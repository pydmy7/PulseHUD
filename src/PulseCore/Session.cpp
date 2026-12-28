#include "Session.h"
#include "FrameSender.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <csignal>
#include <fcntl.h>
#include <memory>
#include <spawn.h>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

#ifdef __APPLE__
#include <crt_externs.h>
#include <mach-o/dyld.h>
#endif

namespace {
constexpr char usage[] = "Usage: PulseHUD [--lower] [--native] -- PROGRAM [ARGS...]\n"
                         "  --lower   Move the FPS display down one line.\n"
                         "  --native  Read FrameSender.h events without enabling the Vulkan layer.\n";
constexpr uint64_t idleNs = 1'500'000'000;
// Signal handlers may run on a graphics driver thread.
static_assert(std::atomic<sig_atomic_t>::is_always_lock_free);
std::atomic<sig_atomic_t> requestedSignal{};

void requestStop(int signal) noexcept { requestedSignal.store(signal, std::memory_order_relaxed); }

class Socket {
  public:
    explicit Socket(int fd) noexcept : fd(fd) {}
    ~Socket() {
        if (fd >= 0) close(fd);
    }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    Socket(Socket&&) = delete;
    Socket& operator=(Socket&&) = delete;
    int get() const noexcept { return fd; }
    int release() noexcept { return std::exchange(fd, -1); }

  private:
    int fd;
};

std::string executableDirectory() {
#ifdef __APPLE__
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::string path(size, '\0');
    if (!size || _NSGetExecutablePath(path.data(), &size) != 0) return {};
    const char* source = path.c_str();
#else
    constexpr auto source = "/proc/self/exe";
#endif
    const std::unique_ptr<char, decltype(&std::free)> absolute(realpath(source, nullptr), std::free);
    if (!absolute) return {};
    const std::string result(absolute.get());
    return result.substr(0, std::max<std::size_t>(1, result.rfind('/')));
}

// Supply a child-specific environment to posix_spawnp. The overlay's Vulkan
// device and its caller's environment must never pick up the capture layer.
std::vector<std::string> environment(int fd, const std::string& layerDir) {
#ifdef __APPLE__
    char** current = *_NSGetEnviron();
#else
    char** current = environ;
#endif
    std::vector<std::string> values;
    for (; *current; ++current)
        values.emplace_back(*current);
    const auto put = [&](std::string key, const std::string& value, bool prepend) {
        key += '=';
        for (auto& entry : values) {
            if (!entry.starts_with(key)) continue;
            const auto prior = entry.substr(key.size());
            if (prepend && !prior.empty()) {
                if ((":" + prior + ":").find(":" + value + ":") == std::string::npos)
                    entry = key + value + ":" + prior;
            } else {
                entry = key + value;
            }
            return;
        }
        values.push_back(key + value);
    };
    put("PULSEHUD_FD", std::to_string(fd), false);
    if (!layerDir.empty()) {
        // The loader ignores VK_ADD_LAYER_PATH when VK_LAYER_PATH is set.
        put(std::getenv("VK_LAYER_PATH") ? "VK_LAYER_PATH" : "VK_ADD_LAYER_PATH", layerDir, true);
        put("VK_INSTANCE_LAYERS", "VK_LAYER_PULSEHUD_capture", true);
    }
    return values;
}
}  // namespace

void Session::restoreSignals() noexcept {
    if (!signalsInstalled) return;
    sigaction(SIGINT, &previousInt, nullptr);
    sigaction(SIGTERM, &previousTerm, nullptr);
    signalsInstalled = false;
}

Session::~Session() {
    restoreSignals();
    if (channel >= 0) close(channel);
}

bool Session::launch(int argc, char** argv, const std::function<bool()>& prepare) {
    if (child >= 0 || channel >= 0) return false;
    bool native = false;
    int program = 1;
    result = 2;
    moveDown = false;
    for (; program < argc; ++program) {
        const std::string_view option = argv[program];
        if (option == "--") {
            ++program;
            break;
        }
        if (option == "--help" || option == "-h") {
            result = 0;
            std::fputs(usage, stderr);
            return false;
        }
        if (option == "--native")
            native = true;
        else if (option == "--lower")
            moveDown = true;
        else if (option.starts_with('-')) {
            std::fprintf(stderr, "PulseHUD: unknown option %s\n%s", argv[program], usage);
            return false;
        } else
            break;
    }
    if (program >= argc || !argv[program][0]) {
        std::fputs(usage, stderr);
        return false;
    }
    result = 1;
    std::string layerDir;
    if (!native) {
        layerDir = executableDirectory();
        if (layerDir.empty() || layerDir.find(':') != std::string::npos ||
            access((layerDir + "/VkLayer_PulseHUD.json").c_str(), R_OK) != 0) {
            std::fputs("PulseHUD: cannot locate VkLayer_PulseHUD.json next to the executable.\n", stderr);
            return false;
        }
    }

    if (prepare && !prepare()) return false;
    std::array<int, 2> pair{};
    if (socketpair(AF_UNIX, SOCK_DGRAM, 0, pair.data()) != 0) {
        std::perror("PulseHUD: socketpair");
        return false;
    }
    // Only the producer endpoint survives exec. Keep it above stderr even
    // when the launcher was invoked with one of the standard streams closed.
    Socket receiver(pair[0]);
    const Socket sender(fcntl(pair[1], F_DUPFD, 3));
    close(pair[1]);
    if (sender.get() < 0 || fcntl(receiver.get(), F_SETFD, FD_CLOEXEC) < 0) {
        std::perror("PulseHUD: configure frame socket");
        return false;
    }
    constexpr int bufferSize = 1024 * 1024;
    setsockopt(sender.get(), SOL_SOCKET, SO_SNDBUF, &bufferSize, sizeof(bufferSize));
#ifdef SO_NOSIGPIPE
    constexpr int noSignal = 1;
    setsockopt(sender.get(), SOL_SOCKET, SO_NOSIGPIPE, &noSignal, sizeof(noSignal));
#endif
    auto values = environment(sender.get(), layerDir);
    std::vector<char*> envp;
    for (auto& entry : values)
        envp.push_back(entry.data());
    envp.push_back(nullptr);

    struct sigaction stop{};
    stop.sa_handler = requestStop;
    sigemptyset(&stop.sa_mask);
    requestedSignal = 0;
    if (sigaction(SIGINT, &stop, &previousInt) == 0) {
        signalsInstalled = sigaction(SIGTERM, &stop, &previousTerm) == 0;
        if (!signalsInstalled) sigaction(SIGINT, &previousInt, nullptr);
    }
    if (!signalsInstalled) {
        std::perror("PulseHUD: configure signals");
        return false;
    }

    pid_t pid = -1;
    const int error = posix_spawnp(&pid, argv[program], nullptr, nullptr, argv + program, envp.data());
    if (error) {
        std::fprintf(stderr, "PulseHUD: %s: %s\n", argv[program], std::strerror(error));
        restoreSignals();
        result = error == ENOENT ? 127 : 126;
        return false;
    }
    child = pid;
    channel = receiver.release();
    return true;
}

bool Session::active() {
    if (child < 0) return false;
    if (const int signal = requestedSignal.exchange(0, std::memory_order_relaxed)) {
        kill(child, signal);
    }
    int status = 0;
    const pid_t pid = waitpid(child, &status, WNOHANG);
    if (pid == 0 || (pid < 0 && errno == EINTR)) return true;
    if (pid < 0) {
        std::perror("PulseHUD: waitpid");
        result = 1;
    } else if (WIFSIGNALED(status)) {
        result = 128 + WTERMSIG(status);
    } else {
        result = WEXITSTATUS(status);
    }
    child = -1;
    restoreSignals();
    return false;
}

int Session::poll() {
    if (channel < 0) return 0;
    // Bound work per tick even if the application is submitting continuously.
    // One extra byte catches overlong datagrams without platform-specific flags.
    for (int i = 0; i < 4096; ++i) {
        pulsehud::FrameEvent frame{};
        std::array<unsigned char, sizeof(frame) + 1> packet{};
        const auto bytes = recv(channel, packet.data(), packet.size(), MSG_DONTWAIT);
        if (bytes < 0) break;
        if (bytes != sizeof(frame)) continue;
        std::memcpy(&frame, packet.data(), sizeof(frame));
        const auto now = pulsehud::nowNs();
        if (frame.version != 1 || !frame.pid || frame.nanoseconds > now || now - frame.nanoseconds > idleNs)
            continue;
        auto& stream = streams[{frame.pid, frame.swapChain}];
        if (!stream.id) stream.id = ++nextStream;
        if (frame.nanoseconds <= stream.last) continue;
        stream.last = frame.nanoseconds;
        rate.add(stream.id, stream.last);
    }
    const auto now = pulsehud::nowNs();
    std::erase_if(streams, [now](const auto& item) { return now - item.second.last > idleNs; });
    return rate.read(now);
}

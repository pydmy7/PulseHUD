#pragma once

// Opt-in POSIX producer. Only the process launched by PulseHUD and its
// descendants inherit this private datagram socket. Never block Present.
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

namespace pulsehud {
#ifdef MSG_NOSIGNAL
inline constexpr int sendFlags = MSG_DONTWAIT | MSG_NOSIGNAL;
#else
inline constexpr int sendFlags = MSG_DONTWAIT;
#endif

struct FrameEvent {
    uint64_t swapChain;
    uint64_t nanoseconds;
    uint32_t pid;
    uint32_t version;
};

[[nodiscard]] inline uint64_t nowNs() noexcept {
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return static_cast<uint64_t>(now.tv_sec) * 1'000'000'000 + now.tv_nsec;
}
}  // namespace pulsehud

inline void pulseSendFrame(uint64_t swapChain) noexcept {
    const int saved = errno;
    static const int channel = [] {
        const char* value = std::getenv("PULSEHUD_FD");
        if (!value || !*value) return -1;
        char* end{};
        const long fd = std::strtol(value, &end, 10);
        if (*end || fd < 3 || fd > std::numeric_limits<int>::max()) return -1;
        return static_cast<int>(fd);
    }();
    if (channel >= 0) {
        const pulsehud::FrameEvent event{swapChain, pulsehud::nowNs(), static_cast<uint32_t>(getpid()), 1};
        send(channel, &event, sizeof(event), pulsehud::sendFlags);
    }
    errno = saved;
}

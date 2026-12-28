#include "FrameSender.h"
#include "Session.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {
void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        std::exit(1);
    }
}

bool start(Session& session, std::vector<std::string> values) {
    std::vector<char*> argv;
    for (auto& value : values)
        argv.push_back(value.data());
    argv.push_back(nullptr);
    return session.launch(static_cast<int>(values.size()), argv.data());
}

int emitFrames(int argc, char** argv) {
    if (argc != 3 || std::strcmp(argv[2], "argument with spaces")) return 10;
    const char* socket = std::getenv("PULSEHUD_FD");
    if (!socket || !std::strcmp(socket, "parent")) return 11;
    const char* layers = std::getenv("VK_INSTANCE_LAYERS");
    if (!layers || std::strcmp(layers, "original")) return 12;
    const int fd = std::atoi(socket);
    const auto start = Clock::now();
    for (int i = 0; i < 30; ++i) {
        std::this_thread::sleep_until(start + i * 20ms);
        pulseSendFrame(42);
        if (i % 3 == 0) {
            pulseSendFrame(43);
            // A second process may use the same swap chain handle. Including
            // it in stream 42 would inflate the estimate from 50 to 67 FPS.
            const pulsehud::FrameEvent other{42, pulsehud::nowNs(), static_cast<uint32_t>(getpid()) + 1, 1};
            send(fd, &other, sizeof(other), pulsehud::sendFlags);
        }
    }
    std::this_thread::sleep_for(1900ms);
    return 23;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && !std::strcmp(argv[1], "--emit")) return emitFrames(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--wait")) {
        std::this_thread::sleep_for(5s);
        return 1;
    }
    setenv("PULSEHUD_FD", "parent", 1);
    setenv("VK_INSTANCE_LAYERS", "original", 1);
    {
        Session session;
        check(!start(session, {argv[0], "--help"}) && session.exitCode() == 0, "help");
        check(!start(session, {argv[0], "--"}) && session.exitCode() == 2, "missing target");
        char native[] = "--native";
        char wait[] = "--wait";
        char* args[] = {argv[0], native, argv[0], wait, nullptr};
        check(!session.launch(4, args, [] { return false; }) && session.exitCode() == 1 && !session.active(),
              "failed overlay preparation must prevent child launch");
        check(!start(session, {argv[0], "--native", "--", "/missing/pulsehud/test/program"}) &&
                  session.exitCode() == 127,
              "unknown executable");
    }
    {
        Session session;
        check(
            start(session, {argv[0], "--native", "--lower", "--", argv[0], "--emit", "argument with spaces"}),
            "launch");
        check(session.lower(), "lower option");
        check(!std::strcmp(std::getenv("PULSEHUD_FD"), "parent"), "parent socket environment");
        check(!std::strcmp(std::getenv("VK_INSTANCE_LAYERS"), "original"), "parent layer environment");
        bool received = false, expired = false;
        const auto end = Clock::now() + 5s;
        while (session.active()) {
            check(Clock::now() < end, "child deadline");
            const int fps = session.poll();
            if (fps >= 47 && fps <= 53) received = true;
            if (received && fps == 0) expired = true;
            std::this_thread::sleep_for(25ms);
        }
        check(session.exitCode() == 23, "propagate child exit status");
        check(received, "separate process and swap chain frame streams");
        check(expired, "expire stale display");
    }
    for (int signal : {SIGINT, SIGTERM}) {
        Session session;
        check(start(session, {argv[0], "--native", "--", argv[0], "--wait"}), "launch interrupt test");
        raise(signal);
        const auto end = Clock::now() + 2s;
        while (session.active()) {
            check(Clock::now() < end, "signal deadline");
            std::this_thread::sleep_for(10ms);
        }
        check(session.exitCode() == 128 + signal, "forward signal and return status");
    }
    std::puts("Session OK");
}

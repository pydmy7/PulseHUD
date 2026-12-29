#include "CaptureRecovery.h"
#include <windows.h>
#include <cstdio>
#include <cstdlib>

namespace {
void check(bool condition, const char* scenario) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", scenario);
    std::exit(1);
}

struct Source : Capture {
    explicit Source(const bool& healthy) : healthy(healthy) {}

    bool poll(uint32_t pid, FrameRate& rate) override {
        if (!pid) return true;
        rate.add(1, 100);
        rate.add(1, 200);
        return healthy;
    }

    const bool& healthy;
};

struct Scenario {
    bool sharedHealthy = false;
    bool localHealthy = true;
    bool sharedAvailable = true;
    bool localAvailable = true;
    unsigned sharedOpens = 0;
    unsigned localOpens = 0;
    FrameRate rate{1000};
    CaptureRecovery recovery;

    explicit Scenario(bool local = false)
        : recovery(std::make_unique<Source>(local ? localHealthy : sharedHealthy), local) {}

    bool poll(uint32_t pid = 1) {
        const auto openShared = [&] {
            ++sharedOpens;
            return sharedAvailable ? std::make_unique<Source>(sharedHealthy) : nullptr;
        };
        const auto openLocal = [&](unsigned long&, const wchar_t* trace) {
            check(!trace, "recovery opens a live session");
            ++localOpens;
            return localAvailable ? std::make_unique<Source>(localHealthy) : nullptr;
        };
        return recovery.poll(pid, rate, openShared, openLocal);
    }
};
}  // namespace

int main() {
    check(!captureTargetExited(GetCurrentProcessId()), "a live PID cannot mask tracking failure");
    check(captureTargetExited(UINT32_MAX), "nonexistent PID");

    Scenario broken;
    check(broken.poll() && !broken.rate.read(200), "discard partial frames on failure");
    check(broken.poll() && broken.sharedOpens == 2 && !broken.localOpens, "retry shared service");
    check(broken.poll() && broken.sharedOpens == 2 && broken.localOpens == 1, "bound shared retries");
    check(broken.poll() && broken.rate.read(200) == 10, "recover FPS on local ETW");
    check(broken.poll(0) && !broken.rate.read(200), "suspending tracking resets samples");

    Scenario transient;
    check(transient.poll() && transient.poll(), "temporary failures");
    transient.sharedHealthy = true;
    check(transient.poll() && transient.rate.read(200) == 10, "service recovered");
    transient.sharedHealthy = false;
    check(transient.poll() && transient.sharedOpens == 3 && !transient.localOpens, "reset retry budget");

    Scenario disconnected;
    disconnected.sharedAvailable = false;
    check(disconnected.poll() && disconnected.localOpens == 1, "fallback immediately if reconnect fails");
    disconnected.localHealthy = false;
    check(disconnected.poll() && disconnected.sharedOpens == 1, "stay on local after fallback");
    check(!disconnected.poll(), "surface repeated local failures");

    Scenario forcedLocal(true);
    forcedLocal.localHealthy = false;
    forcedLocal.localAvailable = false;
    check(!forcedLocal.poll() && !forcedLocal.sharedOpens && forcedLocal.localOpens == 1,
          "--local never opens the shared service");
}

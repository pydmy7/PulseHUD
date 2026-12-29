#pragma once

#include "Capture.h"
#include <utility>

// Some PresentMon versions report a generic failure for an exited process.
[[nodiscard]] bool captureTargetExited(uint32_t pid);

class CaptureRecovery {
  public:
    CaptureRecovery(std::unique_ptr<Capture> source, bool local) : source(std::move(source)), local(local) {}

    [[nodiscard]] bool poll(uint32_t pid, FrameRate& rate, auto openShared, auto openLocal) {
        if (pid != previous) {
            previous = pid;
            rate.reset();
        }
        if (source->poll(pid, rate)) {
            failures = 0;
            return true;
        }

        // Release the old session before opening another. Only a working poll,
        // not successfully opening the service, resets the retry budget.
        rate.reset();
        source.reset();
        ++failures;
        if (!local) {
            if (failures < 3) source = openShared();
            if (source) return true;
            local = true;
            failures = 0;
        } else if (failures > 1) {
            return false;
        }
        unsigned long error = 0;
        source = openLocal(error, nullptr);
        return source != nullptr;
    }

  private:
    std::unique_ptr<Capture> source;
    bool local;
    uint32_t previous = 0;
    unsigned failures = 0;
};

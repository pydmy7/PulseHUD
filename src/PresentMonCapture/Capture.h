#pragma once

#include "FrameRate.h"
#include <cstdint>
#include <memory>

class Capture {
  protected:
    Capture() = default;

  public:
    Capture(const Capture&) = delete;
    Capture& operator=(const Capture&) = delete;
    Capture(Capture&&) = delete;
    Capture& operator=(Capture&&) = delete;
    virtual ~Capture() = default;

    // A zero PID suspends tracking. A false return requires opening a new source.
    [[nodiscard]] virtual bool poll(uint32_t processId, FrameRate& rate) = 0;
};

[[nodiscard]] std::unique_ptr<Capture> openSharedCapture();
[[nodiscard]] std::unique_ptr<Capture> openLocalCapture(unsigned long& error,
                                                        const wchar_t* traceFile = nullptr);

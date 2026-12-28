#pragma once

#include <windows.h>
#include <chrono>
#include <memory>

// A Chromium window belongs to the browser process, while the GPU process
// owns its swap chains. Keep the window itself for overlay placement.
class PresentationTarget {
  public:
    [[nodiscard]] DWORD resolve(HWND foreground, DWORD pinnedPid = 0);

  private:
    DWORD browserPid = 0;
    std::unique_ptr<void, decltype(&CloseHandle)> gpuProcess{nullptr, CloseHandle};
    std::chrono::steady_clock::time_point retryAfter{};
};

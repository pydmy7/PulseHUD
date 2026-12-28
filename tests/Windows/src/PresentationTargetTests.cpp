#include "PresentationTarget.h"

#include <bit>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <memory>
#include <string>
#include <type_traits>

namespace {
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
using Window = std::unique_ptr<std::remove_pointer_t<HWND>, decltype(&DestroyWindow)>;

bool expectPid(const char* scenario, DWORD actual, DWORD expected) {
    if (actual == expected) return true;
    std::fprintf(stderr, "%s: expected PID %lu, got %lu\n", scenario, expected, actual);
    return false;
}

int testTarget() {
    const auto setName = std::bit_cast<decltype(&SetThreadDescription)>(
        GetProcAddress(GetModuleHandleW(L"KernelBase.dll"), "SetThreadDescription"));
    if (!setName) return 77;

    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = DefWindowProcW;
    wc.lpszClassName = L"Chrome_WidgetWin_1";
    if (!RegisterClassW(&wc)) return 1;
    const auto hiddenWindow = [instance = wc.hInstance](const wchar_t* name) {
        return Window{
            CreateWindowExW(0, name, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, instance, nullptr),
            DestroyWindow};
    };
    const auto browser = hiddenWindow(wc.lpszClassName);
    const auto ordinary = hiddenWindow(L"STATIC");
    if (!browser || !ordinary) return 1;

    const DWORD parent = GetCurrentProcessId();
    const auto eventName = L"Local\\PulseHUD.TestGpu." + std::to_wstring(parent);
    const Handle stop{CreateEventW(nullptr, TRUE, FALSE, eventName.c_str()), CloseHandle};
    wchar_t path[32768]{};
    if (!stop || !GetModuleFileNameW(nullptr, path, ARRAYSIZE(path))) return 1;
    auto command = L"PresentationTargetTests --gpu-child " + eventName;
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(path, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                        &startup, &child))
        return 1;
    const Handle process{child.hProcess, CloseHandle};
    const Handle thread{child.hThread, CloseHandle};

    // Name the new primary thread through our own handle before taking the first snapshot.
    PresentationTarget target;
    const bool matched = SUCCEEDED(setName(thread.get(), L"CrGpuMain")) &&
                         expectPid("browser", target.resolve(browser.get()), child.dwProcessId) &&
                         expectPid("ordinary window", target.resolve(ordinary.get()), parent) &&
                         expectPid("pinned PID", target.resolve(browser.get(), parent), parent) &&
                         expectPid("cached GPU", target.resolve(browser.get()), child.dwProcessId);
    SetEvent(stop.get());
    if (WaitForSingleObject(process.get(), 5000) != WAIT_OBJECT_0) return 1;
    return matched && expectPid("GPU exited", target.resolve(browser.get()), parent) ? 0 : 1;
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc == 1) return testTarget();
    if (argc != 3) return 2;
    if (std::wcscmp(argv[1], L"--gpu-child") == 0) {
        // Exit independently if the parent crashes or is stopped by the test runner.
        const Handle stop{OpenEventW(SYNCHRONIZE, FALSE, argv[2]), CloseHandle};
        return stop && WaitForSingleObject(stop.get(), 10000) == WAIT_OBJECT_0 ? 0 : 1;
    }
    if (std::wcscmp(argv[1], L"--resolve") == 0) {
        const auto window =
            reinterpret_cast<HWND>(static_cast<std::uintptr_t>(std::wcstoull(argv[2], nullptr, 0)));
        const DWORD pid = PresentationTarget{}.resolve(window);
        std::printf("%lu\n", pid);
        return pid ? 0 : 1;
    }
    return 2;
}

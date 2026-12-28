#include "PresentationTarget.h"

#include <tlhelp32.h>
#include <bit>
#include <string_view>
#include <unordered_set>

namespace {
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;

Handle findGpuProcess(DWORD browserPid) {
    // Windows 10 1607 only exports this function from KernelBase.
    static const auto describe = std::bit_cast<decltype(&GetThreadDescription)>(
        GetProcAddress(GetModuleHandleW(L"KernelBase.dll"), "GetThreadDescription"));
    if (!describe) return {nullptr, CloseHandle};

    const auto raw = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS | TH32CS_SNAPTHREAD, 0);
    if (raw == INVALID_HANDLE_VALUE) return {nullptr, CloseHandle};
    const Handle snapshot{raw, CloseHandle};
    std::unordered_set<DWORD> children;
    PROCESSENTRY32W process{sizeof(process)};
    for (auto ok = Process32FirstW(raw, &process); ok; ok = Process32NextW(raw, &process)) {
        if (process.th32ParentProcessID == browserPid) children.insert(process.th32ProcessID);
    }

    THREADENTRY32 entry{sizeof(entry)};
    for (auto ok = Thread32First(raw, &entry); ok; ok = Thread32Next(raw, &entry)) {
        if (!children.contains(entry.th32OwnerProcessID)) continue;
        const Handle thread{OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ThreadID),
                            CloseHandle};
        if (!thread || GetProcessIdOfThread(thread.get()) != entry.th32OwnerProcessID) continue;
        PWSTR name = nullptr;
        if (FAILED(describe(thread.get(), &name)) || !name) continue;
        const std::unique_ptr<wchar_t, decltype(&LocalFree)> description{name, LocalFree};
        if (std::wstring_view{description.get()} != L"CrGpuMain") continue;
        // The snapshot may still contain a process that has already exited.
        Handle gpu{
            OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, entry.th32OwnerProcessID),
            CloseHandle};
        if (gpu && WaitForSingleObject(gpu.get(), 0) == WAIT_TIMEOUT) return gpu;
    }
    return {nullptr, CloseHandle};
}
}  // namespace

DWORD PresentationTarget::resolve(HWND foreground, DWORD pinnedPid) {
    if (pinnedPid) return pinnedPid;
    DWORD pid = 0;
    if (foreground) GetWindowThreadProcessId(foreground, &pid);
    if (!pid) return 0;
    wchar_t className[64]{};
    if (!GetClassNameW(foreground, className, ARRAYSIZE(className)) ||
        !std::wstring_view{className}.starts_with(L"Chrome_WidgetWin_"))
        return pid;

    const auto now = std::chrono::steady_clock::now();
    if (browserPid == pid) {
        if (gpuProcess) {
            if (WaitForSingleObject(gpuProcess.get(), 0) == WAIT_TIMEOUT)
                return GetProcessId(gpuProcess.get());
        } else if (now < retryAfter) {
            return pid;
        }
    }

    // Reuse the live process handle across polls. Recheck on GPU restart, and
    // throttle misses while the browser starts or runs without a GPU process.
    browserPid = pid;
    gpuProcess = findGpuProcess(pid);
    retryAfter = now + std::chrono::seconds{3};
    return gpuProcess ? GetProcessId(gpuProcess.get()) : pid;
}

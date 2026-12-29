#include "CaptureRecovery.h"
#include "PresentMonAPI.h"
#include <windows.h>
#include <bit>
#include <cstddef>
#include <cwchar>
#include <iterator>
#include <type_traits>
#include <utility>

#pragma comment(lib, "advapi32.lib")

bool captureTargetExited(uint32_t pid) {
    const auto process = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!process) return GetLastError() == ERROR_INVALID_PARAMETER;
    const auto result = WaitForSingleObject(process, 0);
    CloseHandle(process);
    return result == WAIT_OBJECT_0;
}

namespace {

bool missingTarget(PM_STATUS status, uint32_t pid) {
    return status == PM_STATUS_INVALID_PID || (status == PM_STATUS_FAILURE && captureTargetExited(pid));
}

HMODULE loadMiddleware() {
    // Trust the machine-wide installation only. Never search the current
    // directory or PATH for the middleware or its dependencies.
    wchar_t path[1024]{};
    DWORD bytes = sizeof(path);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Intel\\PresentMon\\Service", L"sharedMiddlewarePath",
                     RRF_RT_REG_SZ, nullptr, path, &bytes) != ERROR_SUCCESS)
        return nullptr;
    const bool drive = (path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z');
    if (!drive || path[1] != L':' || path[2] != L'\\' ||
        _wcsicmp(std::wcsrchr(path, L'\\') + 1, L"PresentMonAPI2.dll") != 0)
        return nullptr;
    return LoadLibraryExW(path, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
}

struct Frame {
    uint64_t swapChain;
    uint64_t presentQpc;
};

class SharedCapture final : public Capture {
    HMODULE module = loadMiddleware();
    PM_SESSION_HANDLE session = nullptr;
    PM_FRAME_QUERY_HANDLE query = nullptr;
    uint32_t tracked = 0;
    decltype(&pmCloseSession) closeSession = nullptr;
    decltype(&pmFreeFrameQuery) freeQuery = nullptr;
    decltype(&pmStartTrackingProcess) start = nullptr;
    decltype(&pmStopTrackingProcess) stop = nullptr;
    decltype(&pmConsumeFrames) consume = nullptr;

    template <class T>
        requires std::is_function_v<std::remove_pointer_t<T>>
    bool bind(T& function, const char* name) const noexcept {
        function = std::bit_cast<T>(GetProcAddress(module, name));
        return function != nullptr;
    }

  public:
    ~SharedCapture() override {
        if (tracked) stop(session, tracked);
        if (query) freeQuery(query);
        if (session) closeSession(session);
        if (module) FreeLibrary(module);
    }

    bool open() {
        decltype(&pmGetApiVersion) getVersion{};
        decltype(&pmOpenSession) openSession{};
        decltype(&pmRegisterFrameQuery) registerQuery{};
        decltype(&pmSetEtwFlushPeriod) setFlush{};
        if (!module || !bind(getVersion, "pmGetApiVersion") || !bind(openSession, "pmOpenSession") ||
            !bind(closeSession, "pmCloseSession") || !bind(registerQuery, "pmRegisterFrameQuery") ||
            !bind(freeQuery, "pmFreeFrameQuery") || !bind(start, "pmStartTrackingProcess") ||
            !bind(stop, "pmStopTrackingProcess") || !bind(consume, "pmConsumeFrames") ||
            !bind(setFlush, "pmSetEtwFlushPeriod"))
            return false;

        PM_VERSION version{};
        if (getVersion(&version) != PM_STATUS_SUCCESS || version.major != PM_API_VERSION_MAJOR ||
            version.minor < PM_API_VERSION_MINOR)
            return false;
        if (openSession(&session) != PM_STATUS_SUCCESS || !session ||
            setFlush(session, 100) != PM_STATUS_SUCCESS)
            return false;

        PM_QUERY_ELEMENT fields[] = {
            {PM_METRIC_SWAP_CHAIN_ADDRESS, PM_STAT_NONE},
            {PM_METRIC_PRESENT_START_QPC, PM_STAT_NONE},
        };
        uint32_t size = 0;
        return registerQuery(session, &query, fields, std::size(fields), &size) == PM_STATUS_SUCCESS &&
               query && size == sizeof(Frame) && fields[0].dataOffset == offsetof(Frame, swapChain) &&
               fields[0].dataSize == sizeof(uint64_t) &&
               fields[1].dataOffset == offsetof(Frame, presentQpc) && fields[1].dataSize == sizeof(uint64_t);
    }

    bool poll(uint32_t processId, FrameRate& rate) override {
        if (processId != tracked) {
            if (tracked) {
                const auto status = stop(session, tracked);
                if (status != PM_STATUS_SUCCESS && !missingTarget(status, tracked)) return false;
                tracked = 0;
            }
            if (!processId) return true;
            const auto status = start(session, processId);
            if (status != PM_STATUS_SUCCESS) return missingTarget(status, processId);
            tracked = processId;
        }
        if (!tracked) return true;

        // Drain backlogs in bounded batches so a busy producer cannot block the UI.
        Frame frames[512];
        for (int batch = 0; batch < 8; ++batch) {
            uint32_t count = static_cast<uint32_t>(std::size(frames));
            const auto status = consume(query, tracked, reinterpret_cast<uint8_t*>(frames), &count);
            if (missingTarget(status, tracked)) {
                stop(session, std::exchange(tracked, 0));
                return true;
            }
            if (status != PM_STATUS_SUCCESS || count > std::size(frames)) return false;
            for (uint32_t i = 0; i < count; ++i)
                rate.add(frames[i].swapChain, frames[i].presentQpc);
            if (count < std::size(frames)) break;
        }
        return true;
    }
};

}  // namespace

std::unique_ptr<Capture> openSharedCapture() {
    auto capture = std::make_unique<SharedCapture>();
    if (!capture->open()) return nullptr;
    return capture;
}

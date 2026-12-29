#include "Capture.h"

#include <atomic>
#include <string>
#include <system_error>
#include <thread>
#include <vector>
#include <PresentData/PresentMonTraceConsumer.hpp>
#include <PresentData/PresentMonTraceSession.hpp>

namespace {
class LocalCapture final : public Capture {
    PMTraceConsumer consumer;
    PMTraceSession session;
    std::atomic<bool> ended = false;
    uint32_t tracked = 0;
    std::vector<std::shared_ptr<PresentEvent>> events;
    std::vector<ProcessEvent> processes;
    // Destroyed first, so the reader joins while the session and ended are still alive.
    std::jthread reader;

  public:
    ~LocalCapture() override { session.Stop(); }

    ULONG start(const wchar_t* traceFile) {
        DWORD desktopSession = 0;
        ProcessIdToSessionId(GetCurrentProcessId(), &desktopSession);
        const auto name = L"PulseHUD.528B4210-61F6-4BC1-B1C7-95173E00741B." + std::to_wstring(desktopSession);
        consumer.mFilteredProcessIds = true;
        // Count application presentations without waiting for the compositor to
        // display them. Hidden or covered windows may never reach scan-out.
        consumer.mTrackDisplay = false;
        LARGE_INTEGER freq{};
        QueryPerformanceFrequency(&freq);
        consumer.mDeferralTimeLimit = freq.QuadPart / 2;
        session.mPMConsumer = &consumer;
        auto status = session.Start(traceFile, name.c_str());
        // A forced termination can leave our own named ETW session running.
        // The application mutex prevents a second instance in this desktop session.
        if (!traceFile && status == ERROR_ALREADY_EXISTS) {
            const auto stopped = StopNamedTraceSession(name.c_str());
            if (stopped == ERROR_ACCESS_DENIED || stopped == ERROR_PRIVILEGE_NOT_HELD) return stopped;
            status = session.Start(nullptr, name.c_str());
        }
        if (status != ERROR_SUCCESS) return status;

        if (traceFile) {
            consumer.mDisableOfflineBackpressure = true;
            return ERROR_SUCCESS;
        }
        try {
            reader = std::jthread([this, trace = session.mTraceHandle]() mutable {
                ProcessTrace(&trace, 1, nullptr, nullptr);
                ended = true;
            });
        } catch (const std::system_error&) {
            return ERROR_NO_SYSTEM_RESOURCES;
        }
        return ERROR_SUCCESS;
    }

    bool poll(uint32_t pid, FrameRate& rate) override {
        if (ended) return false;
        if (pid != tracked) {
            if (tracked) consumer.RemoveTrackedProcessForFiltering(tracked);
            if (pid) consumer.AddTrackedProcessForFiltering(pid);
            tracked = pid;
        }
        if (session.mIsRealtimeSession) {
            // Flush our session only. The default ETW delivery interval can
            // exceed one second, particularly when the game is frame limited.
            if (tracked) {
                struct : EVENT_TRACE_PROPERTIES {
                    wchar_t name[MAX_PATH];
                } props{};
                props.Wnode.BufferSize = sizeof(props);
                props.LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
                const auto status =
                    ControlTraceW(session.mSessionHandle, nullptr, &props, EVENT_TRACE_CONTROL_FLUSH);
                if (status == ERROR_WMI_INSTANCE_NOT_FOUND || status == ERROR_INVALID_HANDLE) return false;
            }
        } else {
            auto trace = session.mTraceHandle;
            if (ProcessTrace(&trace, 1, nullptr, nullptr) != ERROR_SUCCESS) return false;
            ended = true;
        }

        processes.clear();
        consumer.DequeueProcessEvents(processes);
        consumer.DequeuePresentEvents(events);
        for (const auto& event : events) {
            if (event->ProcessId == pid && !event->IsLost && !event->PresentFailed) {
                rate.add(event->SwapChainAddress, event->PresentStartTime);
            }
        }
        return true;
    }
};
}  // namespace

std::unique_ptr<Capture> openLocalCapture(unsigned long& error, const wchar_t* traceFile) {
    auto capture = std::make_unique<LocalCapture>();
    error = capture->start(traceFile);
    if (error != ERROR_SUCCESS) return {};
    return capture;
}

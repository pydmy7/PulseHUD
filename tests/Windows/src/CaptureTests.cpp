#include "Capture.h"
#include "FrameSourceStats.h"
#include "Options.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
struct Sample {
    uint64_t qpc;
    int fps;
};

int fail(const char* what) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    return 1;
}

int replay(const wchar_t* file, DWORD pid, uint64_t first, uint64_t last, unsigned frames) {
    DWORD error = 0;
    auto source = openLocalCapture(error, file);
    if (!source) return fail("open recorded ETW events");
    constexpr uint64_t frequency = 10'000'000;
    const auto expected = std::lround((frames - 1.0) * frequency / (last - first));
    FrameRate rate(frequency);
    if (!source->poll(pid, rate)) return fail("read recorded events");
    const int fps = rate.read(last);
    std::printf("ETL replay PID %lu: %d FPS (reference %ld)\n", pid, fps, expected);
    return fps == expected ? 0 : fail("recorded presentation rate");
}

int replay(const wchar_t* file) {
    // PresentMon v2.3.1 Tests/Gold/test_case_0.csv, Presenter.exe (D3D9).
    const int d3d9 = replay(file, 10792, 2'077'944'157, 2'080'513'157, 18);
    // The ETL has 19 DxgKrnl Flip_Info submissions for this PID, including
    // two at the end with no display completion in the reference CSV.
    const int kernel = replay(file, 11112, 2'103'880'791, 2'106'899'405, 19);
    return d3d9 || kernel;
}

int verify(const FrameSourceStats& stats, uint64_t frequency, const std::vector<Sample>& samples) {
    if (stats.frames < 2 || stats.lastQpc <= stats.firstQpc || stats.lastQpc - stats.firstQpc < 2 * frequency)
        return fail("not enough successful Present calls");
    const double actual =
        (stats.frames - 1) * static_cast<double>(frequency) / (stats.lastQpc - stats.firstQpc);
    const double tolerance = std::max(2.0, actual * 0.10);
    int stable = 0, matched = 0, expired = 0;
    for (const auto& sample : samples) {
        // Wait for a full rolling window after the source's warm-up period.
        if (sample.qpc >= stats.firstQpc + frequency && sample.qpc <= stats.lastQpc) {
            ++stable;
            if (sample.fps > 0 && std::abs(sample.fps - actual) <= tolerance) ++matched;
        } else if (sample.qpc > stats.lastQpc + frequency * 3 / 2) {
            if (sample.fps != 0) return fail("reading did not expire after Present stopped");
            ++expired;
        }
    }
    std::printf("Observed %.2f FPS, %d/%d within %.2f FPS, %d expired samples\n", actual, matched, stable,
                tolerance, expired);
    if (stable < 5 || matched * 4 < stable * 3) return fail("captured FPS differs from Present cadence");
    return expired ? 0 : fail("no samples after expiry");
}

int runLive(Capture& source, const wchar_t* program, const wchar_t* fps, uint64_t frequency) {
    HANDLE readEnd{}, writeEnd{};
    if (!CreatePipe(&readEnd, &writeEnd, nullptr, 0)) return fail("create measurement pipe");
    const Handle reader{readEnd, CloseHandle};
    Handle writer{writeEnd, CloseHandle};
    if (!SetHandleInformation(writeEnd, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT))
        return fail("configure measurement pipe");
    auto command = std::wstring(L"FrameSource --test ") + fps + L" " +
                   std::to_wstring(reinterpret_cast<uintptr_t>(writeEnd));
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(program, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr,
                        &startup, &child))
        return fail("launch FrameSource");
    const Handle process{child.hProcess, CloseHandle};
    CloseHandle(child.hThread);
    writer.reset();

    FrameRate rate(frequency);
    std::vector<Sample> samples;
    const auto deadline = GetTickCount64() + 20000;
    while (WaitForSingleObject(process.get(), 200) == WAIT_TIMEOUT) {
        if (GetTickCount64() > deadline) return fail("FrameSource timeout");
        if (!source.poll(child.dwProcessId, rate)) return fail("poll live capture");
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        samples.push_back({static_cast<uint64_t>(now.QuadPart), rate.read(now.QuadPart)});
        std::printf("%d ", samples.back().fps);
    }
    std::puts("");
    DWORD code = 0;
    if (!GetExitCodeProcess(process.get(), &code)) return fail("read FrameSource exit status");
    if (code == 77) {
        std::puts("SKIP: D3D11 hardware or hidden swap chain unavailable");
        return 77;
    }
    if (code != 0) return fail("FrameSource failed");
    FrameSourceStats stats;
    DWORD bytes = 0;
    if (!ReadFile(reader.get(), &stats, sizeof(stats), &bytes, nullptr) || bytes != sizeof(stats))
        return fail("read FrameSource measurements");
    return verify(stats, frequency, samples);
}

int observe(Capture& source, DWORD pid, uint64_t frequency) {
    FrameRate rate(frequency);
    bool measured = false;
    for (int i = 0; i < 26; ++i) {
        if (!source.poll(pid, rate)) return fail("capture");
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        const int fps = rate.read(now.QuadPart);
        measured |= fps > 0;
        std::printf("%d ", fps);
        std::fflush(stdout);
        Sleep(200);
    }
    std::puts("");
    if (!source.poll(0, rate)) return fail("stop tracking");
    return measured ? 0 : fail("no nonzero FPS reading");
}

int usage() {
    std::fprintf(stderr, "Usage: CaptureTests FILE.etl | (local|shared) PID | "
                         "--live (local|shared) FrameSource.exe (30|60)\n");
    return 2;
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc == 2) return replay(argv[1]);
    const bool live = argc == 5 && std::wstring_view(argv[1]) == L"--live";
    if (!live && argc != 3) return usage();
    const std::wstring_view backend = argv[live ? 2 : 1];
    const bool local = backend == L"local";
    if (!local && backend != L"shared") return usage();
    DWORD pid = 0;
    if (live) {
        const std::wstring_view fps = argv[4];
        if (fps != L"30" && fps != L"60") return usage();
    } else {
        pid = parsePid(argv[2]).value_or(0);
        if (!pid) return usage();
    }

    // Local capture reclaims abandoned ETW sessions. Hold the same mutex as
    // PulseHUD so this probe can never reclaim a running instance's session.
    Handle mutex{nullptr, CloseHandle};
    if (local) {
        mutex.reset(CreateMutexW(nullptr, FALSE, instanceMutex));
        const auto status = GetLastError();
        if (status == ERROR_ALREADY_EXISTS || (!mutex && status == ERROR_ACCESS_DENIED)) {
            std::puts("SKIP: PulseHUD local capture is already in use");
            return live ? 77 : 2;
        }
        if (!mutex) return fail("create PulseHUD mutex");
    }
    DWORD error = 0;
    auto source = local ? openLocalCapture(error) : openSharedCapture();
    if (!source) {
        if (!local || error == ERROR_ACCESS_DENIED || error == ERROR_PRIVILEGE_NOT_HELD) {
            std::puts(local ? "SKIP: no permission to start local ETW"
                            : "SKIP: compatible PresentMon shared service unavailable");
            return live ? 77 : 2;
        }
        std::fprintf(stderr, "Could not start local capture (error %lu)\n", error);
        return 1;
    }
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    return live ? runLive(*source, argv[3], argv[4], frequency.QuadPart)
                : observe(*source, pid, frequency.QuadPart);
}

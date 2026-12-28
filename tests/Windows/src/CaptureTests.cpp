#include "Capture.h"
#include <windows.h>
#include <cstdio>
#include <cstdlib>

static void check(bool condition, const char* what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        std::exit(1);
    }
}

int wmain(int argc, wchar_t** argv) {

    if (argc == 1) return 0;
    DWORD error = 0;
    if (argc == 2) {
        // PresentMon v2.3.1 Tests/Gold/test_case_0.etl, Presenter.exe.
        auto source = openLocalCapture(error, argv[1]);
        check(source != nullptr, "open recorded ETW events");
        FrameRate rate(10000000);
        check(source->poll(10792, rate), "read recorded events");
        int fps = rate.read(2080513157);
        std::printf("ETL replay: %d FPS\n", fps);
        check(fps == 69, "recorded presentation rate");
        return 0;
    }

    auto source = wcscmp(argv[1], L"local") == 0 ? openLocalCapture(error) : openSharedCapture();
    if (!source) {
        std::printf("Could not start capture (error %lu)\n", error);
        return 2;
    }
    const auto pid = wcstoul(argv[2], nullptr, 10);
    LARGE_INTEGER freq{}, now{};
    QueryPerformanceFrequency(&freq);
    FrameRate rate(freq.QuadPart);
    for (int i = 0; i < 26; ++i) {
        check(source->poll(pid, rate), "capture");
        QueryPerformanceCounter(&now);
        std::printf("%d ", rate.read(now.QuadPart));
        std::fflush(stdout);
        Sleep(200);
    }
    std::puts("");
    check(source->poll(0, rate), "stop tracking");
}

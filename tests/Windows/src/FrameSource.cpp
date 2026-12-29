// A paced D3D11 workload for comparing the overlay with actual Present calls.
#include "FrameSourceStats.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "d3d11.lib")

using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;

static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static double ParseNumber(const char* arg) {
    char* end = nullptr;
    double value = std::strtod(arg, &end);
    return *end == '\0' && std::isfinite(value) ? value : 0.0;
}

int main(int argc, char** argv) {
    const bool test = argc == 4 && !std::strcmp(argv[1], "--test");
    const double fps = argc > 1 ? ParseNumber(argv[test ? 2 : 1]) : 60.0;
    const double seconds = test ? 3.5 : (argc > 2 ? ParseNumber(argv[2]) : 8.0);
    if ((!test && argc > 3) || fps <= 0 || seconds <= 0) {
        std::fprintf(stderr, "Usage: FrameSource.exe [fps] [seconds]\n");
        return 1;
    }

    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = WindowProc;
    wc.lpszClassName = L"FrameSource";
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    if (!RegisterClassW(&wc)) return 1;
    HWND window =
        CreateWindowExW(0, wc.lpszClassName, L"FrameSource (D3D11)", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                        CW_USEDEFAULT, 800, 450, nullptr, nullptr, wc.hInstance, nullptr);
    if (!window) return 1;

    DXGI_SWAP_CHAIN_DESC desc{};
    desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.OutputWindow = window;
    desc.Windowed = TRUE;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGISwapChain> chain;
    ComPtr<ID3D11Texture2D> buffer;
    ComPtr<ID3D11RenderTargetView> target;
    const auto created =
        D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
                                      D3D11_SDK_VERSION, &desc, &chain, &device, nullptr, &context);
    if (test && (created == DXGI_ERROR_UNSUPPORTED || created == DXGI_ERROR_NOT_CURRENTLY_AVAILABLE ||
                 created == DXGI_ERROR_NOT_FOUND))
        return 77;
    if (FAILED(created) || FAILED(chain->GetBuffer(0, IID_PPV_ARGS(&buffer))) ||
        FAILED(device->CreateRenderTargetView(buffer.Get(), nullptr, &target))) {
        std::fprintf(stderr, "Failed to create D3D11 render target.\n");
        return 1;
    }

    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                          TIMER_MODIFY_STATE | SYNCHRONIZE);
    if (!timer) timer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    if (!timer) return 1;
    if (!test) ShowWindow(window, SW_SHOW);
    std::printf("PID %lu, target %.2f FPS for %.2f seconds\n", GetCurrentProcessId(), fps, seconds);
    std::fflush(stdout);

    const float blue[] = {0.53f, 0.69f, 0.80f, 1.0f};
    const auto start = Clock::now();
    const auto elapsed = [&]() { return std::chrono::duration<double>(Clock::now() - start).count(); };
    FrameSourceStats stats;
    unsigned long long frames = 0;
    double next = 0;
    int result = 0;
    while (IsWindow(window)) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        const double now = elapsed();
        if (!IsWindow(window) || now >= seconds) break;
        if (now < next) {
            LARGE_INTEGER due{};
            due.QuadPart = -std::max(1LL, std::llround((std::min({next, seconds, now + 1.0}) - now) * 1e7));
            if (!SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) ||
                MsgWaitForMultipleObjects(1, &timer, FALSE, INFINITE, QS_ALLINPUT) == WAIT_FAILED) {
                result = 1;
                break;
            }
            continue;
        }
        context->ClearRenderTargetView(target.Get(), blue);
        LARGE_INTEGER timestamp{};
        if (test) QueryPerformanceCounter(&timestamp);
        const auto status = chain->Present(0, 0);
        if (test && status == DXGI_STATUS_OCCLUDED) return 77;
        if (FAILED(status)) {
            std::fprintf(stderr, "Present failed.\n");
            result = 1;
            break;
        }
        if (test && now >= 0.5) {
            if (stats.frames == 0) stats.firstQpc = timestamp.QuadPart;
            stats.lastQpc = timestamp.QuadPart;
            ++stats.frames;
        }
        ++frames;
        // Anchor the schedule to start and skip missed slots after a stall.
        next = (std::floor(now * fps) + 1) / fps;
    }
    const double duration = elapsed();
    std::printf("%llu frames in %.3f seconds, observed %.2f FPS\n", frames, duration,
                static_cast<double>(frames) / duration);
    CloseHandle(timer);
    if (test && !result) {
        const auto writer =
            reinterpret_cast<HANDLE>(static_cast<uintptr_t>(std::strtoull(argv[3], nullptr, 10)));
        DWORD bytes = 0;
        if (!WriteFile(writer, &stats, sizeof(stats), &bytes, nullptr) || bytes != sizeof(stats)) return 1;
        CloseHandle(writer);
        // Keep the PID and swap chain alive while the captured rate expires.
        Sleep(2100);
    }
    if (IsWindow(window)) DestroyWindow(window);
    return result;
}

#include "Capture.h"
#include "PresentationTarget.h"
#include "Overlay.h"
#include <objidl.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <atomic>
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <system_error>
#include <thread>
#include <type_traits>

namespace {
constexpr wchar_t windowClass[] = L"PulseHUD.Overlay";
constexpr wchar_t title[] = L"PulseHUD";
constexpr UINT trayMessage = WM_APP + 1;
constexpr UINT sampleMessage = WM_APP + 2;
constexpr UINT showMessage = WM_APP + 3;
constexpr UINT captureLost = WM_APP + 4;
constexpr UINT hotkeyId = 1;
enum class MenuItem : UINT_PTR { ShowFps = 1, ExitApp, MoveDown };
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
using PopupMenu = std::unique_ptr<std::remove_pointer_t<HMENU>, decltype(&DestroyMenu)>;
const bool chinese = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE;

struct Options {
    bool local = false;
    bool gdi = false;
    bool retry = false;
    DWORD pinnedPid = 0;
};

Options parseOptions() {
    Options options;
    int count = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!args) return options;
    for (int i = 1; i < count; ++i) {
        if (!wcscmp(args[i], L"--elevated")) options.retry = true;
        if (!wcscmp(args[i], L"--local")) options.local = true;
        if (!wcscmp(args[i], L"--gdi")) options.gdi = true;
        if (!wcscmp(args[i], L"--pid") && i + 1 < count) {
            options.pinnedPid = wcstoul(args[++i], nullptr, 10);
        }
    }
    LocalFree(args);
    return options;
}

struct Overlay {
    std::unique_ptr<Hud> hud;
    HWND window = nullptr;
    HWND foreground = nullptr;
    HMONITOR monitor = nullptr;
    int displayed = -1;
    std::atomic<bool> visible = true;
    NOTIFYICONDATAW tray{sizeof(NOTIFYICONDATAW)};
    bool hotkey = false;
    bool lower = false;
    UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    void init(HWND hwnd) {
        window = hwnd;
        // Explorer and subsequent launches usually run without elevation,
        // even if Windows required elevation for our local ETW session.
        ChangeWindowMessageFilterEx(hwnd, showMessage, MSGFLT_ALLOW, nullptr);
        if (taskbarCreated) ChangeWindowMessageFilterEx(hwnd, taskbarCreated, MSGFLT_ALLOW, nullptr);
        hotkey = RegisterHotKey(hwnd, hotkeyId, MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT, VK_F10) != 0;
        tray.hWnd = hwnd;
        tray.uID = 1;
        tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        tray.uCallbackMessage = trayMessage;
        tray.hIcon = reinterpret_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101),
                                                        IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                                        GetSystemMetrics(SM_CYSMICON), LR_SHARED));
        wcscpy_s(tray.szTip, hotkey ? L"PulseHUD  ·  Ctrl + Shift + F10" : title);
        Shell_NotifyIconW(NIM_ADD, &tray);
        update(GetForegroundWindow(), 0);
    }

    void update(HWND target, int fps) {
        if (!visible) return;
        const auto screen = MonitorFromWindow(target, MONITOR_DEFAULTTOPRIMARY);
        if (fps != displayed || screen != monitor) {
            if (drawOverlay(window, screen, fps, lower, hud.get())) {
                monitor = screen;
                displayed = fps;
            }
        }
        if (target != foreground || !IsWindowVisible(window)) {
            SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
            foreground = target;
        }
    }

    void toggle() {
        visible = !visible;
        if (visible)
            update(GetForegroundWindow(), 0);
        else
            ShowWindow(window, SW_HIDE);
    }

    void menu() const {
        const PopupMenu popup{CreatePopupMenu(), DestroyMenu};
        if (!popup) return;
        std::wstring item = chinese ? L"显示帧率" : L"Show FPS";
        if (hotkey) item += L"\tCtrl+Shift+F10";
        AppendMenuW(popup.get(), visible ? MF_CHECKED : MF_UNCHECKED,
                    static_cast<UINT_PTR>(MenuItem::ShowFps), item.c_str());
        AppendMenuW(popup.get(), lower ? MF_CHECKED : MF_UNCHECKED, static_cast<UINT_PTR>(MenuItem::MoveDown),
                    chinese ? L"下移一行" : L"Move down one line");
        AppendMenuW(popup.get(), MF_SEPARATOR, 0, nullptr);
        AppendMenuW(popup.get(), MF_STRING, static_cast<UINT_PTR>(MenuItem::ExitApp),
                    chinese ? L"退出" : L"Exit");
        POINT pt{};
        GetCursorPos(&pt);
        SetForegroundWindow(window);
        TrackPopupMenu(popup.get(), TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, window, nullptr);
        PostMessageW(window, WM_NULL, 0, 0);
    }
};

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM w, LPARAM l) {
    auto app = reinterpret_cast<Overlay*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_CREATE) {
        app = static_cast<Overlay*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        app->init(window);
        return 0;
    }
    if (!app) return DefWindowProcW(window, message, w, l);
    if (app->taskbarCreated && message == app->taskbarCreated) {
        Shell_NotifyIconW(NIM_ADD, &app->tray);
        return 0;
    }
    switch (message) {
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_DPICHANGED:
    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE:
        app->monitor = nullptr;
        return 0;
    case WM_HOTKEY:
        if (w == hotkeyId) app->toggle();
        return 0;
    case WM_COMMAND:
        switch (static_cast<MenuItem>(LOWORD(w))) {
        case MenuItem::ShowFps:
            app->toggle();
            break;
        case MenuItem::ExitApp:
            DestroyWindow(window);
            break;
        case MenuItem::MoveDown:
            app->lower = !app->lower;
            app->monitor = nullptr;
            break;
        }
        return 0;
    case showMessage:
        if (!app->visible) app->toggle();
        return 0;
    case trayMessage:
        if (l == WM_LBUTTONUP) app->toggle();
        if (l == WM_RBUTTONUP) app->menu();
        return 0;
    case sampleMessage:
        app->update(reinterpret_cast<HWND>(w), static_cast<int>(l));
        return 0;
    case captureLost:
        app->update(GetForegroundWindow(), 0);
        MessageBoxW(nullptr,
                    chinese ? L"帧率采集已中断，请重新启动 PulseHUD。"
                            : L"Capture stopped. Please restart PulseHUD.",
                    title, MB_ICONWARNING);
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        Shell_NotifyIconW(NIM_DELETE, &app->tray);
        if (app->hotkey) UnregisterHotKey(window, hotkeyId);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}

DWORD processId(HWND window) {
    DWORD id = 0;
    if (window) GetWindowThreadProcessId(window, &id);
    return id;
}

void sample(std::stop_token cancel, const Overlay& app, HANDLE stop, std::unique_ptr<Capture> capture,
            Options options) {
    const std::stop_callback wakeOnStop{cancel, [stop] { SetEvent(stop); }};
    LARGE_INTEGER frequency{}, now{};
    QueryPerformanceFrequency(&frequency);
    FrameRate rate(frequency.QuadPart);
    PresentationTarget source;
    DWORD previous = 0;
    do {
        const auto target = GetForegroundWindow();
        DWORD pid = app.visible ? source.resolve(target, options.pinnedPid) : 0;
        if (pid == GetCurrentProcessId() || pid == processId(GetShellWindow())) pid = 0;
        if (pid != previous) {
            previous = pid;
            rate.reset();
        }
        if (!capture->poll(pid, rate)) {
            rate.reset();
            capture.reset();
            DWORD error = 0;
            if (!options.local) capture = openSharedCapture();
            if (!capture) {
                options.local = true;
                capture = openLocalCapture(error);
            }
            if (!capture) {
                PostMessageW(app.window, captureLost, 0, 0);
                return;
            }
        }
        QueryPerformanceCounter(&now);
        const int fps = pid ? rate.read(now.QuadPart) : 0;
        PostMessageW(app.window, sampleMessage, reinterpret_cast<WPARAM>(target), fps);
    } while (WaitForSingleObject(stop, Hud::refreshInterval.count()) == WAIT_TIMEOUT);
}

int run(HINSTANCE instance, std::unique_ptr<Capture> capture, Options options) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = windowProc;
    wc.hInstance = instance;
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(101));
    wc.lpszClassName = windowClass;
    if (!RegisterClassW(&wc)) return 1;

    Overlay app;
    if (!options.gdi) app.hud = std::make_unique<Hud>();
    constexpr DWORD styles =
        WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    HWND window =
        CreateWindowExW(styles, windowClass, title, WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, instance, &app);
    if (!window) return 1;
    const Handle stop{CreateEventW(nullptr, TRUE, FALSE, nullptr), CloseHandle};
    if (!stop) {
        DestroyWindow(window);
        return 1;
    }
    // The worker requests cancellation and joins before either stop or app is destroyed.
    std::jthread worker;
    try {
        worker = std::jthread(sample, std::cref(app), stop.get(), std::move(capture), options);
    } catch (const std::system_error&) {
        DestroyWindow(window);
        return 1;
    }
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwareness(PROCESS_PER_MONITOR_DPI_AWARE);
    Handle mutex{CreateMutexW(nullptr, FALSE, L"Local\\PulseHUD.528B4210-61F6-4BC1-B1C7-95173E00741B"),
                 CloseHandle};
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (auto window = FindWindowW(windowClass, nullptr)) PostMessageW(window, showMessage, 0, 0);
        return 0;
    }

    auto options = parseOptions();
    auto capture = options.local || options.retry ? nullptr : openSharedCapture();
    options.local = !capture;
    DWORD error = 0;
    if (options.local) capture = openLocalCapture(error);
    if (!capture) {
        mutex.reset();  // The elevated instance must acquire its own mutex.
        // Only retry if Windows actually denied access to ETW. An existing
        // service or Performance Log Users membership normally avoids UAC.
        if (!options.retry && (error == ERROR_ACCESS_DENIED || error == ERROR_PRIVILEGE_NOT_HELD)) {
            wchar_t path[32768]{};
            if (!GetModuleFileNameW(nullptr, path, ARRAYSIZE(path))) return 1;
            SHELLEXECUTEINFOW launch{sizeof(launch)};
            launch.lpVerb = L"runas";
            launch.lpFile = path;
            const auto arguments =
                L"--elevated --pid " + std::to_wstring(options.pinnedPid) + (options.gdi ? L" --gdi" : L"");
            launch.lpParameters = arguments.c_str();
            launch.nShow = SW_SHOWNORMAL;
            if (ShellExecuteExW(&launch)) return 0;
            error = GetLastError();
            if (error == ERROR_CANCELLED) return 0;
        }
        const std::wstring msg =
            (chinese ? L"无法启动帧率采集。Windows 错误码 " : L"Cannot start FPS capture. Windows error ") +
            std::to_wstring(error);
        MessageBoxW(nullptr, msg.c_str(), title, MB_OK | MB_ICONERROR);
        return 1;
    }

    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token{};
    if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) return 1;
    const int result = run(instance, std::move(capture), options);
    Gdiplus::GdiplusShutdown(token);
    return result;
}

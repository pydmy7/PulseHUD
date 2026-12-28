#include "Hud.h"
#include "Session.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/Xrandr.h>
#include <X11/extensions/Xrender.h>
#include <X11/extensions/shape.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace {
struct Monitor {
    int right;
    int top;
    float scale;
};

// A focused window may disappear between XGetInputFocus and the geometry
// queries. Limit the error trap to those requests on this single X11 thread.
bool focusCenter(Display* dpy, Window root, int& x, int& y) {
    Window focus, child;
    int revert;
    XGetInputFocus(dpy, &focus, &revert);
    if (focus == None || focus == PointerRoot || focus == root) return false;
    const auto handler = XSetErrorHandler([](Display*, XErrorEvent*) { return 0; });
    XWindowAttributes attr{};
    const bool valid =
        XGetWindowAttributes(dpy, focus, &attr) && attr.width > 1 && attr.height > 1 &&
        XTranslateCoordinates(dpy, focus, root, attr.width / 2, attr.height / 2, &x, &y, &child);
    XSetErrorHandler(handler);
    return valid;
}

Monitor currentMonitor(Display* dpy, Window root, bool randr, float dpi) {
    const int screen = DefaultScreen(dpy);
    Monitor result{DisplayWidth(dpy, screen), 0, dpi > 0 ? dpi / 96.f : 1.f};
    if (!randr) return result;
    int count = 0;
    const std::unique_ptr<XRRMonitorInfo[], decltype(&XRRFreeMonitors)> monitors(
        XRRGetMonitors(dpy, root, True, &count), XRRFreeMonitors);
    if (!monitors || count == 0) {
        return result;
    }
    int x = 0, y = 0;
    if (count > 1 && !focusCenter(dpy, root, x, y)) {
        Window parent, child;
        int wx, wy;
        unsigned int mask;
        XQueryPointer(dpy, root, &parent, &child, &x, &y, &wx, &wy, &mask);
    }
    int index = 0;
    for (int i = 0; i < count; ++i) {
        const auto& m = monitors[i];
        if (m.primary) index = i;
        if (x >= m.x && x < m.x + m.width && y >= m.y && y < m.y + m.height) {
            index = i;
            break;
        }
    }
    const auto& m = monitors[index];
    result.right = m.x + m.width;
    result.top = m.y;
    if (!dpi && m.mwidth > 0) {
        const float physical = 25.4f * m.width / m.mwidth;
        result.scale = std::clamp(std::round(physical / 24.f) / 4.f, 1.f, 3.f);
    }
    return result;
}

class Overlay {
    Display* dpy;
    Window root;
    Window window = None;
    Visual* visual = nullptr;
    int depth = 0;
    bool alpha = false;
    bool randr = false;
    float dpi = 0.f;
    Monitor previous{};
    int displayed = -1;

    bool chooseVisual(int screen) {
        const std::string selection = "_NET_WM_CM_S" + std::to_string(screen);
        const auto owner = XGetSelectionOwner(dpy, XInternAtom(dpy, selection.c_str(), False));
        XVisualInfo info{};
        int evt, err;
        if (owner && XRenderQueryExtension(dpy, &evt, &err) &&
            XMatchVisualInfo(dpy, screen, 32, TrueColor, &info)) {
            const auto* format = XRenderFindVisualFormat(dpy, info.visual);
            alpha = format && format->type == PictTypeDirect && format->direct.alphaMask;
        }
        if (!alpha && !XMatchVisualInfo(dpy, screen, 24, TrueColor, &info)) return false;
        visual = info.visual;
        depth = info.depth;
        return visual->red_mask == 0xff0000 && visual->green_mask == 0xff00 && visual->blue_mask == 0xff;
    }

    bool paint(const Hud& hud) {
        const int w = hud.width(), h = hud.height();
        const auto pixels = hud.pixels();
        if (pixels.empty()) return false;
        // Xlib expects mutable storage. Keep the mapped GPU buffer read-only.
        std::vector<char> data(pixels.begin(), pixels.end());
        auto* image = XCreateImage(dpy, visual, depth, ZPixmap, 0, data.data(), w, h, 32, w * 4);
        if (!image) return false;
        // A 24-bit visual is normally padded to 32 bits. Describe the source
        // explicitly so XPutImage can convert for the remote display if needed.
        image->byte_order = LSBFirst;
        image->bits_per_pixel = 32;
        const Pixmap pixmap = XCreatePixmap(dpy, window, w, h, depth);
        const GC gc = XCreateGC(dpy, pixmap, 0, nullptr);
        if (gc) XPutImage(dpy, pixmap, gc, image, 0, 0, 0, 0, w, h);
        image->data = nullptr;  // Pixel storage belongs to the vector.
        XDestroyImage(image);
        if (!gc) {
            XFreePixmap(dpy, pixmap);
            return false;
        }
        XFreeGC(dpy, gc);
        if (!alpha) {
            // A server without a compositor ignores per-pixel alpha. Shape the
            // visible area to the glyphs so no opaque rectangle covers the game.
            const int stride = (w + 7) / 8;
            std::vector<char> mask(stride * h, 0);
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    if (pixels[(y * w + x) * 4 + 3] >= 64) mask[y * stride + x / 8] |= 1 << (x % 8);
                }
            }
            const auto shape = XCreateBitmapFromData(dpy, window, mask.data(), w, h);
            if (!shape) {
                XFreePixmap(dpy, pixmap);
                return false;
            }
            XShapeCombineMask(dpy, window, ShapeBounding, 0, 0, shape, ShapeSet);
            XFreePixmap(dpy, shape);
        }
        // The server retains the background after XFreePixmap and restores it
        // on expose events, without redrawing unchanged text on every poll.
        XSetWindowBackgroundPixmap(dpy, window, pixmap);
        XFreePixmap(dpy, pixmap);
        XClearWindow(dpy, window);
        return true;
    }

  public:
    explicit Overlay(Display* display) : dpy(display), root(DefaultRootWindow(display)) {}

    Overlay(const Overlay&) = delete;
    Overlay& operator=(const Overlay&) = delete;
    Overlay(Overlay&&) = delete;
    Overlay& operator=(Overlay&&) = delete;
    ~Overlay() {
        if (window) XDestroyWindow(dpy, window);
    }

    bool init() {
        const int screen = DefaultScreen(dpy);
        int major, minor, eventBase, errorBase;
        if (!XShapeQueryVersion(dpy, &major, &minor) || (major == 1 && minor < 1) || !chooseVisual(screen)) {
            std::fputs("PulseHUD requires X11 SHAPE 1.1 and a TrueColor display.\n", stderr);
            return false;
        }
        randr = XRRQueryExtension(dpy, &eventBase, &errorBase) && XRRQueryVersion(dpy, &major, &minor) &&
                (major > 1 || (major == 1 && minor >= 5));
        if (auto text = XGetDefault(dpy, "Xft", "dpi")) {
            const float value = std::strtof(text, nullptr);
            if (value >= 72 && value <= 384) dpi = value;
        }
        XSetWindowAttributes attr{};
        attr.override_redirect = True;
        attr.event_mask = VisibilityChangeMask;
        attr.colormap = XCreateColormap(dpy, root, visual, AllocNone);
        window =
            XCreateWindow(dpy, root, 0, 0, 1, 1, 0, depth, InputOutput, visual,
                          CWOverrideRedirect | CWColormap | CWBorderPixel | CWBackPixel | CWEventMask, &attr);
        const Atom type = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_NOTIFICATION", False);
        XChangeProperty(dpy, window, XInternAtom(dpy, "_NET_WM_WINDOW_TYPE", False), XA_ATOM, 32,
                        PropModeReplace, reinterpret_cast<const unsigned char*>(&type), 1);
        XShapeCombineRectangles(dpy, window, ShapeInput, 0, 0, nullptr, 0, ShapeSet, Unsorted);
        return true;
    }

    bool update(Hud& hud, int fps, bool lower) {
        bool raise = false;
        while (XPending(dpy)) {
            XEvent event;
            XNextEvent(dpy, &event);
            if (event.type == VisibilityNotify) raise = event.xvisibility.state != VisibilityUnobscured;
        }
        const auto screen = currentMonitor(dpy, root, randr, dpi);
        const bool repaint = fps != displayed || previous.scale != screen.scale;
        const bool moved = previous.right != screen.right || previous.top != screen.top;
        if (repaint && !hud.render(fps, screen.scale)) return false;
        if (moved || repaint) {
            const int x = screen.right - hud.width() - std::lround(Hud::rightMargin * screen.scale);
            const int y = screen.top + std::lround(Hud::topMargin(lower) * screen.scale);
            XMoveResizeWindow(dpy, window, x, y, hud.width(), hud.height());
            previous = screen;
        }
        if (repaint) {
            if (!paint(hud)) return false;
            const auto title = "PulseHUD - FPS " + (fps > 0 ? std::to_string(fps) : std::string("N/A"));
            XStoreName(dpy, window, title.c_str());
        }
        if (displayed < 0)
            XMapRaised(dpy, window);
        else if (raise || moved)
            XRaiseWindow(dpy, window);
        displayed = fps;
        XFlush(dpy);
        return true;
    }
};
}  // namespace

int main(int argc, char** argv) {
    Session session;
    std::unique_ptr<Display, decltype(&XCloseDisplay)> display(nullptr, XCloseDisplay);
    std::optional<Overlay> overlay;
    std::optional<Hud> hud;
    const auto prepare = [&] {
        display.reset(XOpenDisplay(nullptr));
        if (!display) {
            std::fputs("PulseHUD needs an X11 or XWayland display. Check DISPLAY.\n", stderr);
            return false;
        }
        overlay.emplace(display.get());
        if (!overlay->init()) return false;
        hud.emplace();
        if (!overlay->update(*hud, 0, session.lower())) {
            std::fputs("PulseHUD could not initialize the overlay.\n", stderr);
            return false;
        }
        return true;
    };
    if (!session.launch(argc, argv, prepare)) return session.exitCode();
    while (session.active()) {
        const int fps = session.poll();
        if (overlay && !overlay->update(*hud, fps, session.lower())) {
            std::fputs("PulseHUD could not render the overlay.\n", stderr);
            // Keep forwarding signals and reaping the already running game.
            overlay.reset();
            hud.reset();
            display.reset();
        }
        std::this_thread::sleep_for(Hud::refreshInterval);
    }
    return overlay ? session.exitCode() : 1;
}

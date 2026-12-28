#include "Overlay.h"

#include <objidl.h>
#include <gdiplus.h>
#include <shellscalingapi.h>
#include <string>
#include <cstring>
#include <memory>
#include <type_traits>

namespace {
using MemoryDC = std::unique_ptr<std::remove_pointer_t<HDC>, decltype(&DeleteDC)>;
using DibBitmap = std::unique_ptr<std::remove_pointer_t<HBITMAP>, decltype(&DeleteObject)>;

void paint(BYTE* pixels, int width, int height, float scale, const wchar_t* value) {
    using namespace Gdiplus;
    Bitmap bitmap(width, height, width * 4, PixelFormat32bppPARGB, pixels);
    Graphics g(&bitmap);
    g.Clear(Color(0, 0, 0, 0));
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.ScaleTransform(scale, scale);

    FontFamily font(L"Arial");
    const auto face = font.IsAvailable() ? &font : FontFamily::GenericSansSerif();
    const auto format = StringFormat::GenericTypographic();
    GraphicsPath text;
    text.AddString(L"FPS", -1, face, FontStyleRegular, 19, PointF(4, 6), format);
    text.AddString(value, -1, face, FontStyleBold, 19, PointF(49, 6), format);

    // Just enough shadow and edge contrast to read white text over bright skies.
    SolidBrush shadow(Color(90, 8, 15, 23));
    Pen halo(Color(45, 8, 15, 23), 2.6f);
    halo.SetLineJoin(LineJoinRound);
    auto saved = g.Save();
    g.TranslateTransform(0, 1);
    g.DrawPath(&halo, &text);
    g.FillPath(&shadow, &text);
    g.Restore(saved);
    Pen edge(Color(82, 8, 15, 23), 1.25f);
    edge.SetLineJoin(LineJoinRound);
    g.DrawPath(&edge, &text);
    SolidBrush white(Color(255, 255, 255, 255));
    g.FillPath(&white, &text);
}
}  // namespace

bool drawOverlay(HWND window, HMONITOR monitor, int fps, bool lower, Hud* hud) {
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info)) return false;
    UINT dpi = 96, dpiY = 96;
    GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpi, &dpiY);
    const auto px = [dpi](int dip) { return MulDiv(dip, dpi, 96); };
    const std::wstring value = fps > 0 ? std::to_wstring(fps) : L"N/A";
    const int extra = value.size() > 3 ? 12 * (static_cast<int>(value.size()) - 3) : 0;
    const bool rendered = hud && hud->render(fps, dpi / 96.0f);
    SIZE size{rendered ? hud->width() : px(90 + extra), rendered ? hud->height() : px(34)};
    POINT position{info.rcMonitor.right - px(Hud::rightMargin) - size.cx,
                   info.rcMonitor.top + px(Hud::topMargin(lower))};

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = size.cx;
    bi.bmiHeader.biHeight = -size.cy;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* pixels = nullptr;
    const MemoryDC dc{CreateCompatibleDC(nullptr), DeleteDC};
    if (!dc) return false;
    const DibBitmap bitmap{CreateDIBSection(dc.get(), &bi, DIB_RGB_COLORS, &pixels, nullptr, 0),
                           DeleteObject};
    if (!bitmap || !pixels) return false;
    if (rendered) {
        const auto source = hud->pixels();
        std::memcpy(pixels, source.data(), source.size_bytes());
    } else {
        paint(static_cast<BYTE*>(pixels), size.cx, size.cy, dpi / 96.0f, value.c_str());
    }
    const auto old = SelectObject(dc.get(), bitmap.get());
    if (!old) return false;
    POINT origin{};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    const BOOL updated =
        UpdateLayeredWindow(window, nullptr, &position, &size, dc.get(), &origin, 0, &blend, ULW_ALPHA);
    SelectObject(dc.get(), old);
    if (updated) SetWindowTextW(window, (L"FPS " + value).c_str());
    return updated != FALSE;
}

#include "FrameRate.h"
#include "Hud.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

static void check(bool condition, const char* what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        std::exit(1);
    }
}

static void testRate() {
    FrameRate rate(120000);
    check(rate.read(1) == 0, "idle");
    for (uint64_t i = 0; i <= 120; ++i) {
        rate.add(1, i * 1000);
        if (i % 4 == 0) rate.add(2, i * 1000);
    }
    rate.add(1, 120000);
    rate.add(1, 95000);
    check(rate.read(140000) == 120, "multiple chains and duplicate/out-of-order events");
    for (uint64_t i = 1; i <= 30; ++i)
        rate.add(1, 120000 + i * 4000);
    check(rate.read(246000) == 30, "rolling one-second window");
    check(rate.read(425000) == 0, "stale frames");
    rate.add(44, 500000);
    rate.add(44, 500010);
    check(rate.read(500020) == 0, "ignore very short bursts");
    rate.add(44, 510000);
    rate.add(44, 520000);
    rate.reset();
    check(rate.read(520000) == 0, "foreground switch");
    rate.add(2, 600000);
    rate.add(2, 720010);
    check(rate.read(730000) == 1, "very low rendering rate");
    rate.add(2, 950000);
    check(rate.read(960000) == 0, "pause and restart");
    rate.reset();
    rate.add(1, 0);
    rate.add(1, 12'000);
    check(rate.read(192'000) == 10, "inclusive observation and expiry thresholds");
    check(rate.read(192'001) == 0, "first tick after expiry");
    std::puts("FrameRate OK");
}

int main(int argc, char** argv) {
    testRate();
    if (argc < 2) return 0;
    Hud hud;
    check(hud.pixels().empty(), "no pixels before rendering");
    if (!hud.render(0, 1.f)) {
        if (!std::strcmp(argv[1], "--require-vulkan")) return 1;
        std::puts("No Vulkan renderer");
        return 77;
    }
    const auto start = hud.pixels();
    const std::vector<uint8_t> idle(start.begin(), start.end());
    check(hud.render(120, 1.f), "120 FPS");
    check(idle.size() == hud.pixels().size() && !std::ranges::equal(idle, hud.pixels()),
          "changing value changes pixels");
    for (float scale : {1.f, 1.25f, 1.5f, 2.f, 4.f}) {
        for (int fps : {0, 1, 60, 120, 1000, 16000}) {
            check(hud.render(fps, scale), "draw");
            const auto pixels = hud.pixels();
            check(pixels.size_bytes() == static_cast<std::size_t>(hud.width()) * hud.height() * 4,
                  "BGRA extent");
            size_t label = 0, number = 0;
            for (std::size_t i = 0; i < pixels.size(); i += 4) {
                const auto pixel = pixels.subspan(i, 4);
                for (int c = 0; c < 3; ++c)
                    check(pixel[c] <= pixel[3] + 1, "premultiplied alpha");
                const auto x = (i / 4) % hud.width();
                const auto y = (i / 4) / hud.width();
                if (!x || !y || x == hud.width() - 1 || y == hud.height() - 1)
                    check(!pixel[3], "transparent border");
                if (pixel[1] > 200) (x < 44 * scale ? label : number)++;
            }
            check(label > 10 && number > 8, "text is visible");
        }
    }
    std::puts("ImGui/Vulkan HUD OK");
}

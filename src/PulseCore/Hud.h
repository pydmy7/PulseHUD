#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <span>

// One renderer per overlay. Pixels are top-down, premultiplied BGRA8, with
// width()*4 bytes per row, valid until the next render call.
class Hud {
  public:
    static constexpr std::chrono::milliseconds refreshInterval{200};
    static constexpr int rightMargin = 16;
    [[nodiscard]] static constexpr int topMargin(bool lower) noexcept { return lower ? 45 : 13; }

    Hud();
    ~Hud();
    Hud(const Hud&) = delete;
    Hud& operator=(const Hud&) = delete;
    Hud(Hud&&) = delete;
    Hud& operator=(Hud&&) = delete;

    [[nodiscard]] bool render(int fps, float scale);
    [[nodiscard]] std::span<const uint8_t> pixels() const noexcept;
    [[nodiscard]] int width() const noexcept;
    [[nodiscard]] int height() const noexcept;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

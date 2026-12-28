#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <unordered_map>

// Use the application's presentation timestamps. A batch of events can arrive
// together, so the time between polls is not the time between frames.
class FrameRate {
  public:
    explicit FrameRate(uint64_t ticksPerSecond) : frequency(ticksPerSecond) {}

    void reset() noexcept { chains.clear(); }

    void add(uint64_t swapChain, uint64_t timestamp) {
        auto& times = chains[swapChain];
        if (!times.empty() && timestamp <= times.back()) return;
        times.push_back(timestamp);
        // Retain one interval for very slow games, allowing a 1 FPS readout
        // even when the frame interval is slightly longer than one second.
        while ((times.size() > 2 && timestamp - times.front() > frequency) ||
               timestamp - times.front() > staleTicks || times.size() > maxSamples) {
            times.pop_front();
        }
    }

    // Zero means unavailable. Count the busiest active swap chain separately
    // so a second window or an in-game video does not inflate the reading.
    [[nodiscard]] int read(uint64_t now) {
        std::size_t mostFrames = 0;
        uint64_t newest = 0;
        int result = 0;
        for (auto it = chains.begin(); it != chains.end();) {
            const auto& times = it->second;
            const auto last = times.back();
            if (now > last && now - last > staleTicks) {
                it = chains.erase(it);
                continue;
            }
            const auto span = last - times.front();
            if (times.size() >= 2 && span >= minimumSpan &&
                (times.size() > mostFrames || (times.size() == mostFrames && last > newest))) {
                mostFrames = times.size();
                newest = last;
                result =
                    static_cast<int>(std::lround(static_cast<double>(times.size() - 1) * frequency / span));
            }
            ++it;
        }
        return result;
    }

  private:
    static constexpr std::size_t maxSamples = 16'384;
    const uint64_t frequency;
    const uint64_t minimumSpan = frequency / 10;
    const uint64_t staleTicks = frequency + frequency / 2;
    std::unordered_map<uint64_t, std::deque<uint64_t>> chains;
};

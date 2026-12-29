#pragma once

#include <cstdint>

// Sent through a private pipe. These timestamps are taken at the actual Present
// calls after warm-up, independently of the capture backend under test.
struct FrameSourceStats {
    std::uint64_t firstQpc = 0;
    std::uint64_t lastQpc = 0;
    std::uint64_t frames = 0;
};

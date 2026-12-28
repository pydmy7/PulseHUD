#pragma once

#include "FrameRate.h"
#include <functional>
#include <map>
#include <signal.h>
#include <sys/types.h>
#include <utility>

// A single opt-in child session on Linux and macOS.
class Session {
  public:
    Session() = default;
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    Session(Session&&) = delete;
    Session& operator=(Session&&) = delete;

    // Validate arguments and layer availability before preparing any graphics.
    [[nodiscard]] bool launch(int argc, char** argv, const std::function<bool()>& prepare = {});
    [[nodiscard]] bool active();
    [[nodiscard]] int poll();
    [[nodiscard]] bool lower() const noexcept { return moveDown; }
    [[nodiscard]] int exitCode() const noexcept { return result; }

  private:
    void restoreSignals() noexcept;

    int channel = -1;
    pid_t child = -1;
    int result = 1;
    bool moveDown = false;
    bool signalsInstalled = false;
    struct sigaction previousInt{}, previousTerm{};
    // A single game launch can include several rendering processes. Swap
    // chain handles are unique only within the creating process.
    struct Stream {
        uint64_t id, last;
    };
    std::map<std::pair<uint32_t, uint64_t>, Stream> streams;
    uint64_t nextStream = 0;
    FrameRate rate{1'000'000'000};
};

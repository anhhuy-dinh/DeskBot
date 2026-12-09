// Countdown timer that doubles as a stopwatch: pure logic (host-tested). Time is passed in.
// With minutes added it counts down to zero; started with nothing set it counts up.
#pragma once

#include <cstdint>

namespace pet {

class TimerClock {
public:
    // Adds to the countdown. Ignored while running (pause or reset first).
    void AddMs(uint32_t ms, uint32_t now);
    void Start(uint32_t now);
    void Pause(uint32_t now);
    void Reset();

    bool running() const { return running_; }
    bool countdown() const { return set_ms_ > 0; }
    // Remaining time for a countdown, elapsed time for a stopwatch.
    uint32_t ShownMs(uint32_t now) const;
    // True once when a running countdown reaches zero; the timer then stops and clears.
    bool CheckFinished(uint32_t now);

private:
    uint32_t Elapsed(uint32_t now) const { return accum_ms_ + (running_ ? now - start_ms_ : 0); }

    bool running_ = false;
    uint32_t set_ms_ = 0;    // countdown length; 0 = stopwatch
    uint32_t accum_ms_ = 0;  // elapsed before the current run
    uint32_t start_ms_ = 0;
};

}  // namespace pet

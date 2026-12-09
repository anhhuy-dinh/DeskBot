#include "timer_clock.h"

namespace pet {

void TimerClock::AddMs(uint32_t ms, uint32_t now) {
    (void)now;
    if (running_) return;
    if (set_ms_ == 0) accum_ms_ = 0;  // switching from a paused stopwatch to a countdown
    set_ms_ += ms;
}

void TimerClock::Start(uint32_t now) {
    if (running_) return;
    running_ = true;
    start_ms_ = now;
}

void TimerClock::Pause(uint32_t now) {
    if (!running_) return;
    accum_ms_ = Elapsed(now);
    running_ = false;
}

void TimerClock::Reset() {
    running_ = false;
    set_ms_ = 0;
    accum_ms_ = 0;
}

uint32_t TimerClock::ShownMs(uint32_t now) const {
    uint32_t e = Elapsed(now);
    if (set_ms_ == 0) return e;
    return e >= set_ms_ ? 0 : set_ms_ - e;
}

bool TimerClock::CheckFinished(uint32_t now) {
    if (!running_ || set_ms_ == 0 || Elapsed(now) < set_ms_) return false;
    Reset();
    return true;
}

}  // namespace pet

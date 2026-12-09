#include "pomodoro.h"

namespace pet {

void Pomodoro::SetPreset(int focus_min, int break_min) {
    if (running_ || focus_min <= 0 || break_min <= 0) return;
    focus_ms_ = static_cast<uint32_t>(focus_min) * 60000;
    break_ms_ = static_cast<uint32_t>(break_min) * 60000;
    Reset();
}

void Pomodoro::Start(uint32_t now) {
    if (running_) return;
    running_ = true;
    start_ms_ = now;
}

void Pomodoro::Pause(uint32_t now) {
    if (!running_) return;
    accum_ms_ = Elapsed(now);
    running_ = false;
}

void Pomodoro::Reset() {
    running_ = false;
    phase_ = Phase::Focus;
    round_ = 1;
    accum_ms_ = 0;
}

uint32_t Pomodoro::RemainingMs(uint32_t now) const {
    uint32_t e = Elapsed(now), len = PhaseMs();
    return e >= len ? 0 : len - e;
}

bool Pomodoro::Update(uint32_t now) {
    if (!running_) return false;
    uint32_t e = Elapsed(now), len = PhaseMs();
    if (e < len) return false;
    // Carry any overshoot into the next phase so the cycle does not drift.
    accum_ms_ = e - len;
    start_ms_ = now;
    if (phase_ == Phase::Focus) {
        phase_ = Phase::Break;
    } else {
        phase_ = Phase::Focus;
        ++round_;
    }
    return true;
}

}  // namespace pet

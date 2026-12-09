// Pomodoro focus/break cycle: pure logic (host-tested). Time is passed in.
#pragma once

#include <cstdint>

namespace pet {

class Pomodoro {
public:
    enum class Phase : uint8_t { Focus, Break };

    // Ignored while running. Resets the cycle to the first focus round.
    void SetPreset(int focus_min, int break_min);
    void Start(uint32_t now);
    void Pause(uint32_t now);
    void Reset();

    bool running() const { return running_; }
    Phase phase() const { return phase_; }
    int round() const { return round_; }
    int focus_min() const { return static_cast<int>(focus_ms_ / 60000); }
    int break_min() const { return static_cast<int>(break_ms_ / 60000); }
    uint32_t RemainingMs(uint32_t now) const;
    // Moves to the next phase when the current one is over. Returns true when it did.
    bool Update(uint32_t now);

private:
    uint32_t PhaseMs() const { return phase_ == Phase::Focus ? focus_ms_ : break_ms_; }
    uint32_t Elapsed(uint32_t now) const { return accum_ms_ + (running_ ? now - start_ms_ : 0); }

    uint32_t focus_ms_ = 30u * 60000, break_ms_ = 10u * 60000;
    Phase phase_ = Phase::Focus;
    int round_ = 1;
    bool running_ = false;
    uint32_t accum_ms_ = 0, start_ms_ = 0;
};

}  // namespace pet

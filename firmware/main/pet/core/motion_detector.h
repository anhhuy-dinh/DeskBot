// Classifies raw IMU samples into pet-level motion events. Pure logic (host-testable).
#pragma once

#include <cstdint>

namespace pet {

struct ImuSample {
    float ax, ay, az;  // accelerometer, g
    float gx, gy, gz;  // gyroscope, deg/s
};

enum class MotionEvent : uint8_t {
    None,
    Shake,       // vigorous back-and-forth
    Knock,       // single sharp tap on the body/desk
    PickedUp,    // was resting, now carried
    PutDown,     // resting again after being carried
    UpsideDown,  // turned over
    Upright,     // back from upside down
    FreeFall,    // dropped
};

class MotionDetector {
public:
    // Feed one sample taken at time `now_ms`. Returns at most one event per call.
    MotionEvent Update(const ImuSample& s, uint32_t now_ms);

    // Tilt relative to the learned resting orientation: the change of the gravity unit
    // vector in the sensor frame (each component roughly -1..1). The controller maps it to
    // screen axes to make the eyes "roll downhill".
    const float* tilt() const { return tilt_; }
    bool resting() const { return resting_; }
    bool carried() const { return carried_; }
    uint32_t still_ms(uint32_t now_ms) const { return now_ms - last_motion_ms_; }

private:
    bool initialized_ = false;
    float grav_[3] = {0, 0, 1};  // low-passed gravity estimate
    float rest_[3] = {0, 0, 1};  // learned resting gravity direction (unit)
    float tilt_[3] = {0, 0, 0};
    bool was_quiet_ = false;

    uint32_t last_ms_ = 0;
    uint32_t last_motion_ms_ = 0;
    uint32_t quiet_since_ms_ = 0;
    uint32_t moving_since_ms_ = 0;
    bool resting_ = true;
    bool carried_ = false;

    // shake
    uint32_t shake_window_start_ = 0;
    int shake_peaks_ = 0;
    int last_peak_sign_ = 0;
    uint32_t shake_cooldown_until_ = 0;

    // knock
    uint32_t spike_ms_ = 0;
    bool spike_pending_ = false;

    // orientation
    bool upside_down_ = false;
    uint32_t flip_candidate_ms_ = 0;
    uint32_t freefall_start_ms_ = 0;
    uint32_t freefall_cooldown_until_ = 0;
};

}  // namespace pet

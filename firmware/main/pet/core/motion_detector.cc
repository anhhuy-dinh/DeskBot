#include "motion_detector.h"

#include <algorithm>
#include <cmath>

namespace pet {
namespace {

constexpr float kGravityAlpha = 0.08f;
constexpr float kMovingLin = 0.06f;      // g
constexpr float kMovingGyro = 12.0f;     // deg/s
constexpr float kQuietLin = 0.05f;
constexpr float kQuietGyro = 8.0f;
constexpr float kShakePeak = 0.9f;       // g of linear acceleration
constexpr int kShakePeaks = 4;
constexpr float kKnockLin = 0.45f;
constexpr float kKnockMaxGyro = 80.0f;
constexpr uint32_t kKnockCalmMs = 300;
constexpr uint32_t kKnockSettleMs = 250;
constexpr float kPickupGyro = 30.0f;
constexpr float kPickupLin = 0.12f;
constexpr uint32_t kPickupMs = 250;
constexpr uint32_t kPutDownQuietMs = 1500;
constexpr uint32_t kRelearnRestMs = 3000;

float Norm3(const float* v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

void Normalize(const float* in, float* out) {
    float n = Norm3(in);
    if (n < 1e-3f) n = 1.0f;
    for (int i = 0; i < 3; ++i) out[i] = in[i] / n;
}

}  // namespace

MotionEvent MotionDetector::Update(const ImuSample& s, uint32_t now) {
    const float a[3] = {s.ax, s.ay, s.az};
    const float g[3] = {s.gx, s.gy, s.gz};
    // An all-zero sample means the sensor has not produced data yet (right after power-up).
    if (a[0] == 0.0f && a[1] == 0.0f && a[2] == 0.0f && g[0] == 0.0f && g[1] == 0.0f && g[2] == 0.0f) {
        return MotionEvent::None;
    }
    if (!initialized_) {
        initialized_ = true;
        for (int i = 0; i < 3; ++i) grav_[i] = a[i];
        Normalize(grav_, rest_);
        last_motion_ms_ = quiet_since_ms_ = last_ms_ = now;
        was_quiet_ = true;
        return MotionEvent::None;
    }
    last_ms_ = now;

    for (int i = 0; i < 3; ++i) grav_[i] += (a[i] - grav_[i]) * kGravityAlpha;
    float lin[3] = {a[0] - grav_[0], a[1] - grav_[1], a[2] - grav_[2]};
    float lin_mag = Norm3(lin);
    float gyro_mag = Norm3(g);
    float acc_mag = Norm3(a);

    bool moving = lin_mag > kMovingLin || gyro_mag > kMovingGyro;
    bool quiet = lin_mag < kQuietLin && gyro_mag < kQuietGyro;
    uint32_t calm_before = was_quiet_ ? now - quiet_since_ms_ : 0;
    if (quiet && !was_quiet_) quiet_since_ms_ = now;
    was_quiet_ = quiet;
    if (moving) last_motion_ms_ = now;
    uint32_t quiet_for = quiet ? now - quiet_since_ms_ : 0;

    // Orientation relative to rest.
    float gu[3];
    Normalize(grav_, gu);
    float dot = gu[0] * rest_[0] + gu[1] * rest_[1] + gu[2] * rest_[2];
    for (int i = 0; i < 3; ++i) tilt_[i] = std::clamp((gu[i] - rest_[i] * dot) * 2.0f, -1.0f, 1.0f);

    // Free fall: total acceleration near zero for a few samples.
    if (acc_mag < 0.35f) {
        if (freefall_start_ms_ == 0) freefall_start_ms_ = now;
        if (now - freefall_start_ms_ >= 80 && static_cast<int32_t>(now - freefall_cooldown_until_) >= 0) {
            freefall_cooldown_until_ = now + 1500;
            freefall_start_ms_ = 0;
            resting_ = false;
            carried_ = true;
            spike_pending_ = false;
            return MotionEvent::FreeFall;
        }
    } else {
        freefall_start_ms_ = 0;
    }

    // Shake: several large alternating peaks within one second.
    if (lin_mag > kShakePeak) {
        int axis = 0;
        for (int i = 1; i < 3; ++i) {
            if (std::fabs(lin[i]) > std::fabs(lin[axis])) axis = i;
        }
        int sign = lin[axis] > 0 ? 1 : -1;
        if (now - shake_window_start_ > 1000) {
            shake_window_start_ = now;
            shake_peaks_ = 0;
            last_peak_sign_ = 0;
        }
        if (sign != last_peak_sign_) {
            ++shake_peaks_;
            last_peak_sign_ = sign;
        }
        if (shake_peaks_ >= kShakePeaks && static_cast<int32_t>(now - shake_cooldown_until_) >= 0) {
            shake_cooldown_until_ = now + 1500;
            shake_peaks_ = 0;
            spike_pending_ = false;
            moving_since_ms_ = 0;
            return MotionEvent::Shake;
        }
    }

    // Knock: a sharp spike out of calm, with little rotation, that settles quickly.
    if (!spike_pending_ && lin_mag > kKnockLin && gyro_mag < kKnockMaxGyro && calm_before >= kKnockCalmMs) {
        spike_pending_ = true;
        spike_ms_ = now;
    }
    if (spike_pending_) {
        if (gyro_mag > 40.0f || (shake_peaks_ >= 2 && now - shake_window_start_ < 1000)) {
            spike_pending_ = false;  // turned into handling/shaking
        } else if (now - spike_ms_ >= kKnockSettleMs) {
            spike_pending_ = false;
            moving_since_ms_ = 0;
            return MotionEvent::Knock;
        }
    }

    // Pick up / put down.
    bool handling = gyro_mag > kPickupGyro || lin_mag > kPickupLin;
    if (resting_ && !spike_pending_) {
        if (handling) {
            if (moving_since_ms_ == 0) moving_since_ms_ = now;
            if (now - moving_since_ms_ >= kPickupMs) {
                resting_ = false;
                carried_ = true;
                moving_since_ms_ = 0;
                return MotionEvent::PickedUp;
            }
        } else if (!moving) {
            moving_since_ms_ = 0;
        }
    }
    if (carried_ && quiet_for >= kPutDownQuietMs) {
        carried_ = false;
        resting_ = true;
        if (!upside_down_) Normalize(grav_, rest_);
        return MotionEvent::PutDown;
    }
    if (resting_ && !upside_down_ && quiet_for >= kRelearnRestMs) {
        Normalize(grav_, rest_);  // follow slow repositioning
    }

    // Upside down / upright.
    if (!upside_down_ && dot < -0.6f) {
        if (flip_candidate_ms_ == 0) flip_candidate_ms_ = now;
        if (now - flip_candidate_ms_ >= 400) {
            upside_down_ = true;
            flip_candidate_ms_ = 0;
            return MotionEvent::UpsideDown;
        }
    } else if (upside_down_ && dot > 0.3f) {
        if (flip_candidate_ms_ == 0) flip_candidate_ms_ = now;
        if (now - flip_candidate_ms_ >= 300) {
            upside_down_ = false;
            flip_candidate_ms_ = 0;
            return MotionEvent::Upright;
        }
    } else {
        flip_candidate_ms_ = 0;
    }
    return MotionEvent::None;
}

}  // namespace pet

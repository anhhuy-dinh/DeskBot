// Daily alarm trigger: pure logic (host-tested). Fires once when the local clock reaches the
// alarm minute, and not again until the next day.
#pragma once

#include <cstdint>

namespace pet {

class DailyAlarm {
public:
    void Set(bool enabled, int hour, int minute);
    bool enabled() const { return enabled_; }
    int hour() const { return hour_; }
    int minute() const { return minute_; }

    // Call about once per second with the local time. `day` identifies the calendar day
    // (e.g. tm_year * 1000 + tm_yday). Returns true exactly once per matching day.
    bool Check(int day, int hour, int minute);

private:
    bool enabled_ = false;
    int hour_ = 7, minute_ = 0;
    int fired_day_ = -1;
};

}  // namespace pet

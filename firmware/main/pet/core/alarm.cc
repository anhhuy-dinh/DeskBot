#include "alarm.h"

namespace pet {

void DailyAlarm::Set(bool enabled, int hour, int minute) {
    enabled_ = enabled;
    hour_ = hour < 0 ? 0 : (hour > 23 ? 23 : hour);
    minute_ = minute < 0 ? 0 : (minute > 59 ? 59 : minute);
    fired_day_ = -1;  // a new alarm time may ring today
}

bool DailyAlarm::Check(int day, int hour, int minute) {
    if (!enabled_ || hour != hour_ || minute != minute_ || day == fired_day_) return false;
    fired_day_ = day;
    return true;
}

}  // namespace pet

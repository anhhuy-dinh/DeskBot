// Fixed-offset time zones for the on-device picker (no daylight saving: pick the offset
// that is in effect now). Pure logic, host-testable.
#pragma once

#include <string>

namespace pet {

int TimeZoneCount();
// Offset from UTC in minutes (UTC+7 = 420), east positive. index in [0, TimeZoneCount()).
int TimeZoneOffset(int index);
// A known place at that offset, e.g. "Bangkok".
const char* TimeZoneCity(int index);
// "UTC+7", "UTC-3:30", "UTC" for 0.
std::string TimeZoneLabel(int offset_min);
// The index whose offset is closest to offset_min (ties go to the lower offset).
int NearestTimeZone(int offset_min);

}  // namespace pet

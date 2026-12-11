#include "time_zones.h"

#include <cstdio>
#include <cstdlib>

namespace pet {
namespace {

struct Zone {
    int offset_min;
    const char* city;
};

// Every offset in use today, west to east.
constexpr Zone kZones[] = {
    {-720, "Baker Island"}, {-660, "Pago Pago"},  {-600, "Honolulu"},   {-570, "Marquesas"},
    {-540, "Anchorage"},    {-480, "Los Angeles"}, {-420, "Denver"},    {-360, "Chicago"},
    {-300, "New York"},     {-240, "Santiago"},    {-210, "St. John's"}, {-180, "Sao Paulo"},
    {-120, "South Georgia"}, {-60, "Azores"},      {0, "London"},       {60, "Paris"},
    {120, "Cairo"},         {180, "Moscow"},       {210, "Tehran"},     {240, "Dubai"},
    {270, "Kabul"},         {300, "Karachi"},      {330, "Delhi"},      {345, "Kathmandu"},
    {360, "Dhaka"},         {390, "Yangon"},       {420, "Bangkok"},    {480, "Singapore"},
    {525, "Eucla"},         {540, "Tokyo"},        {570, "Adelaide"},   {600, "Sydney"},
    {630, "Lord Howe"},     {660, "Noumea"},       {720, "Auckland"},   {765, "Chatham"},
    {780, "Tonga"},         {840, "Kiritimati"},
};
constexpr int kCount = sizeof(kZones) / sizeof(kZones[0]);

}  // namespace

int TimeZoneCount() { return kCount; }

int TimeZoneOffset(int index) {
    if (index < 0 || index >= kCount) return 0;
    return kZones[index].offset_min;
}

const char* TimeZoneCity(int index) {
    if (index < 0 || index >= kCount) return "";
    return kZones[index].city;
}

std::string TimeZoneLabel(int offset_min) {
    if (offset_min == 0) return "UTC";
    char buf[16];
    int a = std::abs(offset_min);
    if (a % 60) snprintf(buf, sizeof(buf), "UTC%c%d:%02d", offset_min > 0 ? '+' : '-', a / 60, a % 60);
    else snprintf(buf, sizeof(buf), "UTC%c%d", offset_min > 0 ? '+' : '-', a / 60);
    return buf;
}

int NearestTimeZone(int offset_min) {
    int best = 0;
    for (int i = 1; i < kCount; ++i) {
        if (std::abs(kZones[i].offset_min - offset_min) < std::abs(kZones[best].offset_min - offset_min)) best = i;
    }
    return best;
}

}  // namespace pet

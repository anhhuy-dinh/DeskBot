#include "theme_code.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace pet {
namespace {

bool ParseInt(std::string_view s, int* out) {
    if (s.empty() || s.size() > 6) return false;
    bool neg = s.front() == '-';
    if (neg) s.remove_prefix(1);
    if (s.empty()) return false;
    int v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
        v = v * 10 + (c - '0');
    }
    *out = neg ? -v : v;
    return true;
}

bool ParseFlag(std::string_view s, bool* out) {
    if (s == "1") return *out = true, true;
    if (s == "0") return *out = false, true;
    return false;
}

float Hundredths(int v, int lo, int hi) { return std::clamp(v, lo, hi) / 100.0f; }

int ToHundredths(float f) { return static_cast<int>(std::lround(f * 100.0f)); }

}  // namespace

bool ValidThemeName(std::string_view name) {
    if (name.empty() || name.size() > 16 || name.front() == ' ' || name.back() == ' ') return false;
    for (char c : name) {
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                  c == ' ' || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

bool ParseThemeCode(std::string_view code, EyeTheme* out) {
    if (code.size() > kMaxThemeCodeLen) return false;
    EyeTheme t;
    bool versioned = false, named = false;
    while (!code.empty()) {
        size_t semi = code.find(';');
        std::string_view item = code.substr(0, semi);
        code = semi == std::string_view::npos ? std::string_view() : code.substr(semi + 1);
        if (item.empty()) continue;
        if (!versioned) {
            if (item != "v1") return false;
            versioned = true;
            continue;
        }
        size_t eq = item.find('=');
        if (eq == std::string_view::npos) continue;  // not a key: ignore, like unknown keys
        std::string_view k = item.substr(0, eq), v = item.substr(eq + 1);
        int n = 0;
        if (k == "n") {
            if (!ValidThemeName(v)) return false;
            t.name = std::string(v);
            named = true;
        } else if (k == "e" || k == "a" || k == "b") {
            if (!v.empty() && v.front() == '#') return false;  // RRGGBB only
            uint32_t& c = k == "e" ? t.eye : k == "a" ? t.accent : t.bg;
            if (!ParseHexColor(v, c)) return false;
        } else if (k == "g" || k == "sh") {
            if (!ParseFlag(v, k == "g" ? &t.glint : &t.shading)) return false;
        } else if (k == "m") {
            if (v == "line") t.mouth = MouthStyle::Line;
            else if (v == "cat") t.mouth = MouthStyle::Cat;
            else if (v == "none") t.mouth = MouthStyle::None;
            // an unknown style keeps the default
        } else if (k == "x") {
            t.accessories = 0;
            while (!v.empty()) {
                size_t plus = v.find('+');
                std::string_view a = v.substr(0, plus);
                v = plus == std::string_view::npos ? std::string_view() : v.substr(plus + 1);
                for (int b = 0; b < kAccessoryCount; ++b) {
                    if (a == AccessoryName(b)) t.accessories |= 1u << b;
                }
            }
        } else if (k == "s" || k == "w" || k == "h" || k == "r" || k == "mw" || k == "sp" || k == "mt") {
            if (!ParseInt(v, &n)) return false;
            if (k == "s") t.size = Hundredths(n, 60, 130);
            else if (k == "w") t.eye_w = Hundredths(n, 70, 130);
            else if (k == "h") t.eye_h = Hundredths(n, 70, 130);
            else if (k == "r") t.roundness = Hundredths(n, 10, 150);
            else if (k == "mw") t.mouth_width = Hundredths(n, 60, 140);
            else if (k == "sp") t.spacing = std::clamp(n, 70, 130);
            else t.mouth_thickness = std::clamp(n, 5, 16);
        }
    }
    if (!versioned || !named) return false;
    *out = std::move(t);
    return true;
}

std::string FormatThemeCode(const EyeTheme& t) {
    char buf[kMaxThemeCodeLen + 64];
    const char* mouth = t.mouth == MouthStyle::Cat ? "cat" : t.mouth == MouthStyle::None ? "none" : "line";
    int n = std::snprintf(buf, sizeof(buf),
                          "v1;n=%s;e=%06X;a=%06X;b=%06X;s=%d;w=%d;h=%d;r=%d;sp=%d;g=%d;sh=%d;m=%s;mt=%d;mw=%d;x=",
                          t.name.c_str(), static_cast<unsigned>(t.eye & 0xFFFFFF),
                          static_cast<unsigned>(t.accent & 0xFFFFFF), static_cast<unsigned>(t.bg & 0xFFFFFF),
                          ToHundredths(t.size), ToHundredths(t.eye_w), ToHundredths(t.eye_h),
                          ToHundredths(t.roundness), t.spacing, t.glint ? 1 : 0, t.shading ? 1 : 0, mouth,
                          t.mouth_thickness, ToHundredths(t.mouth_width));
    std::string s(buf, n > 0 ? std::min<size_t>(n, sizeof(buf) - 1) : 0);
    bool first = true;
    for (int b = 0; b < kAccessoryCount; ++b) {
        if (!(t.accessories & (1u << b))) continue;
        if (!first) s += '+';
        s += AccessoryName(b);
        first = false;
    }
    return s;
}

}  // namespace pet

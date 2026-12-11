// The theme code: one short text form of an EyeTheme, used everywhere a custom face
// travels (share links, the USB console, NVS, the website gallery, SD cards). Pure logic,
// host-tested. The website's mirror (site/theme_code.js, phase 3) must run the same
// test vectors (TestThemeCodeVectors in firmware/test/pet_host).
//
//   v1;n=ocean;e=2EC4FF;a=FF70A6;b=000000;s=105;w=100;h=100;r=80;sp=98;g=1;sh=1;
//   m=line;mt=10;mw=100;x=bow+glasses
//
// Keys: n name, e/a/b eye/accent/background colour (RRGGBB), s size, w/h eye width and
// height, r roundness, mw mouth width (all x100), sp eye spacing (px), g glint and sh
// shading (0/1), m mouth (line|cat|none), mt mouth thickness (px), x accessories joined
// by '+'. The version comes first. Unknown keys and accessories are ignored (newer
// codes still load); out-of-range numbers are clamped; missing keys keep the defaults.
#pragma once

#include <string>
#include <string_view>

#include "themes.h"

namespace pet {

constexpr size_t kMaxThemeCodeLen = 200;

// Returns false (and leaves *out untouched) for a code that is too long, has another
// version, no valid name, a bad colour or a malformed number.
bool ParseThemeCode(std::string_view code, EyeTheme* out);

// The canonical code: every key, in the order above.
std::string FormatThemeCode(const EyeTheme& t);

// Theme names: 1..16 of A-Z a-z 0-9 space _ -, not starting or ending with a space.
bool ValidThemeName(std::string_view name);

}  // namespace pet

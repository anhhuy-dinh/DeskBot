#include "themes.h"

#include <algorithm>
#include <array>

namespace pet {
namespace {

EyeTheme Make(const char* name, uint32_t eye, uint32_t accent, float size, float roundness,
              uint32_t accessories = 0) {
    EyeTheme t;
    t.name = name;
    t.eye = eye;
    t.accent = accent;
    t.size = size;
    t.roundness = roundness;
    t.accessories = accessories;
    return t;
}

const std::array<EyeTheme, 7>& Themes() {
    static const std::array<EyeTheme, 7> themes = {{
        Make("aqua", 0x35E6FF, 0xFF5FA2, 1.0f, 1.0f),
        Make("sunny", 0xFFC93C, 0xFF6B6B, 1.0f, 1.0f),
        Make("mint", 0x5CFFB0, 0xFF7AC8, 0.95f, 1.0f),
        Make("ember", 0xFF6B3D, 0xFFD23F, 1.05f, 0.6f),
        Make("snow", 0xF2F4FF, 0xFF8FB8, 1.0f, 1.0f),
        Make("robo", 0x7CFF4F, 0xFF4F7C, 1.1f, 0.3f),
        Make("pink", 0xFF9ACD, 0xFF3D8B, 1.0f, 1.0f, kAccBow),
    }};
    return themes;
}

int HexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

}  // namespace

const char* AccessoryName(int bit) {
    static const char* const kNames[kAccessoryCount] = {"bow",      "hat",   "glasses", "antenna",
                                                        "cat_ears", "crown", "cheeks",  "freckles"};
    return bit >= 0 && bit < kAccessoryCount ? kNames[bit] : nullptr;
}

float EyeSpacingPx(const EyeTheme& t, float screen_w) {
    float half_w = kBaseEyeW * t.size * t.eye_w / 2;
    float most = screen_w / 2 - 20 - half_w;  // the outer edge stays 20 px in
    float least = half_w + 6 * t.size;        // a small gap between the eyes
    return std::max(std::min(t.spacing * t.size, most), std::min(least, most));
}

int BuiltinThemeCount() { return static_cast<int>(Themes().size()); }

const EyeTheme& BuiltinTheme(int index) {
    if (index < 0 || index >= BuiltinThemeCount()) index = 0;
    return Themes()[index];
}

int BuiltinThemeIndex(std::string_view name) {
    for (int i = 0; i < BuiltinThemeCount(); ++i) {
        if (Themes()[i].name == name) return i;
    }
    return -1;
}

bool ParseHexColor(std::string_view text, uint32_t& out) {
    if (!text.empty() && text.front() == '#') text.remove_prefix(1);
    if (text.size() != 6) return false;
    uint32_t v = 0;
    for (char c : text) {
        int d = HexDigit(c);
        if (d < 0) return false;
        v = (v << 4) | static_cast<uint32_t>(d);
    }
    out = v;
    return true;
}

}  // namespace pet

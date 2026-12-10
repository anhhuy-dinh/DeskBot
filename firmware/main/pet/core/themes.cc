#include "themes.h"

#include <array>

namespace pet {
namespace {

const std::array<EyeTheme, 7>& Themes() {
    static const std::array<EyeTheme, 7> themes = {{
        {"aqua", 0x35E6FF, 0xFF5FA2, 0x000000, 1.0f, 1.0f},
        {"sunny", 0xFFC93C, 0xFF6B6B, 0x000000, 1.0f, 1.0f},
        {"mint", 0x5CFFB0, 0xFF7AC8, 0x000000, 0.95f, 1.0f},
        {"ember", 0xFF6B3D, 0xFFD23F, 0x000000, 1.05f, 0.6f},
        {"snow", 0xF2F4FF, 0xFF8FB8, 0x000000, 1.0f, 1.0f},
        {"robo", 0x7CFF4F, 0xFF4F7C, 0x000000, 1.1f, 0.3f},
        {"pink", 0xFF9ACD, 0xFF3D8B, 0x000000, 1.0f, 1.0f, true},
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

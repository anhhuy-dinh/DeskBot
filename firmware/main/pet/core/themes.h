// DeskBot colour/shape themes. Pure data (host-testable). Built-in themes can be extended
// at runtime from JSON files on the SD card (see sd_store).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace pet {

struct EyeTheme {
    std::string name;
    uint32_t eye = 0x35E6FF;     // main eye colour (0xRRGGBB)
    uint32_t accent = 0xFF5FA2;  // love / blush colour
    uint32_t bg = 0x000000;      // background (keep black on AMOLED to save power)
    float size = 1.0f;           // eye size multiplier
    float roundness = 1.0f;      // multiplies the expression corner radius (0.3 = boxy)
    bool ribbon = false;         // a bow (in the accent colour) on the pet's head
};

int BuiltinThemeCount();
const EyeTheme& BuiltinTheme(int index);
// Returns -1 when not found.
int BuiltinThemeIndex(std::string_view name);

// Parses "#RRGGBB" or "RRGGBB". Returns false on malformed input.
bool ParseHexColor(std::string_view text, uint32_t& out);

}  // namespace pet

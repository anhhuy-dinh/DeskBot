// DeskBot colour/shape themes. Pure data (host-testable). Built-in themes can be extended
// at runtime from JSON files on the SD card and from theme codes (see theme_code.h).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace pet {

enum class MouthStyle : uint8_t { Line, Cat, None };

// Accessories a theme can wear (a bitmask in EyeTheme::accessories).
enum Accessory : uint32_t {
    kAccBow = 1u << 0,
    kAccHat = 1u << 1,
    kAccGlasses = 1u << 2,
    kAccAntenna = 1u << 3,
    kAccCatEars = 1u << 4,
    kAccCrown = 1u << 5,
    kAccCheeks = 1u << 6,
    kAccFreckles = 1u << 7,
};
constexpr int kAccessoryCount = 8;
// "bow", "hat", ... in bit order; nullptr when out of range.
const char* AccessoryName(int bit);

struct EyeTheme {
    std::string name;
    uint32_t eye = 0x35E6FF;     // main eye colour (0xRRGGBB)
    uint32_t accent = 0xFF5FA2;  // love / blush colour
    uint32_t bg = 0x000000;      // background (keep black on AMOLED to save power)
    float size = 1.0f;           // eye size multiplier
    float roundness = 1.0f;      // multiplies the expression corner radius (0.3 = boxy)
    float eye_w = 1.0f;          // eye width multiplier (0.7..1.3)
    float eye_h = 1.0f;          // eye height multiplier (0.7..1.3)
    int spacing = 98;            // eye centre to face centre, px at size 1 (70..130)
    bool glint = true;           // the white highlight in each eye
    bool shading = true;         // the shadow crescent on each eye
    MouthStyle mouth = MouthStyle::Line;
    int mouth_thickness = 10;    // px at size 1 (5..16)
    float mouth_width = 1.0f;    // multiplier (0.6..1.4)
    uint32_t accessories = 0;    // Accessory bits

    bool Has(Accessory a) const { return (accessories & a) != 0; }
};

// The resting eye at size 1 (the renderer scales it by size and eye_w/eye_h).
constexpr int kBaseEyeW = 118;
constexpr int kBaseEyeH = 150;

// Eye centre to face centre in px on a screen screen_w wide: the theme's spacing, kept
// so the eyes neither overlap nor run off the screen.
float EyeSpacingPx(const EyeTheme& t, float screen_w);

int BuiltinThemeCount();
const EyeTheme& BuiltinTheme(int index);
// Returns -1 when not found.
int BuiltinThemeIndex(std::string_view name);

// Parses "#RRGGBB" or "RRGGBB". Returns false on malformed input.
bool ParseHexColor(std::string_view text, uint32_t& out);

}  // namespace pet

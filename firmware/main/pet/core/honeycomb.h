// Honeycomb layout for the round app and theme galleries: rows of 3 and 2 icons that
// alternate, so every icon sits in the gap of the row above. Pure logic, host-testable.
#pragma once

#include <vector>

namespace pet {

struct HoneycombSlot {
    int x = 0, y = 0;  // icon centre, relative to the centre of the whole layout
    int d = 0;         // icon diameter
};

// Lays out `count` icons `pitch` px apart (centre to centre, also between rows on the
// diagonal). Rows alternate 3 and 2 icons; the start (3 or 2) is chosen so the last row
// is full when possible (7 icons: 2-3-2, 8 icons: 3-2-3). The layout is centred on (0, 0).
// With fit_radius > 0 (a round screen), icons near the edge shrink so they stay inside
// that circle, like a watch's app grid; never below 60 % of max_d.
std::vector<HoneycombSlot> HoneycombLayout(int count, int pitch, int max_d, int fit_radius);

// Height of the layout from the top of the first row's icons to the bottom of the last.
int HoneycombHeight(int count, int pitch, int max_d);

}  // namespace pet

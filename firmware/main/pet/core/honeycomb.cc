#include "honeycomb.h"

#include <algorithm>
#include <cmath>

namespace pet {
namespace {

// Row sizes: alternate 3 and 2 from `first`; the last row holds what is left.
std::vector<int> Rows(int count, int first) {
    std::vector<int> rows;
    int width = first;
    while (count > 0) {
        rows.push_back(std::min(width, count));
        count -= rows.back();
        width = width == 3 ? 2 : 3;
    }
    return rows;
}

std::vector<int> BestRows(int count) {
    std::vector<int> a = Rows(count, 3), b = Rows(count, 2);
    // The width the last row would have had if it were full.
    auto full = [](const std::vector<int>& r, int first) {
        int slot = (r.size() % 2 == 1) ? first : (first == 3 ? 2 : 3);
        return r.back() == slot;
    };
    if (count == 0) return {};
    if (full(a, 3)) return a;
    if (full(b, 2)) return b;
    return a;
}

int RowStep(int pitch) { return static_cast<int>(std::lround(pitch * 0.8660254)); }

}  // namespace

std::vector<HoneycombSlot> HoneycombLayout(int count, int pitch, int max_d, int fit_radius) {
    std::vector<HoneycombSlot> out;
    if (count <= 0) return out;
    std::vector<int> rows = BestRows(count);
    int step = RowStep(pitch);
    int n = static_cast<int>(rows.size());
    for (int r = 0; r < n; ++r) {
        // Row centres are symmetric around 0; *2 keeps the half steps exact.
        int y2 = (2 * r - (n - 1)) * step;
        for (int i = 0; i < rows[r]; ++i) {
            int x2 = (2 * i - (rows[r] - 1)) * pitch;
            HoneycombSlot s;
            s.x = x2 / 2;
            s.y = y2 / 2;
            s.d = max_d;
            if (fit_radius > 0) {
                double dist = std::hypot(static_cast<double>(s.x), static_cast<double>(s.y));
                int room = static_cast<int>(2 * (fit_radius - dist));
                s.d = std::clamp(room, max_d * 6 / 10, max_d);
            }
            out.push_back(s);
        }
    }
    return out;
}

int HoneycombHeight(int count, int pitch, int max_d) {
    if (count <= 0) return 0;
    int n = static_cast<int>(BestRows(count).size());
    return (n - 1) * RowStep(pitch) + max_d;
}

}  // namespace pet

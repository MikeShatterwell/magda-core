// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "RuinControls.hpp"

namespace magda::ruin {
// The same CSS document supplies both geometry and pointer targeting. Empty space is -1.
int hit(Rect bounds, Axis axis, std::span<const int> sizes, juce::Point<int> point, int gap = 0);

// Folded and chromatic keyboards both address visual rows from the top.
int pitchRow(int y, int height, int rows);

enum class Part { start, move, end };
struct Grips {
    int width, left, right;
    Part at(int x) const;
};
Grips grips(int width, int edge, bool inclusiveEnd = false);
}  // namespace magda::ruin

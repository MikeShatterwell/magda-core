// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace magda::interaction {
// Keep platform context-click and modified secondary clicks available for menus.
inline bool isTouchErase(juce::ModifierKeys mods) {
    return mods.isRightButtonDown() && !mods.isAnyModifierKeyDown();
}

// Test the whole stroke between pointer samples so fast sweeps hit short events.
inline bool touches(juce::Rectangle<int> bounds, juce::Point<int> from, juce::Point<int> to) {
    if (from == to)
        return bounds.contains(to);
    return bounds.toFloat().intersects(juce::Line<float>(from.toFloat(), to.toFloat()));
}
}  // namespace magda::interaction

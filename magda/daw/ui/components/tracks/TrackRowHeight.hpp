// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_core/juce_core.h>

#include "core/Config.hpp"

namespace magda::track_row {

/// Simple headers are one row, so a stored track height is shown at this fraction of itself.
constexpr double kSimpleScale = 0.42;

/** @brief The on-screen row height for a stored track height. */
inline int shownHeight(int stored) {
    return Config::getInstance().getSimpleTrackHeaders()
               ? juce::jlimit(32, 220, juce::roundToInt(stored * kSimpleScale))
               : stored;
}

/** @brief The height to store for an on-screen row height. */
inline int storedHeight(int shown) {
    return Config::getInstance().getSimpleTrackHeaders() ? juce::roundToInt(shown / kSimpleScale)
                                                         : shown;
}

}  // namespace magda::track_row

// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>

#include "magda/daw/core/DrumGridPads.hpp"

namespace magda::daw::ui {

inline std::optional<int> drumGridOpeningPad(const DeviceInfo& device) {
    if (!device.pads)
        return std::nullopt;

    // Chain IDs follow insertion order. Browse in MIDI note order instead.
    for (int index = 0; index < kPadCount; ++index) {
        const auto* pad = findPadChain(*device.pads.get(), index);
        if (pad && padHasDevices(*pad))
            return index;
    }
    return std::nullopt;
}

}  // namespace magda::daw::ui

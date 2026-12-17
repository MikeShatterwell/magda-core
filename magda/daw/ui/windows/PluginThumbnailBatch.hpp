// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

#include "core/DeviceInfo.hpp"

namespace magda::plugin_thumbs {

struct BatchJob {
    juce::String name;  ///< the name the picture is stored under
    DeviceInfo device;
    bool external = false;
};

/// Photographs each plugin in turn: loads it on a scratch track, shows its interface, removes it.
/// @p showChain brings up the device chain, where built-in devices draw their interface.
void startBatch(std::vector<BatchJob> jobs, std::function<void()> showChain);
void stopBatch();

}  // namespace magda::plugin_thumbs

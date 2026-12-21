// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace magda {

/// Runs an application command from a component that has no route to the window but its parents.
inline bool invokeAppCommand(juce::Component& from, juce::CommandID command) {
    auto* target = from.findParentComponentOfClass<juce::ApplicationCommandTarget>();
    return target != nullptr &&
           target->invoke(juce::ApplicationCommandTarget::InvocationInfo(command), false);
}

}  // namespace magda

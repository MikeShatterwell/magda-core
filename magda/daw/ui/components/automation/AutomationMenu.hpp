// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

#include "core/TypeIds.hpp"
#include "core/ControlTarget.hpp"
#include <optional>

namespace magda {

/// The lane last asked for, so every open arrangement can scroll to it.
struct AutomationReveal {
    AutomationLaneId lane = INVALID_AUTOMATION_LANE_ID;
    double beat = -1.0;
    int count = 0;
};
AutomationReveal& automationReveal();

struct AutomationSpan {
    double start = 0.0, length = 0.0;
};
/**
 * Adds a flat clip over the time selection, the loop, @p fallback, or one bar at the cursor.
 * A clip already there is selected instead. Returns the clip, or an invalid id.
 */
AutomationClipId createTimelineAutomationClip(const ControlTarget& target,
                                              std::optional<double> liveValue = {},
                                              std::optional<AutomationSpan> fallback = {});
/// Shows the target's lane, creating one for the whole track when it has none.
AutomationLaneId showAutomationLane(const ControlTarget& target);
void addAutomationClipItem(juce::PopupMenu& menu, const ControlTarget& target);

/**
 * @brief Show the automation-lane menu for a track and act on the choice.
 *
 * Lists the global show/hide toggle, the track's existing lanes (as visibility
 * toggles), and an "Add New Lane..." submenu walking the track's volume/pan,
 * macros, modulators, sends, and full device chain. Works for any track,
 * including the master channel (trackId == MASTER_TRACK_ID): everything keys
 * off TrackManager::getTrack(trackId) and the device-path resolver, both of
 * which handle the master. Track Pan is omitted for the master (it has none).
 *
 * @param relativeTo Anchor component for the popup (may be null).
 * @param onShowAutomationLane Optional: called after a lane is created/shown so
 *        the host can scroll it into view. The master band updates via its own
 *        AutomationManager listener, so it can pass an empty callback.
 */
void showAutomationMenu(
    TrackId trackId, juce::Component* relativeTo,
    const std::function<void(TrackId, AutomationLaneId)>& onShowAutomationLane = {});

}  // namespace magda

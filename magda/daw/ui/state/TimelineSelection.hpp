// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "TimelineController.hpp"

namespace magda {

// Only direct arrangement gestures should retarget playback. Programmatic
// selections (e.g. editing commands) and automation edits leave the loop alone.
inline void selectTimelineRange(TimelineController& controller,
                                const SetTimeSelectionBeatsEvent& selection) {
    controller.dispatch(selection);
    const auto& state = controller.getState();
    if (state.loop.enabled && state.selection.isActive() && !selection.automationOnly &&
        (state.loop.startBeats != state.selection.startBeats ||
         state.loop.endBeats != state.selection.endBeats))
        controller.dispatch(CreateLoopFromSelectionEvent{});
}

}  // namespace magda

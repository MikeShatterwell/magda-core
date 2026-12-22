// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include "../../core/UndoManager.hpp"
#include "TimelineController.hpp"
#include "TimelineEvents.hpp"

namespace magda {

/// Undoable add, update or removal of a timeline marker, restored through SetMarkersEvent.
class EditMarkersCommand : public UndoableCommand {
  public:
    EditMarkersCommand(TimelineEvent event, juce::String description)
        : event_(std::move(event)), description_(std::move(description)) {}

    void execute() override {
        auto* tc = TimelineController::getCurrent();
        if (!tc)
            return;
        // Redo restores the list, so a marker added again keeps its id.
        if (captured_)
            return restore(*tc, after_);
        before_ = tc->getState().markers;
        tc->dispatch(event_);
        after_ = tc->getState().markers;
        captured_ = true;
    }

    void undo() override {
        if (auto* tc = TimelineController::getCurrent(); tc && captured_)
            restore(*tc, before_);
    }

    juce::String getDescription() const override {
        return description_;
    }

    bool didMutate() const override {
        return !std::ranges::equal(before_, after_, [](const auto& a, const auto& b) {
            return a.id == b.id && a.positionBeats == b.positionBeats && a.name == b.name &&
                   a.colour == b.colour;
        });
    }

  private:
    /// Seconds are derived, and the tempo can have followed Link or MIDI clock since.
    static void restore(TimelineController& tc, std::vector<TimelineMarker> markers) {
        for (auto& marker : markers)
            marker.setFromBeats(marker.positionBeats, tc.getState().tempo.bpm);
        tc.dispatch(SetMarkersEvent{std::move(markers)});
    }

    TimelineEvent event_;
    juce::String description_;
    std::vector<TimelineMarker> before_, after_;
    bool captured_ = false;
};

inline void editMarkers(TimelineEvent event, juce::String description) {
    UndoManager::getInstance().executeCommand(
        std::make_unique<EditMarkersCommand>(std::move(event), std::move(description)));
}

}  // namespace magda

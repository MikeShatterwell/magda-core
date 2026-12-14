// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "AutomationCommands.hpp"
#include "SelectionManager.hpp"

namespace magda {
// Preserve clip and point IDs across redo so subsequent envelope edits still resolve.
class InsertAutomationEnvelopeCommand final : public UndoableCommand {
  public:
    InsertAutomationEnvelopeCommand(ControlTarget target, double start, double length, double value)
        : target_(target), start_(start), length_(length), value_(value) {}

    juce::String getDescription() const override { return "Create Automation Clip"; }

    void execute() override {
        auto& mgr = AutomationManager::getInstance();
        if (after_.captured) {
            restoreBakeAutomationLaneState(lane_, after_);
        } else {
            before_ = captureBakeAutomationLaneState(target_);
            lane_ = mgr.getOrCreateLane(target_, AutomationLaneType::ClipBased);
            const auto* lane = mgr.getLane(lane_);
            if (!lane)
                return;
            if (lane->isAbsolute())
                clip_ = mgr.convertLaneToClipBased(lane_, length_);
            if (clip_ == INVALID_AUTOMATION_CLIP_ID) {
                clip_ = mgr.createClip(lane_, start_, length_);
                if (clip_ == INVALID_AUTOMATION_CLIP_ID) {
                    restoreBakeAutomationLaneState(lane_, before_);
                    return;
                }
                mgr.addPointToClip(clip_, 0, value_);
                mgr.addPointToClip(clip_, length_, value_);
            } else if (const auto* clip = mgr.getClip(clip_); clip && clip->points.size() == 1) {
                mgr.addPointToClip(clip_, length_, clip->points.front().value);
                if (clip->startBeats == 0.0)
                    mgr.moveClip(clip_, start_);
            }
            mgr.setLaneVisible(lane_, true);
            after_ = captureBakeAutomationLaneState(target_);
        }
        SelectionManager::getInstance().selectAutomationClip(clip_, lane_);
    }

    void undo() override {
        if (after_.captured)
            restoreBakeAutomationLaneState(lane_, before_);
    }

  private:
    ControlTarget target_;
    double start_, length_, value_;
    AutomationLaneId lane_ = INVALID_AUTOMATION_LANE_ID;
    AutomationClipId clip_ = INVALID_AUTOMATION_CLIP_ID;
    BakeAutomationLaneState before_, after_;
};
}  // namespace magda

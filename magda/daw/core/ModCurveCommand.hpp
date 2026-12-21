// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "TrackManager.hpp"
#include "UndoManager.hpp"

namespace magda {
class SetLFOCurveStateCommand : public UndoableCommand {
  public:
    SetLFOCurveStateCommand(ChainNodePath ownerPath, int modIndex, CurvePreset beforePreset,
                            std::vector<CurvePointData> beforePoints, CurvePreset afterPreset,
                            std::vector<CurvePointData> afterPoints, juce::String description)
        : ownerPath_(std::move(ownerPath)),
          modIndex_(modIndex),
          beforePreset_(beforePreset),
          beforePoints_(std::move(beforePoints)),
          afterPreset_(afterPreset),
          afterPoints_(std::move(afterPoints)),
          description_(std::move(description)) {}

    void execute() override {
        TrackManager::getInstance().setModCurveState(ownerPath_, modIndex_, afterPreset_,
                                                     afterPoints_);
    }

    void undo() override {
        TrackManager::getInstance().setModCurveState(ownerPath_, modIndex_, beforePreset_,
                                                     beforePoints_);
    }

    juce::String getDescription() const override {
        return description_;
    }

  private:
    ChainNodePath ownerPath_;
    int modIndex_ = -1;
    CurvePreset beforePreset_ = CurvePreset::Custom;
    std::vector<CurvePointData> beforePoints_;
    CurvePreset afterPreset_ = CurvePreset::Custom;
    std::vector<CurvePointData> afterPoints_;
    juce::String description_;
};

}  // namespace magda

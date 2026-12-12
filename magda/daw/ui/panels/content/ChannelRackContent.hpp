// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <map>
#include <memory>
#include <vector>

#include "PanelContent.hpp"
#include "PatternOps.hpp"

namespace magda::daw::ui {

/**
 * @brief Step sequencer and pattern picker, after FL Studio's channel rack.
 *
 * One row of sixteenth-note steps per instrument track, editing that track's pattern (MIDI
 * clip) under the edit cursor; a step in an empty bar creates the pattern. The list on the left
 * holds the project's patterns, to stamp at the cursor or drag onto the arrangement as ghosts.
 */
class ChannelRackContent : public PanelContent, private juce::Timer {
  public:
    ChannelRackContent();
    ~ChannelRackContent() override;

    PanelContentType getContentType() const override {
        return PanelContentType::ChannelRack;
    }

    PanelContentInfo getContentInfo() const override {
        return {PanelContentType::ChannelRack, "Channel Rack", "Step sequencer and patterns",
                "DrumGrid"};
    }

    void onActivated() override;
    void onDeactivated() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

    struct Row {
        TrackId trackId = INVALID_TRACK_ID;
        juce::String name;
        juce::Colour colour;
        ClipId clipId = INVALID_CLIP_ID;
        double clipStartBeat = 0.0;
        int pitch = pattern_ops::kDefaultStepPitch;
        std::vector<bool> steps;
        bool selected = false;

        bool operator==(const Row&) const = default;
    };

  private:
    class PatternList;
    class RackBody;

    void timerCallback() override;
    void refresh();
    std::vector<Row> buildRows() const;
    TrackId newPatternTrack() const;

    std::vector<Row> rows_;
    std::vector<pattern_ops::Pattern> patterns_;
    std::map<TrackId, int> pitchOverrides_;
    ClipId selectedPattern_ = INVALID_CLIP_ID;
    double editBeat_ = 0.0;
    int playingStepBeatIndex_ = -1;  // The playhead in steps from beat 0, -1 while stopped.

    std::unique_ptr<PatternList> patternList_;
    std::unique_ptr<juce::Viewport> patternViewport_;
    std::unique_ptr<RackBody> rackBody_;
    std::unique_ptr<juce::Viewport> rackViewport_;
    juce::TextButton newPatternButton_{"+ New"};
    juce::TextButton stampButton_{"Stamp"};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ChannelRackContent)
};

}  // namespace magda::daw::ui

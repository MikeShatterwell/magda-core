// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>
#include <map>
#include <memory>
#include <vector>

#include "../../themes/ControlState.hpp"
#include "PanelContent.hpp"
#include "PatternOps.hpp"

namespace magda::daw::ui {

/**
 * @brief Step sequencer and pattern picker, after FL Studio's channel rack.
 *
 * All channels follows the arrangement cursor. Picking a pattern opens its
 * source in a clip-relative editor and leaves the arrangement unchanged.
 */
class ChannelRackContent : public PanelContent, private juce::Timer {
  public:
    using EditorFactory = std::function<std::unique_ptr<PanelContent>(ClipId, bool)>;
    explicit ChannelRackContent(EditorFactory createEditor = {});
    ClipId editingPattern() const {
        return editor_ ? selectedPattern_ : INVALID_CLIP_ID;
    }
    PanelContent* patternEditor() const {
        return editor_.get();
    }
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
        std::vector<int> steps;  // MIDI velocity, -1 for an empty step.
        bool selected = false;
        bool pad = false;
        bool muted = false;

        bool operator==(const Row&) const = default;
    };

  private:
    class PatternList;
    class RackBody;

    void timerCallback() override;
    void refresh();
    std::vector<Row> buildRows() const;
    TrackId newPatternTrack() const;
    void openPattern(ClipId id, bool drums);
    void choosePattern(ClipId id);
    void showChannels();
    bool prefersDrums(TrackId trackId) const;
    void updateButtons();
    EditorFactory createEditor_;
    std::unique_ptr<PanelContent> editor_;
    bool drums_ = false;
    bool active_ = false;
    struct EditorTab final : juce::TextButton {
        using juce::TextButton::TextButton;
        void paintButton(juce::Graphics&, bool, bool) override;
        void lookAndFeelChanged() override;
        std::unique_ptr<juce::Drawable> icon;
    };
    EditorTab channelsButton_{"All channels"}, pianoButton_{"Piano roll"}, drumButton_{"Drum grid"};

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
    juce::TextButton fillButton_{"Fill steps"};
    StateSwitchButton velocityButton_{"Velocity"};
    juce::TextButton stampButton_{"Place linked"};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ChannelRackContent)
};

}  // namespace magda::daw::ui

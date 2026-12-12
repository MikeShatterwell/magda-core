// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ChannelRackContent.hpp"

#include <algorithm>
#include <cmath>

#include "../../state/TimelineController.hpp"
#include "../../themes/ActiveTheme.hpp"
#include "../../themes/FontManager.hpp"
#include "../state/PanelController.hpp"
#include "core/ClipManager.hpp"
#include "core/SelectionManager.hpp"
#include "core/TrackManager.hpp"
#include "engine/AudioEngine.hpp"

namespace magda::daw::ui {

namespace {

constexpr int kListWidth = 200;
constexpr int kToolbarHeight = 26;
constexpr int kRowHeight = 24;
constexpr int kPatternRowHeight = 22;
constexpr int kNameWidth = 150;
constexpr int kPitchWidth = 40;
constexpr int kStepWidth = 20;
constexpr int kStepsLeft = kNameWidth + kPitchWidth + 6;

juce::String pitchName(int noteNumber) {
    return juce::MidiMessage::getMidiNoteName(juce::jlimit(0, 127, noteNumber), true, true, 3);
}

/// Opens the track's instrument window; a built-in instrument has none, so show its chain.
void openInstrument(TrackId trackId) {
    auto& tracks = TrackManager::getInstance();
    const auto* instrument = tracks.getPrimaryInstrument(trackId);
    auto* engine = tracks.getAudioEngine();
    if (instrument != nullptr && instrument->hasEditorWindow() && engine != nullptr) {
        engine->toggleDeviceEditor(tracks.findDevicePath(instrument->id));
        return;
    }
    SelectionManager::getInstance().selectTrack(trackId);
    PanelController::getInstance().setActiveTabByType(PanelLocation::Bottom,
                                                      PanelContentType::TrackChain);
}

}  // namespace

// ---------------------------------------------------------------------------------------------

class ChannelRackContent::PatternList : public juce::Component {
  public:
    explicit PatternList(ChannelRackContent& owner) : owner_(owner) {}

    void paint(juce::Graphics& g) override {
        g.setFont(FontManager::getInstance().getUIFont(11.0f));
        if (owner_.patterns_.empty()) {
            g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_DIM));
            g.drawFittedText("No patterns yet. Click a step, or + New.",
                             getLocalBounds().reduced(8), juce::Justification::centredTop, 3);
            return;
        }
        auto& tracks = TrackManager::getInstance();
        int y = 0;
        for (const auto& pattern : owner_.patterns_) {
            auto row = juce::Rectangle<int>(0, y, getWidth(), kPatternRowHeight);
            y += kPatternRowHeight;
            if (pattern.clipId == owner_.selectedPattern_) {
                g.setColour(ActiveTheme::getColour(ActiveTheme::ACCENT_PRIMARY).withAlpha(0.25f));
                g.fillRect(row);
            }
            g.setColour(pattern.colour);
            g.fillRect(row.removeFromLeft(10).reduced(3, 5));
            auto count = row.removeFromRight(30);
            g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_DIM));
            g.drawText(juce::String::fromUTF8("\xc3\x97") + juce::String(pattern.instances), count,
                       juce::Justification::centred);
            const auto* track = tracks.getTrack(pattern.trackId);
            const auto trackName = track != nullptr ? track->name : juce::String();
            auto trackArea = row.removeFromRight(juce::jmin(70, row.getWidth() / 2));
            g.drawText(trackName, trackArea, juce::Justification::centredRight, true);
            g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_PRIMARY));
            g.drawText(pattern.name, row.reduced(4, 0), juce::Justification::centredLeft, true);
        }
    }

    void mouseDown(const juce::MouseEvent& e) override {
        const auto* pattern = patternAt(e.y);
        if (pattern == nullptr)
            return;
        owner_.selectedPattern_ = pattern->clipId;
        repaint();
        if (!e.mods.isPopupMenu())
            return;

        const auto clipId = pattern->clipId;
        juce::PopupMenu menu;
        menu.addItem(1, "Stamp at Cursor");
        menu.addItem(2, "Open in Piano Roll");
        menu.showMenuAsync({}, [clipId](int result) {
            if (result == 1)
                pattern_ops::stampPattern(clipId, pattern_ops::editBeat());
            else if (result == 2)
                SelectionManager::getInstance().selectClip(clipId);
        });
    }

    void mouseDoubleClick(const juce::MouseEvent& e) override {
        if (const auto* pattern = patternAt(e.y))
            pattern_ops::stampPattern(pattern->clipId, pattern_ops::editBeat());
    }

    void mouseDrag(const juce::MouseEvent& e) override {
        if (e.getDistanceFromDragStart() < 6 || owner_.selectedPattern_ == INVALID_CLIP_ID)
            return;
        auto* container = juce::DragAndDropContainer::findParentDragContainerFor(this);
        if (container == nullptr || container->isDragAndDropActive())
            return;
        auto description = std::make_unique<juce::DynamicObject>();
        description->setProperty("type", "pattern");
        description->setProperty("clipId", static_cast<int>(owner_.selectedPattern_));
        container->startDragging(juce::var(description.release()), this);
    }

  private:
    const pattern_ops::Pattern* patternAt(int y) const {
        const int index = y / kPatternRowHeight;
        return index >= 0 && index < static_cast<int>(owner_.patterns_.size())
                   ? &owner_.patterns_[static_cast<size_t>(index)]
                   : nullptr;
    }

    ChannelRackContent& owner_;
};

// ---------------------------------------------------------------------------------------------

class ChannelRackContent::RackBody : public juce::Component {
  public:
    explicit RackBody(ChannelRackContent& owner) : owner_(owner) {}

    void paint(juce::Graphics& g) override {
        if (owner_.rows_.empty()) {
            g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_DIM));
            g.setFont(FontManager::getInstance().getUIFont(11.0f));
            g.drawFittedText("Add an instrument track to sequence it here.",
                             getLocalBounds().reduced(12), juce::Justification::centredTop, 2);
            return;
        }

        const auto stepOff = ActiveTheme::getColour(ActiveTheme::BUTTON_NORMAL);
        const auto text = ActiveTheme::getColour(ActiveTheme::TEXT_PRIMARY);
        int y = 0;
        for (const auto& row : owner_.rows_) {
            auto name = juce::Rectangle<int>(0, y, kNameWidth, kRowHeight).reduced(0, 2);
            g.setColour(row.selected ? ActiveTheme::getColour(ActiveTheme::SURFACE_HOVER)
                                     : ActiveTheme::getColour(ActiveTheme::SURFACE));
            g.fillRoundedRectangle(name.toFloat(), 3.0f);
            g.setColour(row.colour);
            g.fillRect(name.removeFromLeft(4));
            g.setColour(text);
            g.setFont(FontManager::getInstance().getUIFont(11.0f));
            g.drawText(row.name, name.reduced(6, 0), juce::Justification::centredLeft, true);

            auto pitch = juce::Rectangle<int>(kNameWidth + 3, y, kPitchWidth, kRowHeight);
            g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_DIM));
            g.setFont(FontManager::getInstance().getMonoFont(10.0f));
            g.drawText(pitchName(row.pitch), pitch, juce::Justification::centred);

            const int playing = playingStep(row);
            for (int step = 0; step < static_cast<int>(row.steps.size()); ++step) {
                const auto cell = stepBounds(y, step).toFloat();
                // Beats alternate in shade, as the rack groups its steps in fours.
                const bool oddBeat = (step / pattern_ops::kStepsPerBeat) % 2 == 1;
                auto colour = row.steps[static_cast<size_t>(step)]
                                  ? row.colour.withMultipliedSaturation(0.9f).brighter(0.25f)
                                  : stepOff.brighter(oddBeat ? 0.18f : 0.0f);
                if (row.clipId == INVALID_CLIP_ID)
                    colour = colour.withMultipliedAlpha(0.55f);
                g.setColour(colour);
                g.fillRoundedRectangle(cell, 2.5f);
                if (step == playing) {
                    g.setColour(text.withAlpha(0.8f));
                    g.drawRoundedRectangle(cell.reduced(0.5f), 2.5f, 1.2f);
                }
            }
            y += kRowHeight;
        }
    }

    void mouseDown(const juce::MouseEvent& e) override {
        dragRow_ = e.y / kRowHeight;
        dragZone_ = Zone::None;
        if (dragRow_ < 0 || dragRow_ >= static_cast<int>(owner_.rows_.size()))
            return;
        const auto row = owner_.rows_[static_cast<size_t>(dragRow_)];

        if (e.x < kNameWidth) {
            SelectionManager::getInstance().selectTrack(row.trackId);
        } else if (e.x < kStepsLeft) {
            dragZone_ = Zone::Pitch;
            dragStartPitch_ = row.pitch;
        } else if (const int step = stepAt(e.x); step >= 0) {
            dragZone_ = Zone::Steps;
            // Right-click clears, as in FL; a left drag paints what the first step became.
            paintOn_ = !e.mods.isPopupMenu() && !row.steps[static_cast<size_t>(step)];
            setStep(step);
        }
    }

    void mouseDrag(const juce::MouseEvent& e) override {
        if (dragZone_ == Zone::Steps) {
            if (const int step = stepAt(e.x); step >= 0)
                setStep(step);
        } else if (dragZone_ == Zone::Pitch) {
            setPitch(dragStartPitch_ - e.getDistanceFromDragStartY() / 4);
        }
    }

    void mouseDoubleClick(const juce::MouseEvent& e) override {
        const int index = e.y / kRowHeight;
        if (e.x < kNameWidth && index >= 0 && index < static_cast<int>(owner_.rows_.size()))
            openInstrument(owner_.rows_[static_cast<size_t>(index)].trackId);
    }

    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override {
        const int index = e.y / kRowHeight;
        const bool overPitch = e.x >= kNameWidth && e.x < kStepsLeft && index >= 0 &&
                               index < static_cast<int>(owner_.rows_.size());
        if (!overPitch) {
            juce::Component::mouseWheelMove(e, wheel);
            return;
        }
        dragRow_ = index;
        setPitch(owner_.rows_[static_cast<size_t>(index)].pitch + (wheel.deltaY > 0 ? 1 : -1));
    }

    int contentWidth() const {
        size_t steps = 16;
        for (const auto& row : owner_.rows_)
            steps = juce::jmax(steps, row.steps.size());
        return kStepsLeft + static_cast<int>(steps) * kStepWidth + 8;
    }

  private:
    enum class Zone { None, Pitch, Steps };

    static juce::Rectangle<int> stepBounds(int rowY, int step) {
        // A wider gap every beat.
        const int x = kStepsLeft + step * kStepWidth + (step / pattern_ops::kStepsPerBeat);
        return {x, rowY + 3, kStepWidth - 3, kRowHeight - 6};
    }

    int stepAt(int x) const {
        const auto& row = owner_.rows_[static_cast<size_t>(dragRow_)];
        for (int step = 0; step < static_cast<int>(row.steps.size()); ++step) {
            const auto cell = stepBounds(0, step);
            if (x >= cell.getX() && x < cell.getX() + kStepWidth)
                return step;
        }
        return -1;
    }

    int playingStep(const Row& row) const {
        if (owner_.playingStepBeatIndex_ < 0 || row.clipId == INVALID_CLIP_ID)
            return -1;
        const int clipStartStep =
            juce::roundToInt(row.clipStartBeat * pattern_ops::kStepsPerBeat);
        return owner_.playingStepBeatIndex_ - clipStartStep;
    }

    void setStep(int step) {
        if (dragRow_ < 0 || dragRow_ >= static_cast<int>(owner_.rows_.size()))
            return;
        const auto row = owner_.rows_[static_cast<size_t>(dragRow_)];
        if (step >= static_cast<int>(row.steps.size()) ||
            row.steps[static_cast<size_t>(step)] == paintOn_)
            return;
        const auto* track = TrackManager::getInstance().getTrack(row.trackId);
        if (track == nullptr || track->frozen)
            return;
        // The row's pitch is pinned once it has a step, so a second step cannot retune it.
        owner_.pitchOverrides_[row.trackId] = row.pitch;
        pattern_ops::toggleStep(row.trackId, owner_.editBeat_, step, row.pitch);
        owner_.refresh();
    }

    void setPitch(int pitch) {
        if (dragRow_ < 0 || dragRow_ >= static_cast<int>(owner_.rows_.size()))
            return;
        owner_.pitchOverrides_[owner_.rows_[static_cast<size_t>(dragRow_)].trackId] =
            juce::jlimit(0, 127, pitch);
        owner_.refresh();
    }

    ChannelRackContent& owner_;
    Zone dragZone_ = Zone::None;
    int dragRow_ = -1;
    int dragStartPitch_ = pattern_ops::kDefaultStepPitch;
    bool paintOn_ = true;
};

// ---------------------------------------------------------------------------------------------

ChannelRackContent::ChannelRackContent() {
    setName("Channel Rack");

    patternList_ = std::make_unique<PatternList>(*this);
    patternViewport_ = std::make_unique<juce::Viewport>();
    patternViewport_->setViewedComponent(patternList_.get(), false);
    patternViewport_->setScrollBarsShown(true, false);
    patternViewport_->setScrollBarThickness(8);
    addAndMakeVisible(*patternViewport_);

    rackBody_ = std::make_unique<RackBody>(*this);
    rackViewport_ = std::make_unique<juce::Viewport>();
    rackViewport_->setViewedComponent(rackBody_.get(), false);
    rackViewport_->setScrollBarThickness(8);
    addAndMakeVisible(*rackViewport_);

    newPatternButton_.setTooltip("New one-bar pattern on the selected track, at the cursor");
    newPatternButton_.onClick = [this]() {
        if (const auto trackId = newPatternTrack(); trackId != INVALID_TRACK_ID)
            selectedPattern_ = pattern_ops::createPattern(trackId, pattern_ops::editBeat());
        refresh();
    };
    addAndMakeVisible(newPatternButton_);

    stampButton_.setTooltip(
        "Place a linked copy of the selected pattern at the cursor (or drag it onto a track)");
    stampButton_.onClick = [this]() {
        pattern_ops::stampPattern(selectedPattern_, pattern_ops::editBeat());
        refresh();
    };
    addAndMakeVisible(stampButton_);

    refresh();
}

ChannelRackContent::~ChannelRackContent() {
    stopTimer();
}

void ChannelRackContent::onActivated() {
    refresh();
    startTimerHz(12);
}

void ChannelRackContent::onDeactivated() {
    stopTimer();
}

void ChannelRackContent::timerCallback() {
    if (isShowing())
        refresh();
}

TrackId ChannelRackContent::newPatternTrack() const {
    const auto selected = TrackManager::getInstance().getSelectedTrack();
    const auto isRow = [selected](const Row& row) { return row.trackId == selected; };
    if (std::ranges::any_of(rows_, isRow))
        return selected;
    return rows_.empty() ? INVALID_TRACK_ID : rows_.front().trackId;
}

std::vector<ChannelRackContent::Row> ChannelRackContent::buildRows() const {
    std::vector<Row> rows;
    auto& tracks = TrackManager::getInstance();
    auto& clips = ClipManager::getInstance();
    const double bar = pattern_ops::projectBeatsPerBar();
    const auto selected = tracks.getSelectedTrack();

    for (const auto& track : tracks.getTracks()) {
        if (!track.hasInstrument() || !track.acceptsUserClip(ClipType::MIDI))
            continue;
        Row row;
        row.trackId = track.id;
        row.name = track.name;
        row.colour = track.colour;
        row.selected = track.id == selected;
        row.clipId = pattern_ops::midiClipAtBeat(track.id, editBeat_);
        const auto* clip = clips.getClip(row.clipId);
        const auto pinned = pitchOverrides_.find(track.id);
        row.pitch = pinned != pitchOverrides_.end() ? pinned->second : pattern_ops::rowPitch(clip);

        const int steps = clip != nullptr ? pattern_ops::stepCount(*clip, bar)
                                          : juce::roundToInt(bar * pattern_ops::kStepsPerBeat);
        row.steps.assign(static_cast<size_t>(steps), false);
        if (clip != nullptr) {
            row.clipStartBeat = clip->placement.startBeat;
            for (int step = 0; step < steps; ++step)
                row.steps[static_cast<size_t>(step)] =
                    pattern_ops::noteAtStep(*clip, step, row.pitch).has_value();
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

void ChannelRackContent::refresh() {
    editBeat_ = pattern_ops::editBeat();

    int playingStep = -1;
    if (const auto* timeline = TimelineController::getCurrent()) {
        const auto& playhead = timeline->getState().playhead;
        if (playhead.isPlaying)
            playingStep = static_cast<int>(
                std::floor(playhead.playbackPositionBeats * pattern_ops::kStepsPerBeat));
    }

    auto rows = buildRows();
    const bool rowsChanged = rows != rows_ || playingStep != playingStepBeatIndex_;
    rows_ = std::move(rows);
    playingStepBeatIndex_ = playingStep;

    auto patterns = pattern_ops::listPatterns(ClipManager::getInstance().getArrangementClips());
    const auto same = [](const pattern_ops::Pattern& a, const pattern_ops::Pattern& b) {
        return a.clipId == b.clipId && a.name == b.name && a.instances == b.instances &&
               a.colour == b.colour && a.trackId == b.trackId;
    };
    const bool patternsChanged = !std::ranges::equal(patterns, patterns_, same);
    patterns_ = std::move(patterns);

    stampButton_.setEnabled(ClipManager::getInstance().getClip(selectedPattern_) != nullptr);

    if (rowsChanged) {
        rackBody_->setSize(juce::jmax(rackViewport_->getMaximumVisibleWidth(),
                                      rackBody_->contentWidth()),
                           juce::jmax(rackViewport_->getMaximumVisibleHeight(),
                                      static_cast<int>(rows_.size()) * kRowHeight));
        rackBody_->repaint();
    }
    if (patternsChanged) {
        patternList_->setSize(patternViewport_->getMaximumVisibleWidth(),
                              juce::jmax(patternViewport_->getMaximumVisibleHeight(),
                                         static_cast<int>(patterns_.size()) * kPatternRowHeight));
        patternList_->repaint();
    }
}

void ChannelRackContent::paint(juce::Graphics& g) {
    g.fillAll(ActiveTheme::getColour(ActiveTheme::PANEL_BACKGROUND));
    g.setColour(ActiveTheme::getColour(ActiveTheme::BORDER));
    g.drawVerticalLine(kListWidth, 0.0f, static_cast<float>(getHeight()));

    // What the step rows are editing: the bar at the edit cursor.
    const double bar = pattern_ops::projectBeatsPerBar();
    const int barNumber = static_cast<int>(pattern_ops::barStart(editBeat_, bar) / bar) + 1;
    g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_DIM));
    g.setFont(FontManager::getInstance().getUIFont(11.0f));
    g.drawText("Steps edit each track's pattern at the cursor (bar " + juce::String(barNumber) +
                   "). Click a step in an empty row to start one.",
               juce::Rectangle<int>(kListWidth + 10, 0, getWidth() - kListWidth - 20,
                                    kToolbarHeight),
               juce::Justification::centredLeft, true);
}

void ChannelRackContent::resized() {
    auto bounds = getLocalBounds();
    auto list = bounds.removeFromLeft(kListWidth);
    auto toolbar = list.removeFromTop(kToolbarHeight).reduced(4, 3);
    newPatternButton_.setBounds(toolbar.removeFromLeft(toolbar.getWidth() / 2).reduced(2, 0));
    stampButton_.setBounds(toolbar.reduced(2, 0));
    patternViewport_->setBounds(list.reduced(2));

    bounds.removeFromLeft(1);
    bounds.removeFromTop(kToolbarHeight);
    rackViewport_->setBounds(bounds.reduced(6, 2));

    rackBody_->setSize(juce::jmax(rackViewport_->getMaximumVisibleWidth(),
                                  rackBody_->contentWidth()),
                       juce::jmax(rackViewport_->getMaximumVisibleHeight(),
                                  static_cast<int>(rows_.size()) * kRowHeight));
    patternList_->setSize(patternViewport_->getMaximumVisibleWidth(),
                          juce::jmax(patternViewport_->getMaximumVisibleHeight(),
                                     static_cast<int>(patterns_.size()) * kPatternRowHeight));
}

}  // namespace magda::daw::ui

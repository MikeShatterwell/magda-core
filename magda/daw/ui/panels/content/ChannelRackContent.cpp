// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "../../themes/RuinInput.hpp"
#include "../../themes/RuinPaint.hpp"
#include "ChannelRackContent.hpp"

#include <algorithm>
#include <cmath>

#include "../../state/TimelineController.hpp"
#include "../../themes/ActiveTheme.hpp"
#include "../../themes/FontManager.hpp"
#include "../../themes/Skeuo.hpp"
#include "../../themes/StudioIcons.hpp"
#include "../state/PanelController.hpp"
#include "NoteReview.hpp"
#include "core/ClipCommands.hpp"
#include "core/DrumGridPads.hpp"
#include "core/PadCommands.hpp"
#include "core/RackInfo.hpp"
#include "core/ClipManager.hpp"
#include "core/ClipOperations.hpp"
#include "core/MidiNoteCommands.hpp"
#include "core/PluginPreferences.hpp"
#include "core/SelectionManager.hpp"
#include "core/TrackManager.hpp"
#include "core/UndoManager.hpp"
#include "engine/AudioEngine.hpp"

namespace magda::daw::ui {

namespace {

constexpr int kListWidth = 200;
constexpr int kToolbarHeight = 32;
constexpr int kRulerHeight = 21;
constexpr int kRowHeight = 28;
constexpr int kPatternRowHeight = 39;
constexpr int kNameWidth = 150;
constexpr int kPitchWidth = 40;
constexpr int kStepWidth = 23;
constexpr int kStepsLeft = kNameWidth + kPitchWidth + 6;

class RackViewport final : public juce::Viewport {
    void visibleAreaChanged(const juce::Rectangle<int>& area) override {
        if (auto* body = getViewedComponent())
            body->repaint(area);
        if (auto* parent = getParentComponent())
            parent->repaint(0, kToolbarHeight, parent->getWidth(), kRulerHeight);
    }
};

juce::Rectangle<int> stepBounds(int rowY, int step) {
    const int x = kStepsLeft + step * kStepWidth + (step / pattern_ops::kStepsPerBeat);
    return {x, rowY + 3, kStepWidth - 3, kRowHeight - 6};
}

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

class ChannelRackContent::PatternList : public juce::Component, public juce::TooltipClient {
  public:
    juce::String getTooltip() override {
        return "Open this pattern here. Drag to the arrangement to place a linked copy.";
    }

    explicit PatternList(ChannelRackContent& owner) : owner_(owner) {}

    void paint(juce::Graphics& g) override {
        g.setFont(FontManager::getInstance().getUIFont(11.0f));
        if (owner_.patterns_.empty()) {
            g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_DIM));
            ruin::drawFittedText(g, "No patterns yet. Click a step, or + New.",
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
            auto count = row.removeFromRight(pattern.instances > 1 ? 30 : 0);
            row = row.reduced(5, 2);
            const auto* track = tracks.getTrack(pattern.trackId);
            const auto title = pattern.name.isNotEmpty() ? pattern.name
                               : track                   ? track->name
                                                         : juce::String("MIDI pattern");
            g.setColour(ActiveTheme::getTextColour());
            g.setFont(FontManager::getInstance().getUIFont(13).boldened());
            ruin::drawText(g, title, row.removeFromTop(18), juce::Justification::centredLeft);
            g.setColour(ActiveTheme::getSecondaryTextColour());
            g.setFont(FontManager::getInstance().getUIFont(11.5f));
            auto detail =
                owner_.prefersDrums(pattern.trackId) ? juce::String("Drums") : juce::String("MIDI");
            if (track && track->name != title && !track->name.equalsIgnoreCase(detail))
                detail += "  /  " + track->name;
            if (const auto* clip = ClipManager::getInstance().getClip(pattern.clipId))
                detail += "  /  Bar " + juce::String(1 + int(clip->placement.startBeat /
                                                             pattern_ops::projectBeatsPerBar()));
            ruin::drawText(g, detail, row, juce::Justification::centredLeft);
            if (pattern.instances > 1)
                ruin::drawText(g, "x" + juce::String(pattern.instances), count,
                           juce::Justification::centred);
        }
    }

    void mouseDown(const juce::MouseEvent& e) override {
        const auto* pattern = patternAt(e.y);
        if (pattern == nullptr)
            return;
        const auto clipId = pattern->clipId;
        owner_.choosePattern(clipId);
        if (!e.mods.isPopupMenu())
            return;
        juce::PopupMenu menu;
        menu.addItem(2, "Edit in piano roll");
        menu.addItem(5, "Edit in drum grid");
        menu.addSeparator();
        menu.addItem(1, "Place linked copy at cursor", owner_.stampButton_.isEnabled());
        menu.addSeparator();
        menu.addItem(3, "Duplicate pattern");
        menu.addItem(4, "Duplicate as linked ghost");
        studio_icons::style(menu, [](int id) -> studio_icons::Mark {
            using G = studio_icons::Glyph;
            switch (id) {
                case 1:
                    return {G::marker};
                case 2:
                    return {G::piano};
                case 5:
                    return G::grid;
                case 3:
                    return {G::copy};
                default:
                    return G::link;
            }
        });
        menu.showMenuAsync({}, [clipId, safe = juce::Component::SafePointer<ChannelRackContent>(
                                            &owner_)](int result) {
            if (!safe || !ClipManager::getInstance().getClip(clipId))
                return;
            if (result == 1)
                pattern_ops::stampPattern(clipId, pattern_ops::editBeat());
            else if (result == 2 || result == 5) {
                safe->openPattern(clipId, result == 5);
            } else if (result == 3 || result == 4) {
                auto cmd = std::make_unique<DuplicateClipCommand>(clipId, result == 4);
                auto* duplicated = cmd.get();
                if (UndoManager::getInstance().executeCommand(std::move(cmd))) {
                    const auto id = duplicated->getDuplicatedClipId();
                    if (id != INVALID_CLIP_ID)
                        safe->choosePattern(id);
                }
            }
        });
    }

    void mouseDoubleClick(const juce::MouseEvent& e) override {
        if (!e.mods.isPopupMenu())
            if (const auto* pattern = patternAt(e.y))
                owner_.choosePattern(pattern->clipId);
    }

    void mouseDrag(const juce::MouseEvent& e) override {
        if (e.mods.isPopupMenu() || e.getDistanceFromDragStart() < 6 ||
            owner_.selectedPattern_ == INVALID_CLIP_ID)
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

class ChannelRackContent::RackBody : public juce::Component, public juce::TooltipClient {
  public:
    juce::String getTooltip() override {
        const auto p =
            getMouseXYRelative().translated(-owner_.rackViewport_->getViewPositionX(), 0);
        if (p.y / rowHeight() >= static_cast<int>(owner_.rows_.size()))
            return {};
        if (p.y % rowHeight() >= kRowHeight)
            return "Drag beneath a hit to set velocity. Right-click to reset to 100.";
        if (p.y >= 0 && owner_.rows_[static_cast<size_t>(p.y / rowHeight())].pad &&
            p.x < kStepsLeft)
            return "Click the lamp to mute. Select a pad for Fill steps. Double-click its name to open the drum grid.";
        if (p.x < kNameWidth)
            return "Select channel. Double-click to open its instrument.";
        if (p.x < kStepsLeft)
            return "Drag vertically or scroll to change pitch.";
        return "Drag to paint. Shift adds accents. Right-drag erases.";
    }

    explicit RackBody(ChannelRackContent& owner) : owner_(owner) {}

    int rowHeight() const {
        return kRowHeight + (owner_.velocityButton_.getToggleState() ? 50 : 0);
    }

    int contentHeight() const {
        return static_cast<int>(owner_.rows_.size()) * rowHeight();
    }

    void paint(juce::Graphics& g) override {
        if (owner_.rows_.empty()) {
            g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_DIM));
            g.setFont(FontManager::getInstance().getUIFont(11.0f));
            ruin::drawFittedText(g, "Add an instrument track to sequence it here.",
                             getLocalBounds().reduced(12), juce::Justification::centredTop, 2);
            return;
        }

        const auto stepOff = ActiveTheme::getColour(ActiveTheme::SURFACE_HOVER);
        const auto visible = g.getClipBounds();
        const auto text = ActiveTheme::getColour(ActiveTheme::TEXT_PRIMARY);
        int y = 0;
        for (const auto& row : owner_.rows_) {
            if (y >= visible.getBottom())
                break;
            if (y + rowHeight() < visible.getY()) {
                y += rowHeight();
                continue;
            }
            if (row.selected) {
                g.setColour(row.colour.withAlpha(0.09f));
                g.fillRect(0, y, getWidth(), rowHeight());
            }
            const int playing = playingStep(row);
            for (int step = 0; step < static_cast<int>(row.steps.size()); ++step) {
                const auto cell = stepBounds(y, step).toFloat();
                if (cell.getRight() < visible.getX())
                    continue;
                if (cell.getX() >= visible.getRight())
                    break;
                const bool oddBeat = (step / pattern_ops::kStepsPerBeat) % 2 == 1;
                const auto painted = pending_.find(step);
                const int velocity = row.trackId == dragTrack_ && row.pitch == dragPitch_ && row.clipId == dragClip_ && painted != pending_.end()
                                         ? painted->second
                                         : row.steps[static_cast<size_t>(step)];
                const bool on = velocity >= 0;
                const auto off = oddBeat
                                     ? stepOff.interpolatedWith(
                                           ActiveTheme::getColour(ActiveTheme::STATUS_ERROR), 0.20f)
                                     : stepOff;
                const auto face =
                    on ? row.colour.interpolatedWith(text, 0.08f + 0.16f * velocity / 127.f) : off;
                skeuo::fillInset(g, cell.expanded(1), juce::Colours::black.withAlpha(0.48f), 3);
                g.setColour(face);
                ruin::fillRoundedRectangle(g, cell, 2.5f);
                skeuo::shadeRaised(g, cell, 2.5f, on ? 0.8f : 0.55f);
                if (on) {
                    g.setColour(face.contrasting(0.85f));
                    ruin::fillRoundedRectangle(g, cell.getX() + 3, cell.getBottom() - 5,
                                           (cell.getWidth() - 6) * velocity / 127.f, 2.f, 1.f);
                }
                if (owner_.velocityButton_.getToggleState()) {
                    auto lane = juce::Rectangle<int>(static_cast<int>(cell.getX()),
                                                     y + kRowHeight + 2, kStepWidth - 3, 44);
                    g.setColour(ActiveTheme::getColour(ActiveTheme::BACKGROUND));
                    g.fillRect(lane);
                    g.setColour(text.withAlpha(0.18f));
                    g.fillRect(lane.getX(), lane.getCentreY(), lane.getWidth(), 1);
                    if (on) {
                        g.setColour(row.colour);
                        g.fillRect(lane.removeFromBottom(
                            juce::jmax(1, juce::roundToInt(44.f * velocity / 127.f))));
                    }
                }
                if (step == playing) {
                    g.setColour(text.withAlpha(0.8f));
                    g.drawRoundedRectangle(cell.reduced(0.5f), 2.5f, 1.2f);
                }
            }
            // Paint the fixed channel strip over the scrolling cells.
            const int left = owner_.rackViewport_->getViewPositionX();
            g.setColour(ActiveTheme::getPanelBackgroundColour());
            g.fillRect(left, y, kStepsLeft, rowHeight());
            auto name = juce::Rectangle<int>(left, y, kNameWidth, kRowHeight).reduced(0, 2);
            g.setColour(row.selected ? ActiveTheme::getColour(ActiveTheme::SURFACE_HOVER)
                                     : ActiveTheme::getColour(ActiveTheme::SURFACE));
            ruin::fillRoundedRectangle(g, name.toFloat(), 3.0f);
            skeuo::shadeRaised(g, name.toFloat(), 3.0f, 0.65f);
            g.setColour(row.colour);
            g.fillRect(name.removeFromLeft(4));
            if (row.pad) {
                auto lamp = name.removeFromLeft(18).toFloat().withSizeKeepingCentre(10.f, 10.f);
                g.setColour(juce::Colours::black.withAlpha(0.65f));
                g.fillEllipse(lamp.expanded(1.5f));
                g.setColour(row.muted ? ActiveTheme::getColour(ActiveTheme::TEXT_DIM)
                                      : juce::Colour(0xff89df96));
                g.fillEllipse(lamp);
            }
            g.setColour(text);
            g.setFont(FontManager::getInstance().getUIFont(13.0f));
            if (row.muted)
                g.setColour(text.withAlpha(0.48f));
            ruin::drawText(g, row.name, name.reduced(6, 0), juce::Justification::centredLeft, true);

            auto pitch = juce::Rectangle<int>(left + kNameWidth + 3, y, kPitchWidth, kRowHeight);
            g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_DIM));
            g.setFont(FontManager::getInstance().getMonoFont(12.0f));
            ruin::drawText(g, pitchName(row.pitch), pitch, juce::Justification::centred);

            if (rowHeight() > kRowHeight) {
                g.setColour(ActiveTheme::getSecondaryTextColour());
                g.setFont(FontManager::getInstance().getUIFont(12));
                const auto label = dragZone_ == Zone::Velocity && row.trackId == dragTrack_ &&
                                           row.pitch == dragPitch_ && row.clipId == dragClip_ &&
                                           !pending_.empty()
                                       ? "Velocity   " + juce::String(lastVelocity_)
                                       : juce::String("Velocity");
                ruin::drawText(g, label, left + 10, y + kRowHeight, kStepsLeft - 16, 44,
                           juce::Justification::centredLeft);
            }
            y += rowHeight();
        }
    }

    void mouseDown(const juce::MouseEvent& e) override {
        pending_.clear();
        dragClip_ = INVALID_CLIP_ID;
        dragRow_ = e.y / rowHeight();
        dragZone_ = Zone::None;
        if (dragRow_ < 0 || dragRow_ >= static_cast<int>(owner_.rows_.size()))
            return;
        const auto row = owner_.rows_[static_cast<size_t>(dragRow_)];

        dragBeat_ = owner_.editBeat_;
        dragTrack_ = row.trackId;
        dragPitch_ = row.pitch;
        dragClip_ = row.clipId;
        const int localX = e.x - owner_.rackViewport_->getViewPositionX();
        if (row.pad && localX < 23 && e.y % rowHeight() < kRowHeight) {
            auto& tracks = TrackManager::getInstance();
            const auto* device = tracks.findPadDevice(row.trackId);
            const auto* track = tracks.getTrack(row.trackId);
            if (!device || !track || track->frozen)
                return;
            auto path = tracks.findDevicePath(device->id);
            if (path.isValid())
                editPads(path, row.muted ? "Unmute Pad" : "Mute Pad", [&] {
                    tracks.setPadMuted(path, row.pitch - kPadBaseNote, !row.muted);
                });
            owner_.refresh();
            return;
        }
        if (row.pad) {
            owner_.pitchOverrides_[row.trackId] = row.pitch;
            SelectionManager::getInstance().selectTrack(row.trackId);
            owner_.refresh();
        }
        if (e.y % rowHeight() >= kRowHeight) {
            if (row.clipId == INVALID_CLIP_ID || localX < kStepsLeft)
                return;
            dragZone_ = Zone::Velocity;
            lastStep_ = -1;
            paintVelocity(e);
            return;
        }
        if (localX < kNameWidth || (row.pad && localX < kStepsLeft)) {
            SelectionManager::getInstance().selectTrack(row.trackId);
        } else if (localX < kStepsLeft) {
            dragZone_ = Zone::Pitch;
            dragStartPitch_ = row.pitch;
        } else if (const int step = stepAt(e.x); step >= 0) {
            dragZone_ = Zone::Steps;
            // Right-click clears, as in FL; a left drag paints what the first step became.
            paintOn_ = !e.mods.isPopupMenu() && row.steps[static_cast<size_t>(step)] < 0;
            lastVelocity_ = e.mods.isShiftDown() ? 127 : pattern_ops::kDefaultStepVelocity;
            lastStep_ = step;
            setStep(step);
        }
    }

    void mouseUp(const juce::MouseEvent& e) override {
        if (dragZone_ == Zone::Steps)
            mouseDrag(e);
        if (dragZone_ == Zone::Steps && !pending_.empty() &&
            pattern_ops::midiClipAtBeat(dragTrack_, dragBeat_) == dragClip_) {
            const auto* track = TrackManager::getInstance().getTrack(dragTrack_);
            if (track && !track->frozen) {
                CompoundOperationScope scope(paintOn_ ? "Paint Steps" : "Erase Steps");
                owner_.pitchOverrides_[dragTrack_] = dragPitch_;
                auto id = dragClip_;
                if (id == INVALID_CLIP_ID && paintOn_)
                    id = pattern_ops::createPattern(dragTrack_, dragBeat_);
                if (const auto* clip = ClipManager::getInstance().getClip(id)) {
                    const auto range = ClipOperations::getMidiVisibleRange(*clip);
                    std::vector<MidiNote> hits;
                    std::vector<size_t> removed;
                    for (const auto& [step, value] : pending_) {
                        auto index = pattern_ops::noteAtStep(*clip, step, dragPitch_);
                        if (index && !paintOn_)
                            removed.push_back(*index);
                        if (!index && paintOn_) {
                            MidiNote n;
                            n.startBeat = range.startBeat + step * pattern_ops::kStepBeats;
                            n.lengthBeats = pattern_ops::kStepBeats;
                            n.noteNumber = dragPitch_;
                            n.velocity = value;
                            if (ClipOperations::clipMidiNoteToVisibleRange(*clip, n))
                                hits.push_back(n);
                        }
                    }
                    if (!hits.empty())
                        UndoManager::getInstance().executeCommand(
                            std::make_unique<AddMultipleMidiNotesCommand>(id, std::move(hits),
                                                                          "Paint Steps"));
                    if (!removed.empty())
                        UndoManager::getInstance().executeCommand(
                            std::make_unique<DeleteMultipleMidiNotesCommand>(id,
                                                                             std::move(removed)));
                }
            }
        }
        if (dragZone_ == Zone::Velocity && !pending_.empty()) {
            const auto* clip = ClipManager::getInstance().getClip(dragClip_);
            const auto* track = TrackManager::getInstance().getTrack(dragTrack_);
            if (clip && track && !track->frozen && clip->trackId == dragTrack_) {
                std::vector<SetMultipleMidiNoteVelocitiesCommand::Entry> edits;
                for (auto [step, value] : pending_) {
                    auto index = pattern_ops::noteAtStep(*clip, step, dragPitch_);
                    if (index && clip->midiNotes[*index].velocity != value)
                        edits.push_back({*index, value});
                }
                if (!edits.empty())
                    UndoManager::getInstance().executeCommand(
                        std::make_unique<SetMultipleMidiNoteVelocitiesCommand>(dragClip_, edits));
            }
        }
        pending_.clear();
        dragZone_ = Zone::None;
        dragClip_ = INVALID_CLIP_ID;
        owner_.refresh();
        repaint();
    }

    void mouseDrag(const juce::MouseEvent& e) override {
        if (!juce::isPositiveAndBelow(dragRow_, static_cast<int>(owner_.rows_.size())) ||
            owner_.rows_[static_cast<size_t>(dragRow_)].trackId != dragTrack_ ||
            (dragZone_ != Zone::Pitch &&
             owner_.rows_[static_cast<size_t>(dragRow_)].pitch != dragPitch_))
            return;
        if (dragZone_ == Zone::Velocity) {
            paintVelocity(e);
        } else if (dragZone_ == Zone::Steps) {
            if (const int step = stepAt(e.x); step >= 0) {
                while (lastStep_ != step) {
                    lastStep_ += step > lastStep_ ? 1 : -1;
                    setStep(lastStep_);
                }
            }
        } else if (dragZone_ == Zone::Pitch) {
            setPitch(dragStartPitch_ - e.getDistanceFromDragStartY() / 4);
        }
    }

    void mouseDoubleClick(const juce::MouseEvent& e) override {
        const int index = e.y / rowHeight();
        if (e.x - owner_.rackViewport_->getViewPositionX() < kNameWidth && index >= 0 &&
            index < static_cast<int>(owner_.rows_.size())) {
            const auto row = owner_.rows_[static_cast<size_t>(index)];
            if (row.pad && row.clipId != INVALID_CLIP_ID) {
                if (e.x - owner_.rackViewport_->getViewPositionX() >= 23)
                    owner_.openPattern(row.clipId, true);
            } else
                openInstrument(row.trackId);
        }
    }

    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override {
        const int index = e.y / rowHeight();
        const int localX = e.x - owner_.rackViewport_->getViewPositionX();
        const bool overPitch = localX >= kNameWidth && localX < kStepsLeft && index >= 0 &&
                               index < static_cast<int>(owner_.rows_.size());
        if (!overPitch || owner_.rows_[static_cast<size_t>(index)].pad) {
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
        return stepBounds(0, static_cast<int>(steps) - 1).getRight() + 8;
    }

  private:
    enum class Zone { None, Pitch, Steps, Velocity };

    void paintVelocity(const juce::MouseEvent& e) {
        const auto& row = owner_.rows_[static_cast<size_t>(dragRow_)];
        const int target = stepAt(e.x);
        if (row.clipId != dragClip_ || row.pitch != dragPitch_ || target < 0)
            return;
        const int top = dragRow_ * rowHeight() + kRowHeight + 2;
        const int value =
            e.mods.isPopupMenu()
                ? pattern_ops::kDefaultStepVelocity
                : juce::jlimit(1, 127, juce::roundToInt((top + 44 - e.y) * 127.f / 44.f));
        const int start = lastStep_ < 0 ? target : lastStep_;
        const int distance = std::abs(target - start);
        for (int n = 0; n <= distance; ++n) {
            int step = start + (target >= start ? n : -n);
            if (step < static_cast<int>(row.steps.size()) &&
                row.steps[static_cast<size_t>(step)] >= 0)
                pending_[step] = distance == 0
                                     ? value
                                     : lastVelocity_ + juce::roundToInt((value - lastVelocity_) *
                                                                        float(n) / distance);
        }
        lastVelocity_ = value;
        lastStep_ = target;
        repaint();
    }

    double dragBeat_ = 0;
    TrackId dragTrack_ = INVALID_TRACK_ID;
    ClipId dragClip_ = INVALID_CLIP_ID;
    int dragPitch_ = 0, lastStep_ = -1, lastVelocity_ = 0;
    std::map<int, int> pending_;

    int stepAt(int x) const {
        if (x < owner_.rackViewport_->getViewPositionX() + kStepsLeft)
            return -1;
        const auto& row = owner_.rows_[static_cast<size_t>(dragRow_)];
        constexpr int beatWidth = kStepWidth * pattern_ops::kStepsPerBeat + 1;
        const int offset = x - kStepsLeft;
        const int local = offset % beatWidth;
        // The one-pixel separator between beats is never a playable step.
        if (offset < 0 || local == beatWidth - 1)
            return -1;
        std::array<int,pattern_ops::kStepsPerBeat> cells;
        cells.fill(kStepWidth);
        const int hit = ruin::hit({0,0,beatWidth-1,kRowHeight},ruin::Axis::row,cells,{local,1});
        const int step = offset / beatWidth * pattern_ops::kStepsPerBeat +
                         (hit < 0 ? local/kStepWidth : hit);
        return step < static_cast<int>(row.steps.size()) ? step : -1;
    }

    int playingStep(const Row& row) const {
        if (owner_.playingStepBeatIndex_ < 0 || row.clipId == INVALID_CLIP_ID)
            return -1;
        const int clipStartStep = juce::roundToInt(row.clipStartBeat * pattern_ops::kStepsPerBeat);
        return owner_.playingStepBeatIndex_ - clipStartStep;
    }

    void setStep(int step) {
        if (dragRow_ < 0 || dragRow_ >= static_cast<int>(owner_.rows_.size()))
            return;
        const auto& row = owner_.rows_[static_cast<size_t>(dragRow_)];
        if (step >= static_cast<int>(row.steps.size()) ||
            (row.steps[static_cast<size_t>(step)] >= 0) == paintOn_)
            return;
        const auto* track = TrackManager::getInstance().getTrack(row.trackId);
        if (track == nullptr || track->frozen)
            return;
        if (row.clipId != dragClip_ || row.pitch != dragPitch_)
            return;
        pending_[step] = paintOn_ ? lastVelocity_ : -1;
        repaint();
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

void ChannelRackContent::EditorTab::lookAndFeelChanged() {
    juce::TextButton::lookAndFeelChanged();
    using G = studio_icons::Glyph;
    icon = studio_icons::icon(getComponentID() == "piano"   ? G::piano
                              : getComponentID() == "drums" ? G::beat
                                                            : G::grid);
}

void ChannelRackContent::EditorTab::paintButton(juce::Graphics& g, bool hover, bool down) {
    const bool active = getToggleState();
    auto box = getLocalBounds();
    const auto accent = ActiveTheme::getAccentColour();
    if (active || hover || down) {
        g.setColour(accent.withAlpha(active ? .26f : .12f));
        ruin::fillRoundedRectangle(g, box.toFloat(), 4.f);
        if (active) {
            g.setColour(accent);
            g.fillRect(5, getHeight() - 2, getWidth() - 10, 2);
        }
    }
    if (icon && getWidth() >= 94)
        icon->drawWithin(g, box.removeFromLeft(24).withSizeKeepingCentre(16, 16).toFloat(),
                         juce::RectanglePlacement::centred, isEnabled() ? 1.f : .45f);
    g.setColour(ActiveTheme::getTextColour().withMultipliedAlpha(isEnabled() ? 1.f : .45f));
    g.setFont(FontManager::getInstance().getUIFont(12.5f).boldened());
    ruin::drawText(g, getButtonText(), box, juce::Justification::centred);
}

ChannelRackContent::ChannelRackContent(EditorFactory createEditor)
    : createEditor_(std::move(createEditor)) {
    setName("Channel Rack");

    patternList_ = std::make_unique<PatternList>(*this);
    patternViewport_ = std::make_unique<juce::Viewport>();
    patternViewport_->setViewedComponent(patternList_.get(), false);
    patternViewport_->setScrollBarsShown(true, false);
    patternViewport_->setScrollBarThickness(8);
    addAndMakeVisible(*patternViewport_);

    rackBody_ = std::make_unique<RackBody>(*this);
    rackViewport_ = std::make_unique<RackViewport>();
    rackViewport_->setViewedComponent(rackBody_.get(), false);
    rackViewport_->setScrollBarThickness(8);
    addAndMakeVisible(*rackViewport_);

    pianoButton_.setComponentID("piano");
    drumButton_.setComponentID("drums");
    for (auto* mode : {&channelsButton_, &pianoButton_, &drumButton_}) {
        mode->setRadioGroupId(1, juce::dontSendNotification);
        mode->lookAndFeelChanged();
        mode->setWantsKeyboardFocus(false);
        mode->setMouseCursor(juce::MouseCursor::PointingHandCursor);
        addAndMakeVisible(mode);
    }
    channelsButton_.setTooltip(
        "Show the step sequencer for all channels at the arrangement cursor");
    pianoButton_.setTooltip("Edit the selected pattern's notes and velocities here");
    drumButton_.setTooltip("Edit the same pattern as drum hits and pad rows");
    channelsButton_.onClick = [this] { showChannels(); };
    pianoButton_.onClick = [this] { openPattern(selectedPattern_, false); };
    drumButton_.onClick = [this] { openPattern(selectedPattern_, true); };
    newPatternButton_.setTooltip("Create a one-bar pattern in the first free bar from the cursor");
    newPatternButton_.onClick = [this]() {
        const auto trackId = newPatternTrack();
        if (trackId == INVALID_TRACK_ID)
            return;
        auto beat =
            pattern_ops::barStart(pattern_ops::editBeat(), pattern_ops::projectBeatsPerBar());
        const double bar = pattern_ops::projectBeatsPerBar();
        if (bar <= 0.)
            return;
        auto& clips = ClipManager::getInstance();
        std::vector<std::pair<double, double>> spans;
        for (auto id : clips.getClipsOnTrack(trackId, ClipView::Arrangement))
            if (const auto* clip = clips.getClip(id))
                spans.emplace_back(clip->placement.startBeat, clip->placement.endBeat());
        std::sort(spans.begin(), spans.end());
        for (auto [start, end] : spans) {
            if (start >= beat + bar - 1.e-7)
                break;
            if (end > beat + 1.e-7)
                beat = std::ceil((end - 1.e-7) / bar) * bar;
        }
        choosePattern(pattern_ops::createPattern(trackId, beat));
    };
    addAndMakeVisible(newPatternButton_);

    stampButton_.setTooltip(
        "Place a linked copy of the selected pattern at the cursor (or drag it onto a track)");
    stampButton_.onClick = [this]() {
        pattern_ops::stampPattern(selectedPattern_, pattern_ops::editBeat());
        refresh();
    };
    addAndMakeVisible(stampButton_);
    velocityButton_.setClickingTogglesState(true);
    velocityButton_.setTooltip(
        "Drag beneath steps to draw velocities. Right-click to reset to 100.");
    velocityButton_.onClick = [this] {
        resized();
        rackBody_->repaint();
        repaint();
    };
    addAndMakeVisible(velocityButton_);

    fillButton_.setTooltip("Fill, swing, humanize or ratchet the selected channel pitch");
    fillButton_.onClick = [this] {
        auto selected = std::ranges::find(rows_, true, &Row::selected);
        if (selected == rows_.end())
            return;
        juce::PopupMenu menu;
        menu.addSectionHeader(selected->name + "   /   " + pitchName(selected->pitch));
        menu.addItem(4, "Every four steps");
        menu.addItem(2, "Every two steps");
        menu.addItem(1, "Every step");
        menu.addItem(pattern_ops::kOffbeatEighths, "Offbeat eighths");
        menu.addSectionHeader("Existing hits at this pitch");
        performance::addMenu(menu, false);
        studio_icons::style(menu,
                            [](int id) -> studio_icons::Mark {
                                using G = studio_icons::Glyph;
                                switch (id) {
                                    case performance::Strum:
                                        return {G::up};
                                    case performance::Reverse:
                                        return {G::down};
                                    case performance::Arp:
                                        return {G::notes};
                                    case performance::Swing:
                                        return {G::clock};
                                    case performance::Humanize:
                                        return {G::automation};
                                    case performance::Flam:
                                        return {G::beat};
                                    case 1:
                                    case 2:
                                    case 4:
                                        return {G::grid};
                                    default:
                                        return G::beat;
                                }
                            },
                            {studio_icons::Glyph::beat});
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&fillButton_),
                           [safe = juce::Component::SafePointer<ChannelRackContent>(this),
                            row = *selected, beat = editBeat_](int stride) {
                               if (!safe || stride <= 0)
                                   return;
                               const auto* track =
                                   TrackManager::getInstance().getTrack(row.trackId);
                               if (!track || track->frozen ||
                                   pattern_ops::midiClipAtBeat(row.trackId, beat) != row.clipId)
                                   return;
                               if (stride >= performance::Strum) {
                                   if (auto* c = ClipManager::getInstance().getClip(row.clipId)) {
                                       std::vector<size_t> indices;
                                       for (size_t i = 0; i < c->midiNotes.size(); ++i)
                                           if (c->midiNotes[i].noteNumber == row.pitch)
                                               indices.push_back(i);
                                       NoteReview::tool(*c, indices, stride);
                                   }
                                   return;
                               }
                               safe->pitchOverrides_[row.trackId] = row.pitch;
                               pattern_ops::fillSteps(row.trackId, beat, row.pitch, stride);
                               safe->refresh();
                           });
    };
    fillButton_.setEnabled(false);
    addAndMakeVisible(fillButton_);

    refresh();
}

ChannelRackContent::~ChannelRackContent() {
    onDeactivated();
}

void ChannelRackContent::onActivated() {
    refresh();
    if (!active_ && editor_)
        editor_->onActivated();
    active_ = true;
    startTimerHz(12);
}

void ChannelRackContent::onDeactivated() {
    if (active_ && editor_)
        editor_->onDeactivated();
    active_ = false;
    stopTimer();
}

void ChannelRackContent::timerCallback() {
    if (isShowing())
        refresh();
}

bool ChannelRackContent::prefersDrums(TrackId track) const {
    const auto* device = TrackManager::getInstance().getPrimaryInstrument(track);
    return device && (device->pluginId.equalsIgnoreCase("drumgrid") ||
                      PluginPreferences::getInstance().prefersDrumGrid(
                          PluginPreferences::identifierForDevice(*device)));
}

void ChannelRackContent::choosePattern(ClipId id) {
    if (id == editingPattern() && editor_)
        return;
    if (const auto* clip = ClipManager::getInstance().getClip(id))
        openPattern(id, prefersDrums(clip->trackId));
}

void ChannelRackContent::openPattern(ClipId id, bool drums) {
    const auto* clip = ClipManager::getInstance().getClip(id);
    if (!clip || !clip->isMidi() || (editingPattern() == id && drums == drums_))
        return;
    if (editor_ && active_)
        editor_->onDeactivated();
    editor_.reset();
    selectedPattern_ = id;
    drums_ = drums;
    if (createEditor_)
        editor_ = createEditor_(id, drums);
    if (editor_) {
        addAndMakeVisible(*editor_);
        resized();
        SelectionManager::getInstance().selectClip(id);
        if (active_)
            editor_->onActivated();
    }
    refresh();
    resized();
    const auto it = std::ranges::find(patterns_, id, &pattern_ops::Pattern::clipId);
    if (it != patterns_.end()) {
        const int y = int(it - patterns_.begin()) * kPatternRowHeight;
        const auto visible = patternViewport_->getViewArea();
        if (y < visible.getY() || y + kPatternRowHeight > visible.getBottom())
            patternViewport_->setViewPosition(0, juce::jmax(0, y - visible.getHeight() / 2));
    }
    patternList_->repaint();
    repaint();
}

void ChannelRackContent::showChannels() {
    if (editor_ && active_)
        editor_->onDeactivated();
    editor_.reset();
    refresh();
    resized();
    repaint();
}

void ChannelRackContent::updateButtons() {
    auto& clips = ClipManager::getInstance();
    const auto* clip = clips.getClip(selectedPattern_);
    bool place = clip && clip->isMidi();
    if (place) {
        const auto* track = TrackManager::getInstance().getTrack(clip->trackId);
        place = track && !track->frozen;
        for (auto otherId : clips.getClipsOnTrack(clip->trackId, ClipView::Arrangement)) {
            const auto* other = clips.getClip(otherId);
            if (other &&
                other->placement.startBeat < editBeat_ + clip->placement.lengthBeats - 1.e-7 &&
                other->placement.endBeat() > editBeat_ + 1.e-7) {
                place = false;
                break;
            }
        }
    }
    stampButton_.setEnabled(place);
    stampButton_.setTooltip(!clip   ? "Choose a pattern first"
                            : place ? "Place a linked copy at the arrangement cursor"
                                    : "Move the cursor to empty space on an unlocked track");
    const auto* target = TrackManager::getInstance().getTrack(newPatternTrack());
    newPatternButton_.setEnabled(target && !target->frozen);
    channelsButton_.setToggleState(!editor_, juce::dontSendNotification);
    pianoButton_.setToggleState(editor_ && !drums_, juce::dontSendNotification);
    drumButton_.setToggleState(editor_ && drums_, juce::dontSendNotification);
    for (auto* mode : {&pianoButton_, &drumButton_})
        mode->setEnabled(clip && createEditor_);
    rackViewport_->setVisible(!editor_);
    velocityButton_.setVisible(!editor_);
    fillButton_.setVisible(!editor_);
}

TrackId ChannelRackContent::newPatternTrack() const {
    if (const auto* clip = ClipManager::getInstance().getClip(editingPattern()))
        return clip->trackId;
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
        // A loaded kit is a bank of fixed pitches sharing one MIDI clip.
        if (const auto* device = tracks.findPadDevice(track.id); device && device->pads) {
            const auto first = rows.size();
            for (int i = 0; i < kPadCount; ++i) {
                const auto* pad = findPadChain(*device->pads.get(), i);
                if (!pad || !padHasDevices(*pad))
                    continue;
                auto lane = row;
                lane.pad = true;
                lane.muted = pad->muted;
                lane.pitch = padNoteFor(i);
                lane.name = padDisplayName(*pad);
                lane.selected = row.selected && lane.pitch == row.pitch;
                lane.clipStartBeat = clip ? clip->placement.startBeat : 0.0;
                lane.steps = clip ? pattern_ops::stepVelocities(*clip, steps, lane.pitch)
                                  : std::vector<int>(static_cast<size_t>(steps), -1);
                rows.push_back(std::move(lane));
            }
            if (rows.size() > first) {
                if (row.selected && std::none_of(rows.begin() + first, rows.end(),
                                                 [](const Row& r) { return r.selected; }))
                    rows[first].selected = true;
                continue;
            }
        }
        if (clip != nullptr) {
            row.clipStartBeat = clip->placement.startBeat;
            row.steps = pattern_ops::stepVelocities(*clip, steps, row.pitch);
        } else {
            row.steps.assign(static_cast<size_t>(steps), -1);
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

void ChannelRackContent::refresh() {
    const auto beat = pattern_ops::editBeat();
    if (beat != editBeat_) {
        editBeat_ = beat;
        repaint(0, 0, getWidth(), kToolbarHeight);
    }

    int playingStep = -1;
    if (const auto* timeline = TimelineController::getCurrent()) {
        const auto& playhead = timeline->getState().playhead;
        if (playhead.isPlaying)
            playingStep = static_cast<int>(
                std::floor(playhead.playbackPositionBeats * pattern_ops::kStepsPerBeat));
    }

    bool rowsChanged = false;
    if (!editor_) {
        auto rows = buildRows();
        rowsChanged = rows != rows_ || playingStep != playingStepBeatIndex_;
        rows_ = std::move(rows);
    }
    playingStepBeatIndex_ = playingStep;

    auto patterns = pattern_ops::listPatterns(ClipManager::getInstance().getArrangementClips());
    const auto same = [](const pattern_ops::Pattern& a, const pattern_ops::Pattern& b) {
        return a.clipId == b.clipId && a.name == b.name && a.instances == b.instances &&
               a.colour == b.colour && a.trackId == b.trackId && a.lengthBeats == b.lengthBeats;
    };
    const bool patternsChanged = !std::ranges::equal(patterns, patterns_, same);
    patterns_ = std::move(patterns);

    if (selectedPattern_ != INVALID_CLIP_ID &&
        !ClipManager::getInstance().getClip(selectedPattern_)) {
        if (editor_ && active_)
            editor_->onDeactivated();
        editor_.reset();
        selectedPattern_ = INVALID_CLIP_ID;
        resized();
        repaint();
    }
    updateButtons();

    if (rowsChanged) {
        fillButton_.setEnabled(std::ranges::any_of(rows_, [](const auto& row) {
            const auto* track = TrackManager::getInstance().getTrack(row.trackId);
            return row.selected && track && !track->frozen;
        }));
        repaint(0, kToolbarHeight, getWidth(), kRulerHeight);
        rackBody_->setSize(
            juce::jmax(rackViewport_->getMaximumVisibleWidth(), rackBody_->contentWidth()),
            juce::jmax(rackViewport_->getMaximumVisibleHeight(), rackBody_->contentHeight()));
        rackBody_->repaint();
    }
    if (patternsChanged) {
        repaint(0, 0, getWidth(), kToolbarHeight);
        patternList_->setSize(patternViewport_->getMaximumVisibleWidth(),
                              juce::jmax(patternViewport_->getMaximumVisibleHeight(),
                                         static_cast<int>(patterns_.size()) * kPatternRowHeight));
        patternList_->repaint();
    }
}

void ChannelRackContent::paint(juce::Graphics& g) {
    ruin::fillAll(g, ActiveTheme::getColour(ActiveTheme::PANEL_BACKGROUND));
    g.setColour(ActiveTheme::getColour(ActiveTheme::BORDER));
    g.drawVerticalLine(kListWidth, 0.0f, static_cast<float>(getHeight()));

    auto info =
        getLocalBounds()
            .removeFromTop(kToolbarHeight)
            .withTrimmedLeft((editor_ ? drumButton_.getRight() : fillButton_.getRight()) + 12);
    g.setFont(FontManager::getInstance().getUIFont(13).boldened());
    g.setColour(ActiveTheme::getTextColour());
    if (const auto* clip = ClipManager::getInstance().getClip(editingPattern())) {
        const auto* track = TrackManager::getInstance().getTrack(clip->trackId);
        auto name = clip->name;
        if (track && track->name != name)
            name = track->name + "  /  " + name;
        ruin::drawText(g, name + "    " +
                       juce::String(clip->placement.lengthBeats, 2)
                           .trimCharactersAtEnd("0")
                           .trimCharactersAtEnd(".") +
                       " beats",
                   info, juce::Justification::centredLeft);
    } else {
        const double bar = pattern_ops::projectBeatsPerBar();
        ruin::drawText(g, "Bar " + juce::String(1 + int(editBeat_ / bar)), info.removeFromLeft(64),
                   juce::Justification::centredLeft);
        g.setColour(ActiveTheme::getSecondaryTextColour());
        g.setFont(FontManager::getInstance().getUIFont(12));
        ruin::drawText(g, velocityButton_.getToggleState() ? "Drag below hits to set velocity"
                                                    : "Choose a pattern to edit notes or drums",
                   info, juce::Justification::centredLeft);
    }
    auto ruler = getLocalBounds().withY(kToolbarHeight).withHeight(kRulerHeight);
    g.setColour(ActiveTheme::getColour(ActiveTheme::BACKGROUND));
    g.fillRect(ruler);
    g.setColour(ActiveTheme::getSecondaryTextColour());
    g.setFont(FontManager::getInstance().getUIFont(12).boldened());
    ruin::drawText(g, "Patterns", ruler.removeFromLeft(kListWidth).reduced(8, 0),
               juce::Justification::centredLeft);
    if (editor_)
        return;
    g.reduceClipRegion(ruler);
    const int origin = rackViewport_->getX();
    ruin::drawText(g, "Channel", origin + 8, kToolbarHeight, kNameWidth - 8, kRulerHeight,
               juce::Justification::centredLeft);
    ruin::drawText(g, "Pitch", origin + kNameWidth + 3, kToolbarHeight, kPitchWidth, kRulerHeight,
               juce::Justification::centred);
    g.reduceClipRegion(ruler.withTrimmedLeft(kStepsLeft + 6));
    int steps = 0;
    for (const auto& row : rows_)
        steps = juce::jmax(steps, static_cast<int>(row.steps.size()));
    for (int step = 0; step < steps; step += pattern_ops::kStepsPerBeat) {
        const int x = origin + stepBounds(0, step).getX() - rackViewport_->getViewPositionX();
        if (x >= getWidth())
            break;
        if (x + 4 * kStepWidth < kListWidth)
            continue;
        g.setColour(ActiveTheme::getSecondaryTextColour());
        ruin::drawText(g, juce::String(1 + step / pattern_ops::kStepsPerBeat), x, kToolbarHeight, 30,
                   kRulerHeight, juce::Justification::centredLeft);
        g.setColour(ActiveTheme::getBorderColour());
        g.fillRect(x + 22, kToolbarHeight + kRulerHeight / 2, 4 * kStepWidth - 26, 1);
    }
}

void ChannelRackContent::resized() {
    auto bounds = getLocalBounds();
    auto list = bounds.removeFromLeft(kListWidth);
    auto toolbar = list.removeFromTop(kToolbarHeight).reduced(4, 3);
    newPatternButton_.setBounds(toolbar.removeFromLeft(toolbar.getWidth() / 2).reduced(2, 0));
    stampButton_.setBounds(toolbar.reduced(2, 0));
    list.removeFromTop(kRulerHeight);
    patternViewport_->setBounds(list.reduced(2));

    bounds.removeFromLeft(1);
    auto controls = bounds.removeFromTop(kToolbarHeight).reduced(3, 3);
    auto take = [&](juce::Button& button, int width) {
        button.setBounds(controls.removeFromLeft(width).reduced(2, 0));
    };
    const int modeWidth = juce::jmin(100, controls.getWidth() / 3);
    take(channelsButton_, modeWidth);
    take(pianoButton_, modeWidth);
    take(drumButton_, modeWidth);
    controls.removeFromLeft(8);
    take(velocityButton_, 94);
    take(fillButton_, 94);
    if (editor_)
        editor_->setBounds(bounds);
    bounds.removeFromTop(kRulerHeight);
    rackViewport_->setBounds(bounds.reduced(6, 2));

    rackBody_->setSize(
        juce::jmax(rackViewport_->getMaximumVisibleWidth(), rackBody_->contentWidth()),
        juce::jmax(rackViewport_->getMaximumVisibleHeight(), rackBody_->contentHeight()));
    patternList_->setSize(patternViewport_->getMaximumVisibleWidth(),
                          juce::jmax(patternViewport_->getMaximumVisibleHeight(),
                                     static_cast<int>(patterns_.size()) * kPatternRowHeight));
}

}  // namespace magda::daw::ui

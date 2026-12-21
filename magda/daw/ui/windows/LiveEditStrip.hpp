// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../themes/ActiveTheme.hpp"
#include "../themes/Ruin.hpp"
#include "../themes/RuinPaint.hpp"
#include "api/live_edits.hpp"
#include "core/AutomationManager.hpp"
#include "core/ClipManager.hpp"
#include "core/TrackManager.hpp"
#include "core/UndoManager.hpp"

namespace magda {

class LiveEditStrip final : public juce::Component, private juce::Timer {
    using Queue = remote::LiveEdits;
    using Mode = Queue::Mode;
    Queue edits;
    juce::TextButton pause{"Pause"}, stop{"Stop"};

    // Resolve live IDs just before execution. Never keep a model pointer across frames.
    bool describe(const Queue::Edit& edit, bool local = false) {
        std::set<int> tracks, clips;
        juce::String detail, position;
        auto collect = [&](const juce::var& args) {
            auto add = [&](const juce::var& id) {
                if (id.isInt() || id.isInt64())
                    tracks.insert(static_cast<int>(id));
            };
            add(args["trackId"]);
            if (args["placement"].hasProperty("startBeat") && args.hasProperty("lengthBeats")) {
                const double start = args["placement"]["startBeat"];
                position = "   /   Beats " + juce::String(start, 1) + " - " +
                           juce::String(start + static_cast<double>(args["lengthBeats"]), 1);
            }
            for (auto key :
                 {"placement", "destination", "devicePath", "parentPath", "gridPath", "ownerPath"})
                add(args[key]["trackId"]);
            add(args["target"]["devicePath"]["trackId"]);
            if (const auto* writes = args["writes"].getArray())
                for (const auto& write : *writes)
                    add(write["devicePath"]["trackId"]);
            auto clipTarget = [&](const juce::var& id) {
                if (!id.isInt() && !id.isInt64())
                    return;
                if (auto* clip = ClipManager::getInstance().getClip(static_cast<int>(id))) {
                    clips.insert(clip->id);
                    tracks.insert(clip->trackId);
                    detail = clip->name;
                }
            };
            clipTarget(args["clipId"]);
            if (const auto* ids = args["clipIds"].getArray())
                for (const auto& id : *ids)
                    clipTarget(id);
            if (const auto* ids = args["trackIds"].getArray())
                for (const auto& id : *ids)
                    add(id);
            if (args["laneId"].isInt() || args["laneId"].isInt64()) {
                if (auto* lane =
                        AutomationManager::getInstance().getLane(static_cast<int>(args["laneId"])))
                    tracks.insert(lane->target.devicePath.trackId);
            }
            if (args["name"].isString())
                detail = args["name"].toString();
        };
        collect(edit.input);
        auto action = edit.method;
        if (auto* steps = edit.input["steps"].getArray()) {
            for (const auto& step : *steps)
                collect(step["params"]);
            if (!steps->isEmpty())
                action = steps->getReference(0)["method"].toString();
        }
        if (local) {
            for (const auto id : tracks)
                edits.touched(id);
            return true;
        }
        if (action == "clips.createMidi" || action.endsWith("MidiEvents"))
            action = "Writing MIDI";
        else if (action == "devices.add")
            action = "Loading instrument or effect";
        else if (action == "devices.applyPreset")
            action = "Loading preset";
        else if (action.startsWith("devices."))
            action = "Adjusting sound";
        else if (action.startsWith("automation."))
            action = "Editing automation";
        else if (action == "tracks.create")
            action = "Adding track";
        else if (action == "tracks.update")
            action = "Mixing";
        edits.targetClips = std::move(clips);
        edits.client = edit.client.substring(0, 40);
        edits.operation = action;
        edits.refused = false;
        if (tracks.size() == 1) {
            if (auto* track = TrackManager::getInstance().getTrack(*tracks.begin()))
                action += "   /   " + track->name;
        }
        if (detail.isNotEmpty())
            action += "   /   " + detail;
        edits.activity = action + position + "      " + edit.client.substring(0, 40);
        return edits.accept(tracks);
    }

    void refresh() {
        const bool show = edits.visible();
        if (show && edits.activity.isEmpty() && !edits.blocked())
            edits.activity = "Waiting for the next edit";
        if (show != isVisible()) {
            setVisible(show);
            if (onLayout)
                onLayout();
        }
        if (!show || edits.blocked())
            stopTimer();
        pause.setButtonText(edits.blocked()              ? "Allow edits"
                            : edits.mode == Mode::paused ? "Resume"
                                                         : "Pause");
        stop.setVisible(!edits.blocked());
        resized();
        repaint();
    }

    void timerCallback() override {
        const auto before = edits.activity;
        const auto mode = edits.mode;
        edits.tick(UndoManager::getInstance().isInCompoundOperation() ||
                       (!edits.cooperative && isMouseButtonDownAnywhere()),
                   [this](const auto& edit) { return describe(edit); });
        if (before != edits.activity || mode != edits.mode || isVisible() != edits.visible())
            refresh();
    }

  public:
    std::function<void()> onLayout;
    LiveEditStrip() {
        addAndMakeVisible(pause);
        addAndMakeVisible(stop);
        pause.setWantsKeyboardFocus(false);
        stop.setWantsKeyboardFocus(false);
        stop.setTooltip("Cancel pending agent edits and block new ones. Keep completed edits.");
        pause.onClick = [this] {
            if (edits.blocked())
                edits.unlock();
            else
                edits.mode = edits.mode == Mode::paused ? Mode::running : Mode::paused;
            refresh();
        };
        stop.onClick = [this] {
            edits.stop();
            refresh();
        };
        edits.wake = [this] {
            if (!isTimerRunning()) {
                startTimerHz(60);
                refresh();
            }
        };
        edits.refresh = [this] { refresh(); };
        edits.localWrite = [this](const juce::var& input) {
            describe({{}, {}, input, {}, {}}, true);
        };
        Queue::active = &edits;
    }
    ~LiveEditStrip() override {
        stopTimer();
        Queue::active = nullptr;
        edits.stop();
    }
    int stripHeight() const {
        return isVisible() ? 29 : 0;
    }
    void resized() override {
        auto line = getLocalBounds().reduced(8, 3);
        stop.setBounds(line.removeFromRight(edits.blocked() ? 0 : 62));
        line.removeFromRight(5);
        pause.setBounds(line.removeFromRight(edits.blocked() ? 96 : 78));
    }
    void paint(juce::Graphics& g) override {
        const auto accent = juce::Colour(edits.mode == Mode::running ? 0xff52d5ba : 0xffffbc64);
        ruin::fillAll(g, accent.withAlpha(.09f));
        auto area = getLocalBounds().withRight(pause.getX() - 8).reduced(12, 0);
        g.setColour(accent);
        g.fillEllipse(area.removeFromLeft(8).withSizeKeepingCentre(8, 8).toFloat());
        area.removeFromLeft(8);
        g.setFont(juce::FontOptions(13.f, juce::Font::bold));
        const auto state = edits.mode == Mode::conflict  ? "TRACK PROTECTED"
                           : edits.mode == Mode::stopped ? "EDITS STOPPED"
                           : edits.mode == Mode::paused  ? "EDITS PAUSED"
                                                         : "LIVE EDITS";
        const auto badge = area.removeFromLeft(edits.blocked() ? 148 : 112);
        if (!ruin::label(g, badge, state, accent, 12.f, true))
            g.drawText(state, badge, juce::Justification::centredLeft);
        g.setColour(ActiveTheme::getTextColour());
        g.setFont(juce::FontOptions(13.f));
        if (!ruin::label(g, area, edits.activity, ActiveTheme::getTextColour(), 12.f))
            g.drawText(edits.activity, area, juce::Justification::centredLeft, true);
    }
};
}  // namespace magda

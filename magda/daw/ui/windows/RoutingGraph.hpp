// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../themes/RuinPaint.hpp"
#include "../components/tracks/TrackControlsPolicy.hpp"
#include "../themes/ActiveTheme.hpp"
#include "core/TrackCommands.hpp"
#include "core/TrackManager.hpp"
#include "core/UndoManager.hpp"
namespace magda {
class RoutingGraph final : public juce::Component, private juce::Timer {
    class Change final : public UndoableCommand {
        TrackId source;
        juce::String before, after;

      public:
        Change(const TrackInfo& track, juce::String output)
            : source(track.id), before(track.audioOutputDevice), after(output) {}
        void execute() override {
            TrackManager::getInstance().setTrackAudioOutput(source, after);
        }
        void undo() override {
            TrackManager::getInstance().setTrackAudioOutput(source, before);
        }
        juce::String getDescription() const override {
            return "Change audio output";
        }
    };
    struct Node {
        TrackId id;
        juce::String name, key;
        juce::Rectangle<int> bounds;
        juce::Colour colour;
    };
    std::vector<Node> sources, destinations;
    TrackId selected = INVALID_TRACK_ID;
    juce::Point<int> pointer;
    bool dragging = false;
    juce::String status = "Drag to route audio. Shift-click a destination to toggle a send.";
    static constexpr int row = 40;
    static juce::String key(TrackId id) {
        return "track:" + juce::String(id);
    }
    static bool blocked(TrackId source, TrackId dest) {
        auto& tm = TrackManager::getInstance();
        if (dest == INVALID_TRACK_ID || dest == MASTER_TRACK_ID)
            return false;
        if (std::ranges::contains(tm.getAllDescendants(source), dest))
            return true;
        std::set<TrackId> seen;
        std::vector<TrackId> pending{dest};
        while (!pending.empty()) {
            auto id = pending.back();
            pending.pop_back();
            if (id == source)
                return true;
            if (!seen.insert(id).second)
                continue;
            auto* t = tm.getTrack(id);
            if (!t)
                continue;
            if (t->audioOutputDevice.startsWith("track:"))
                pending.push_back(t->audioOutputDevice.substring(6).getIntValue());
            if (t->hasParent())
                pending.push_back(t->parentId);
            for (auto& s : t->sends)
                if (s.enabled && s.destTrackId != INVALID_TRACK_ID)
                    pending.push_back(s.destTrackId);
            for (auto other : tm.tracksFedBy(id))
                if (other != id)
                    pending.push_back(other);
        }
        return false;
    }
    void timerCallback() override {
        sources.clear();
        destinations.clear();
        auto add = [&](auto& list, TrackId id, juce::String title, juce::String route,
                       juce::Colour colour, int x) {
            list.push_back({id, title, route, {x, 65 + row * (int)list.size(), 227, 32}, colour});
        };
        add(destinations, MASTER_TRACK_ID, "Master", "master", ActiveTheme::getAccentColour(), 527);
        add(destinations, INVALID_TRACK_ID, "Disconnect", "", juce::Colours::grey, 527);
        for (auto& t : TrackManager::getInstance().getTracks()) {
            if (t.isSeparator())
                continue;
            if (TrackControlsPolicy::forType(t.type).audioOut)
                add(sources, t.id, t.name, t.audioOutputDevice, t.colour, 14);
            if (t.type == TrackType::Group || t.type == TrackType::Aux)
                add(destinations, t.id, t.name, key(t.id), t.colour, 527);
        }
        setSize(768, 85 + row * (int)std::max(sources.size(), destinations.size()));
        repaint();
    }
    void connect(Node target, bool send) {
        auto& tm = TrackManager::getInstance();
        auto* source = tm.getTrack(selected);
        if (!source || source->id == MASTER_TRACK_ID)
            return;
        auto* dest = tm.getTrack(target.id);
        if (target.id != INVALID_TRACK_ID && target.id != MASTER_TRACK_ID &&
            (!dest || (dest->type != TrackType::Group && dest->type != TrackType::Aux)))
            return;
        if (send) {
            if (!dest || target.id == MASTER_TRACK_ID ||
                !TrackControlsPolicy::forType(source->type).sends || source->frozen) {
                status = "Choose a group or return to add a send.";
                repaint();
                return;
            }
            auto sends = source->sends;
            auto existing = std::ranges::find(sends, target.id, &SendInfo::destTrackId);
            if (existing != sends.end()) {
                sends.erase(existing);
                status = "Removed send from " + source->name + " to " + target.name;
            } else {
                if (blocked(selected, target.id) ||
                    sends.size() >= TrackManager::MAX_SENDS_PER_TRACK) {
                    status = "Send limit reached or feedback detected.";
                    repaint();
                    return;
                }
                SendInfo info;
                info.id = juce::Uuid().toString();
                info.destTrackId = target.id;
                info.level = .25f;
                sends.push_back(info);
                status =
                    source->name + "   >   " + target.name + "   /   post-fader send at -12 dB";
            }
            UndoManager::getInstance().executeCommand(
                std::make_unique<SetTrackSendsCommand>(selected, source->sends, std::move(sends)));
            timerCallback();
            return;
        }
        if (source->frozen || blocked(selected, target.id)) {
            status = "This route would create feedback or change a frozen track.";
            repaint();
            return;
        }
        if (target.key != source->audioOutputDevice) {
            status = source->name + "   >   " + target.name;
            UndoManager::getInstance().executeCommand(
                std::make_unique<Change>(*source, target.key));
            timerCallback();
        }
    }

  public:
    bool route(TrackId from, TrackId to, bool send) {
        if (std::ranges::find(sources, from, &Node::id) == sources.end())
            return false;
        auto it = std::ranges::find(destinations, to, &Node::id);
        if (it == destinations.end())
            return false;
        selected = from;
        auto state = UndoManager::getInstance().currentState();
        connect(*it, send);
        return state != UndoManager::getInstance().currentState();
    }
    RoutingGraph() {
        timerCallback();
        startTimer(500);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        pointer = e.getPosition();
        for (auto& s : sources)
            if (s.bounds.contains(pointer)) {
                selected = s.id;
                dragging = true;
                repaint();
                return;
            }
        for (auto& d : destinations)
            if (d.bounds.contains(pointer)) {
                route(selected, d.id, e.mods.isShiftDown());
                return;
            }
        selected = INVALID_TRACK_ID;
        repaint();
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        pointer = e.getPosition();
        repaint();
    }
    void mouseUp(const juce::MouseEvent& e) override {
        if (!dragging)
            return;
        dragging = false;
        repaint();
        for (auto& d : destinations)
            if (d.bounds.contains(e.getPosition())) {
                route(selected, d.id, e.mods.isShiftDown());
                return;
            }
    }
    void paint(juce::Graphics& g) override {
        ruin::fillAll(g, ActiveTheme::getPanelBackgroundColour());
        g.setFont(14.f);
        g.setColour(ActiveTheme::getTextColour());
        ruin::drawText(g, status, 14, 4, 740, 26, juce::Justification::centredLeft);
        g.setColour(ActiveTheme::getSecondaryTextColour());
        ruin::drawText(g, "TRACK", 14, 34, 180, 24, juce::Justification::centredLeft);
        ruin::drawText(g, "Audio output    /    Orange sends", 245, 34, 280, 24,
                   juce::Justification::centred);
        ruin::drawText(g, "DESTINATION", 527, 34, 220, 24, juce::Justification::centredLeft);
        auto drawNode = [&](const Node& n, bool active) {
            auto r = n.bounds;
            g.setColour(n.colour.withAlpha(active ? .46f : .13f));
            ruin::fillRoundedRectangle(g, r.toFloat(), 5);
            g.setColour(n.colour);
            g.fillRect(r.removeFromLeft(4));
            g.setColour(ActiveTheme::getTextColour());
            ruin::drawText(g, n.name, r.reduced(9, 0), juce::Justification::centredLeft);
        };
        for (auto& d : destinations)
            drawNode(d, false);
        for (auto& s : sources) {
            bool active = s.id == selected;
            drawNode(s, active);
            auto wire = [&](juce::Point<int> end, bool send) {
                float y = (float)s.bounds.getCentreY();
                juce::Path path;
                path.startNewSubPath(241.f, y);
                path.cubicTo(366.f, y, 407.f, (float)end.y, (float)end.x, (float)end.y);
                g.setColour((send ? juce::Colours::orange : s.colour)
                                .withAlpha(active                         ? .98f
                                           : selected == INVALID_TRACK_ID ? .57f
                                                                          : .14f));
                g.strokePath(path, juce::PathStrokeType(active ? 2.6f : 1.3f));
            };
            auto* t = TrackManager::getInstance().getTrack(s.id);
            if (!t)
                continue;
            bool matched = false;
            for (auto& d : destinations) {
                if (s.key == d.key) {
                    wire(juce::Point<int>(d.bounds.getX(), d.bounds.getCentreY()), false);
                    matched = true;
                }
                for (auto& send : t->sends)
                    if (send.enabled && send.destTrackId != INVALID_TRACK_ID &&
                        send.destTrackId == d.id)
                        wire(juce::Point<int>(d.bounds.getX(), d.bounds.getCentreY())
                                 .translated(0, 5),
                             true);
            }
            if (!matched) {
                g.setColour(ActiveTheme::getTextColour());
                ruin::drawText(g, s.key, 252, s.bounds.getY(), 254, 32, juce::Justification::centredLeft);
            }
            if (active && dragging)
                wire(pointer, false);
        }
    }
    static void open() {
        juce::DialogWindow::LaunchOptions o;
        auto* viewport = new juce::Viewport();
        viewport->setViewedComponent(new RoutingGraph(), true);
        viewport->setSize(794, 540);
        o.content.setOwned(viewport);
        o.dialogTitle = "Audio routing";
        o.dialogBackgroundColour = ActiveTheme::getPanelBackgroundColour();
        o.useNativeTitleBar = true;
        o.resizable = true;
        o.launchAsync();
    }
};
}  // namespace magda

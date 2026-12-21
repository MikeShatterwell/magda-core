// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../themes/RuinPaint.hpp"
#include "../../themes/ActiveTheme.hpp"
#include "PerformanceTools.hpp"
#include "core/ClipManager.hpp"
#include "core/ClipOperations.hpp"
#include "core/MidiNoteCommands.hpp"
#include "core/SelectionManager.hpp"
#include "core/TrackManager.hpp"
#include "core/UndoManager.hpp"
#include "project/ProjectManager.hpp"
namespace magda::daw::ui {
class NoteReview final : public juce::Component, private juce::Timer {
    const std::uint64_t generation = ProjectManager::getInstance().getProjectGeneration();
    ClipId clip;
    TrackId track;
    std::vector<size_t> targets;
    std::vector<MidiNote> snapshot, original, proposal;
    juce::String label;
    juce::TextButton a{"A   Original"}, b{"B   Proposed"}, stop{"Stop"}, cancel{"Discard"},
        accept{"Apply"}, layer{"Layer"};
    double first = 1e12, last = -1e12, started = 0, bpm = 120;
    int low = 127, high = 0;
    struct Event {
        double beat;
        int pitch, velocity;
    };
    std::vector<Event> events;
    size_t next = 0;
    std::array<bool, 128> held{};
    bool replace;
    bool valid() const {
        auto* c = ClipManager::getInstance().getClip(clip);
        auto* t = TrackManager::getInstance().getTrack(track);
        if (generation != ProjectManager::getInstance().getProjectGeneration() || !c || !t ||
            t->frozen || c->trackId != track || c->midiNotes != snapshot)
            return false;
        const auto range = ClipOperations::getMidiVisibleRange(*c);
        return std::all_of(proposal.begin(), proposal.end(), [&](const auto& n) {
            return n.startBeat >= range.startBeat &&
                   n.startBeat + n.lengthBeats <= range.endBeat() + 1e-6;
        });
    }
    void halt() {
        stopTimer();
        for (int p = 0; p < 128; ++p)
            if (held[p]) {
                TrackManager::getInstance().previewNote(track, p, 0, false);
                held[p] = false;
            }
        a.setToggleState(false, juce::dontSendNotification);
        b.setToggleState(false, juce::dontSendNotification);
        repaint();
    }
    void audition(bool alt) {
        halt();
        if (!valid())
            return stale();
        events.clear();
        next = 0;
        auto append = [this](const auto& list) {
            for (const auto& n : list)
                if (n.velocity > 0 && !n.keyswitch) {
                    events.push_back({n.startBeat, n.noteNumber, n.velocity});
                    events.push_back({n.startBeat + n.lengthBeats, n.noteNumber, 0});
                }
        };
        if (!alt || !replace)
            append(original);
        if (alt)
            append(proposal);
        if (events.empty())
            return;
        std::sort(events.begin(), events.end(), [](auto x, auto y) {
            return x.beat == y.beat ? x.velocity < y.velocity : x.beat < y.beat;
        });
        (alt ? b : a).setToggleState(true, juce::dontSendNotification);
        bpm = std::max(
            1.0, static_cast<double>(ProjectManager::getInstance().getCurrentProjectInfo().tempo));
        started = juce::Time::getMillisecondCounterHiRes();
        startTimer(5);
        timerCallback();
    }
    double cursor() const {
        return first + (juce::Time::getMillisecondCounterHiRes() - started) * bpm / 60000;
    }
    void timerCallback() override {
        const auto now = cursor();
        while (next < events.size() && events[next].beat <= now) {
            auto e = events[next++];
            held[e.pitch] = e.velocity > 0;
            TrackManager::getInstance().previewNote(track, e.pitch, e.velocity, e.velocity > 0);
        }
        if (next == events.size())
            halt();
        else
            repaint();
    }
    void close() {
        halt();
        if (auto* w = findParentComponentOfClass<juce::DialogWindow>())
            w->exitModalState(0);
    }
    void stale() {
        juce::AlertWindow::showMessageBoxAsync(
            juce::MessageBoxIconType::WarningIcon, "Clip changed",
            "Open a new preview for this clip. No edits were applied.");
        close();
    }
    void commit(bool remove) {
        halt();
        if (!valid())
            return stale();
        CompoundOperationScope scope(label);
        auto& edits = UndoManager::getInstance();
        if (remove && !targets.empty())
            edits.executeCommand(std::make_unique<DeleteMultipleMidiNotesCommand>(clip, targets));
        if (!remove)
            for (auto& n : proposal) {
                n.id = INVALID_EVENT_ID;
                n.chordGroup = 0;
            }
        auto command = std::make_unique<AddMultipleMidiNotesCommand>(clip, proposal, label);
        auto* added = command.get();
        edits.executeCommand(std::move(command));
        SelectionManager::getInstance().selectNotes(clip, added->getInsertedIndices());
        close();
    }

  public:
    NoteReview(const ClipInfo& c, std::vector<size_t> indices, std::vector<MidiNote> notes,
               juce::String title, bool remove)
        : clip(c.id),
          track(c.trackId),
          targets(std::move(indices)),
          snapshot(c.midiNotes),
          proposal(std::move(notes)),
          label(title),
          replace(remove) {
        for (auto i : targets)
            original.push_back(snapshot[i]);
        for (auto* list : {&original, &proposal})
            for (auto& n : *list) {
                first = std::min(first, n.startBeat);
                last = std::max(last, n.startBeat + n.lengthBeats);
                low = std::min(low, n.noteNumber);
                high = std::max(high, n.noteNumber);
            }
        for (auto* btn : {&a, &b, &stop, &cancel, &accept, &layer})
            addAndMakeVisible(btn);
        layer.setVisible(remove && !original.empty());
        accept.setButtonText(remove ? "Replace" : "Add notes");
        accept.setColour(juce::TextButton::buttonColourId,
                         ActiveTheme::getAccentColour().darker(0.45f));
        a.setEnabled(!original.empty());
        a.onClick = [this] { audition(false); };
        b.onClick = [this] { audition(true); };
        stop.onClick = [this] { halt(); };
        cancel.onClick = [this] { close(); };
        accept.onClick = [this] { commit(replace); };
        layer.onClick = [this] { commit(false); };
        setSize(650, 346);
    }
    ~NoteReview() override {
        halt();
    }
    void resized() override {
        auto bar = getLocalBounds().reduced(12).removeFromBottom(32);
        for (auto* btn : {&a, &b, &stop})
            btn->setBounds(bar.removeFromLeft(btn == &stop ? 65 : 112).reduced(3, 0));
        for (auto* btn : {&accept, &layer, &cancel})
            btn->setBounds(bar.removeFromRight(94).reduced(3, 0));
    }
    void paint(juce::Graphics& g) override {
        auto area = getLocalBounds().reduced(15);
        g.setColour(ActiveTheme::getTextColour());
        g.setFont(16.f);
        ruin::drawText(g, label, area.removeFromTop(26), juce::Justification::centredLeft);
        area.removeFromBottom(42);
        for (auto* list : {&original, &proposal}) {
            auto box = area.removeFromTop(124);
            const bool alt = list == &proposal;
            auto ink = alt ? ActiveTheme::getAccentColour() : ActiveTheme::getSecondaryTextColour();
            g.setColour(ink);
            g.setFont(13.f);
            ruin::drawText(g, juce::String(alt ? (replace ? "B    Replacement" : "B    Additions")
                                        : "A    Original") +
                           "    /    " + juce::String((int)list->size()) + " notes",
                       box.removeFromTop(24), juce::Justification::centredLeft);
            g.setColour(juce::Colours::black.withAlpha(.35f));
            ruin::fillRoundedRectangle(g, box.toFloat(), 4);
            auto x = [&](double t) {
                return box.getX() + static_cast<float>((t - first) * box.getWidth() /
                                                       std::max(0.001, last - first));
            };
            g.setColour(ActiveTheme::getSecondaryTextColour().withAlpha(.22f));
            double stride = 1.;
            while ((last - first) / stride > 32.)
                stride *= 2.;
            for (double beat = std::ceil(first / stride) * stride; beat < last; beat += stride)
                g.drawVerticalLine(juce::roundToInt(x(beat)), (float)box.getY(),
                                   (float)box.getBottom());
            float dy = box.getHeight() / float(high - low + 3);
            for (auto& n : *list) {
                g.setColour(ink.withAlpha(0.45f + 0.55f * n.velocity / 127.f));
                g.fillRect(x(n.startBeat),
                           box.getY() + (high - n.noteNumber + 1.5f) * dy -
                               std::min(4.5f, dy * .45f),
                           std::max(1.f, x(n.startBeat + n.lengthBeats) - x(n.startBeat) - 1),
                           juce::jlimit(1.f, 9.f, dy * .9f));
            }
            if (isTimerRunning()) {
                g.setColour(juce::Colours::white);
                g.drawVerticalLine((int)x(cursor()), (float)box.getY(), (float)box.getBottom());
            }
        }
    }
    static void show(const ClipInfo& c, std::vector<size_t> indices, std::vector<MidiNote> notes,
                     juce::String title, bool remove = true) {
        juce::DialogWindow::LaunchOptions options;
        options.content.setOwned(
            new NoteReview(c, std::move(indices), std::move(notes), title, remove));
        options.dialogTitle = "Review MIDI changes";
        options.dialogBackgroundColour = ActiveTheme::getPanelBackgroundColour();
        options.useNativeTitleBar = true;
        options.resizable = false;
        options.launchAsync();
    }
    static void tool(const ClipInfo& c, std::vector<size_t> indices, int id) {
        auto range = ClipOperations::getMidiVisibleRange(c);
        std::erase_if(indices, [&](auto i) {
            const auto& n = c.midiNotes[i];
            return n.keyswitch || n.hasExpression() || n.startBeat < range.startBeat ||
                   n.startBeat + n.lengthBeats > range.endBeat() + 1e-6;
        });
        std::vector<MidiNote> input;
        for (auto i : indices)
            input.push_back(c.midiNotes[i]);
        auto out = performance::transform(input, id, range.startBeat, range.endBeat(),
                                          juce::Random::getSystemRandom());
        if (out.empty() || out == input) {
            juce::AlertWindow::showMessageBoxAsync(
                juce::MessageBoxIconType::InfoIcon, "No matching notes",
                "Select suitable notes in this clip. Keyswitches and notes with MPE expression are "
                "preserved.");
            return;
        }
        show(c, std::move(indices), std::move(out), "Performance edit  /  " + c.name);
    }
};
}  // namespace magda::daw::ui

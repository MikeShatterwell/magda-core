// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <unordered_set>
#include <unordered_map>

#include "core/TypeIds.hpp"

namespace magda {

/**
 * @brief Maps QWERTY keyboard keys to MIDI notes and plays them via MidiBridge.
 *
 * When enabled, intercepts raw key events before they reach the command
 * manager or any other handler. Modifier combos (Cmd/Ctrl/Alt) and
 * spacebar always pass through.
 *
 * Z and Q start two chromatic rows an octave apart.
 */
class QwertyMidiKeyboard : public juce::KeyListener, private juce::Timer {
  public:
    QwertyMidiKeyboard() = default;
    ~QwertyMidiKeyboard() override;

    void setEnabled(bool enabled);
    bool isEnabled() const {
        return enabled_;
    }

    int getBaseOctave() const {
        return baseOctave_;
    }
    void setBaseOctave(int octave) {
        baseOctave_ = juce::jlimit(0, 8, octave);
    }

    void setVelocity(int vel) {
        velocity_ = juce::jlimit(1, 127, vel);
    }
    int getVelocity() const {
        return velocity_;
    }

    /** Snapshot of currently held notes, for UI visualisation. */
    std::unordered_set<int> getHeldNotes() const {
        return heldNotes_;
    }

    /** @brief Whether the enabled keyboard plays @p key, so a shortcut on it should stand down. */
    static bool claimsKey(const juce::KeyPress& key);

    /// A key pressed or released while a plugin editor has the keyboard. Windows only.
    void pluginKey(int keyCode, bool down);

    // juce::KeyListener
    bool keyPressed(const juce::KeyPress& key, juce::Component* originatingComponent) override;
    bool keyStateChanged(bool isKeyDown, juce::Component* originatingComponent) override;

  private:
    void timerCallback() override {
        if (!juce::Process::isForegroundProcess())
            allNotesOff();
        else
            keyStateChanged(false, nullptr);
    }
    int keyToNote(int keyCode) const;
    void sendNoteOn(int note);
    void sendNoteOff(int note);
    void allNotesOff();

    bool enabled_ = false;
    int baseOctave_ = 3;
    int velocity_ = 100;
    std::unordered_set<int> heldNotes_;
    std::unordered_map<int, TrackId> previewTargets_;
};

}  // namespace magda

// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "../../../audio/midi/QwertyMidiKeyboard.hpp"

namespace magda {

/**
 * Interactive layout hint for the QWERTY MIDI keyboard.
 *
 * Shows a two-octave piano with the QWERTY letters overlaid on each key,
 * reflects the current base octave (labels become "C3"/"C#3"/…), highlights
 * keys that are currently held down, and offers octave-shift buttons mirroring
 * the Z / X shortcuts.
 *
 * Designed to live inside a juce::CallOutBox attached to the transport's
 * QWERTY toggle. The caller instantiates it, sets the size, and hands it to
 * CallOutBox::launchAsynchronously().
 */
class QwertyKeyboardPopup : public juce::Component, private juce::Timer {
  public:
    explicit QwertyKeyboardPopup(QwertyMidiKeyboard& keyboard);
    ~QwertyKeyboardPopup() override;

    void lookAndFeelChanged() override;
    void paint(juce::Graphics& g) override;
    void resized() override;

  private:
    void timerCallback() override;
    void shiftOctave(int delta);

    struct KeyCell {
        char letter;       // Displayed QWERTY letter
        int semitone;      // 0..11 inside octave
        int octaveOffset;  // 0 for lower row, 1 for upper row
        bool isBlack;      // Drawn as a black key when true
    };

    static constexpr std::array<KeyCell, 19> kWhiteKeys_ = {{
        {'Z', 0, 0, false},
        {'X', 2, 0, false},
        {'C', 4, 0, false},
        {'V', 5, 0, false},
        {'B', 7, 0, false},
        {'N', 9, 0, false},
        {'M', 11, 0, false},
        {'Q', 0, 1, false},
        {'W', 2, 1, false},
        {'E', 4, 1, false},
        {'R', 5, 1, false},
        {'T', 7, 1, false},
        {'Y', 9, 1, false},
        {'U', 11, 1, false},
        {'I', 0, 2, false},
        {'O', 2, 2, false},
        {'P', 4, 2, false},
        {'[', 5, 2, false},
        {']', 7, 2, false},
    }};

    // Black keys are positioned by their anchoring white-key index
    // (right edge of white[i] is the centre of the black key between i and i+1).
    struct BlackKey {
        char letter;
        int semitone;
        int octaveOffset;
        int anchorWhiteIndex;  // black key sits above the right edge of whites_[anchorWhiteIndex]
    };
    static constexpr std::array<BlackKey, 13> kBlackKeys_ = {{
        {'S', 1, 0, 0},
        {'D', 3, 0, 1},
        {'G', 6, 0, 3},
        {'H', 8, 0, 4},
        {'J', 10, 0, 5},
        {'2', 1, 1, 7},
        {'3', 3, 1, 8},
        {'5', 6, 1, 10},
        {'6', 8, 1, 11},
        {'7', 10, 1, 12},
        {'9', 1, 2, 14},
        {'0', 3, 2, 15},
        {'=', 6, 2, 17},
    }};

    juce::Rectangle<float> whiteKeyBounds(size_t index) const;
    juce::Rectangle<float> blackKeyBounds(const BlackKey& bk) const;

    static juce::String noteName(int semitone, int octave);

    QwertyMidiKeyboard& keyboard_;
    juce::TextButton octaveDownButton_{"-"};
    juce::TextButton octaveUpButton_{"+"};
    juce::Label octaveLabel_;
    juce::Label hintLabel_;

    // Cached for change-detection so we only repaint on state change.
    int lastBaseOctave_ = -1;
    std::unordered_set<int> lastHeldNotes_;

    juce::Rectangle<int> keyboardArea_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(QwertyKeyboardPopup)
};

}  // namespace magda

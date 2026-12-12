// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "midi/QwertyMidiKeyboard.hpp"

#include <algorithm>
#include <span>
#include <vector>

#include "core/Config.hpp"

#include "MidiBridge.hpp"

namespace magda {

namespace {
QwertyMidiKeyboard* activeKeyboard = nullptr;

// FL Studio's typing keyboard: two rows a semitone a key, the upper an octave above.
constexpr int kFlLowerRow[] = {'Z', 'S', 'X', 'D', 'C', 'V', 'G', 'B', 'H',
                               'N', 'J', 'M', ',', 'L', '.', ';', '/'};
constexpr int kFlUpperRow[] = {'Q', '2', 'W', '3', 'E', 'R', '5', 'T', '6', 'Y',
                               '7', 'U', 'I', '9', 'O', '0', 'P', '[', '=', ']'};
constexpr int kClassicKeys[] = {'A', 'S', 'D', 'F', 'G', 'H', 'J', 'W',
                                'E', 'T', 'Y', 'U', 'K', 'L', 'O', 'P'};

bool flLayout() {
    return Config::getInstance().getFlStyleNoteEditing();
}

int upperCased(int keyCode) {
    return keyCode >= 'a' && keyCode <= 'z' ? keyCode - 'a' + 'A' : keyCode;
}

bool hasCommandModifier(const juce::KeyPress& key) {
    const auto mods = key.getModifiers();
    return mods.isCommandDown() || mods.isCtrlDown() || mods.isAltDown();
}
}  // namespace

QwertyMidiKeyboard::~QwertyMidiKeyboard() {
    allNotesOff();
    if (activeKeyboard == this)
        activeKeyboard = nullptr;
}

bool QwertyMidiKeyboard::claimsKey(const juce::KeyPress& key) {
    return activeKeyboard != nullptr && activeKeyboard->enabled_ && !hasCommandModifier(key) &&
           activeKeyboard->keyToNote(upperCased(key.getKeyCode())) >= 0;
}

void QwertyMidiKeyboard::setEnabled(bool enabled) {
    if (enabled_ == enabled)
        return;
    if (!enabled)
        allNotesOff();
    enabled_ = enabled;
    if (enabled)
        activeKeyboard = this;
}

// Key mapping: returns a MIDI note number for the configured base octave, or -1
// if the key is not mapped.
// Base octave (octaveOffset = 0): A=C, S=D, D=E, F=F, G=G, H=A, J=B,
// with black keys W=C#, E=D#, T=F#, Y=G#, U=A#.
// Upper extension (octaveOffset = 1): K=C, L=D, with black keys O=C#, P=D#.
int QwertyMidiKeyboard::keyToNote(int keyCode) const {
    if (flLayout()) {
        const auto indexIn = [keyCode](std::span<const int> row) {
            const auto it = std::ranges::find(row, keyCode);
            return it == row.end() ? -1 : static_cast<int>(it - row.begin());
        };
        if (const int i = indexIn(kFlLowerRow); i >= 0)
            return juce::jlimit(0, 127, baseOctave_ * 12 + i);
        if (const int i = indexIn(kFlUpperRow); i >= 0)
            return juce::jlimit(0, 127, (baseOctave_ + 1) * 12 + i);
        return -1;
    }

    int semitone = -1;
    int octaveOffset = 0;

    switch (keyCode) {
        // Lower row: white keys (C..B)
        case 'A':
            semitone = 0;
            break;  // C
        case 'S':
            semitone = 2;
            break;  // D
        case 'D':
            semitone = 4;
            break;  // E
        case 'F':
            semitone = 5;
            break;  // F
        case 'G':
            semitone = 7;
            break;  // G
        case 'H':
            semitone = 9;
            break;  // A
        case 'J':
            semitone = 11;
            break;  // B
        // Lower row: black keys
        case 'W':
            semitone = 1;
            break;  // C#
        case 'E':
            semitone = 3;
            break;  // D#
        case 'T':
            semitone = 6;
            break;  // F#
        case 'Y':
            semitone = 8;
            break;  // G#
        case 'U':
            semitone = 10;
            break;  // A#

        // Upper row: white keys (one octave up)
        case 'K':
            semitone = 0;
            octaveOffset = 1;
            break;  // C
        case 'L':
            semitone = 2;
            octaveOffset = 1;
            break;  // D
        // Upper row: black keys
        case 'O':
            semitone = 1;
            octaveOffset = 1;
            break;  // C#
        case 'P':
            semitone = 3;
            octaveOffset = 1;
            break;  // D#

        default:
            return -1;
    }

    int note = (baseOctave_ + octaveOffset) * 12 + semitone;
    return juce::jlimit(0, 127, note);
}

void QwertyMidiKeyboard::sendNoteOn(int note) {
    MidiBridge::getInstance().playQwertyNote(note, velocity_, /*isNoteOn=*/true);
}

void QwertyMidiKeyboard::sendNoteOff(int note) {
    MidiBridge::getInstance().playQwertyNote(note, velocity_, /*isNoteOn=*/false);
}

void QwertyMidiKeyboard::allNotesOff() {
    for (int note : heldNotes_)
        sendNoteOff(note);
    heldNotes_.clear();
}

bool QwertyMidiKeyboard::keyPressed(const juce::KeyPress& key, juce::Component*) {
    if (!enabled_)
        return false;

    // Always pass through modifier combos
    auto mods = key.getModifiers();
    if (mods.isCommandDown() || mods.isCtrlDown() || mods.isAltDown())
        return false;

    // Normalize ASCII letter keys to uppercase. JUCE returns the char-level
    // code from getKeyCode(): uppercase on macOS but lowercase on Linux/X11
    // for unshifted letters, which would otherwise miss our A-Z switch.
    int keyCode = key.getKeyCode();
    if (keyCode >= 'a' && keyCode <= 'z')
        keyCode = keyCode - 'a' + 'A';

    // Octave shift: Z down, X up (FL's layout plays those keys)
    if (!flLayout() && keyCode == 'Z') {
        setBaseOctave(baseOctave_ - 1);
        return true;
    }
    if (!flLayout() && keyCode == 'X') {
        setBaseOctave(baseOctave_ + 1);
        return true;
    }

    // Spacebar passes through for transport
    if (keyCode == juce::KeyPress::spaceKey)
        return false;

    int note = keyToNote(keyCode);
    if (note < 0)
        return false;

    if (heldNotes_.find(note) == heldNotes_.end()) {
        heldNotes_.insert(note);
        sendNoteOn(note);
    }
    return true;
}

bool QwertyMidiKeyboard::keyStateChanged(bool /*isKeyDown*/, juce::Component*) {
    if (!enabled_)
        return false;

    // Check which held notes are no longer pressed and send note-off.
    // JUCE doesn't give us the specific key in keyStateChanged, so we
    // poll all held notes against KeyPress::isCurrentlyDown().
    std::vector<int> released;
    for (int note : heldNotes_) {
        // Reverse-map note to all possible key codes to check if still held.
        // This is a bit brute-force but the set is tiny (max ~10 keys).
        bool stillDown = false;

        // Build reverse map inline — check each key that maps to this note
        std::vector<int> keys(std::begin(kClassicKeys), std::end(kClassicKeys));
        if (flLayout()) {
            keys.assign(std::begin(kFlLowerRow), std::end(kFlLowerRow));
            keys.insert(keys.end(), std::begin(kFlUpperRow), std::end(kFlUpperRow));
        }
        for (int kc : keys) {
            if (keyToNote(kc) != note)
                continue;
            // Linux/X11 reports letter keys as lowercase — check both so held
            // notes release correctly across platforms.
            const int lower = kc >= 'A' && kc <= 'Z' ? kc - 'A' + 'a' : kc;
            if (juce::KeyPress::isKeyCurrentlyDown(kc) ||
                juce::KeyPress::isKeyCurrentlyDown(lower)) {
                stillDown = true;
                break;
            }
        }
        if (!stillDown)
            released.push_back(note);
    }

    for (int note : released) {
        heldNotes_.erase(note);
        sendNoteOff(note);
    }

    return !released.empty();
}

}  // namespace magda

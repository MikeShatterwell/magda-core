// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "midi/QwertyMidiKeyboard.hpp"

#include <algorithm>
#include <span>
#include <vector>

#include <juce_audio_processors/juce_audio_processors.h>

#include "MidiBridge.hpp"
#include "core/TrackManager.hpp"
#include "core/ClipManager.hpp"
#include "core/SelectionManager.hpp"

#if JUCE_WINDOWS
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
#endif

namespace magda {

namespace {
QwertyMidiKeyboard* activeKeyboard = nullptr;

// FL Studio's typing keyboard: two rows a semitone a key, the upper an octave above.
constexpr int kFlLowerRow[] = {'Z', 'S', 'X', 'D', 'C', 'V', 'G', 'B', 'H',
                               'N', 'J', 'M', ',', 'L', '.', ';', '/'};
constexpr int kFlUpperRow[] = {'Q', '2', 'W', '3', 'E', 'R', '5', 'T', '6', 'Y',
                               '7', 'U', 'I', '9', 'O', '0', 'P', '[', '=', ']'};
int upperCased(int keyCode) {
    return keyCode >= 'a' && keyCode <= 'z' ? keyCode - 'a' + 'A' : keyCode;
}

bool hasCommandModifier(const juce::KeyPress& key) {
    const auto mods = key.getModifiers();
    return mods.isCommandDown() || mods.isCtrlDown() || mods.isAltDown();
}

#if JUCE_WINDOWS
HHOOK pluginKeyHook = nullptr;

/// The key a virtual-key code stands for in the note rows, or 0.
int keyForVirtualKey(WPARAM vk) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'))
        return static_cast<int>(vk);
    switch (vk) {
        case VK_OEM_COMMA:  return ',';
        case VK_OEM_PERIOD: return '.';
        case VK_OEM_1:      return ';';
        case VK_OEM_2:      return '/';
        case VK_OEM_4:      return '[';
        case VK_OEM_6:      return ']';
        case VK_OEM_PLUS:   return '=';
        default:            return 0;
    }
}

/// True while typing lands in a plugin's editor, whose own window takes the keys from JUCE.
bool focusIsInPluginEditor() {
    auto* focus = juce::Component::getCurrentlyFocusedComponent();
    if (focus != nullptr)
        return dynamic_cast<juce::AudioProcessorEditor*>(focus) != nullptr ||
               focus->findParentComponentOfClass<juce::AudioProcessorEditor>() != nullptr;
    const HWND focused = GetFocus();
    if (focused == nullptr)
        return false;
    for (int i = juce::ComponentPeer::getNumPeers(); --i >= 0;)
        if (juce::ComponentPeer::getPeer(i)->getNativeHandle() == focused)
            return false;
    return true;
}
#endif
}  // namespace

#if JUCE_WINDOWS
// Plugin editors own a native window, so their keys never reach a JUCE key listener.
static LRESULT CALLBACK pluginKeyProc(int code, WPARAM vk, LPARAM flags) {
    if (code == HC_ACTION && activeKeyboard != nullptr)
        activeKeyboard->pluginKey(keyForVirtualKey(vk), (flags & (LPARAM{1} << 31)) == 0);
    return CallNextHookEx(pluginKeyHook, code, vk, flags);
}
#endif

void QwertyMidiKeyboard::pluginKey(int keyCode, bool down) {
#if JUCE_WINDOWS
    const int note = keyCode != 0 ? keyToNote(keyCode) : -1;
    if (!enabled_ || note < 0)
        return;
    if (!down) {
        if (heldNotes_.erase(note) > 0)
            sendNoteOff(note);
        return;
    }
    const bool command = (GetKeyState(VK_CONTROL) | GetKeyState(VK_MENU)) & 0x8000;
    if (command || heldNotes_.contains(note) || !focusIsInPluginEditor())
        return;
    heldNotes_.insert(note);
    sendNoteOn(note);
    startTimerHz(50);
#else
    juce::ignoreUnused(keyCode, down);
#endif
}

QwertyMidiKeyboard::~QwertyMidiKeyboard() {
    setEnabled(false);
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
#if JUCE_WINDOWS
    if (enabled && pluginKeyHook == nullptr)
        pluginKeyHook = SetWindowsHookExW(WH_KEYBOARD, pluginKeyProc, nullptr, GetCurrentThreadId());
    else if (!enabled && pluginKeyHook != nullptr && activeKeyboard == this) {
        UnhookWindowsHookEx(pluginKeyHook);
        pluginKeyHook = nullptr;
    }
#endif
}

int QwertyMidiKeyboard::keyToNote(int keyCode) const {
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

void QwertyMidiKeyboard::sendNoteOn(int note) {
    // Keep the virtual MIDI path for recording and input monitoring. Audition
    // the selected source directly only when that route cannot already hear it.
    auto& tracks = TrackManager::getInstance();
    auto& selection = SelectionManager::getInstance();
    auto id = selection.getSelectedTrack();
    if (id == INVALID_TRACK_ID) {
        auto clipId = selection.getSelectedClip();
        if (clipId == INVALID_CLIP_ID)
            clipId = selection.getClipInEditor();
        if (auto* clip = ClipManager::getInstance().getClip(clipId))
            id = clip->trackId;
        else
            id = tracks.getSelectedTrack();
    }
    if (const auto* track = tracks.getTrack(id); track && track->hasInstrument()) {
        const bool monitored = track->monitorsInput() && track->midiInputChannel <= 1 &&
            (track->midiInputDevice == "all" || track->midiInputDevice == qwertyMidiDeviceId());
        if (!monitored) {
            previewTargets_[note] = id;
            tracks.previewNote(id, note, velocity_, true);
        }
    }
    MidiBridge::getInstance().playQwertyNote(note, velocity_, true);
}

void QwertyMidiKeyboard::sendNoteOff(int note) {
    if (auto target = previewTargets_.extract(note); !target.empty())
        TrackManager::getInstance().previewNote(target.mapped(), note, 0, false);
    MidiBridge::getInstance().playQwertyNote(note, velocity_, false);
}

void QwertyMidiKeyboard::allNotesOff() {
    for (int note : heldNotes_)
        sendNoteOff(note);
    heldNotes_.clear();
    stopTimer();
}

bool QwertyMidiKeyboard::keyPressed(const juce::KeyPress& key, juce::Component*) {
    if (!enabled_)
        return false;

    auto* focus = juce::Component::getCurrentlyFocusedComponent();
    if (hasCommandModifier(key) || (focus && (dynamic_cast<juce::TextEditor*>(focus) ||
        focus->findParentComponentOfClass<juce::TextEditor>())))
        return false;
    const int note = keyToNote(upperCased(key.getKeyCode()));
    if (note < 0)
        return false;

    if (heldNotes_.find(note) == heldNotes_.end()) {
        heldNotes_.insert(note);
        sendNoteOn(note);
        startTimerHz(50);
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
        const auto down = [this, note](int kc) {
            if (keyToNote(kc) != note)
                return false;
            // Linux/X11 reports letter keys as lowercase — check both so held
            // notes release correctly across platforms.
            const int lower = kc >= 'A' && kc <= 'Z' ? kc - 'A' + 'a' : kc;
            return juce::KeyPress::isKeyCurrentlyDown(kc) ||
                   (lower != kc && juce::KeyPress::isKeyCurrentlyDown(lower));
        };
        if (!std::ranges::any_of(kFlLowerRow, down) && !std::ranges::any_of(kFlUpperRow, down))
            released.push_back(note);
    }

    for (int note : released) {
        heldNotes_.erase(note);
        sendNoteOff(note);
    }

    if (heldNotes_.empty())
        stopTimer();
    return !released.empty();
}

}  // namespace magda

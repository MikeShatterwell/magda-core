// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <memory>
#include <numeric>
#include <optional>
#include <vector>

#include "MenuNotes.hpp"
#include "VelocityLaneUtils.hpp"
#include "core/ClipInfo.hpp"
#include "core/ClipManager.hpp"
#include "core/MidiNoteCommands.hpp"
#include "core/UndoManager.hpp"
#include "ui/components/common/MagdaAlertWindow.hpp"

/// Copying, pasting and setting note velocities, shared by the velocity lane and both note grids.
namespace magda::velocity_edits {

/// Menu ids. Under 100, so the grids treat them as acting on the menu's notes.
enum MenuId { kCopy = 80, kPaste, kSet, kSameAsFirst, kRepeatFirstTwo, kReverse };

/// The copied velocities in time order. Separate from the note clipboard.
inline std::vector<int>& clipboard() {
    static std::vector<int> velocities;
    return velocities;
}

/// @p indices by start beat, then pitch, without any that the clip no longer has.
inline std::vector<size_t> inTimeOrder(const ClipInfo& clip, std::vector<size_t> indices) {
    std::erase_if(indices, [&](size_t i) { return i >= clip.midiNotes.size(); });
    std::ranges::sort(indices, [&](size_t a, size_t b) {
        const auto& x = clip.midiNotes[a];
        const auto& y = clip.midiNotes[b];
        return x.startBeat != y.startBeat ? x.startBeat < y.startBeat : x.noteNumber < y.noteNumber;
    });
    return indices;
}

inline std::vector<int> velocitiesOf(ClipId clipId, const std::vector<size_t>& indices) {
    std::vector<int> velocities;
    if (const auto* clip = ClipManager::getInstance().getClip(clipId); clip && clip->isMidi())
        for (const size_t i : inTimeOrder(*clip, indices))
            velocities.push_back(clip->midiNotes[i].velocity);
    return velocities;
}

/// Writes @p pattern over the notes in time order, repeating it, as one undo step.
inline void apply(ClipId clipId, const std::vector<size_t>& indices,
                  const std::vector<int>& pattern) {
    const auto* clip = ClipManager::getInstance().getClip(clipId);
    if (!clip || !clip->isMidi() || pattern.empty())
        return;
    const auto ordered = inTimeOrder(*clip, indices);
    const auto values = velocity_lane::repeatPattern(pattern, ordered.size());
    std::vector<std::pair<size_t, int>> changes;
    for (size_t k = 0; k < ordered.size(); ++k)
        if (clip->midiNotes[ordered[k]].velocity != values[k])
            changes.emplace_back(ordered[k], values[k]);
    if (!changes.empty())
        UndoManager::getInstance().executeCommand(
            std::make_unique<SetMultipleNoteVelocitiesCommand>(clipId, std::move(changes)));
}

inline void copy(ClipId clipId, const std::vector<size_t>& indices) {
    if (auto velocities = velocitiesOf(clipId, indices); !velocities.empty())
        clipboard() = std::move(velocities);
}

/// One target takes the whole pattern onward from it; more targets repeat the pattern.
inline void paste(ClipId clipId, std::vector<size_t> indices, std::optional<int> pitch = {}) {
    const auto* clip = ClipManager::getInstance().getClip(clipId);
    if (!clip || !clip->isMidi() || clipboard().empty())
        return;
    if (indices.size() == 1 && clipboard().size() > 1) {
        std::vector<size_t> all(clip->midiNotes.size());
        std::iota(all.begin(), all.end(), size_t{0});
        if (pitch)
            std::erase_if(all, [&](size_t i) { return clip->midiNotes[i].noteNumber != *pitch; });
        all = inTimeOrder(*clip, std::move(all));
        const auto from = std::ranges::find(all, indices.front());
        const auto left = static_cast<size_t>(all.end() - from);
        if (left > 0)
            indices.assign(from, from + static_cast<std::ptrdiff_t>(
                                            std::min(left, clipboard().size())));
    }
    apply(clipId, indices, clipboard());
}

inline void promptForValue(ClipId clipId, const std::vector<size_t>& indices) {
    const auto now = velocitiesOf(clipId, indices);
    if (now.empty())
        return;
    auto* alert = new MagdaAlertWindow("Set Velocity", "", juce::MessageBoxIconType::NoIcon);
    alert->addTextEditor("value", juce::String(now.front()), "1 to 127:");
    alert->getTextEditor("value")->setInputRestrictions(3, "0123456789");
    alert->addButton("Set", 1, juce::KeyPress(juce::KeyPress::returnKey));
    alert->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    alert->enterModalState(
        true, juce::ModalCallbackFunction::create(
                  [alert, notes = MenuNotes(clipId, indices)](int result) {
                      const auto text = alert->getTextEditorContents("value");
                      delete alert;
                      if (result == 1 && text.isNotEmpty())
                          apply(notes.clipId, notes.currentIndices(),
                                {juce::jlimit(1, 127, text.getIntValue())});
                  }));
}

/// @p count is how many notes the menu acts on.
inline void addMenuItems(juce::PopupMenu& menu, size_t count) {
    const auto item = [&menu](int id, const char* text, bool enabled, const char* key = "") {
        juce::PopupMenu::Item entry(text);
        entry.itemID = id;
        entry.isEnabled = enabled;
        entry.shortcutKeyDescription = key;
        menu.addItem(std::move(entry));
    };
    const auto copied = clipboard().size();
    item(kCopy, "Copy Velocities", count > 0, "Alt+C");
    const auto label = copied > 1 ? "Paste " + juce::String(static_cast<int>(copied)) + " Velocities"
                                  : juce::String("Paste Velocity");
    item(kPaste, label.toRawUTF8(), count > 0 && copied > 0, "Alt+V");
    menu.addSeparator();
    item(kSet, "Set Velocity...", count > 0);
    item(kSameAsFirst, "All Same as First", count > 1);
    item(kRepeatFirstTwo, "Alternate First Two", count > 2);
    item(kReverse, "Reverse Order", count > 1);
}

inline bool handleMenuResult(int result, ClipId clipId, const std::vector<size_t>& indices,
                             std::optional<int> pitch = {}) {
    if (result < kCopy || result > kReverse)
        return false;
    auto now = velocitiesOf(clipId, indices);
    if (now.empty())
        return true;
    switch (result) {
        case kCopy:
            copy(clipId, indices);
            break;
        case kPaste:
            paste(clipId, indices, pitch);
            break;
        case kSet:
            promptForValue(clipId, indices);
            break;
        case kSameAsFirst:
            apply(clipId, indices, {now.front()});
            break;
        case kRepeatFirstTwo:
            now.resize(std::min<size_t>(2, now.size()));
            apply(clipId, indices, now);
            break;
        case kReverse:
            std::ranges::reverse(now);
            apply(clipId, indices, now);
            break;
        default:
            break;
    }
    return true;
}

/// Alt+C and Alt+V on the selected notes. Ctrl+Shift+C is Recent Capture.
inline bool handleKey(const juce::KeyPress& key, ClipId clipId,
                      const std::vector<size_t>& indices) {
    const auto mods = key.getModifiers();
    if (!mods.isAltDown() || mods.isCtrlDown() || mods.isCommandDown() || mods.isShiftDown() ||
        indices.empty())
        return false;
    const auto letter = juce::CharacterFunctions::toUpperCase(
        static_cast<juce::juce_wchar>(key.getKeyCode()));
    if (letter == 'C')
        copy(clipId, indices);
    else if (letter == 'V')
        paste(clipId, indices);
    else
        return false;
    return true;
}

}  // namespace magda::velocity_edits

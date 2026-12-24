// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <cstddef>
#include <vector>

#include "core/ClipManager.hpp"

namespace magda {

/// The notes a context menu was opened on, held by event id: notes can be added to or
/// removed from the clip while the menu is open, and a row index then names another note.
struct MenuNotes {
    struct Note {
        size_t index;
        EventId id;
        double startBeat;
        int noteNumber;
    };

    MenuNotes(ClipId clip, const std::vector<size_t>& indices) : clipId(clip) {
        const auto* info = ClipManager::getInstance().getClip(clip);
        if (info == nullptr)
            return;
        for (const size_t index : indices) {
            if (index >= info->midiNotes.size())
                continue;
            const auto& note = info->midiNotes[index];
            notes.push_back({index, note.id, note.startBeat, note.noteNumber});
        }
    }

    /// Where those notes are now. The ones that are gone are left out.
    std::vector<size_t> currentIndices() const {
        std::vector<size_t> indices;
        const auto* info = ClipManager::getInstance().getClip(clipId);
        if (info == nullptr)
            return indices;
        const auto& live = info->midiNotes;
        for (const auto& note : notes) {
            // A note with no id can only be recognised in place.
            const auto isNote = [&note](const MidiNote& candidate) {
                return candidate.id == note.id &&
                       (note.id != INVALID_EVENT_ID || (candidate.startBeat == note.startBeat &&
                                                        candidate.noteNumber == note.noteNumber));
            };
            if (note.index < live.size() && isNote(live[note.index])) {
                indices.push_back(note.index);
            } else if (note.id != INVALID_EVENT_ID) {
                const auto found = std::ranges::find(live, note.id, &MidiNote::id);
                if (found != live.end())
                    indices.push_back(static_cast<size_t>(found - live.begin()));
            }
        }
        return indices;
    }

    ClipId clipId = INVALID_CLIP_ID;
    std::vector<Note> notes;
};

}  // namespace magda

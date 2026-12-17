// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PasteTargetResolver.hpp"

#include <unordered_set>

#include "ClipManager.hpp"
#include "SelectionManager.hpp"
#include "TrackManager.hpp"

namespace magda {

PasteTarget resolvePasteTarget(ViewMode mode, PasteTrackMode trackMode,
                               const PasteInvocation& invocation) {
    // Ripple paste keeps every clip on its own source track: there is no single
    // target, and INVALID_TRACK_ID is the correct, expected value.
    if (trackMode == PasteTrackMode::PreserveOriginalTracks)
        return {.trackId = INVALID_TRACK_ID, .ok = true};

    auto& trackManager = TrackManager::getInstance();

    // A context invocation (right-click on a clip, a track area, or a session
    // slot) has an explicit target: land on that track, or abort. Never fall
    // through to the selection. If the context track disappeared between
    // opening the async menu and running the action, migrating the paste to
    // whatever is selected is the wrong-track failure this resolver exists to
    // prevent; a no-op is the safe answer.
    if (invocation.kind == PasteInvocation::Kind::ContextClip) {
        if (invocation.contextTrackId != INVALID_TRACK_ID &&
            trackManager.getTrack(invocation.contextTrackId) != nullptr)
            return {.trackId = invocation.contextTrackId, .ok = true};
        return {.trackId = INVALID_TRACK_ID, .ok = false};
    }

    // Selection-based: the selected track, else the track of the selected clips,
    // else the first visible track in this view, else the first in the arrangement.
    auto& selection = SelectionManager::getInstance();
    const auto selectedTrack = selection.getSelectedTrack();
    if (selectedTrack != INVALID_TRACK_ID && trackManager.getTrack(selectedTrack) != nullptr)
        return {.trackId = selectedTrack, .ok = true};

    // Selecting a clip clears the track selection, and the first track is
    // rarely where a copy of that clip belongs.
    auto& clipManager = ClipManager::getInstance();
    std::unordered_set<TrackId> clipTracks;
    for (const auto clipId : selection.getSelectedClips())
        if (const auto* clip = clipManager.getClip(clipId))
            clipTracks.insert(clip->trackId);
    if (!clipTracks.empty()) {
        for (const auto trackId : trackManager.getVisibleTracks(mode))
            if (clipTracks.contains(trackId))
                return {.trackId = trackId, .ok = true};
    }

    // The first that takes anything: the chord track leads the list and only
    // takes progressions (#3228).
    const auto firstTakingAnything = [&trackManager](ViewMode viewMode) {
        for (const auto trackId : trackManager.getVisibleTracks(viewMode)) {
            const auto* track = trackManager.getTrack(trackId);
            if (track != nullptr && traitsOf(track->type).userClips == UserClipAcceptance::Any)
                return trackId;
        }
        return INVALID_TRACK_ID;
    };

    if (const auto trackId = firstTakingAnything(mode); trackId != INVALID_TRACK_ID)
        return {.trackId = trackId, .ok = true};

    if (mode != ViewMode::Arrange) {
        if (const auto trackId = firstTakingAnything(ViewMode::Arrange);
            trackId != INVALID_TRACK_ID)
            return {.trackId = trackId, .ok = true};
    }

    return {.trackId = INVALID_TRACK_ID, .ok = false};
}

}  // namespace magda

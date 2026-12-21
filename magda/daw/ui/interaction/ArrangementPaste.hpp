// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <unordered_set>
#include <vector>

#include "core/ClipTypes.hpp"
#include "core/TypeIds.hpp"

namespace magda {

/// Paste the clip clipboard onto the arrangement at @p beat, on @p trackId. The
/// paste moves on to the first stretch where it covers no clip, selects what it
/// pasted, and leaves the edit cursor at its end so the next paste follows on.
std::vector<ClipId> pasteClipsIntoArrangement(double beat, TrackId trackId);

/// Put the edit cursor at the end of @p clipIds: where the next paste lands.
void placeEditCursorAfterClips(const std::unordered_set<ClipId>& clipIds);

/// Say so when a paste or duplicate landed later than asked, to stay off other clips.
void reportMovedToFreeSpace(double requestedBeat, double landedBeat, const char* what);

/// Clips @p clipIds hide completely, counted across all of them.
size_t countClipsHiddenBeneath(const std::vector<ClipId>& clipIds);

/// After a drop, say so when it hid more clips than @p hiddenBefore: they are
/// still on the lane, under it.
void reportNewlyHiddenClips(const std::vector<ClipId>& clipIds, size_t hiddenBefore);

}  // namespace magda

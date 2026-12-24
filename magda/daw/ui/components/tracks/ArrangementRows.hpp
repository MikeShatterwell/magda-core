// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <vector>

#include "TrackControlsPolicy.hpp"
#include "TrackRowHeight.hpp"
#include "core/TrackManager.hpp"

namespace magda {

/// One arrangement row, with its height before vertical zoom.
struct ArrangementRow {
    TrackId trackId = INVALID_TRACK_ID;
    int height = 0;
};

/// The rows a headers rebuild would lay out, in display order, read from the model alone:
/// a parked headers panel answers layout questions from this without building anything.
inline std::vector<ArrangementRow> arrangementRows(ViewMode mode) {
    const auto& trackManager = TrackManager::getInstance();
    std::vector<ArrangementRow> rows;
    const auto add = [&](const auto& self, TrackId trackId) -> void {
        const auto* track = trackManager.getTrack(trackId);
        if (track == nullptr || !track->isVisibleIn(mode) || !occupiesArrangementRow(track->type))
            return;
        const int stored = track->viewSettings.getHeight(mode);
        rows.push_back({trackId, track->isSeparator() ? stored : track_row::shownHeight(stored)});
        if (track->hasChildren() && !track->isCollapsedIn(mode))
            for (const auto childId : track->childIds)
                self(self, childId);
    };
    for (const auto trackId : trackManager.getVisibleTopLevelTracks(mode))
        add(add, trackId);
    return rows;
}

}  // namespace magda

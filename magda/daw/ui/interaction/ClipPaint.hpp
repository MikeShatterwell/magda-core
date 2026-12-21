// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

#include "../../core/ClipCommands.hpp"
#include "../../core/ClipManager.hpp"
#include "../../core/ClipPlacementPolicy.hpp"
#include "../../core/TrackManager.hpp"
#include "../../core/UndoManager.hpp"

namespace magda {

// A stroke is anchored to the first snapped beat. Spacing follows the visible
// clip length, even for fractional lengths and fast or reversed drags.
inline std::vector<double> clipPaintStarts(ClipId source, TrackId target, double anchor,
                                           double left, double right) {
    auto& clips = ClipManager::getInstance();
    const auto* clip = clips.getClip(source);
    const auto* track = TrackManager::getInstance().getTrack(target);
    if (!clip || clip->view != ClipView::Arrangement || !track || track->frozen ||
        !trackAcceptsClip(*track, *clip))
        return {};

    constexpr double eps = 1e-8;
    const double length = clip->placement.lengthBeats;
    if (!(length > eps) || !std::isfinite(length))
        return {};

    std::vector<std::pair<double, double>> occupied;
    for (auto id : clips.getClipsOnTrack(target, ClipView::Arrangement)) {
        if (const auto* other = clips.getClip(id)) {
            const auto& p = other->placement;
            occupied.emplace_back(p.startBeat, p.startBeat + p.lengthBeats);
        }
    }
    std::sort(occupied.begin(), occupied.end());
    auto next = occupied.begin();
    std::vector<double> starts;
    // Bound work for pathological sub-tick clips at extreme zoom.
    const double first = std::max(-4095.0, std::ceil((std::max(0.0, left) - anchor - eps) / length));
    const double last = std::min(4095.0, std::floor((right - anchor + eps) / length));
    for (double i = first; i <= last; ++i) {
        const double beat = std::max(0.0, anchor + i * length);
        while (next != occupied.end() && next->second <= beat + eps)
            ++next;
        if (next == occupied.end() || next->first >= beat + length - eps)
            starts.push_back(beat);
    }
    return starts;
}

inline void paintClipCopies(ClipId source, TrackId target, const std::vector<double>& starts,
                            double bpm) {
    if (starts.empty())
        return;
    CompoundOperationScope scope("Paint Clips");
    for (double start : starts)
        UndoManager::getInstance().executeCommand(
            std::make_unique<DuplicateClipCommand>(source, BeatPosition{start}, target, bpm));
}

}  // namespace magda

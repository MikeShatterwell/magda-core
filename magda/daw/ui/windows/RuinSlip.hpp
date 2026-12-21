// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../../core/ClipPropertyCommands.hpp"
#include "../../core/TempoMap.hpp"

namespace magda::ruin_slip {
// The gesture moves the content, so a drag to the left advances the read position.
// Work in the event's warp domain. Keep placement, source, fades and loop bounds intact.
inline double wrap(double x, double period) {
    return x - std::floor(x / period) * period;
}

inline std::optional<double> audioOffset(const AudioEvent& event, double duration, bool loop,
                                         double length, double delta, double bpm) {
    if (!(duration > 0 && bpm > 0 && length > 0) || !std::isfinite(duration))
        return {};
    const auto extent = [&](double beats) { return event.warpExtentSeconds(beats, beats * 60.0 / bpm); };
    const double old = event.warpedSourceSeconds(event.anchorSeconds());
    double target = old + extent(delta);
    if (loop) {
        const double start = event.loopStartSeconds();
        const double left = event.warpedSourceSeconds(start);
        const double period = event.warpedSourceSeconds(start + event.loopLengthSeconds()) - left;
        if (!(period > 0))
            return {};
        target = left + wrap(target - left, period);
    } else {
        const double left = event.warpedSourceSeconds(0.0);
        const double last = event.warpedSourceSeconds(duration) - extent(length);
        if (!(last >= left))
            return {};
        target = juce::jlimit(left, last, target);
    }
    const auto source = event.unwarpedSourceSeconds(target);
    if (!std::isfinite(source) || source < 0 || source > duration ||
        std::abs(source - event.anchorSeconds()) < 1.e-8)
        return {};
    return source;
}

inline std::optional<double> offset(const ClipInfo& clip, double delta, double bpm) {
    if (!std::isfinite(delta) || std::abs(delta) > 1000000 || delta == 0 ||
        clip.view != ClipView::Arrangement)
        return {};
    if (clip.isMidi()) {
        if (clip.loopEnabled) {
            const auto period = clip.effectiveLoopLengthBeats();
            if (period > 0) {
                const auto next = wrap(clip.midiOffset + delta, period);
                if (std::abs(next - clip.midiOffset) > 1.e-8)
                    return next;
            }
        } else {
            const auto next = std::max(0.0, clip.midiTrimOffset + delta);
            if (next != clip.midiTrimOffset)
                return next;
        }
        return {};
    }
    const auto* event = clip.primaryEvent();
    if (!event || clip.audio().events.size() != 1 || clip.audio().envelopeWindow)
        return {};
    return audioOffset(*event, event->sourceDurationSeconds(), clip.loopEnabled,
                       clip.placement.lengthBeats, delta, bpm);
}

inline bool apply(const juce::var& args, const TempoMap* tempo) {
    if (!args.hasProperty("clipId") || !args.hasProperty("deltaBeats") || !tempo)
        return false;
    const auto id = static_cast<ClipId>(static_cast<int>(args["clipId"]));
    const auto* clip = ClipManager::getInstance().getClip(id);
    if (!clip)
        return false;
    const auto& p = clip->placement;
    const double seconds = tempo->beatToTime(p.endBeat()) - tempo->beatToTime(p.startBeat);
    const double bpm = seconds > 0 ? p.lengthBeats * 60.0 / seconds : tempo->bpmAt(p.startBeat);
    const auto next = offset(*clip, static_cast<double>(args["deltaBeats"]), bpm);
    if (!next)
        return false;
    return UndoManager::getInstance().executeCommand(std::make_unique<SetClipPropertyCommand>(
        id, "Slip clip content", [value = *next](auto& manager, auto key) {
            if (auto* item = manager.getClip(key)) {
                if (item->isMidi()) {
                    if (item->loopEnabled)
                        item->midiOffset = value;
                    else
                        item->midiTrimOffset = value;
                } else if (auto* event = item->primaryEvent()) {
                    event->setAnchorSeconds(value);
                }
                manager.forceNotifyClipPropertyChanged(key);
            }
        }));
}
}  // namespace magda::ruin_slip

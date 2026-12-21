// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../core/ClipManager.hpp"
#include "../../core/ClipPropertyCommands.hpp"
#include "../../core/TimeStretchModes.hpp"
#include "../../core/WarpMarkerCommands.hpp"

namespace magda::ruin_wave {
inline void append(juce::var& clip) {
    const auto id = static_cast<ClipId>(static_cast<int>(clip["id"]));
    auto* item = ClipManager::getInstance().getClip(id);
    auto* event = item ? item->primaryEvent() : nullptr;
    auto* obj = clip["audio"].getDynamicObject();
    if (!obj || !event)
        return;
    obj->setProperty("reversed", event->reversed);
    obj->setProperty("warped", event->warpEnabled);
    const int mode = event->timeStretchMode;
    using namespace time_stretch_mode;
    obj->setProperty("stretch", mode == kDisabled           ? "off"
                                : mode == kSignalsmith      ? "signalsmith"
                                : mode == kSoundTouchNormal ? "soundtouch"
                                : mode == kSoundTouchBetter ? "soundtouch_hq"
                                                            : "custom");
    juce::Array<juce::var> points;
    for (auto& p : getClipWarpMarkers(id)) {
        juce::var v(new juce::DynamicObject());
        v.getDynamicObject()->setProperty("source", p.sourceTime);
        v.getDynamicObject()->setProperty("warp", p.warpTime);
        points.add(v);
    }
    obj->setProperty("markers", points);
}
// Edit one point against the displayed source coordinate. Copy the live
// envelope so unrelated Bezier handles and per-point metadata survive.
inline bool edit(const juce::var& args) {
    const auto id = static_cast<ClipId>(static_cast<int>(args["clipId"]));
    auto* item = ClipManager::getInstance().getClip(id);
    auto* event = item ? item->primaryEvent() : nullptr;
    if (!event || !args.hasProperty("clipId"))
        return false;
    auto& undo = UndoManager::getInstance();
    const auto mode = args["mode"].toString();
    if (mode == "toggle") {
        const bool enabled = !event->warpEnabled;
        return undo.executeCommand(std::make_unique<SetClipPropertyCommand>(
            id, "Toggle clip warp",
            [enabled](auto& m, auto k) { m.setClipWarpEnabled(k, enabled); }));
    }
    const int index = args["index"];
    const double source = args["source"];
    const double before = args["before"];
    const double target = args["target"];
    if (!std::isfinite(source) || !std::isfinite(target) || source < 0 || target < 0 ||
        source > event->sourceDurationSeconds() + 0.000001)
        return false;
    if (static_cast<bool>(args["warp"])) {
        if (!event->warpEnabled)
            return false;
        auto markers = getClipWarpMarkers(id);
        if (mode == "add") {
            if (markers.size() < 2 || source <= markers.front().sourceTime ||
                source >= markers.back().sourceTime)
                return false;
            for (auto& p : markers)
                if (std::abs(source - p.sourceTime) < 1.e-6)
                    return false;
            return undo.executeCommand(std::make_unique<AddWarpMarkerCommand>(id, source, target));
        }
        if (index <= 0 || index >= static_cast<int>(markers.size()) - 1 ||
            std::abs(markers[static_cast<size_t>(index)].sourceTime - before) > 1.e-6)
            return false;
        if (mode == "remove")
            return undo.executeCommand(std::make_unique<RemoveWarpMarkerCommand>(id, index));
        if (mode == "move")
            return undo.executeCommand(std::make_unique<MoveWarpMarkerCommand>(id, index, target));
        return false;
    }
    auto envelope = event->gainEnvelope;
    auto& points = envelope.points;
    const double gain = args["gain"];
    if (!std::isfinite(gain) || gain < -60. || gain > 6.)
        return false;
    if (mode == "add") {
        sdk::AutomationPoint point;
        point.beatPosition = source;
        point.value = gain_envelope::dbToPosition(gain);
        point.curveType = AutomationCurveType::Linear;
        points.push_back(point);
    } else {
        if (index < 0 || index >= static_cast<int>(points.size()))
            return false;
        auto& p = points[static_cast<size_t>(index)];
        if (std::abs(before - p.beatPosition) > 1.e-6)
            return false;
        if (mode == "remove")
            points.erase(points.begin() + index);
        else if (mode == "move") {
            p.beatPosition = source;
            p.value = gain_envelope::dbToPosition(gain);
        } else if (mode == "curve")
            p.curveType = p.curveType == AutomationCurveType::Step ? AutomationCurveType::Linear
                                                                   : AutomationCurveType::Step;
        else
            return false;
    }
    std::ranges::stable_sort(points, {}, &sdk::AutomationPoint::beatPosition);
    return undo.executeCommand(std::make_unique<SetClipGainEnvelopeCommand>(id, envelope));
}
}  // namespace magda::ruin_wave

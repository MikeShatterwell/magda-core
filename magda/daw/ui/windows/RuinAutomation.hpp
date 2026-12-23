#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
#include <optional>
#include <unordered_map>

#include "../../core/AutomationCommands.hpp"
#include "../../core/AutomationInfo.hpp"
#include "../../core/AutomationManager.hpp"
#include "../../core/UndoManager.hpp"
#include "RuinSettings.hpp"

namespace magda::ruin_automation {
using ruin_settings::put;

// The public point has no bend or handles. The desktop draws and returns them.
inline void addShapes(const juce::var& row, const std::vector<AutomationPoint>& points) {
    const auto* items = row["points"].getArray();
    if (!items || items->size() != static_cast<int>(points.size()))
        return;
    for (int i = 0; i < items->size(); ++i) {
        auto item = items->getReference(i);
        const auto& point = points[static_cast<size_t>(i)];
        if (point.tension != 0.0)
            put(item, "tension", point.tension);
        if (!point.inHandle.isZero() || !point.outHandle.isZero())
            put(item, "shape",
                juce::Array<juce::var>{point.inHandle.beatOffset, point.inHandle.value,
                                       point.outHandle.beatOffset, point.outHandle.value});
    }
}
/// Adds the curve shapes, and what turns a lane position into its target's units.
inline void annotate(const juce::var& lanes, const juce::var& clips) {
    auto& manager = AutomationManager::getInstance();
    if (const auto* rows = lanes.getArray())
        for (auto row : *rows) {
            const auto* lane = manager.getLane(static_cast<int>(row["id"]));
            if (!lane)
                continue;
            addShapes(row, lane->absolutePoints);
            const auto info = getParameterInfoForTarget(lane->target);
            put(row, "scaleAnchor", info.scaleAnchor);
            put(row, "exponent", info.skewFactor);
            put(row, "unityPosition", info.unityPosition);
            put(row, "unityDb", info.unityDb);
            if (!info.choices.empty() && info.choices.size() <= 256) {
                juce::Array<juce::var> labels;
                for (const auto& choice : info.choices)
                    labels.add(juce::String(choice).substring(0, 48));
                put(row, "choices", labels);
            }
        }
    if (const auto* rows = clips.getArray())
        for (auto row : *rows)
            if (const auto* clip = manager.getClip(static_cast<int>(row["id"])))
                addShapes(row, clip->points);
}
inline std::optional<std::vector<AutomationPoint>> read(const juce::var& items) {
    const auto* rows = items.getArray();
    if (!rows || rows->size() > 100000)
        return {};
    std::vector<AutomationPoint> points;
    points.reserve(static_cast<size_t>(rows->size()));
    for (const auto& row : *rows) {
        AutomationPoint point;
        point.beatPosition = static_cast<double>(row["beatPosition"]);
        point.value = static_cast<double>(row["value"]);
        point.tension = juce::jlimit(-3.0, 3.0, static_cast<double>(row["tension"]));
        const auto curve = row["curve"].toString();
        point.curveType = curve == "step"          ? AutomationCurveType::Step
                          : curve == "bezier"      ? AutomationCurveType::Bezier
                          : curve == "hard_corner" ? AutomationCurveType::HardCorner
                                                   : AutomationCurveType::Linear;
        if (const auto& shape = row["shape"]; shape.size() == 4) {
            point.inHandle.beatOffset = static_cast<double>(shape[0]);
            point.inHandle.value = static_cast<double>(shape[1]);
            point.outHandle.beatOffset = static_cast<double>(shape[2]);
            point.outHandle.value = static_cast<double>(shape[3]);
        }
        for (double v : {point.beatPosition, point.value, point.inHandle.beatOffset,
                         point.inHandle.value, point.outHandle.beatOffset, point.outHandle.value})
            if (!std::isfinite(v))
                return {};
        if (point.beatPosition < 0 || point.value < 0 ||
            point.value > 1)
            return {};
        points.push_back(point);
    }
    std::ranges::stable_sort(points, {}, &AutomationPoint::beatPosition);
    return points;
}
/// Replace a lane's or region's points, shapes included, as one undo step.
inline bool write(const juce::var& args) {
    auto& manager = AutomationManager::getInstance();
    auto& history = UndoManager::getInstance();
    if (args.hasProperty("clipId")) {
        const int id = static_cast<int>(args["clipId"]);
        const auto* clip = manager.getClip(id);
        auto points = clip ? read(args["points"]) : std::nullopt;
        if (!points)
            return false;
        auto desired = *clip;
        desired.points = std::move(*points);
        history.executeCommand(
            std::make_unique<UpdateAutomationClipCommand>(id, std::move(desired), true));
        return true;
    }
    const int id = static_cast<int>(args["laneId"]);
    const auto* lane = manager.getLane(id);
    auto points = lane && lane->isAbsolute() ? read(args["points"]) : std::nullopt;
    if (!points)
        return false;
    history.executeCommand(
        std::make_unique<SetAutomationLanePointsCommand>(id, std::move(*points)));
    return true;
}
}  // namespace magda::ruin_automation

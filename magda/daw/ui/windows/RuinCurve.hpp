// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <magda/sdk/curve/ModCurve.hpp>

#include "../../api/remote_api.hpp"
#include "../../core/ModCurveCommand.hpp"

namespace magda::ruin_curve {
inline juce::var encode(const std::vector<CurvePointData>& points) {
    juce::Array<juce::var> result;
    for (const auto& p : points)
        result.add(juce::Array<juce::var>{p.phase, p.value, p.tension, p.curveType, p.inHandleX,
                                          p.inHandleY, p.outHandleX, p.outHandleY});
    return result;
}
inline std::optional<std::vector<CurvePointData>> decode(const juce::var& rows) {
    if (!rows.isArray() || rows.size() < 2 || rows.size() > 512)
        return {};
    std::vector<CurvePointData> points;
    for (const auto& r : *rows.getArray()) {
        if (!r.isArray() || r.size() != 8 || !r[3].isInt())
            return {};
        for (const auto& v : *r.getArray())
            if (!(v.isDouble() || v.isInt() || v.isInt64()) || !std::isfinite(double(v)) ||
                std::abs(double(v)) > 3.)
                return {};
        CurvePointData p{float(r[0]), float(r[1]), float(r[2]), int(r[3]),
                         float(r[4]), float(r[5]), float(r[6]), float(r[7])};
        if (p.phase < 0 || p.phase > 1 || p.value < 0 || p.value > 1 || p.curveType < 0 ||
            p.curveType > 3 || (!points.empty() && p.phase <= points.back().phase))
            return {};
        points.push_back(p);
    }
    return points;
}
inline juce::var preview(const std::vector<CurvePointData>& points) {
    juce::Array<juce::var> values;
    for (int i = 0; i <= 256; ++i)
        values.add(sdk::modcurve::points(points, i / 256.f));
    return values;
}
inline const ModInfo* source(const std::vector<ModInfo>& mods, int index) {
    if (index < 0 || index >= int(mods.size()))
        return nullptr;
    const auto& m = mods[static_cast<size_t>(index)];
    return m.id == index && m.type == ModType::LFO && m.waveform == LFOWaveform::Custom ? &m
                                                                                        : nullptr;
}
inline bool apply(const ChainNodePath& path, const ModInfo& m, const juce::var& args,
                  std::vector<CurvePointData> after) {
    if (!args["before"].isArray() || !args["preset"].isInt() ||
        int(args["preset"]) != static_cast<int>(m.curvePreset))
        return false;
    if (m.curvePoints.empty() ? args["before"].size() != 0
                              : decode(args["before"]) != m.curvePoints)
        return false;
    UndoManager::getInstance().executeCommand(std::make_unique<SetLFOCurveStateCommand>(
        path, m.id, m.curvePreset, m.curvePoints, CurvePreset::Custom, std::move(after),
        "Edit LFO curve"));
    return true;
}
}  // namespace magda::ruin_curve

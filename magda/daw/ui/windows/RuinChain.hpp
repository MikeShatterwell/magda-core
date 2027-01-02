// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../core/DeviceInfo.hpp"
#include "../../core/ParameterUtils.hpp"
#include "RuinSettings.hpp"

namespace magda::ruin_chain {
// Read only the existing model, never call a plug-in formatter or enumerate
// live VST parameters while projecting the workspace.
inline void summarize(juce::var& row, const DeviceInfo& device) {
    using namespace ruin_settings;
    const auto& params = device.parameters;
    const bool internal = device.format == PluginFormat::Internal;
    if (internal)
        put(row, "processor", device.pluginId);
    if (device.presetName.isNotEmpty())
        put(row, "preset", device.presetName.substring(0, 80));
    if (params.empty())
        return;
    juce::Array<Value> values;
    auto add = [&](size_t i) {
        const auto& p = params[i];
        const int slot = p.paramIndex >= 0 ? p.paramIndex : static_cast<int>(i);
        if (values.size() >= 4 || p.hidden || p.name.isEmpty() ||
            p.name.equalsIgnoreCase("Bypass") || !std::isfinite(p.currentValue))
            return;
        for (const auto& v : values)
            if (static_cast<int>(v["index"]) == slot)
                return;
        const auto pos = ParameterUtils::modelToNormalizedValue({p.currentValue}, p).value;
        const auto real = ParameterUtils::normalizedToReal(pos, p);
        if (!std::isfinite(pos) || !std::isfinite(real))
            return;
        auto item = object();
        put(item, "index", slot);
        put(item, "name", p.name.substring(0, 64));
        put(item, "unit", p.unit.substring(0, 12));
        put(item, "currentValue", real);
        put(item, "normalizedValue", pos);
        if (p.minValue == 0 && p.maxValue == 1)
            put(item, "fraction", true);
        if (!p.choices.empty()) {
            const int idx =
                juce::roundToInt(juce::jlimit(0.f, 1.f, pos) * float(p.choices.size() - 1));
            put(item, "displayValue", p.choices[static_cast<size_t>(idx)].substring(0, 48));
        }
        values.add(item);
    };
    auto pinned = [&](const std::vector<int>& slots) {
        for (int slot : slots) {
            if (values.size() == 4)
                break;
            if (slot < 0)
                continue;
            const size_t i = static_cast<size_t>(slot);
            if (i < params.size() && (params[i].paramIndex == slot || params[i].paramIndex < 0)) {
                add(i);
            } else {
                auto it = std::ranges::find(params, slot, &ParameterInfo::paramIndex);
                if (it != params.end())
                    add(static_cast<size_t>(it - params.begin()));
            }
        }
    };
    pinned(device.miniMixerParameters);
    if (device.pluginId == "magda_eq" || device.pluginId == "magda_dyneq") {
        // These are the enabled control points, not a measured transfer curve.
        juce::Array<Value> bands;
        for (size_t i = 0; i + 4 < params.size() && i < 96; ++i) {
            if (!params[i].name.endsWith(" Enabled") || params[i].currentValue < 0.5f)
                continue;
            const auto freq = i + (device.pluginId == "magda_eq" ? 2 : 3);
            if (!params[freq].name.endsWith(" Freq") || !params[freq + 1].name.endsWith(" Gain"))
                continue;
            add(freq);
            if (device.pluginId == "magda_dyneq" && freq + 3 < params.size())
                add(freq + 3);
            add(freq + 1);
            auto band = object();
            put(band, "hz", params[freq].currentValue);
            put(band, "db", params[freq + 1].currentValue);
            const auto shape = static_cast<size_t>(juce::jmax(0.f, params[i + 1].currentValue));
            if (freq + 2 < params.size() && shape < params[i + 1].choices.size()) {
                put(band, "q", params[freq + 2].currentValue);
                put(band, "shape", params[i + 1].choices[shape]);
            }
            bands.add(band);
        }
        put(row, "bands", bands);
    }
    if (internal && values.size() < 4) {
        for (auto name :
             {"Threshold", "Ratio", "Drive", "Time", "Decay", "Feedback", "Amount", "Mix", "Cutoff",
              "Resonance", "Gain", "Width", "Attack", "Release", "Output", "Depth", "Rate"}) {
            if (values.size() == 4)
                break;
            for (size_t i = 0; i < std::min<size_t>(params.size(), 96); ++i)
                if (params[i].name.equalsIgnoreCase(name)) {
                    add(i);
                    break;
                }
        }
    }
    pinned(device.visibleParameters);
    for (size_t i = 0; i < std::min<size_t>(params.size(), 64) && values.size() < 4; ++i)
        add(i);
    if (!values.isEmpty())
        put(row, "summary", values);
}
}  // namespace magda::ruin_chain

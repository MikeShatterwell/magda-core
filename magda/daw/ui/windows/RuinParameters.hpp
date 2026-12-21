// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../core/ParameterDetector.hpp"
#include "../../core/PluginParameterConfigStore.hpp"
#include "RuinSettings.hpp"

namespace magda::ruin_params {
using namespace ruin_settings;
namespace store = PluginParameterConfigStore;

// Keep value tables in native memory. The UI edits a draft and only returns
// rows it actually changed, addressed by the index in this frozen description.
struct Draft {
    PluginParameterConfig config;
    bool internal = false;
    String name;
    int token = 0;
    std::optional<juce::MemoryBlock> original;
    std::vector<ParameterScanInput> sources;
    void captureSources() {
        for (const auto& e : config.entries) {
            ParameterScanInput input;
            input.paramIndex = e.index;
            input.name = e.name;
            input.label = e.unit.value_or("");
            input.rangeMin = e.rangeMin.value_or(0);
            input.rangeMax = e.rangeMax.value_or(1);
            if (e.choices && !e.choices->empty()) {
                input.displayTexts = *e.choices;
                input.stateCount = int(input.displayTexts.size());
            } else if (e.valueTable)
                input.displayTexts = *e.valueTable;
            sources.push_back(std::move(input));
        }
    }
    Value detected(const std::vector<DetectedParameterInfo>& results) const {
        auto data = object();
        put(data, "kind", "parameterDetection");
        put(data, "token", token);
        juce::Array<Value> rows;
        for (const auto& item : results) {
            if (!(item.confidence > 0) || !std::isfinite(item.minValue) ||
                !std::isfinite(item.maxValue) || item.minValue >= item.maxValue ||
                item.paramIndex < 0 || size_t(item.paramIndex) >= config.entries.size())
                continue;
            auto row = object();
            put(row, "index", item.paramIndex);
            put(row, "unit", item.unit);
            put(row, "scale", store::scaleToString(item.scale));
            put(row, "min", item.minValue);
            put(row, "max", item.maxValue);
            put(row, "center", (double(item.minValue) + item.maxValue) * 0.5);
            if (!item.choices.empty())
                put(row, "choices",
                    juce::StringArray(item.choices.data(), int(item.choices.size()))
                        .joinIntoString("|"));
            rows.add(row);
        }
        put(data, "entries", rows);
        return data;
    }
    void merge(const PluginParameterConfig& saved) {
        config.aiPrompt = saved.aiPrompt;
        config.controlStyle = saved.controlStyle;
        std::vector<String> ids;
        for (const auto& e : config.entries)
            ids.push_back(e.id);
        const auto positions = store::entryPositions(saved, ids);
        for (size_t i = 0; i < positions.size(); ++i) {
            const int at = positions[i];
            if (at < 0 || size_t(at) >= config.entries.size())
                continue;
            auto& dst = config.entries[size_t(at)];
            const auto& src = saved.entries[i];
            dst.visible = src.visible;
            dst.miniMixer = src.miniMixer;
            dst.aiAgent = src.aiAgent;
            if (src.unit)
                dst.unit = src.unit;
            if (src.scale)
                dst.scale = src.scale;
            if (src.rangeMin)
                dst.rangeMin = src.rangeMin;
            if (src.rangeMax)
                dst.rangeMax = src.rangeMax;
            if (src.rangeCenter)
                dst.rangeCenter = src.rangeCenter;
            if (src.choices)
                dst.choices = src.choices;
            if (src.valueTable)
                dst.valueTable = src.valueTable;
        }
    }
    Value describe() const {
        auto data = object();
        put(data, "kind", "parameterDraft");
        put(data, "name", name);
        put(data, "token", token);
        put(data, "internal", internal);
        put(data, "style", config.controlStyle);
        put(data, "prompt", config.aiPrompt);
        juce::Array<Value> rows;
        for (const auto& e : config.entries) {
            auto row = object();
            put(row, "name", e.name);
            put(row, "visible", e.visible);
            put(row, "mini", e.miniMixer);
            put(row, "agent", e.aiAgent);
            put(row, "unit", e.unit.value_or(""));
            put(row, "scale", store::scaleToString(e.scale.value_or(ParameterScale::Linear)));
            auto low = e.rangeMin.value_or(0), high = e.rangeMax.value_or(1);
            if (!std::isfinite(low))
                low = 0;
            if (!std::isfinite(high))
                high = 1;
            put(row, "min", low);
            put(row, "max", high);
            put(row, "center", e.rangeCenter.value_or((low + high) * 0.5f));
            if (e.choices)
                put(row, "choices",
                    juce::StringArray(e.choices->data(), int(e.choices->size()))
                        .joinIntoString("|"));
            rows.add(row);
        }
        put(data, "entries", rows);
        return data;
    }
    bool load() {
        if (config.pluginId.isEmpty() || config.entries.empty())
            return false;
        captureSources();
        const auto file = store::configFileFor(config.pluginId);
        if (file.existsAsFile()) {
            original.emplace();
            if (!file.loadFileAsData(*original))
                return false;
            auto saved = store::load(config.pluginId);
            if (!saved)
                return false;
            merge(*saved);
        }
        return true;
    }
    bool edit(const Value& args, PluginParameterConfig& next) const {
        auto* changes = args["changes"].getArray();
        if (!args["token"].isInt() || int(args["token"]) != token || !changes ||
            !bool(args["confirm"]))
            return false;
        next = config;
        const auto style = args["style"].toString();
        if (style.isNotEmpty() && style != "knobs" && style != "sliders" && style != "text")
            return false;
        next.controlStyle = style;
        next.aiPrompt = args["prompt"].toString();
        if (next.aiPrompt.length() > 32768)
            return false;
        std::set<int> seen;
        for (const auto& delta : *changes) {
            const int i = int(delta["index"]);
            if (!delta["index"].isInt() || i < 0 || size_t(i) >= next.entries.size() ||
                !seen.insert(i).second)
                return false;
            auto& e = next.entries[size_t(i)];
            if (delta["mini"].isBool())
                e.miniMixer = bool(delta["mini"]);
            if (internal)
                continue;
            if (delta["visible"].isBool())
                e.visible = bool(delta["visible"]);
            if (delta["agent"].isBool())
                e.aiAgent = bool(delta["agent"]);
            if (delta.hasProperty("unit"))
                e.unit = delta["unit"].toString();
            if (delta.hasProperty("scale")) {
                auto scale = store::scaleFromString(delta["scale"].toString());
                if (store::scaleToString(scale) != delta["scale"].toString())
                    return false;
                e.scale = scale;
            }
            if (delta.hasProperty("choices")) {
                const auto parts =
                    juce::StringArray::fromTokens(delta["choices"].toString(), "|", "");
                e.choices = std::vector<String>(parts.begin(), parts.end());
                e.valueTable.reset();
            }
            if (delta.hasProperty("min") || delta.hasProperty("max") ||
                delta.hasProperty("center")) {
                const float low = delta["min"], high = delta["max"], mid = delta["center"];
                if (!std::isfinite(low) || !std::isfinite(high) || !std::isfinite(mid) ||
                    !(low < high && low <= mid && mid <= high))
                    return false;
                e.rangeMin = low;
                e.rangeMax = high;
                e.rangeCenter = mid;
            }
        }
        return true;
    }
};
}  // namespace magda::ruin_params

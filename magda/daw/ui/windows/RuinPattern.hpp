// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../audio/plugins/MagdaConvolutionPlugin.hpp"
#include "../../core/DeviceStateCommands.hpp"
#include "../../core/StepPatternCommands.hpp"
#include "../../core/UndoManager.hpp"
#include "../components/chain/slot/StepSequencerClipExport.hpp"
#include "RuinChain.hpp"
#include "RuinSampler.hpp"
#include "RuinSettings.hpp"

namespace magda::ruin_pattern {
using namespace ruin_settings;
using namespace step_pattern;
template <typename Pattern> Value encode(const Pattern& pattern) {
    constexpr bool poly = std::is_same_v<Pattern, PolyPattern>;
    auto result = object();
    put(result, "poly", poly);
    put(result, "length", pattern.playingLength());
    juce::Array<Value> steps;
    for (const auto& step : pattern.steps) {
        auto item = object();
        put(item, "gate", step.gate);
        put(item, "tie", step.tie);
        if constexpr (poly) {
            put(item, "velocity", step.velocity);
            put(item, "chance", juce::roundToInt(step.probability * 100));
            juce::Array<Value> notes;
            for (int i = 0; i < std::clamp(step.noteCount, 0, int(step.notes.size())); ++i) {
                auto n = object();
                put(n, "pitch", step.notes[i].noteNumber);
                put(n, "level", step.notes[i].velocity);
                notes.add(n);
            }
            put(item, "notes", notes);
        } else {
            put(item, "pitch", step.noteNumber);
            put(item, "octave", step.octaveShift);
            put(item, "accent", step.accent);
            put(item, "glide", step.glide);
        }
        steps.add(item);
    }
    put(result, "steps", steps);
    return result;
}

template <typename Pattern> bool edit(Pattern& pattern, const Value& args) {
    const int i = args["index"], v = args["value"];
    const auto key = args["field"].toString();
    if (!args["index"].isInt() || i < 0 || i >= int(pattern.steps.size()) || !args["value"].isInt())
        return false;
    auto& step = pattern.steps[i];
    if (key == "length" && v >= 1 && v <= int(pattern.steps.size()))
        pattern.length = v;
    else if (key == "gate")
        step.gate = !step.gate;
    else if (key == "tie")
        step.tie = !step.tie;
    else if constexpr (std::is_same_v<Pattern, MonoPattern>) {
        if (key == "pitch" && v >= 0 && v < 128)
            step.noteNumber = v;
        else if (key == "octave" && std::abs(double(v)) <= 2)
            step.octaveShift = v;
        else if (key == "accent")
            step.accent = !step.accent;
        else if (key == "glide")
            step.glide = !step.glide;
        else
            return false;
    } else {
        if (step.noteCount < 0 || step.noteCount > int(step.notes.size()))
            return false;
        const int j = args["note"];
        if (key == "chance" && v >= 0 && v <= 100)
            step.probability = v / 100.f;
        else if (key == "velocity" && v >= 1 && v < 128)
            step.velocity = v;
        else if (key == "add" && v >= 0 && v < 128 && step.noteCount < int(step.notes.size())) {
            for (int k = 0; k < step.noteCount; ++k)
                if (step.notes[k].noteNumber == v)
                    return false;
            step.notes[step.noteCount++] = {v, 0};
            step.gate = true;
        } else if (!args["note"].isInt() || j < 0 || j >= step.noteCount)
            return false;
        else if (key == "remove") {
            for (int k = j + 1; k < step.noteCount; ++k)
                step.notes[k - 1] = step.notes[k];
            step.notes[--step.noteCount] = {};
        } else if (key == "pitch" && v >= 0 && v < 128) {
            for (int k = 0; k < step.noteCount; ++k)
                if (k != j && step.notes[k].noteNumber == v)
                    return false;
            step.notes[j].noteNumber = v;
        } else if (key == "level" && v >= 0 && v < 128)
            step.notes[j].velocity = v;
        else
            return false;
    }
    return true;
}

// The file is read whole on the message thread. 64 MiB holds any real impulse response.
inline constexpr juce::int64 kMaxImpulseBytes = 64 * 1024 * 1024;
inline bool impulse(const ChainNodePath& path, const String& source) {
    if (!juce::File::isAbsolutePath(source))
        return false;
    const juce::File file(source);
    juce::MemoryBlock raw, encoded;
    if (!file.existsAsFile() || file.getSize() > kMaxImpulseBytes || !file.loadFileAsData(raw) ||
        !daw::audio::MagdaConvolutionPlugin::encodeImpulseResponse(raw.getData(), raw.getSize(),
                                                                   encoded))
        return false;
    auto command = std::make_unique<LoadImpulseResponseCommand>(
        path, file.getFileNameWithoutExtension(), std::move(encoded));
    if (!command->canExecute())
        return false;
    UndoManager::getInstance().executeCommand(std::move(command));
    return true;
}
class Editor {
    std::vector<std::pair<ChainNodePath, String>> shown;

  public:
    void annotate(const Value& devices) {
        shown.clear();
        if (auto* list = devices.getArray())
            for (auto& item : *list) {
                auto path = remote::toChainNodePath(remote::devicePathFromJson(item["devicePath"]));
                if (!path)
                    continue;
                auto* device = TrackManager::getInstance().getDeviceInChainByPath(*path);
                if (!device)
                    continue;
                put(item, "controlStyle", device->controlStyle);
                put(item, "flowId", path->getDeviceId());
                put(item, "postFx", path->isPostFx());
                // Racks share the numbering, so the frontend cannot count this itself.
                if (const int at = TrackManager::getInstance().getChainElementIndex(*path); at >= 0)
                    put(item, "chainIndex", at);
                put(item, "nested", path->steps.size() > 2);
                ruin_chain::summarize(item, *device);
                if (device->format != PluginFormat::Internal)
                    continue;
                if (device->pluginId == "stepsequencer")
                    put(item, "pattern", encode(currentMonoPattern(*path)));
                else if (device->pluginId == "polystepsequencer")
                    put(item, "pattern", encode(currentPolyPattern(*path)));
                else if (device->pluginId == daw::audio::MagdaConvolutionPlugin::xmlTypeName)
                    put(item, "impulse", true);
                else
                    continue;
                shown.emplace_back(*path, device->pluginState);
            }
    }
    bool apply(const Value& args) {
        auto path = remote::toChainNodePath(remote::devicePathFromJson(args["devicePath"]));
        if (!path)
            return false;
        auto* device = TrackManager::getInstance().getDeviceInChainByPath(*path);
        if (!device || device->format != PluginFormat::Internal ||
            !std::ranges::any_of(shown, [&](const auto& pair) {
                return pair.first == *path && pair.second == device->pluginState;
            }))
            return false;
        if (device->pluginId == daw::audio::MagdaConvolutionPlugin::xmlTypeName)
            return args["field"] == "ir" && impulse(*path, args["path"].toString());
        const bool poly = device->pluginId == "polystepsequencer";
        if (!poly && device->pluginId != "stepsequencer")
            return false;
        if (args["field"] == "copy") {
            if (poly)
                daw::ui::copyPolyStepSequencerPatternToClipboard(*path);
            else
                daw::ui::copyStepSequencerPatternToClipboard(*path);
            return true;
        }
        if (args["field"] == "random")
            return poly ? randomizePolyStepPattern(*path) : randomizeMonoStepPattern(*path);
        if (poly) {
            auto pattern = currentPolyPattern(*path);
            return edit(pattern, args) &&
                   editPolyStepPattern(*path, "Edit poly step", [&](auto& p) { p = pattern; });
        }
        auto pattern = currentMonoPattern(*path);
        return edit(pattern, args) &&
               editMonoStepPattern(*path, "Edit mono step", [&](auto& p) { p = pattern; });
    }
};
}  // namespace magda::ruin_pattern

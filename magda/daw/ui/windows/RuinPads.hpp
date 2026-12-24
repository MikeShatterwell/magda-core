// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../api/remote_handlers.hpp"
#include "../../audio/plugins/MagdaSamplerPlugin.hpp"
#include "../../audio/sampling/SamplerModelEdits.hpp"
#include "../../core/DrumGridPads.hpp"
#include "../../core/PadCommands.hpp"
#include "../../core/SamplerDevices.hpp"
#include "../../core/TrackManager.hpp"
#include "RuinSamples.hpp"
#include "RuinSettings.hpp"

namespace magda::ruin_pads {
inline std::optional<ChainNodePath> pathOf(const juce::var& json) {
    return remote::toChainNodePath(remote::devicePathFromJson(json));
}

/// Marks the Drum Grids and says what each pad plays. A file not known yet is read in the
/// background, and the cache's version moves when it is ready.
inline void annotate(ruin_samples::Cache& cache, const juce::var& devices, const juce::var& pads) {
    using ruin_settings::put;
    auto& tracks = TrackManager::getInstance();
    if (auto* list = devices.getArray())
        for (auto row : *list)
            if (const auto path = pathOf(row["devicePath"]))
                if (const auto* device = tracks.getDeviceInChainByPath(*path);
                    device && isPadRackDevice(device->pluginId))
                    put(row, "kit", true);
    auto* list = pads.getArray();
    if (!list)
        return;
    for (auto pad : *list) {
        const auto* paths = pad["devicePaths"].getArray();
        if (!paths)
            continue;
        for (const auto& json : *paths) {
            const auto path = pathOf(json);
            const auto* device = path ? tracks.getDeviceInChainByPath(*path) : nullptr;
            if (!device || !sampler_devices::isSampler(device->pluginId))
                continue;
            const auto zones = sampler_edits::zones(*path);
            if (zones.empty() || !juce::File::isAbsolutePath(zones.front().source))
                break;
            const juce::File file(zones.front().source);
            auto sample = ruin_settings::object();
            put(sample, "path", file.getFullPathName());
            put(sample, "file", file.getFileName());
            put(sample, "zones", static_cast<int>(zones.size()));
            // How far the pad's own note moves the file from the pitch it was recorded at.
            put(sample, "shift", static_cast<int>(pad["rootNote"]) - zones.front().rootNote);
            cache.want(file);
            if (const auto details = cache.find(file.getFullPathName()))
                ruin_samples::describe(sample, *details);
            put(pad, "sample", sample);
            break;
        }
    }
}

/// Sets a pad's tuning in one undo step. Returns what went wrong, or nothing.
inline juce::String tune(const juce::var& args) {
    using Sampler = daw::audio::MagdaSamplerPlugin;
    auto& tracks = TrackManager::getInstance();
    const auto grid = pathOf(args["gridPath"]);
    const auto* pad = grid ? tracks.getPad(*grid, static_cast<int>(args["padIndex"])) : nullptr;
    const double pitch = args["pitch"], fine = args["fine"];
    if (!pad || !std::isfinite(pitch) || !std::isfinite(fine))
        return "This pad is no longer in the project.";
    for (const auto& element : pad->elements) {
        if (!isDevice(element) || !sampler_devices::isSampler(getDevice(element).pluginId))
            continue;
        const auto voice =
            TrackManager::padChainPath(*grid, pad->id).withDevice(getDevice(element).id);
        editPads(*grid, "Tune Pad", [&] {
            tracks.setDeviceParameterValue(voice, Sampler::kPitch,
                                           static_cast<float>(juce::jlimit(-24.0, 24.0, pitch)));
            tracks.setDeviceParameterValue(voice, Sampler::kFine,
                                           static_cast<float>(juce::jlimit(-100.0, 100.0, fine)));
        });
        return {};
    }
    return "This pad does not play a sample.";
}

/// Puts a file on a pad in one undo step. The pad keeps its level, effects and envelope.
/// Returns what went wrong, or nothing.
inline juce::String setSample(const juce::var& args) {
    auto& tracks = TrackManager::getInstance();
    const auto grid = pathOf(args["gridPath"]);
    const auto* device = grid ? tracks.getDeviceInChainByPath(*grid) : nullptr;
    const int index = args["padIndex"].isInt() || args["padIndex"].isInt64()
                          ? static_cast<int>(args["padIndex"])
                          : -1;
    if (!device || !isPadRackDevice(device->pluginId) || index < 0 || index >= kPadCount)
        return "This Drum Grid is no longer in the project.";
    const auto path = args["path"].toString();
    if (!juce::File::isAbsolutePath(path) || !juce::File(path).existsAsFile())
        return "This file has moved or was deleted.";
    const juce::File file(path);
    if (!daw::audio::MagdaSamplerPlugin::readSampleChoice(file).valid)
        return "MAGDA cannot read " + file.getFileName() + ".";
    int position = 0;
    DeviceId old = INVALID_DEVICE_ID;
    bool sampler = false;
    if (const auto* pad = tracks.getPad(*grid, index)) {
        if (pad->lowNote != padNoteFor(index) || pad->highNote != padNoteFor(index))
            return "This pad shares its sound with other notes. Edit it from All devices.";
        for (size_t i = 0; i < pad->elements.size() && old == INVALID_DEVICE_ID; ++i) {
            if (!isDevice(pad->elements[i]))
                return "This pad plays a rack. Edit it from All devices.";
            const auto& voice = getDevice(pad->elements[i]);
            if (!voice.isInstrument)
                continue;
            old = voice.id;
            position = static_cast<int>(i);
            sampler = sampler_devices::isSampler(voice.pluginId);
        }
    }
    bool loaded = false;
    editPads(*grid, "Change Pad Sample", [&] {
        const auto chain = tracks.ensurePad(*grid, index);
        const auto base = TrackManager::padChainPath(*grid, chain);
        auto target = old;
        if (sampler) {
            // A voice still called after its file follows the new one.
            const auto zones = sampler_edits::zones(base.withDevice(old));
            auto* live = tracks.getDeviceInChainByPath(base.withDevice(old));
            if (live &&
                (zones.empty() ||
                 live->name == juce::File(zones.front().source).getFileNameWithoutExtension()))
                live->name = file.getFileNameWithoutExtension();
        } else {
            if (old != INVALID_DEVICE_ID)
                tracks.removeDeviceFromPad(*grid, chain, old);
            target = tracks.addDeviceToPad(
                *grid, chain, padSamplerDevice(path, padRootNote(tracks.getPad(*grid, index))),
                position);
        }
        loaded = sampler_edits::loadSample(base.withDevice(target), file);
    });
    return loaded ? juce::String() : juce::String("This pad could not take the sample.");
}
}  // namespace magda::ruin_pads

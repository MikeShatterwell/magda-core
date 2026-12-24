// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <juce_audio_formats/juce_audio_formats.h>

#include <map>

#include "../../api/remote_handlers.hpp"
#include "../../audio/plugins/MagdaSamplerPlugin.hpp"
#include "../../audio/sampling/SamplerModelEdits.hpp"
#include "../../core/DrumGridPads.hpp"
#include "../../core/PadCommands.hpp"
#include "../../core/SamplerDevices.hpp"
#include "../../core/TrackManager.hpp"
#include "RuinSettings.hpp"

namespace magda::ruin_pads {
inline std::optional<ChainNodePath> pathOf(const juce::var& json) {
    return remote::toChainNodePath(remote::devicePathFromJson(json));
}

/// Waveforms for the pads' files, kept until a file changes.
class Samples {
    struct Entry {
        juce::int64 stamp = -1, checked = 0;
        double seconds = 0;
        juce::Array<juce::var> peaks;
    };
    std::map<juce::String, Entry> entries;
    juce::AudioFormatManager formats;
    static constexpr int kBins = 240;

    void read(const juce::File& file, Entry& entry) {
        entry.seconds = 0;
        entry.peaks.clear();
        const std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
        if (!reader || reader->lengthInSamples <= 0 || reader->sampleRate <= 0)
            return;
        entry.seconds = static_cast<double>(reader->lengthInSamples) / reader->sampleRate;
        // A long file is sampled within each bin, so a kit never waits on a whole song.
        const auto span = juce::jlimit<juce::int64>(1, 4096, reader->lengthInSamples / kBins);
        for (int i = 0; i < kBins; ++i) {
            juce::Range<float> levels[2];
            reader->readMaxLevels(reader->lengthInSamples * i / kBins, span, levels,
                                  juce::jmin(2, static_cast<int>(reader->numChannels)));
            float peak = 0;
            for (const auto& level : levels)
                peak = juce::jmax(peak, std::abs(level.getStart()), std::abs(level.getEnd()));
            entry.peaks.add(juce::roundToInt(juce::jmin(1.f, peak) * 255));
        }
    }

    /// False when the file still has to be read and this pass is out of time.
    bool refresh(const juce::File& file, Entry& entry, juce::uint32 start) {
        const auto now = juce::Time::currentTimeMillis();
        if (now - entry.checked < 2000)
            return true;
        if (juce::Time::getMillisecondCounter() - start > 25)
            return false;
        entry.checked = now;
        const auto stamp =
            file.existsAsFile() ? file.getLastModificationTime().toMilliseconds() : 0;
        if (stamp != entry.stamp) {
            entry.stamp = stamp;
            read(file, entry);
        }
        return true;
    }

  public:
    Samples() {
        formats.registerBasicFormats();
    }

    /// Marks the Drum Grids and says what each pad plays. False while files are left to read.
    bool annotate(const juce::var& devices, const juce::var& pads) {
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
            return true;
        const auto start = juce::Time::getMillisecondCounter();
        bool complete = true;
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
                auto& entry = entries[file.getFullPathName()];
                complete &= refresh(file, entry, start);
                auto sample = ruin_settings::object();
                put(sample, "path", file.getFullPathName());
                put(sample, "file", file.getFileName());
                put(sample, "zones", static_cast<int>(zones.size()));
                put(sample, "missing", entry.stamp == 0);
                put(sample, "seconds", entry.seconds);
                put(sample, "peaks", entry.peaks);
                put(pad, "sample", sample);
                break;
            }
        }
        return complete;
    }
};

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

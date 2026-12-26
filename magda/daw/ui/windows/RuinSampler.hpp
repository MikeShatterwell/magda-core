// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../api/remote_handlers.hpp"
#include "../../audio/plugins/MagdaSamplerPlugin.hpp"
#include "../../audio/sampling/SamplerModelEdits.hpp"
#include "../../core/SamplerDevices.hpp"
#include "../../core/TrackManager.hpp"
#include "../../engine/AudioEngine.hpp"

namespace magda::ruin_sampler {
using Zone = daw::audio::SamplerZoneSettings;
inline juce::var encode(const Zone& z) {
    auto* v = new juce::DynamicObject();
    v->setProperty(
        "file",
        z.source.fromLastOccurrenceOf("/", false, false).fromLastOccurrenceOf("\\", false, false));
    v->setProperty("root", z.rootNote);
    v->setProperty("low", z.zones.keyLow);
    v->setProperty("high", z.zones.keyHigh);
    v->setProperty("soft", z.zones.velocityLow);
    v->setProperty("hard", z.zones.velocityHigh);
    v->setProperty("tune", z.tuneCents);
    v->setProperty("gain", z.gainDb);
    v->setProperty("loop", z.region.loop);
    v->setProperty("rr", z.zones.roundRobin);
    return juce::var(v);
}

inline std::optional<Zone> edited(Zone z, const juce::var& value) {
    for (auto field : {"root", "low", "high", "soft", "hard"})
        if (!value[field].isInt())
            return {};
    for (auto field : {"tune", "gain"})
        if (!(value[field].isInt() || value[field].isDouble()) ||
            !std::isfinite(double(value[field])))
            return {};
    if (!value["loop"].isBool() || !value["rr"].isBool())
        return {};
    z.rootNote = value["root"];
    z.zones.keyLow = value["low"];
    z.zones.keyHigh = value["high"];
    z.zones.velocityLow = value["soft"];
    z.zones.velocityHigh = value["hard"];
    z.tuneCents = float(value["tune"]);
    z.gainDb = float(value["gain"]);
    z.zones.roundRobin = value["rr"];
    z.region.loop = value["loop"];
    if (z.rootNote < 0 || z.rootNote > 127 || z.zones.keyLow < 0 || z.zones.keyHigh > 127 ||
        z.zones.keyLow > z.zones.keyHigh || z.zones.velocityLow < 1 || z.zones.velocityHigh > 127 ||
        z.zones.velocityLow > z.zones.velocityHigh || std::abs(z.tuneCents) > 1200 ||
        z.gainDb < -48 || z.gainDb > 12)
        return {};
    z.zones = z.zones.clamped();
    return z;
}

/// The sounds listed beside a monolith recording, as [name, start, end] in seconds.
inline juce::var slices(const juce::File& wav) {
    struct Listing {
        juce::Time changed;
        juce::var rows;
    };
    static std::map<juce::String, Listing> known;
    const auto file = wav.withFileExtension("json");
    const auto changed = file.getLastModificationTime();
    if (changed == juce::Time())
        return {};
    auto& listing = known[file.getFullPathName()];
    if (listing.changed != changed) {
        listing = {changed, {}};
        juce::Array<juce::var> rows;
        // Any sample may have an unrelated JSON file next to it.
        const auto map =
            file.getSize() < 4 << 20 ? juce::JSON::parse(file.loadFileAsString()) : juce::var();
        if (const auto* list = map["slices"].getArray())
            for (const auto& s : *list)
                if (double(s["end"]) > double(s["start"]))
                    rows.add(juce::Array<juce::var>{s["name"], s["start"], s["end"]});
        if (!rows.isEmpty())
            listing.rows = rows;
    }
    return listing.rows;
}
/// What the Monolith face needs, or nothing unless every zone plays one sliced recording.
inline juce::var monolith(const std::vector<Zone>& zones, float velocityStart) {
    if (zones.empty() || zones.front().source.isEmpty() ||
        !juce::File::isAbsolutePath(zones.front().source))
        return {};
    juce::Array<juce::var> spans;
    const juce::File wav(zones.front().source);
    const auto sounds = slices(wav);
    if (!sounds.isArray())
        return {};
    for (const auto& z : zones) {
        if (z.source != zones.front().source)
            return {};
        const double end = z.region.end > 0 ? z.region.end : double(sounds[sounds.size() - 1][2]);
        spans.add(juce::Array<juce::var>{z.zones.keyLow, z.rootNote, z.zones.velocityLow,
                                         z.zones.velocityHigh, z.region.start, end});
    }
    auto* v = new juce::DynamicObject();
    v->setProperty("wav", wav.getFullPathName());
    v->setProperty("name", wav.getFileNameWithoutExtension());
    v->setProperty("stamp", wav.getLastModificationTime().toMilliseconds());
    v->setProperty("scan", velocityStart);
    v->setProperty("slices", sounds);
    v->setProperty("zones", spans);
    return juce::var(v);
}
/// Where the sampler at @p device is in its recording, in seconds, or -1 when it is silent.
inline double position(const juce::var& device) {
    const auto path = remote::toChainNodePath(remote::devicePathFromJson(device));
    auto* engine = TrackManager::getInstance().getAudioEngine();
    if (!path || !engine)
        return -1;
    const auto live = engine->renderedDevice(*path);
    const auto* sampler = dynamic_cast<const daw::audio::MagdaSamplerPlugin*>(live.get());
    return sampler && sampler->getPlaybackZone() >= 0 ? sampler->getPlaybackPosition() : -1;
}

class Map {
    std::optional<ChainNodePath> current;
    std::vector<Zone> shown;
    static bool supported(const ChainNodePath& path) {
        auto* device = TrackManager::getInstance().getDeviceInChainByPath(path);
        return device && sampler_devices::isSampler(device->pluginId);
    }

  public:
    // Device rows are built once for every view. Mark the samplers while they are new.
    static void flag(const juce::var& devices) {
        if (auto* list = devices.getArray())
            for (auto& entry : *list) {
                auto path =
                    remote::toChainNodePath(remote::devicePathFromJson(entry["devicePath"]));
                if (!path || !supported(*path))
                    continue;
                auto& row = *entry.getDynamicObject();
                row.setProperty("sampler", true);
                const auto* device = TrackManager::getInstance().getDeviceInChainByPath(*path);
                const auto* scan =
                    device->findParameterByIndex(daw::audio::MagdaSamplerPlugin::kVelStart);
                const auto face =
                    monolith(sampler_edits::zones(*path), scan ? scan->currentValue : 0.0f);
                if (face.isObject())
                    row.setProperty("monolith", face);
            }
    }
    // The open sample map belongs to this view, so its zones go on a copy of the shared row.
    juce::var overlay(const juce::var& devices) {
        const auto* list = devices.getArray();
        for (int i = 0; current && list && i < list->size(); ++i) {
            const auto& entry = list->getReference(i);
            auto path = remote::toChainNodePath(remote::devicePathFromJson(entry["devicePath"]));
            if (current != path || !supported(*path))
                continue;
            shown = sampler_edits::zones(*path);
            juce::Array<juce::var> items;
            for (const auto& z : shown)
                items.add(encode(z));
            auto own = entry.clone();
            own.getDynamicObject()->setProperty("sampleMap", items);
            juce::Array<juce::var> rows(*list);
            rows.set(i, own);
            return rows;
        }
        current.reset();
        shown.clear();
        return devices;
    }
    bool apply(const juce::var& args) {
        const auto mode = args["mode"].toString();
        auto path = remote::toChainNodePath(remote::devicePathFromJson(args["devicePath"]));
        if (mode == "close") {
            current.reset();
            shown.clear();
            return true;
        }
        if (!path || !supported(*path))
            return false;
        if (mode == "open") {
            current = path;
            return true;
        }
        // The engine revision alone does not detect every source or marker edit.
        if (path != current || shown != sampler_edits::zones(*path))
            return false;
        if (mode == "blank")
            return sampler_edits::addEmptyZone(*path);
        if (mode == "add" && args["key"].isInt() && int(args["key"]) >= 0 &&
            int(args["key"]) < 128) {
            const auto file = args["path"].toString();
            return juce::File::isAbsolutePath(file) && juce::File(file).existsAsFile() &&
                   sampler_edits::addZone(*path, juce::File(file), args["key"]);
        }
        const int i = args["index"];
        if (!args["index"].isInt() || i < 0 || i >= static_cast<int>(shown.size()))
            return false;
        if (mode == "replace") {
            const auto file = args["path"].toString();
            return juce::File::isAbsolutePath(file) && juce::File(file).existsAsFile() &&
                   sampler_edits::setZoneSample(*path, i, juce::File(file));
        }
        if (mode == "remove")
            return sampler_edits::removeZone(*path, i);
        if (mode != "edit")
            return false;
        auto updated = edited(shown[static_cast<size_t>(i)], args["value"]);
        return updated && sampler_edits::updateZone(*path, i, *updated);
    }
};
}  // namespace magda::ruin_sampler

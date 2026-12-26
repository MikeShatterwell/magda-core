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

/// Slice maps are rounded to the microsecond, so equal times agree only this closely.
inline constexpr double kNear = 0.001;

/// What the JSON file beside a recording says about it.
struct Recording {
    juce::Time changed;
    /// [name, start, end, starred] of each sound, in seconds, or nothing for any other JSON file.
    juce::var sounds;
    juce::String name;
    double seconds = 0;
    int root = 60;
    bool hidden = false;
    /// How many performances of each sound there are.
    int takes = 1;
};
inline std::map<juce::String, Recording>& recordings() {
    static std::map<juce::String, Recording> known;
    return known;
}
inline const Recording& recording(const juce::File& wav) {
    const auto file = wav.withFileExtension("json");
    const auto changed = file.getLastModificationTime();
    auto& entry = recordings()[file.getFullPathName()];
    if (changed == juce::Time() || entry.changed != changed)
        entry = {};
    if (changed == juce::Time() || entry.changed == changed)
        return entry;
    entry.changed = changed;
    const auto map =
        file.getSize() < 4 << 20 ? juce::JSON::parse(file.loadFileAsString()) : juce::var();
    juce::Array<juce::var> rows;
    if (const auto* list = map["slices"].getArray())
        for (const auto& s : *list)
            if (double(s["end"]) > double(s["start"]))
                rows.add(juce::Array<juce::var>{s["name"], s["start"], s["end"], bool(s["star"])});
    if (rows.isEmpty())
        return entry;
    entry.sounds = rows;
    entry.name = map.getProperty("name", wav.getFileNameWithoutExtension()).toString();
    entry.seconds = map.getProperty("seconds", rows.getLast()[2]);
    entry.root = juce::jlimit(0, 127, int(map.getProperty("rootNote", 60)));
    entry.hidden = map["hidden"];
    while (entry.takes < daw::audio::kMostTakes &&
           daw::audio::recordingTake(wav.getFullPathName(), entry.takes + 1).existsAsFile())
        ++entry.takes;
    return entry;
}
/// What the Monolith face needs, or nothing unless every zone plays a sliced recording.
/// Several zones are a sound each. One zone holds every sound it runs through.
inline juce::var monolith(const std::vector<Zone>& zones, float velocityStart) {
    juce::Array<juce::var> spans, sounds, wavs;
    std::map<juce::String, int> index;
    for (const auto& z : zones) {
        if (z.source.isEmpty() || !juce::File::isAbsolutePath(z.source))
            return {};
        const juce::File wav(z.source);
        const auto& map = recording(wav);
        const auto* list = map.sounds.getArray();
        if (!list)
            return {};
        const auto [place, added] = index.try_emplace(z.source, wavs.size());
        if (added)
            wavs.add(juce::Array<juce::var>{wav.getFullPathName(),
                                            wav.getLastModificationTime().toMilliseconds(),
                                            map.name, map.takes});
        const double start = z.region.start;
        const double end = z.region.end > 0 ? z.region.end : double(list->getLast()[2]);
        spans.add(juce::Array<juce::var>{z.zones.keyLow, z.rootNote, z.zones.velocityLow,
                                         z.zones.velocityHigh, start, end});
        juce::var name, star = false;
        for (const auto& s : *list) {
            const double from = s[1], to = s[2];
            if (zones.size() == 1 && from < end - kNear && to > start + kNear)
                sounds.add(juce::Array<juce::var>{s[0], from, to, place->second, s[3]});
            else if (from <= start + kNear && to > start + kNear) {
                name = s[0];
                star = s[3];
            }
        }
        if (zones.size() > 1)
            sounds.add(juce::Array<juce::var>{name, start, end, place->second, star});
    }
    if (sounds.isEmpty())
        return {};
    auto* v = new juce::DynamicObject();
    v->setProperty("wavs", wavs);
    v->setProperty("scan", velocityStart);
    v->setProperty("slices", sounds);
    v->setProperty("zones", spans);
    return juce::var(v);
}
inline std::shared_ptr<daw::audio::MagdaSamplerPlugin> live(const juce::var& device) {
    const auto path = remote::toChainNodePath(remote::devicePathFromJson(device));
    auto* engine = TrackManager::getInstance().getAudioEngine();
    if (!path || !engine)
        return {};
    return std::dynamic_pointer_cast<daw::audio::MagdaSamplerPlugin>(engine->renderedDevice(*path));
}
/// Where the sampler at @p device is, as [seconds into its recording, zone, beats into its riff],
/// each below 0 when there is none.
inline juce::var position(const juce::var& device) {
    const auto sampler = live(device);
    if (!sampler)
        return -1;
    const int zone = sampler->getPlaybackZone();
    return juce::Array<juce::var>{zone < 0 ? -1.0 : sampler->getPlaybackPosition(), zone,
                                  sampler->riff().position()};
}
/// The riff in @p value, or null when it has none. Its notes are [start, length, key, velocity]
/// and, when struck softer or harder, an accent.
inline std::shared_ptr<const daw::audio::SamplerRiff> riff(const juce::var& value) {
    using Riff = daw::audio::SamplerRiff;
    const auto* rows = value["notes"].getArray();
    auto made = std::make_shared<Riff>();
    made->beats = value["beats"];
    if (!rows || rows->isEmpty() || rows->size() > Riff::kMaxNotes ||
        !(made->beats >= 1 && made->beats <= 256))
        return {};
    for (const auto& row : *rows) {
        const Riff::Note note{row[0], row[1], row[2], row[3], row.size() > 4 ? int(row[4]) : 0};
        if (!(note.start >= 0 && note.start < made->beats && note.length > 0 &&
              note.length <= made->beats) ||
            note.note < 0 || note.note > 127 || note.velocity < 1 || note.velocity > 127 ||
            std::abs(note.accent) > 64)
            return {};
        made->notes.push_back(note);
    }
    return made;
}
/// Keeps one riff looping on one sampler, also after the engine rebuilds it.
class Riffs {
    juce::var device;
    std::shared_ptr<const daw::audio::SamplerRiff> playing;

  public:
    void set(const juce::var& wanted) {
        auto next = wanted.isObject() ? riff(wanted) : nullptr;
        if (playing && (!next || wanted["devicePath"] != device))
            stop();
        if (!next)
            return;
        playing = std::move(next);
        device = wanted["devicePath"];
        if (const auto sampler = live(device))
            sampler->riff().set(playing, wanted["restart"]);
    }
    void stop() {
        if (const auto sampler = playing ? live(device) : nullptr)
            sampler->riff().set({}, false);
        playing = {};
        device = juce::var();
    }
    void refresh() {
        if (!playing)
            return;
        if (const auto sampler = live(device); sampler && sampler->riff().wanted() != playing)
            sampler->riff().set(playing, false);
    }
};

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
                const auto zones = sampler_edits::zones(*path);
                if (std::ranges::all_of(zones, [](const Zone& z) { return z.source.isEmpty(); }))
                    row.setProperty("empty", true);
                const auto face = monolith(zones, scan ? scan->currentValue : 0.0f);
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

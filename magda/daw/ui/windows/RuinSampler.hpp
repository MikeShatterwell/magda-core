// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../api/remote_handlers.hpp"
#include "../../audio/sampling/SamplerModelEdits.hpp"
#include "../../core/SamplerDevices.hpp"
#include "../../core/TrackManager.hpp"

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
                if (path && supported(*path))
                    entry.getDynamicObject()->setProperty("sampler", true);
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

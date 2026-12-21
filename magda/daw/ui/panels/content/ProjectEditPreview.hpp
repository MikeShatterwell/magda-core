// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "core/ClipManager.hpp"
#include "core/TrackManager.hpp"
#include "project/ProjectManager.hpp"
namespace magda::daw::ui {
inline juce::String describeProjectEdits(const juce::String& name, const juce::var& args) {
    juce::String body;
    std::set<int> tracks, clips;
    int changes = 0, removals = 0;
    auto describe = [&](juce::String method, const juce::var& params) {
        const auto& device = params["devicePath"];
        auto id = params.hasProperty("trackId") ? params["trackId"] : device["trackId"];
        auto cid = params["clipId"];
        auto* clip =
            cid.isInt() || cid.isInt64() ? ClipManager::getInstance().getClip((int)cid) : nullptr;
        if (clip && id.isVoid())
            id = clip->trackId;
        auto* t =
            id.isInt() || id.isInt64() ? TrackManager::getInstance().getTrack((int)id) : nullptr;
        const bool destructive =
            method.containsIgnoreCase("delete") || method.containsIgnoreCase("remove") ||
            method.containsIgnoreCase("clear") || method.containsIgnoreCase("replace");
        if (destructive)
            ++removals;
        body << "\n" << ++changes << ".  " << (destructive ? "[REMOVE / REPLACE]  " : "") << method;
        if (t) {
            tracks.insert(t->id);
            body << "    /    " << t->name;
        }
        if (clip) {
            clips.insert(clip->id);
            body << "    /    " << clip->name << "  (" << (int)clip->midiNotes.size() << " notes)";
        }
        auto did = device["topLevelDeviceId"];
        auto* slot = t && (did.isInt() || did.isInt64()) && device["steps"].size() == 0
                         ? TrackManager::getInstance().getDevice(t->id, (int)did)
                         : nullptr;
        auto* parameter = slot && params.hasProperty("parameterIndex")
                              ? slot->findParameterByIndex((int)params["parameterIndex"])
                              : nullptr;
        if (slot)
            body << "    /    " << slot->name;
        if (parameter)
            body << "    /    " << parameter->name;
        body << "\n";
        if (auto* obj = params.getDynamicObject())
            for (auto& item : obj->getProperties()) {
                auto key = item.name.toString();
                auto proposed = juce::JSON::toString(item.value, true);
                juce::var before;
                if (t && method == "tracks.update") {
                    if (key == "name")
                        before = t->name;
                    if (key == "volume")
                        before = t->volume;
                    if (key == "pan")
                        before = t->pan;
                    if (key == "muted")
                        before = t->muted;
                    if (key == "soloed")
                        before = t->soloed;
                    if (key == "recordArmed")
                        before = t->recordArmed;
                }
                if (clip && method == "clips.update") {
                    if (key == "name")
                        before = clip->name;
                    if (key == "enabled")
                        before = clip->enabled;
                }
                if (parameter && method == "devices.setParameter" && key == "value")
                    before = parameter->currentValue;
                if (method == "project.setTempo" && key == "tempo")
                    before = ProjectManager::getInstance().getCurrentProjectInfo().tempo;
                body << "      " << key << "    ";
                if (!before.isVoid())
                    body << juce::JSON::toString(before, true) << "   ->   ";
                if (item.value.isArray())
                    body << "[" << item.value.size() << " items]  ";
                body << proposed << "\n";
            }
    };
    if (name == "batch.apply" && args["steps"].isArray()) {
        for (auto& step : *args["steps"].getArray())
            describe(step["method"].toString(), step["params"]);
    } else
        describe(name, args);
    return juce::String(changes) + " proposed actions   /   " + juce::String((int)tracks.size()) +
           " existing tracks   /   " + juce::String((int)clips.size()) + " existing clips   /   " +
           juce::String(removals) +
           " removal or replacement actions\nCurrent values come from the project before this "
           "request. $ref points to an earlier step.\n" +
           body;
}
}  // namespace magda::daw::ui

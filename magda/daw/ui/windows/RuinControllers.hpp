// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../core/controllers/BindingRegistry.hpp"
#include "../../core/controllers/ControllerProfileRegistry.hpp"
#include "../../core/controllers/ControllerRegistry.hpp"
#include "../../scripting_app.hpp"
#include "RuinSettings.hpp"

namespace magda::ruin_controllers {
using namespace ruin_settings;
namespace scripts = scripting_app;
inline Value ports(const juce::Array<juce::MidiDeviceInfo>& devices) {
    juce::Array<Value> items;
    auto none = object();
    put(none, "name", "Unassigned");
    put(none, "id", "");
    items.add(none);
    for (const auto& port : devices) {
        auto item = object();
        put(item, "name", port.name);
        put(item, "id", port.identifier);
        items.add(item);
    }
    return items;
}
inline Value list() {
    auto data = object();
    put(data, "kind", "controllers");
    put(data, "inputs", ports(juce::MidiInput::getAvailableDevices()));
    put(data, "outputs", ports(juce::MidiOutput::getAvailableDevices()));
    auto& bindings = BindingRegistry::getInstance();
    auto project = bindings.bindings(BindingScope::Project);
    juce::Array<Value> connected, profiles, active, available;
    for (auto& c : ControllerRegistry::getInstance().all()) {
        auto v = object();
        put(v, "id", c.id.toString());
        put(v, "name", c.name);
        put(v, "detail", c.profileId);
        put(v, "input", c.inputPort);
        put(v, "output", c.outputPort);
        put(v, "enabled", bindings.hasAnyBindingForController(c.id));
        put(v, "project", std::ranges::any_of(project, [&](const auto& b) {
                return b.source.controllerId == c.id;
            }));
        connected.add(v);
    }
    for (auto& p : ControllerProfileRegistry::getInstance().all()) {
        auto v = object();
        put(v, "id", p.id);
        put(v, "name", (p.vendor + "  " + p.name).trim());
        put(v, "detail",
            String(int(p.controls.size())) + " controls   /   " +
                String(int(p.defaultBindings.size())) + " bindings");
        profiles.add(v);
    }
    for (bool enabled : {true, false}) {
        for (auto& f : enabled ? scripts::enumerateLuaScripts()
                               : scripts::enumerateAvailableFactoryLuaScripts()) {
            const auto name = f.getFileName();
            const auto assignment = scripts::luaScriptPorts(name);
            auto v = object();
            put(v, "id", name);
            put(v, "name", name);
            put(v, "detail",
                scripts::isFactoryLuaScript(f) ? "Bundled Lua script" : "User Lua script");
            put(v, "factory", scripts::isFactoryLuaScript(f));
            put(v, "active", scripts::activeLuaScriptName() == name);
            put(v, "modified", f.getLastModificationTime().toMilliseconds());
            put(v, "size", f.getSize());
            put(v, "input", assignment.dawInputPort);
            put(v, "output", assignment.midiOutputPort);
            (enabled ? active : available).add(v);
        }
    }
    put(data, "controllers", connected);
    put(data, "profiles", profiles);
    put(data, "scripts", active);
    put(data, "factory", available);
    return data;
}
inline bool known(const Value& ports, const String& id) {
    if (auto* items = ports.getArray())
        for (auto& p : *items)
            if (p["id"].toString() == id)
                return true;
    return false;
}
inline bool apply(const Value& data, const Value& args) {
    const auto mode = args["mode"].toString(), section = args["section"].toString();
    const auto id = args["id"].toString();
    auto& cfg = Config::getInstance();
    auto& registry = ControllerRegistry::getInstance();
    auto& bindings = BindingRegistry::getInstance();
    auto& profiles = ControllerProfileRegistry::getInstance();
    if (section != "controllers" && section != "profiles" && section != "scripts" &&
        section != "factory")
        return false;
    auto* entries = data[juce::Identifier(section)].getArray();
    if (!entries || id.isEmpty())
        return false;
    auto it =
        std::ranges::find_if(*entries, [&](const Value& v) { return v["id"].toString() == id; });
    if (it == entries->end())
        return false;
    const auto& entry = *it;
    const auto in = args["input"].toString(), out = args["output"].toString();
    if (mode == "assign" && (!known(data["inputs"], in) || !known(data["outputs"], out)))
        return false;
    if (section == "scripts" || section == "factory") {
        if (section == "scripts" && mode == "assign") {
            scripts::setLuaScriptPorts(id, {out, in});
            return true;
        }
        if (section == "scripts" && mode == "stop" && entry["active"]) {
            scripts::unloadLuaScript();
            return true;
        }
        if (section == "scripts" && mode == "load") {
            for (auto& f : scripts::enumerateLuaScripts())
                if (f.getFileName() == id)
                    return scripts::loadLuaScript(f);
            return false;
        }
        if ((section == "factory" && mode == "add") ||
            (section == "scripts" && mode == "remove" && entry["factory"])) {
            auto names = cfg.getEnabledFactoryLuaScripts();
            std::erase(names, id.toStdString());
            if (mode == "add")
                names.push_back(id.toStdString());
            else if (entry["active"])
                scripts::unloadLuaScript();
            cfg.setEnabledFactoryLuaScripts(std::move(names));
            cfg.save();
            return true;
        }
        return false;
    }
    if (section == "profiles" && mode == "add") {
        auto profile = profiles.findById(id);
        if (!profile)
            return false;
        auto created = materialiseControllerFromProfile(*profile, {}, {});
        registry.add(created.controller);
        for (const auto& binding : created.bindings)
            bindings.add(BindingScope::Global, binding);
    } else if (section == "controllers") {
        auto current = registry.find(juce::Uuid(id));
        if (!current)
            return false;
        if (mode == "assign") {
            for (auto& other : registry.all())
                if (other.id != current->id && in.isNotEmpty() && in == other.inputPort)
                    return false;
            current->inputPort = in;
            current->outputPort = out;
            current->inputPortName.clear();
            for (auto& port : juce::MidiInput::getAvailableDevices())
                if (port.identifier == in)
                    current->inputPortName = port.name;
            registry.update(*current);
        } else if ((mode == "remove" || mode == "disable") && !entry["project"]) {
            bindings.removeAllForController(BindingScope::Global, current->id);
            if (mode == "remove")
                registry.remove(current->id);
        } else if (mode == "enable" && !entry["enabled"]) {
            auto profile = profiles.findById(current->profileId);
            if (!profile)
                return false;
            auto created = materialiseControllerFromProfile(
                *profile, current->inputPort, current->outputPort, current->inputPortName);
            if (created.bindings.empty())
                return false;
            for (auto& b : created.bindings) {
                b.source.controllerId = current->id;
                bindings.add(BindingScope::Global, b);
            }
        } else
            return false;
    } else
        return false;
    cfg.setControllers(registry.saveToConfig());
    cfg.setGlobalBindings(bindings.saveGlobal());
    cfg.save();
    return true;
}

class Session {
    int version = 0;
    String shown;
    static String snapshot(const Value& state) {
        return juce::JSON::toString(state, true) + "\n" +
               juce::JSON::toString(BindingRegistry::getInstance().saveGlobal(), true);
    }

  public:
    Value handle(const Value& args) {
        const auto mode = args["mode"].toString();
        if (mode == "open")
            ControllerProfileRegistry::getInstance().load();
        auto state = list();
        String status;
        if (mode == "folder") {
            if (args["scripts"])
                scripts::revealLuaScriptsFolder();
            else
                ControllerProfileRegistry::userControllersDirectory().revealToUser();
        } else if (mode != "open") {
            if (int(args["version"]) != version || snapshot(state) != shown)
                status = "MIDI configuration changed. Check the current assignments.";
            else {
                status = apply(state, args) ? "Updated."
                                            : "Unable to apply. Check port conflicts, bindings and "
                                              "script availability.";
                state = list();
            }
        }
        shown = snapshot(state);
        put(state, "status", status);
        put(state, "version", ++version);
        return state;
    }
};
}  // namespace magda::ruin_controllers

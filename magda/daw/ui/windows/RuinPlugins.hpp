// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../core/Config.hpp"
#include "../../engine/PluginService.hpp"
#include "RuinSettings.hpp"

namespace magda::ruin_plugins {
using namespace ruin_settings;
struct Scan : std::enable_shared_from_this<Scan> {
    String text;
    int run = 0, percent = -1;
    bool own = false, stopping = false;
    void complete(int id, bool ok, int total, int failures) {
        if (id != run)
            return;
        text = stopping ? "Scan stopped" : ok ? "Scan finished" : "Scan failed";
        text += "    /    " + String(total) + " known    /    " + String(failures) + " failed";
        own = stopping = false;
        percent = -1;
    }
    void request(const Value& args) {
        auto& service = PluginService::getInstance();
        auto mode = args["mode"].toString();
        if (mode == "stop" && own && args["run"].isInt() && int(args["run"]) == run) {
            stopping = true;
            text = "Stopping scan";
            service.abortScan();
            if (!service.isScanRunning())
                complete(run, false, service.knownList() ? service.knownList()->getNumTypes() : 0,
                         0);
            return;
        }
        if (mode == "open" || !args["confirm"].isBool() || !bool(args["confirm"]) ||
            service.isScanRunning() || !service.knownList() || !service.formats())
            return;
        if (mode == "restore") {
            auto list = service.excludedPlugins();
            auto it = std::find_if(list.begin(), list.end(), [&](const auto& e) {
                return e.path == args["path"].toString() &&
                       e.timestamp == args["timestamp"].toString() &&
                       e.reason == args["reason"].toString();
            });
            if (it == list.end()) {
                text = "The exclusions changed. Review the refreshed list.";
                return;
            }
            list.erase(it);
            service.setExcludedPlugins(list);
            text = "Exclusion removed. Scan new to retry.";
            return;
        }
        if (mode != "new" && mode != "all")
            return;
        own = true;
        stopping = false;
        text = "Discovering plug-ins";
        percent = -1;
        const int id = ++run;
        auto weak = weak_from_this();
        if (mode == "new") {
            service.detectNewPlugins(
                [weak, id](PluginScanPhase phase, const String& file) {
                    if (auto self = weak.lock(); self && self->run == id && !self->stopping &&
                                                 phase == PluginScanPhase::Scanning)
                        self->text =
                            "Scanning    /    " + file.fromLastOccurrenceOf("\\", false, false)
                                                      .fromLastOccurrenceOf("/", false, false);
                },
                [weak, id](bool ok, int added, int total, const juce::StringArray& failed) {
                    if (auto self = weak.lock(); self && self->run == id) {
                        self->complete(id, ok, total, failed.size());
                        if (ok)
                            self->text += "    /    " + String(added) + " new";
                    }
                });
        } else {
            service.setScanCompletionCallback(
                [weak, id](bool ok, int total, const juce::StringArray& failed) {
                    if (auto self = weak.lock())
                        self->complete(id, ok, total, failed.size());
                });
            service.startScan([weak, id](float progress, const String& file) {
                if (auto self = weak.lock(); self && self->run == id && !self->stopping) {
                    self->percent = juce::jlimit(0, 100, juce::roundToInt(progress * 100));
                    self->text = "Scanning    /    " + file.fromLastOccurrenceOf("\\", false, false)
                                                           .fromLastOccurrenceOf("/", false, false);
                }
            });
        }
    }
    Value snapshot(bool details) {
        auto& service = PluginService::getInstance();
        const bool busy = service.isScanRunning();
        if (!busy && own)
            complete(run, false, service.knownList() ? service.knownList()->getNumTypes() : 0, 0);
        auto v = object();
        put(v, "kind", "plugins");
        put(v, "running", busy);
        put(v, "run", run);
        put(v, "canStop", own && !stopping);
        put(v, "percent", percent);
        put(v, "text", busy && !own ? "Another plug-in scan is in progress" : text);
        put(v, "count", service.knownList() ? service.knownList()->getNumTypes() : 0);
        if (details) {
            juce::Array<Value> list, paths;
            for (const auto& item : service.excludedPlugins()) {
                auto row = object();
                put(row, "path", item.path);
                put(row, "reason", item.reason);
                put(row, "timestamp", item.timestamp);
                list.add(row);
            }
            for (const auto& path : service.systemSearchPaths())
                paths.add(String(path));
            for (const auto& path : Config::getInstance().getCustomPluginPaths())
                paths.add(String(path));
            put(v, "entries", list);
            put(v, "paths", paths);
        }
        return v;
    }
};
}  // namespace magda::ruin_plugins

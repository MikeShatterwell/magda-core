// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <functional>

#include "../../engine/PluginIsolation.hpp"
#include "RuinPads.hpp"
#include "RuinSettings.hpp"

namespace magda::ruin_isolation {
using Report = isolation::Report;
using State = Report::State;
// The engine owns the workers; the application points this at it. Unset, nothing is reported.
inline std::function<Report(const ChainNodePath&)> read;

// One row for each hosted device whose worker is not running normally.
inline juce::var rows(const juce::var& devices) {
    juce::Array<juce::var> out;
    const auto* list = devices.getArray();
    if (!read || !list)
        return out;
    for (const auto& device : *list) {
        const auto path = device["format"].toString() == "internal"
                              ? std::nullopt
                              : ruin_pads::pathOf(device["devicePath"]);
        const auto report = path ? read(*path) : Report{};
        if (report.state == State::running)
            continue;
        auto row = ruin_settings::object();
        ruin_settings::put(row, "devicePath", device["devicePath"]);
        ruin_settings::put(row, "label",
                           report.state == State::behind
                               ? juce::String(report.lateBlocks) + " blocks late"
                               : juce::String(report.state == State::refused ? "Layout refused"
                                                                             : "Process stopped"));
        out.add(row);
    }
    return out;
}
}  // namespace magda::ruin_isolation

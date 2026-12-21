// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <thread>

#include "../../../agents/gain_staging_agent.hpp"
#include "../../core/GainStagingManager.hpp"
#include "../../core/TrackManager.hpp"
#include "RuinSettings.hpp"

namespace magda::ruin_gain {
using namespace ruin_settings;
using Snapshot = GainStagingManager::DeviceSnapshot;
struct Proposal {
    std::atomic<bool> ready{false};
    GainStagingAgent::Result result;
};

// Windows share one pass, but never borrow one another's selected track.
// A closed sheet can keep collecting. Only a reviewed pass can write gains.
struct Pass {
    TrackId track = INVALID_TRACK_ID;
    uint64_t serial = 0, revision = 0;
    int version = 0;
    std::vector<Snapshot> capture;
    std::vector<std::pair<ChainNodePath, float>> moves;
    std::shared_ptr<Proposal> pending;
    std::vector<String> reasons;
    String note;
    bool active = false, ai = false;

    bool owns() const {
        auto& m = GainStagingManager::getInstance();
        return active && serial == m.passSerial() && m.getActiveTrack() == track;
    }
    void clear(String message) {
        if (owns())
            GainStagingManager::getInstance().reset();
        active = false;
        pending.reset();
        moves.clear();
        capture.clear();
        reasons.clear();
        note = message;
        ++version;
    }
    void suggest() {
        std::vector<GainStagingAgent::DeviceLevel> levels;
        for (const auto& d : capture) {
            GainStagingAgent::DeviceLevel level;
            level.name = d.name.toStdString();
            level.pluginId = d.pluginId.toStdString();
            level.isInstrument = d.isInstrument;
            level.capturedPeakDb = d.capturedPeakDb;
            level.currentGainDb = d.currentGainDb;
            level.suggestedGainDb = d.suggestedGainDb;
            for (const auto& p : d.params)
                level.params.push_back(
                    {p.name.toStdString(), double(p.value), p.unit.toStdString()});
            levels.push_back(std::move(level));
        }
        pending = std::make_shared<Proposal>();
        const auto target = GainStagingManager::getInstance().getTargetDb();
        std::thread([job = pending, target, levels = std::move(levels)] {
            try {
                job->result = GainStagingAgent().generate(target, levels);
            } catch (...) {
                job->result.hasError = true;
            }
            job->ready = true;
        }).detach();
    }
    void poll(uint64_t rev) {
        if (!active)
            return;
        if (!owns() || revision != rev)
            return clear("Project changed. Capture again before applying a trim.");
        if (!pending || !pending->ready)
            return;
        auto job = std::move(pending);
        auto& result = job->result;
        if (result.hasError || result.decisions.empty())
            return clear("No agent proposal. " + String(result.error).substring(0, 200));
        std::set<int> seen;
        for (const auto& decision : result.decisions) {
            const int i = decision.index;
            if (i < 0 || size_t(i) >= capture.size() || !seen.insert(i).second ||
                !std::isfinite(decision.newGainDb))
                return clear("Invalid proposal. No trims were changed.");
            const auto& d = capture[size_t(i)];
            if (d.capturedPeakDb <= kGainStageSilenceDb)
                continue;
            moves.emplace_back(
                d.path, juce::jlimit(kGainStageMinGainDb, kGainStageMaxGainDb, decision.newGainDb));
            reasons[size_t(i)] = String(decision.reason);
        }
        if (moves.empty())
            return clear("No measured devices to adjust.");
        note = String(result.summary);
        ++version;
    }
    void request(const Value& args, uint64_t rev, bool fresh) {
        auto& m = GainStagingManager::getInstance();
        poll(rev);
        const String mode = args["mode"].toString();
        if (!args["version"].isInt() || int(args["version"]) != version)
            return;
        if (mode == "discard" && active)
            return clear("Pass discarded. No trims changed.");
        if (!fresh || !args["track"].isInt())
            return;
        const TrackId id = int(args["track"]);
        if (mode == "start" && !active && !m.isCollecting()) {
            const auto target = float(args["target"]);
            if (!TrackManager::getInstance().getTrack(id) || !std::isfinite(target) ||
                target < -36 || target > 0 ||
                !(args["target"].isDouble() || args["target"].isInt()))
                return;
            track = id;
            m.setTargetDb(target);
            m.startCollection(id);
            ai = bool(args["ai"]);
            active = true;
            revision = rev;
            serial = m.passSerial();
            note.clear();
            ++version;
            bool any = false;
            m.visitCapture([&](auto&, auto&) { any = true; });
            if (!any)
                clear("Add a device to this track before measuring.");
            return;
        }
        if (!owns() || track != id || pending)
            return;
        if (mode == "review" && m.isCollecting() && (!ai || bool(args["send"]))) {
            capture = m.finishCaptureForAi();
            reasons.resize(capture.size());
            ++version;
            for (const auto& d : capture)
                if (d.capturedPeakDb > kGainStageSilenceDb && std::isfinite(d.suggestedGainDb))
                    moves.emplace_back(d.path, d.suggestedGainDb);
            if (moves.empty())
                return clear("No signal captured. Play the loudest passage and try again.");
            if (ai) {
                moves.clear();
                suggest();
            }
        } else if (mode == "apply" && !m.isCollecting() && !moves.empty()) {
            for (const auto& d : capture)
                if (!m.stillMatches(d))
                    return clear("The device chain changed. Capture again.");
            m.applyAiMoves(moves);
            clear("Pass complete. Changed trims share one undo step.");
        }
    }

    Value status(TrackId selected) const {
        auto& m = GainStagingManager::getInstance();
        auto data = object();
        auto id = active ? track : selected;
        const auto* t = TrackManager::getInstance().getTrack(id);
        put(data, "kind", "gains");
        put(data, "track", int(id));
        put(data, "name", t ? t->name : String());
        put(data, "version", version);
        put(data, "target", m.getTargetDb());
        put(data, "note", note);
        put(data, "ai", ai);
        put(data, "phase",
            !active            ? (m.isCollecting() ? "busy" : "idle")
            : pending          ? "thinking"
            : m.isCollecting() ? "capture"
                               : "review");
        juce::Array<Value> rows;
        if (owns() && m.isCollecting()) {
            m.visitCapture([&](const auto& path, const auto& info) {
                if (const auto* d = TrackManager::getInstance().getDeviceInChainByPath(path)) {
                    auto row = object();
                    put(row, "name", d->name);
                    put(row, "peak", info.capturedPeakDb);
                    rows.add(row);
                }
            });
        } else if (active) {
            for (size_t i = 0; i < capture.size(); ++i) {
                const auto& d = capture[i];
                auto row = object();
                put(row, "name", d.name);
                put(row, "peak", d.capturedPeakDb);
                put(row, "gain", d.currentGainDb);
                put(row, "reason", reasons[i]);
                for (const auto& [path, gain] : moves)
                    if (path == d.path)
                        put(row, "proposal", gain);
                rows.add(row);
            }
        }
        put(data, "entries", rows);
        return data;
    }
};
}  // namespace magda::ruin_gain

// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <deque>
#include <functional>
#include <map>
#include <set>
#include <utility>

#include "remote_api.hpp"

namespace magda::remote {

// Owned and pumped by the studio bar. Only the message thread sees this hook.
// Headless hosts, synchronous callers and other transports keep normal dispatch.
class LiveEdits {
  public:
    using Clock = std::chrono::steady_clock;
    using Job = std::function<void(std::optional<Error>)>;
    struct Edit {
        juce::String method, client;
        juce::var input;
        std::optional<Clock::time_point> deadline;
        Job finish;
        bool announced = false;
    };
    enum class Mode { running, paused, stopped, conflict };

    static inline thread_local LiveEdits* active = nullptr;
    // True while the engine writes back what a plugin reported (a finished load, a read
    // state): the notification is not the player editing, even when an agent's edit caused it.
    static inline thread_local bool engineWriteback = false;
    Mode mode = Mode::running;
    std::optional<int> highlight;
    std::set<int> targetTracks, targetClips;
    juce::String client, operation;
    bool refused = false;
    void clearTargets() {
        highlight.reset();
        targetTracks.clear();
        targetClips.clear();
        client.clear();
        operation.clear();
        refused = false;
    }
    std::set<int> protectedTracks;
    juce::String activity;
    Clock::time_point showUntil{};
    bool applying = false;
    std::function<void()> wake;
    bool cooperative = false;
    std::function<void()> refresh;
    std::map<const void*, std::set<int>> editing;
    std::function<void(const juce::var&)> localWrite;
    std::uint64_t commits = 0;

    void control(const juce::String& command) {
        if (command == "stop")
            stop();
        else if (command == "allow" && blocked())
            unlock();
        else if (command == "resume" && mode == Mode::paused)
            mode = Mode::running;
        else if (command == "pause" && mode == Mode::running) {
            mode = Mode::paused;
            if (cooperative) {
                auto waiting = std::exchange(pending, {});
                for (auto& edit : waiting)
                    edit.finish(Error{ErrorCode::Cancelled, "Live edits paused by the player"});
            }
        }
        if (refresh)
            refresh();
    }

    void enqueue(Edit edit) {
        if (cooperative && (mode == Mode::paused || pending.size() >= 16))
            edit.finish(
                Error{ErrorCode::Cancelled, mode == Mode::paused
                                                ? "Live edits paused by the player"
                                                : "Live edit queue is full. Refresh and retry."});
        else if (blocked())
            edit.finish(cancelled());
        else {
            pending.push_back(std::move(edit));
            if (wake)
                wake();
        }
    }

    bool visible() const {
        return mode != Mode::running || !pending.empty() || Clock::now() < showUntil;
    }

    bool accept(const std::set<int>& tracks) {
        targetTracks = tracks;
        highlight = tracks.size() == 1 ? std::optional<int>(*tracks.begin()) : std::nullopt;
        for (auto id : tracks) {
            if (protectedTracks.contains(id))
                return false;
            if (cooperative)
                for (const auto& owner : editing)
                    if (owner.second.contains(id))
                        return false;
        }
        return true;
    }

    void touched(int track) {
        if (!applying && !engineWriteback && visible())
            protectedTracks.insert(track);
    }

    bool blocked() const {
        return mode == Mode::stopped || mode == Mode::conflict;
    }

    void stop(Mode reason = Mode::stopped) {
        mode = reason;
        clearTargets();
        auto waiting = std::exchange(pending, {});
        for (auto& edit : waiting)
            edit.finish(cancelled());
    }

    void unlock() {
        clearTargets();
        protectedTracks.clear();
        activity.clear();
        showUntil = {};
        mode = Mode::running;
    }

    // Never leave a transaction open across a timer tick. In particular, an
    // interactive drag can own the undo manager for many consecutive frames.
    template <typename Describe> void tick(bool busy, Describe describe) {
        if (applying)
            return;
        if (!visible()) {
            clearTargets();
            protectedTracks.clear();
            activity.clear();
        }
        if (pending.empty())
            return;
        auto& front = pending.front();
        const bool expired = front.deadline && Clock::now() >= *front.deadline;
        if (!expired && (mode == Mode::paused || busy)) {
            if (cooperative) {
                auto edit = std::move(front);
                pending.pop_front();
                edit.finish(Error{ErrorCode::Conflict,
                                  "A local transaction is in progress. Refresh and retry."});
            }
            return;
        }
        if (!expired) {
            const bool slow =
                front.method == "devices.add" || front.method == "devices.applyPreset" ||
                front.method == "project.open" || front.method == "tracks.applyPreset";
            showUntil = Clock::now() + std::chrono::seconds(slow ? 30 : 6);
            if (!describe(front)) {
                if (cooperative) {
                    // Refuse just this edit. A collision must not stall other
                    // clients or cancel unrelated tracks behind it.
                    auto edit = std::move(front);
                    pending.pop_front();
                    refused = true;
                    activity = "Protected local edit   /   " + activity;
                    edit.finish(Error{ErrorCode::Conflict,
                                      "Local edit on this track. Refresh before continuing."});
                } else {
                    stop(Mode::conflict);
                }
                return;
            }
            // Give the strip a paint pass before entering a hosted plugin.
            // Resolve the target again on the next tick in case the player edited it.
            if (slow && !front.announced) {
                front.announced = true;
                return;
            }
        }
        auto edit = std::move(front);
        pending.pop_front();
        if (expired && mode == Mode::paused) {
            edit.finish(Error{ErrorCode::Cancelled, "Live edits paused before execution"});
            return;
        }
        // Expired calls still go through the service's cache/deadline checks.
        const juce::ScopedValueSetter<bool> guard(applying, true);
        edit.finish(std::nullopt);
    }

  private:
    std::deque<Edit> pending;
    Error cancelled() const {
        if (mode == Mode::conflict)
            return {ErrorCode::Conflict, "Local edits on this track. Refresh before continuing."};
        return {ErrorCode::Cancelled, "Live edits stopped by the player"};
    }
};
}  // namespace magda::remote

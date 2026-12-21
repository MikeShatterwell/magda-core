// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <juce_core/juce_core.h>

#include "../../project/ProjectFileStamp.hpp"

namespace magda::ruin_song {
// UI-thread projection of the existing OST Maker handoff. The project owner
// validates the sidecar path and reads it once for both views.
struct Scope {
    juce::File file;
    juce::String title, detail;
    int generation = 0, focus = 0, track = -1;
    double first = 0, last = 0;
    void set(const juce::File& project, const juce::String& name, const juce::String& hint,
             int target = -1) {
        file = project;
        title = name.substring(0, 128);
        detail = hint.substring(0, 2048);
        track = target;
        first = last = 0;
        ++generation;
        ++focus;
    }
    void select(const juce::File& project, double start, double end, const juce::String& section,
                bool song) {
        if (file != project || !(start >= 0. && end > start && end < 10000000.))
            return;
        first = start;
        last = end;
        if (song) {
            title = "SONG  /  " + section.substring(0, 45);
            detail = "Track instruments, effects and mix apply across all sections. Notes belong "
                     "to a clip. Automation follows its lane and time range. The master affects "
                     "the whole song.";
        }
        ++focus;
    }
    juce::var snapshot(const juce::File& project) const {
        if (project == juce::File{} || file != project || title.isEmpty())
            return {};
        auto* data = new juce::DynamicObject();
        data->setProperty("title", title);
        data->setProperty("detail", detail);
        data->setProperty("first", first);
        data->setProperty("last", last);
        data->setProperty("track", track);
        data->setProperty("generation", generation);
        data->setProperty("focus", focus);
        return juce::var(data);
    }
};
inline Scope current;

// Keep pending disk updates separate from the agent edits already in memory.
// Only an explicit Reload can replace a clean song.
struct DiskWatch {
    juce::File file;
    ProjectFileStamp baseline, seen;
    int generation = 0;
    void reset(const juce::File& path) {
        file = path;
        baseline = seen = path == juce::File{} ? ProjectFileStamp{} : ProjectFileStamp::read(path);
        ++generation;
    }
    bool changed() const {
        return file != juce::File{} && seen != baseline;
    }
    void observe(int ticket, ProjectFileStamp stamp) {
        if (ticket == generation && stamp != seen) {
            seen = stamp;
            ++generation;
        }
    }
};
inline DiskWatch disk;
}  // namespace magda::ruin_song

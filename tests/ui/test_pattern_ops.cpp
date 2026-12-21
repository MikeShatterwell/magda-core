// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

// The channel rack's pattern and step arithmetic: pure functions over ClipInfo.

#include <catch2/catch_test_macros.hpp>
#include <juce_gui_basics/juce_gui_basics.h>
#include "magda/daw/ui/panels/content/PerformanceTools.hpp"

#include "magda/daw/ui/panels/content/PatternOps.hpp"

using magda::ClipInfo;
namespace ops = magda::pattern_ops;

namespace {

ClipInfo midiClip(magda::ClipId id, double startBeat, double lengthBeats, int linkGroup = 0,
                  const juce::String& name = {}) {
    ClipInfo clip;
    clip.id = id;
    clip.trackId = 1;
    clip.name = name;
    clip.setMidiContent();
    clip.placement.startBeat = startBeat;
    clip.placement.lengthBeats = lengthBeats;
    clip.linkGroupId = linkGroup;
    return clip;
}

void addNote(ClipInfo& clip, double startBeat, int noteNumber) {
    magda::MidiNote note;
    note.startBeat = startBeat;
    note.noteNumber = noteNumber;
    note.lengthBeats = ops::kStepBeats;
    clip.midiNotes.push_back(note);
}

}  // namespace

TEST_CASE("Patterns group ghost clips and count their stamps", "[pattern_ops]") {
    const std::vector<ClipInfo> clips = {
        midiClip(3, 8.0, 4.0, 7, "Beat"),
        midiClip(1, 0.0, 4.0, 7, "Beat"),
        midiClip(2, 4.0, 4.0, 0, "Fill"),
        midiClip(4, 12.0, 4.0, 7, "Beat"),
    };
    const auto patterns = ops::listPatterns(clips);
    REQUIRE(patterns.size() == 2);
    // The earliest clip of the group stands for the pattern.
    CHECK(patterns[0].clipId == 1);
    CHECK(patterns[0].instances == 3);
    CHECK(patterns[1].clipId == 2);
    CHECK(patterns[1].instances == 1);
}

TEST_CASE("Audio clips are not patterns", "[pattern_ops]") {
    ClipInfo audio;
    audio.id = 9;
    audio.content = magda::AudioClipModel{};
    CHECK(ops::listPatterns({audio}).empty());
}

TEST_CASE("A row shows at least a bar of steps", "[pattern_ops]") {
    CHECK(ops::stepCount(midiClip(1, 0.0, 4.0), 4.0) == 16);
    CHECK(ops::stepCount(midiClip(1, 0.0, 8.0), 4.0) == 32);
    CHECK(ops::stepCount(midiClip(1, 0.0, 1.0), 4.0) == 16);
    CHECK(ops::stepCount(midiClip(1, 0.0, 3.0), 3.0) == 12);
}

TEST_CASE("A step finds the note of its pitch that starts inside it", "[pattern_ops]") {
    auto clip = midiClip(1, 0.0, 4.0);
    addNote(clip, 0.0, 60);
    addNote(clip, 1.0, 60);
    addNote(clip, 1.3, 62);  // Off the grid, inside step 5.
    CHECK(ops::noteAtStep(clip, 0, 60) == std::optional<size_t>{0});
    CHECK(ops::noteAtStep(clip, 4, 60) == std::optional<size_t>{1});
    CHECK(ops::noteAtStep(clip, 5, 62) == std::optional<size_t>{2});
    CHECK_FALSE(ops::noteAtStep(clip, 4, 62).has_value());
    CHECK_FALSE(ops::noteAtStep(clip, 1, 60).has_value());
}

TEST_CASE("A row plays the clip's most used pitch", "[pattern_ops]") {
    CHECK(ops::rowPitch(nullptr) == ops::kDefaultStepPitch);
    auto clip = midiClip(1, 0.0, 4.0);
    CHECK(ops::rowPitch(&clip, 48) == 48);
    addNote(clip, 0.0, 36);
    addNote(clip, 1.0, 38);
    addNote(clip, 2.0, 36);
    CHECK(ops::rowPitch(&clip) == 36);
}

TEST_CASE("New patterns take the first free name", "[pattern_ops]") {
    CHECK(ops::nextPatternName({}) == "Pattern 1");
    const std::vector<ClipInfo> clips = {midiClip(1, 0.0, 4.0, 0, "Pattern 1"),
                                         midiClip(2, 4.0, 4.0, 0, "Pattern 3")};
    CHECK(ops::nextPatternName(clips) == "Pattern 2");
}

TEST_CASE("A beat maps to the start of its bar", "[pattern_ops]") {
    CHECK(ops::barStart(0.0, 4.0) == 0.0);
    CHECK(ops::barStart(5.5, 4.0) == 4.0);
    CHECK(ops::barStart(8.0, 4.0) == 8.0);
    CHECK(ops::barStart(7.0, 3.0) == 6.0);
    CHECK(ops::barStart(-2.0, 4.0) == 0.0);
}

TEST_CASE("Rack dynamics match the first editable note at each step", "[pattern_ops]") {
    auto clip = midiClip(1, 0, 4);
    addNote(clip, 0, 60);
    clip.midiNotes.back().velocity = 0;
    addNote(clip, 0.1, 60);
    addNote(clip, 0.25, 61);
    addNote(clip, 0.5, 60);
    clip.midiNotes.back().velocity = 127;
    addNote(clip, 1, 60);
    const auto cells = ops::stepVelocities(clip, 4, 60);
    REQUIRE(cells.size() == 4);
    CHECK(cells[0] == 0);
    CHECK(cells[1] == -1);
    CHECK(cells[2] == 127);
    CHECK(cells[3] == -1);
    CHECK(ops::stepVelocities(clip, 0, 60).empty());
}

TEST_CASE("Offbeat fill respects trim, existing hits and other pads", "[pattern_ops]") {
    auto clip = midiClip(1, 0, 3.6);
    clip.midiTrimOffset = 2.0;
    addNote(clip, 2.52, 24);
    addNote(clip, 3.5, 25);
    CHECK(ops::noteAtStep(clip, 2, 24) == std::optional<size_t>{0});
    const auto hits = ops::missingHits(clip, 24, ops::kOffbeatEighths);
    REQUIRE(hits.size() == 2);
    CHECK(hits[0].startBeat == 3.5);
    CHECK(hits[1].startBeat == 4.5);
    CHECK(hits[0].noteNumber == 24);
    CHECK(ops::missingHits(clip, 24, 0).empty());
}

TEST_CASE("Chop preserves note ends and protects keyswitches", "[pattern_ops]") {
    namespace perf = magda::performance;
    auto clip = midiClip(1, 0, 4);
    addNote(clip, 0.125, 60);
    clip.midiNotes.front().lengthBeats = 0.625;
    addNote(clip, 1, 12);
    clip.midiNotes.back().keyswitch = true;
    clip.midiNotes.back().lengthBeats = 1;
    juce::Random random(42);
    auto out = perf::transform(clip.midiNotes, perf::Chop16, 0, 4, random);
    REQUIRE(out.size() == 4);
    CHECK(out[0].startBeat == 0.125);
    CHECK(out[1].startBeat == 0.375);
    CHECK(out[2].startBeat == 0.625);
    CHECK(out[2].lengthBeats == 0.125);
    CHECK(out.back() == clip.midiNotes.back());
}

TEST_CASE("Velocity ramps use beat positions and keep chords together", "[pattern_ops]") {
    namespace perf = magda::performance;
    auto clip = midiClip(1, 0, 4);
    for (int pitch : {60, 64, 67})
        addNote(clip, 0, pitch);
    addNote(clip, 2, 60);
    for (auto& n : clip.midiNotes)
        n.velocity = 100;
    juce::Random random(42);
    auto out = perf::transform(clip.midiNotes, perf::Crescendo, 0, 4, random);
    REQUIRE(out.size() == 4);
    CHECK(out[0].velocity == 35);
    CHECK(out[2].velocity == 35);
    CHECK(out[3].velocity == 100);
}

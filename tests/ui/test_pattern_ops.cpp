// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

// The channel rack's pattern and step arithmetic: pure functions over ClipInfo.

#include <catch2/catch_test_macros.hpp>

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

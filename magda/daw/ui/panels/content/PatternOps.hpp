// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <juce_graphics/juce_graphics.h>

#include <optional>
#include <vector>

#include "core/ClipInfo.hpp"
#include "core/TypeIds.hpp"

namespace magda::pattern_ops {

// A pattern is a MIDI clip and its ghosts (ClipInfo::linkGroupId): stamping one onto the
// arrangement adds a ghost, so an edit to any stamp reaches them all. The channel rack shows
// each instrument track's pattern under the edit cursor as a row of sixteenth-note steps.

inline constexpr int kStepsPerBeat = 4;
inline constexpr double kStepBeats = 1.0 / kStepsPerBeat;
inline constexpr int kDefaultStepPitch = 60;
inline constexpr int kDefaultStepVelocity = 100;

struct Pattern {
    ClipId clipId = INVALID_CLIP_ID;  ///< Its earliest clip, the one a stamp copies.
    int linkGroupId = 0;
    TrackId trackId = INVALID_TRACK_ID;
    juce::String name;
    juce::Colour colour;
    double lengthBeats = 0.0;
    int instances = 0;
};

/// The arrangement's MIDI clips as patterns, one per link group, in timeline order.
std::vector<Pattern> listPatterns(const std::vector<ClipInfo>& arrangementClips);

/// Whole steps in the clip, at least one bar's worth.
int stepCount(const ClipInfo& clip, double beatsPerBar);

/// The note of @p noteNumber starting inside @p step, if the clip has one.
std::optional<size_t> noteAtStep(const ClipInfo& clip, int step, int noteNumber);

/// One cell per sixteenth. Empty cells are -1 so even velocity zero remains editable.
std::vector<int> stepVelocities(const ClipInfo& clip, int count, int noteNumber);

/// The pitch a track's row plays: the clip's most used note, else @p fallback.
int rowPitch(const ClipInfo* clip, int fallback = kDefaultStepPitch);

/// The first unused "Pattern N".
juce::String nextPatternName(const std::vector<ClipInfo>& arrangementClips);

/// The start of the bar holding @p beat.
double barStart(double beat, double beatsPerBar);

// --- Against the live project ---------------------------------------------------------------

/// Where rack edits and stamps land: the edit cursor, else the playhead.
double editBeat();
double projectBeatsPerBar();

/// The arrangement MIDI clip on @p trackId that covers @p beat.
ClipId midiClipAtBeat(TrackId trackId, double beat);

/// The selected MIDI clip, or the current track's clip at or nearest the edit cursor.
ClipId pianoRollTarget();
inline constexpr auto pianoRollLockedHint =
    "Piano roll locked. Select a MIDI clip or a track containing one.";

/// A new one-bar pattern on @p trackId, in the bar at @p beat. Undoable.
ClipId createPattern(TrackId trackId, double beat);

/// A ghost of @p sourceClipId at @p beat on @p trackId (its own track when invalid). Undoable.
ClipId stampPattern(ClipId sourceClipId, double beat, TrackId trackId = INVALID_TRACK_ID);

inline constexpr int kOffbeatEighths = 6;
std::vector<MidiNote> missingHits(const ClipInfo& clip, int pitch, int stride);
void fillClipSteps(const ClipInfo& clip, int pitch, int stride);

/// Add missing hits to one pitch without replacing notes or crossing the clip end.
void fillSteps(TrackId track, double beat, int pitch, int stride);

/// Turns @p step of the track's pattern at @p beat on or off, creating the pattern if the bar
/// is empty. Undoable. Returns the edited clip.
ClipId toggleStep(TrackId trackId, double beat, int step, int noteNumber,
                  int velocity = kDefaultStepVelocity);

}  // namespace magda::pattern_ops

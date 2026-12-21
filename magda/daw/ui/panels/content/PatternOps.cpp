// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PatternOps.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

#include "../../state/TimelineController.hpp"
#include "core/ClipCommands.hpp"
#include "core/ClipOperations.hpp"
#include "core/ClipManager.hpp"
#include "core/ClipPropertyCommands.hpp"
#include "core/MidiNoteCommands.hpp"
#include "core/SelectionManager.hpp"
#include "core/TrackManager.hpp"
#include "core/UndoManager.hpp"

namespace magda::pattern_ops {

namespace {

constexpr double kEpsilon = 1.0e-6;

int stepOf(const MidiNote& note, double origin) {
    return static_cast<int>(std::floor((note.startBeat - origin) / kStepBeats + kEpsilon));
}

}  // namespace

std::vector<Pattern> listPatterns(const std::vector<ClipInfo>& arrangementClips) {
    std::vector<const ClipInfo*> clips;
    for (const auto& clip : arrangementClips)
        if (clip.isMidi() && clip.view == ClipView::Arrangement)
            clips.push_back(&clip);
    std::ranges::sort(clips, [](const ClipInfo* a, const ClipInfo* b) {
        return a->placement.startBeat < b->placement.startBeat;
    });

    std::vector<Pattern> patterns;
    std::map<int, size_t> byGroup;
    for (const auto* clip : clips) {
        if (clip->linkGroupId != 0)
            if (const auto found = byGroup.find(clip->linkGroupId); found != byGroup.end()) {
                ++patterns[found->second].instances;
                continue;
            }
        if (clip->linkGroupId != 0)
            byGroup[clip->linkGroupId] = patterns.size();
        patterns.push_back({clip->id, clip->linkGroupId, clip->trackId, clip->name, clip->colour,
                            clip->placement.lengthBeats, 1});
    }
    return patterns;
}

int stepCount(const ClipInfo& clip, double beatsPerBar) {
    const double beats = juce::jmax(beatsPerBar, clip.placement.lengthBeats);
    return juce::jmax(1, static_cast<int>(std::floor(beats * kStepsPerBeat + kEpsilon)));
}

std::optional<size_t> noteAtStep(const ClipInfo& clip, int step, int noteNumber) {
    const double origin = ClipOperations::getMidiVisibleRange(clip).startBeat;
    for (size_t i = 0; i < clip.midiNotes.size(); ++i)
        if (clip.midiNotes[i].noteNumber == noteNumber && stepOf(clip.midiNotes[i], origin) == step)
            return i;
    return std::nullopt;
}

std::vector<int> stepVelocities(const ClipInfo& clip, int count, int noteNumber) {
    std::vector<int> cells(static_cast<size_t>(juce::jmax(0, count)), -1);
    const double origin = ClipOperations::getMidiVisibleRange(clip).startBeat;
    for (const auto& note : clip.midiNotes) {
        if (note.noteNumber != noteNumber)
            continue;
        const auto step = stepOf(note, origin);
        if (juce::isPositiveAndBelow(step, count) && cells[static_cast<size_t>(step)] < 0)
            cells[static_cast<size_t>(step)] = note.velocity;
    }
    return cells;
}

int rowPitch(const ClipInfo* clip, int fallback) {
    if (clip == nullptr || clip->midiNotes.empty())
        return fallback;
    std::map<int, int> uses;
    for (const auto& note : clip->midiNotes)
        ++uses[note.noteNumber];
    return std::ranges::max_element(uses, {}, [](const auto& entry) { return entry.second; })
        ->first;
}

juce::String nextPatternName(const std::vector<ClipInfo>& arrangementClips) {
    for (int n = 1;; ++n) {
        const auto name = "Pattern " + juce::String(n);
        if (std::ranges::none_of(arrangementClips, [&](const ClipInfo& c) { return c.name == name; }))
            return name;
    }
}

double barStart(double beat, double beatsPerBar) {
    if (beatsPerBar <= 0.0)
        return beat;
    return std::floor(juce::jmax(0.0, beat) / beatsPerBar + kEpsilon) * beatsPerBar;
}

double editBeat() {
    const auto* timeline = TimelineController::getCurrent();
    if (timeline == nullptr)
        return 0.0;
    const auto& state = timeline->getState();
    // The parked transport position, so the rows do not change under a running playhead.
    return state.editCursorBeats >= 0.0 ? state.editCursorBeats
                                        : state.playhead.editPositionBeats;
}

double projectBeatsPerBar() {
    const auto* timeline = TimelineController::getCurrent();
    return timeline != nullptr ? timeline->getState().tempo.beatsPerBar() : 4.0;
}

ClipId midiClipAtBeat(TrackId trackId, double beat) {
    if (trackId == INVALID_TRACK_ID)
        return INVALID_CLIP_ID;
    auto& clips = ClipManager::getInstance();
    for (const auto clipId : clips.getClipsOnTrack(trackId, ClipView::Arrangement)) {
        const auto* clip = clips.getClip(clipId);
        if (clip != nullptr && clip->isMidi() && beat >= clip->placement.startBeat - kEpsilon &&
            beat < clip->placement.endBeat() - kEpsilon)
            return clipId;
    }
    return INVALID_CLIP_ID;
}

ClipId pianoRollTarget() {
    auto& clips = ClipManager::getInstance();
    const auto* selected = clips.getClip(SelectionManager::getInstance().getSelectedClip());
    if (selected && selected->isMidi())
        return selected->id;

    auto track = TrackManager::getInstance().getSelectedTrack();
    if (track == INVALID_TRACK_ID)
        if (const auto* clip = clips.getClip(clips.getSelectedClip()))
            track = clip->trackId;
    if (track == INVALID_TRACK_ID)
        return INVALID_CLIP_ID;

    const double beat = editBeat();
    auto target = INVALID_CLIP_ID;
    double nearest = std::numeric_limits<double>::max();
    for (auto id : clips.getClipsOnTrack(track, ClipView::Arrangement)) {
        const auto* candidate = clips.getClip(id);
        if (!candidate || !candidate->isMidi())
            continue;
        const auto& placement = candidate->placement;
        if (beat >= placement.startBeat - kEpsilon && beat < placement.endBeat() - kEpsilon)
            return id;
        if (const double distance = std::abs(placement.startBeat - beat); distance < nearest) {
            nearest = distance;
            target = id;
        }
    }
    return target;
}

ClipId createPattern(TrackId trackId, double beat) {
    const auto* track = TrackManager::getInstance().getTrack(trackId);
    if (track == nullptr || !track->acceptsUserClip(ClipType::MIDI))
        return INVALID_CLIP_ID;

    const double bar = projectBeatsPerBar();
    const auto name = nextPatternName(ClipManager::getInstance().getArrangementClips());

    CompoundOperationScope scope("New Pattern");
    auto create = std::make_unique<CreateClipCommand>(
        ClipType::MIDI, trackId, BeatPosition{barStart(beat, bar)}, BeatDuration{bar});
    auto* created = create.get();
    UndoManager::getInstance().executeCommand(std::move(create));
    const auto clipId = created->getCreatedClipId();
    if (clipId != INVALID_CLIP_ID)
        UndoManager::getInstance().executeCommand(
            std::make_unique<SetClipNameCommand>(clipId, name));
    return clipId;
}

ClipId stampPattern(ClipId sourceClipId, double beat, TrackId trackId) {
    if (ClipManager::getInstance().getClip(sourceClipId) == nullptr)
        return INVALID_CLIP_ID;
    auto stamp = std::make_unique<DuplicateClipCommand>(sourceClipId, BeatPosition{beat}, trackId,
                                                        0.0, -1, /*asGhost=*/true);
    auto* stamped = stamp.get();
    UndoManager::getInstance().executeCommand(std::move(stamp));
    return stamped->getDuplicatedClipId();
}

void fillSteps(TrackId trackId, double beat, int pitch, int stride) {
    const auto* track = TrackManager::getInstance().getTrack(trackId);
    if (!track || track->frozen || stride <= 0 || pitch < 0 || pitch > 127)
        return;
    CompoundOperationScope scope("Fill Steps");
    auto id = midiClipAtBeat(trackId, beat);
    if (id == INVALID_CLIP_ID)
        id = createPattern(trackId, beat);
    const auto* clip = ClipManager::getInstance().getClip(id);
    if (!clip)
        return;
    fillClipSteps(*clip, pitch, stride);
}

std::vector<MidiNote> missingHits(const ClipInfo& clip, int pitch, int stride) {
    if (stride <= 0 || pitch < 0 || pitch > 127)
        return {};
    const auto range = ClipOperations::getMidiVisibleRange(clip);
    const int count = static_cast<int>(std::floor((range.endBeat() - range.startBeat) *
                                                   kStepsPerBeat + kEpsilon));
    if (count <= 0)
        return {};
    const auto cells = stepVelocities(clip, count, pitch);
    std::vector<MidiNote> notes;
    const bool offbeat = stride == kOffbeatEighths;
    for (int step = offbeat ? 2 : 0; step < count; step += offbeat ? 4 : stride) {
        if (cells[static_cast<size_t>(step)] >= 0)
            continue;
        MidiNote note;
        note.startBeat = range.startBeat + step * kStepBeats;
        note.lengthBeats = kStepBeats;
        note.noteNumber = pitch;
        note.velocity = kDefaultStepVelocity;
        notes.push_back(note);
    }
    return notes;
}

void fillClipSteps(const ClipInfo& clip, int pitch, int stride) {
    auto notes = missingHits(clip, pitch, stride);
    if (!notes.empty())
        UndoManager::getInstance().executeCommand(
            std::make_unique<AddMultipleMidiNotesCommand>(clip.id, std::move(notes), "Fill Steps"));
}

ClipId toggleStep(TrackId trackId, double beat, int step, int noteNumber, int velocity) {
    auto clipId = midiClipAtBeat(trackId, beat);

    CompoundOperationScope scope("Toggle Step");
    if (clipId == INVALID_CLIP_ID)
        clipId = createPattern(trackId, beat);
    const auto* clip = ClipManager::getInstance().getClip(clipId);
    if (clip == nullptr)
        return INVALID_CLIP_ID;

    if (const auto existing = noteAtStep(*clip, step, noteNumber))
        UndoManager::getInstance().executeCommand(
            std::make_unique<DeleteMidiNoteCommand>(clipId, *existing));
    else
        UndoManager::getInstance().executeCommand(std::make_unique<AddMidiNoteCommand>(
            clipId, ClipOperations::getMidiVisibleRange(*clip).startBeat + step * kStepBeats,
            noteNumber, kStepBeats, velocity));
    return clipId;
}

}  // namespace magda::pattern_ops

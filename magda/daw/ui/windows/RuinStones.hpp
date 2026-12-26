// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../core/ClipManager.hpp"
#include "../../core/CommandPattern.hpp"
#include "../../core/MidiNoteCommands.hpp"
#include "RuinSampler.hpp"

/// Organizing the sounds of a Monolith: which it holds, in what order and under what names.
namespace magda::ruin_stones {
using Zone = ruin_sampler::Zone;

/// Replaces a sampler's zones. Setting up an empty sampler also makes it play like a monolith.
class SetSounds final : public SnapshotCommand<std::pair<juce::String, std::vector<float>>> {
    using State = std::pair<juce::String, std::vector<float>>;
    ChainNodePath path;
    std::vector<Zone> zones;
    bool fresh, done = false;

  public:
    SetSounds(ChainNodePath device, std::vector<Zone> list, bool empty)
        : path(std::move(device)), zones(std::move(list)), fresh(empty) {}
    juce::String getDescription() const override {
        return "Arrange Monolith";
    }
    bool didMutate() const override {
        return executed_;
    }
    bool validateState() const override {
        return done;
    }

  protected:
    State captureState() override {
        State state;
        if (const auto* d = TrackManager::getInstance().getDeviceInChainByPath(path)) {
            state.first = d->pluginState;
            for (const auto& p : d->parameters)
                state.second.push_back(p.currentValue);
        }
        return state;
    }
    void restoreState(const State& state) override {
        auto& tracks = TrackManager::getInstance();
        tracks.setDeviceAuthoredState(path, state.first);
        const auto* d = tracks.getDeviceInChainByPath(path);
        if (!d || d->parameters.size() != state.second.size())
            return;
        std::vector<std::pair<int, float>> moved;
        for (size_t i = 0; i < state.second.size(); ++i)
            if (d->parameters[i].currentValue != state.second[i])
                moved.emplace_back(d->parameters[i].paramIndex, state.second[i]);
        for (const auto& [index, value] : moved)
            tracks.setDeviceParameterValue(path, index, value);
    }
    void performAction() override {
        using S = daw::audio::MagdaSamplerPlugin;
        done = sampler_edits::setZones(path, zones);
        auto& tracks = TrackManager::getInstance();
        // One voice, a short release, and velocity picks the sound instead of its level.
        if (done && fresh)
            for (const auto& [index, value] :
                 {std::pair{int(S::kVoiceMode), 1.0f}, {int(S::kRelease), 0.03f},
                  {int(S::kVelAmount), 0.0f}})
                tracks.setDeviceParameterValue(path, index, value);
    }
};

/// Gives a sampler the sounds in @p args and moves the notes on its track to the velocities
/// that now play them, in one undo step. Returns what went wrong, or nothing.
/// A sound is [zone it comes from or -1, wav, start, end, lowest velocity, highest velocity].
inline juce::String arrange(const juce::var& args) {
    const auto path = remote::toChainNodePath(remote::devicePathFromJson(args["devicePath"]));
    const auto* device = path ? TrackManager::getInstance().getDeviceInChainByPath(*path) : nullptr;
    if (!device || !sampler_devices::isSampler(device->pluginId))
        return "This instrument is no longer in the project.";
    const auto* sounds = args["sounds"].getArray();
    const auto* moved = args["velocities"].getArray();
    if (!sounds || sounds->isEmpty() || sounds->size() > 127 || !moved || moved->size() != 128)
        return "A monolith holds 1 to 127 sounds.";
    const auto before = sampler_edits::zones(*path);
    std::vector<Zone> zones;
    for (const auto& sound : *sounds) {
        if (sound.size() != 6)
            return "The sounds changed. Try again.";
        const int from = sound[0], low = sound[4], high = sound[5];
        const double start = sound[2], end = sound[3];
        if (from >= int(before.size()) || !(start >= 0 && end > start) || low < 1 || high < low ||
            high > 127)
            return "The sounds changed. Try again.";
        Zone zone;
        if (from >= 0) {
            zone = before[size_t(from)];
        } else {
            const auto wav = sound[1].toString();
            if (!juce::File::isAbsolutePath(wav) || !juce::File(wav).existsAsFile())
                return "The recording is missing: " + wav;
            zone.source = wav;
            zone.rootNote = ruin_sampler::recording(juce::File(wav)).root;
        }
        if (zone.region.start != start || zone.region.end != end) {
            zone.region.start = zone.region.loopStart = start;
            zone.region.end = zone.region.loopEnd = end;
        }
        zone.zones.velocityLow = low;
        zone.zones.velocityHigh = high;
        zone.zones.velocityFadeLow = zone.zones.velocityFadeHigh = 0;
        zones.push_back(std::move(zone));
    }
    // One sound's markers are parameters, which reach 300 seconds.
    if (zones.size() == 1 && zones.front().region.end > 300)
        return "A sound this far into its recording needs another beside it.";

    // Read every note first: linked clips change together.
    std::vector<std::pair<ClipId, std::vector<std::pair<size_t, int>>>> edits;
    auto& clips = ClipManager::getInstance();
    // A pad hears only its own note, so its track's other notes are not this sampler's.
    if (path->topLevelDeviceId != INVALID_DEVICE_ID)
        for (const auto id : clips.getClipsOnTrack(path->trackId)) {
            const auto* clip = clips.getClip(id);
            if (!clip || !clip->isMidi())
                continue;
            std::vector<std::pair<size_t, int>> notes;
            for (size_t i = 0; i < clip->midiNotes.size(); ++i) {
                const int was = clip->midiNotes[i].velocity;
                const int now = was >= 1 && was <= 127 ? int((*moved)[was]) : was;
                if (now != was && now >= 1 && now <= 127)
                    notes.emplace_back(i, now);
            }
            if (!notes.empty())
                edits.emplace_back(id, std::move(notes));
        }
    const bool empty =
        std::ranges::all_of(before, [](const Zone& z) { return z.source.isEmpty(); });
    auto& undo = UndoManager::getInstance();
    const CompoundOperationScope step("Arrange Monolith");
    if (!undo.executeCommand(std::make_unique<SetSounds>(*path, std::move(zones), empty)))
        return "Could not change this instrument.";
    for (auto& [id, notes] : edits)
        undo.executeCommand(std::make_unique<SetMultipleNoteVelocitiesCommand>(id, notes));
    return {};
}

/// Changes the list beside a recording: its own name, the name of the sound at @p args start,
/// whether that sound is starred, or whether the library shows the recording. The audio and the file names stay as other songs know them.
inline juce::String label(const juce::var& args) {
    const auto wav = args["wav"].toString();
    if (!juce::File::isAbsolutePath(wav))
        return "This recording is missing.";
    const auto file = juce::File(wav).withFileExtension("json");
    auto map = juce::JSON::parse(file);
    auto* own = map.getDynamicObject();
    const auto* sounds = map["slices"].getArray();
    if (!own || !sounds)
        return "Cannot read " + file.getFileName() + ".";
    const auto name = args["name"].toString().trim().substring(0, 120);
    if (args.hasProperty("hidden")) {
        own->setProperty("hidden", bool(args["hidden"]));
    } else if (name.isEmpty() && !args.hasProperty("star")) {
        return "Enter a name.";
    } else if (args.hasProperty("start")) {
        const double start = args["start"];
        auto* sound = std::ranges::find_if(*sounds, [&](const juce::var& v) {
            return std::abs(double(v["start"]) - start) < ruin_sampler::kNear;
        });
        if (sound == sounds->end() || !sound->getDynamicObject())
            return "This sound is not listed with its recording.";
        if (args.hasProperty("star"))
            sound->getDynamicObject()->setProperty("star", bool(args["star"]));
        else
            sound->getDynamicObject()->setProperty("name", name);
    } else {
        own->setProperty("name", name);
    }
    if (!file.replaceWithText(juce::JSON::toString(map)))
        return "Cannot write " + file.getFullPathName() + ".";
    ruin_sampler::recordings().erase(file.getFullPathName());
    return {};
}
}  // namespace magda::ruin_stones

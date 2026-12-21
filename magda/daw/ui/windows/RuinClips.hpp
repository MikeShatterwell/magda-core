// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <map>

#include "../../api/remote_api.hpp"
#include "../../core/ClipInfo.hpp"

namespace magda {
// The desktop retains event arrays across snapshots. Compare source values,
// not pointers or clip IDs alone, including undo, ghost clips and same-ID loads.
// Each view has an independent cache and receives a full first snapshot.
class RuinClips {
    std::map<ClipId, MidiEventState> prior, next;

  public:
    juce::var append(const ClipInfo& clip, const TempoMap* tempo) {
        if (clip.isMidi()) {
            auto old = prior.find(clip.id);
            if (old != prior.end() && same(old->second, clip)) {
                next.insert(prior.extract(old));
                auto entry = remote::toJson(remote::makeClipSummaryDto(clip, tempo));
                entry.getDynamicObject()->setProperty("retainMidi", true);
                return entry;
            }
            next.emplace(clip.id, clip.midiEventState());
        }
        return remote::toJson(remote::makeClipDto(clip, tempo));
    }
    void finish() {
        prior.swap(next);
        next.clear();
    }

  private:
    static bool same(const MidiEventState& old, const ClipInfo& clip) {
        return old.notes == clip.midiNotes && old.cc == clip.midiCCData &&
               old.pitchBend == clip.midiPitchBendData &&
               old.channelPressure == clip.midiChannelPressureData &&
               old.polyAftertouch == clip.midiPolyAftertouchData &&
               old.programChanges == clip.midiProgramChangeData;
    }
};
}  // namespace magda

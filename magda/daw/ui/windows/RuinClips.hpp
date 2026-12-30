// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cstdint>
#include <map>
#include <vector>

#include "../../api/remote_api.hpp"
#include "../../core/ClipInfo.hpp"

namespace magda {
// The desktop retains event arrays across snapshots. Compare source values,
// not pointers or clip IDs alone, including undo, ghost clips and same-ID loads.
// One book serves every view, so events are compared once per build. A view
// keeps only the version it last received, and gets a full first snapshot.
class RuinClips {
    struct Entry {
        MidiEventState state;
        std::uint64_t version = 0;
    };
    std::map<ClipId, Entry> prior, next;
    std::map<ClipId, juce::var> samples;
    std::uint64_t counter = 0;

    std::uint64_t version(const ClipInfo& clip) {
        if (auto again = next.find(clip.id); again != next.end()) {
            if (!same(again->second.state, clip))
                again->second = Entry{clip.midiEventState(), ++counter};
            return again->second.version;
        }
        auto old = prior.find(clip.id);
        if (old != prior.end() && same(old->second.state, clip))
            return next.insert(prior.extract(old)).position->second.version;
        return next.emplace(clip.id, Entry{clip.midiEventState(), ++counter}).first->second.version;
    }
    static void timing(juce::var& entry, const ClipInfo& clip) {
        auto& out = *entry.getDynamicObject();
        out.setProperty("trimBeats", clip.loopEnabled ? clip.midiOffset : clip.midiTrimOffset);
        if (clip.loopEnabled) {
            out.setProperty("periodBeats", clip.effectiveLoopLengthBeats());
            out.setProperty("loopBase", clip.loopStartBeats);
        }
    }

  public:
    // Rows are shared with the surface worker. Never change one after a view took it.
    struct Row {
        ClipId id = INVALID_CLIP_ID;
        std::uint64_t version = 0;  // 0: no MIDI events to retain
        juce::var summary, full, stub;
    };
    std::vector<Row> rows;

    void begin() {
        rows.clear();
    }
    Row& append(const ClipInfo& clip, const TempoMap* tempo) {
        auto& row = rows.emplace_back();
        row.id = clip.id;
        if (!clip.isMidi()) {
            row.full = remote::toJson(remote::makeClipDto(clip, tempo));
            return row;
        }
        row.version = version(clip);
        row.summary = remote::toJson(remote::makeClipSummaryDto(clip, tempo));
        row.summary.getDynamicObject()->setProperty("retainMidi", true);
        timing(row.summary, clip);
        return row;
    }
    void finish() {
        prior.swap(next);
        next.clear();
        // An unchanged sample keeps its last row, so a view can tell by identity.
        std::map<ClipId, juce::var> now;
        for (auto& row : rows) {
            if (row.version != 0)
                continue;
            if (const auto old = samples.find(row.id);
                old != samples.end() && alike(old->second, row.full))
                row.full = old->second;
            now.emplace(row.id, row.full);
        }
        samples.swap(now);
    }
    static juce::var whole(const ClipInfo& clip, const TempoMap* tempo) {
        auto entry = remote::toJson(remote::makeClipDto(clip, tempo));
        if (clip.isMidi())
            timing(entry, clip);
        return entry;
    }

    class View {
        std::map<ClipId, std::uint64_t> held;
        // Pin the immutable arrays from Peaks::read. Keeping a reference makes
        // identity safe even when a thumbnail or a whole project is replaced.
        std::map<ClipId, juce::var> heldPeaks;
        std::map<ClipId, juce::var> heldSamples;

      public:
        // `whole` builds one MIDI clip in full, once for all views, or void if it is gone.
        template <typename Whole> juce::var choose(RuinClips& clips, Whole&& whole) {
            juce::Array<juce::var> items;
            std::map<ClipId, std::uint64_t> now;
            std::map<ClipId, juce::var> nextPeaks, nextSamples;
            items.ensureStorageAllocated(static_cast<int>(clips.rows.size()));
            for (auto& row : clips.rows) {
                if (row.version == 0) {
                    const auto& peaks = row.full["peaks"];
                    const auto last = heldPeaks.find(row.id);
                    const bool samePeaks =
                        (last == heldPeaks.end() ? nullptr : last->second.getArray()) ==
                        peaks.getArray();
                    const auto sample = heldSamples.find(row.id);
                    const bool sameRow = sample != heldSamples.end() &&
                                         sample->second.getObject() == row.full.getObject();
                    nextSamples.emplace(row.id, row.full);
                    if (peaks.isArray())
                        nextPeaks.emplace(row.id, peaks);
                    if (sameRow && samePeaks) {
                        if (!row.stub.isObject()) {
                            auto* stub = new juce::DynamicObject();
                            row.stub = juce::var(stub);
                            stub->setProperty("id", row.full["id"]);
                            stub->setProperty("retain", true);
                        }
                        items.add(row.stub);
                        continue;
                    }
                    if (peaks.isArray()) {
                        if (samePeaks) {
                            if (!row.summary.isObject()) {
                                auto* summary = new juce::DynamicObject();
                                row.summary = juce::var(summary);
                                summary->getProperties() = row.full.getDynamicObject()->getProperties();
                                summary->removeProperty("peaks");
                                summary->setProperty("retainPeaks", true);
                            }
                            items.add(row.summary);
                            continue;
                        }
                    }
                    items.add(row.full);
                    continue;
                }
                const auto last = held.find(row.id);
                if (last != held.end() && last->second == row.version) {
                    items.add(row.summary);
                } else {
                    if (!row.full.isObject())
                        row.full = whole(row.id);
                    if (!row.full.isObject())
                        continue;
                    items.add(row.full);
                }
                now[row.id] = row.version;
            }
            held.swap(now);
            heldPeaks.swap(nextPeaks);
            heldSamples.swap(nextSamples);
            return items;
        }
    };

  private:
    // JUCE compares objects by address. These are built in one place, in one order.
    static bool alike(const juce::var& a, const juce::var& b) {
        if (const auto* x = a.getArray()) {
            const auto* y = b.getArray();
            return x == y || (y && x->size() == y->size() &&
                              std::equal(x->begin(), x->end(), y->begin(), alike));
        }
        const auto* x = a.getDynamicObject();
        const auto* y = b.getDynamicObject();
        if (!x || !y)
            return x == y && a.equalsWithSameType(b);
        const auto &p = x->getProperties(), &q = y->getProperties();
        if (p.size() != q.size())
            return false;
        for (int i = 0; i < p.size(); ++i)
            if (p.getName(i) != q.getName(i) || !alike(p.getValueAt(i), q.getValueAt(i)))
                return false;
        return true;
    }
    static bool same(const MidiEventState& old, const ClipInfo& clip) {
        return old.notes == clip.midiNotes && old.cc == clip.midiCCData &&
               old.pitchBend == clip.midiPitchBendData &&
               old.channelPressure == clip.midiChannelPressureData &&
               old.polyAftertouch == clip.midiPolyAftertouchData &&
               old.programChanges == clip.midiProgramChangeData;
    }
};
}  // namespace magda

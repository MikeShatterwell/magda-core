// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <juce_core/juce_core.h>

#include <cstdint>

/**
 * @file TakeNotices.hpp
 * @brief What the player is told when a recorded take did not come out whole.
 *
 * One line each, because the alert is a toast and a toast shows one line.
 */

namespace magda::daw::engine_host {

/// What became of an audio take, as engine::RecordedTake reports it.
struct AudioTakeFaults {
    std::int64_t samplesLost = 0;
    std::int64_t samplesUnwritten = 0;
    std::int64_t passesLost = 0;
    bool failed = false;
    /// Whether a file holds anything of the take.
    bool kept = true;
};

/// What became of a MIDI take, as engine::RecordedMidiTake reports it.
struct MidiTakeFaults {
    std::int64_t eventsLost = 0;
    std::int64_t passesLost = 0;
};

inline juce::String takeSeconds(std::int64_t samples, double sampleRate) {
    const auto seconds = sampleRate > 0.0 ? static_cast<double>(samples) / sampleRate : 0.0;
    return juce::String(seconds, seconds < 10.0 ? 2 : 1) + " s";
}

/// Empty for a take that came out whole.
inline juce::String audioTakeNotice(const juce::String& track, const AudioTakeFaults& take,
                                    double sampleRate) {
    juce::StringArray parts;
    if (take.failed && !take.kept)
        parts.add("the take could not be written to disk, so nothing was recorded.");
    else if (take.failed && take.samplesUnwritten > 0)
        parts.add("recording stopped on a disk error. The last " +
                  takeSeconds(take.samplesUnwritten, sampleRate) + " were not kept.");
    else if (take.failed)
        parts.add("the take hit a disk error. What was written before it was kept.");
    if (take.samplesLost > 0)
        parts.add("The disk fell behind, so " + takeSeconds(take.samplesLost, sampleRate) +
                  " of the take is silent.");
    if (take.passesLost > 0)
        parts.add("Some loop passes ran together in one take.");
    if (parts.isEmpty())
        return {};
    return track + ": " + parts.joinIntoString(" ");
}

/// Empty for a take that lost nothing.
inline juce::String midiTakeNotice(const juce::String& track, const MidiTakeFaults& take) {
    juce::StringArray parts;
    if (take.eventsLost > 0)
        parts.add(juce::String(take.eventsLost) +
                  (take.eventsLost == 1 ? " MIDI event was" : " MIDI events were") +
                  " lost from the take.");
    if (take.passesLost > 0)
        parts.add("Some loop passes ran together in one take.");
    if (parts.isEmpty())
        return {};
    return track + ": " + parts.joinIntoString(" ");
}

/// Several takes' notices as the one line a toast can show.
inline juce::String joinTakeNotices(const juce::StringArray& notices) {
    if (notices.isEmpty())
        return {};
    if (notices.size() == 1)
        return notices[0];
    return notices[0] + " (" + juce::String(notices.size() - 1) +
           (notices.size() == 2 ? " more take" : " more takes") + " had faults; see the log.)";
}

}  // namespace magda::daw::engine_host

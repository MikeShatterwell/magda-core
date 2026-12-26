// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <magda/sdk/device/ProcessContext.hpp>
#include <memory>
#include <utility>
#include <vector>

#include "core/MpeWire.hpp"

namespace magda::daw::audio {

/// A phrase to try on a sampler without a clip: notes in beats, looped.
struct SamplerRiff {
    struct Note {
        double start = 0, length = 0;
        int note = 60, velocity = 100;
        /// From -64, soft, to 63, hard.
        int accent = 0;
    };
    static constexpr int kMaxNotes = 512;
    std::vector<Note> notes;
    double beats = 4;
};

/**
 * @brief Loops a riff on the sampler's own clock, on the exact sample.
 *
 * It keeps the song's bars while the song plays and its tempo while it is stopped. Never part of
 * the document, and never in an offline render.
 */
class SamplerRiffPlayer final : private sdk::MidiInput {
  public:
    using Shared = std::shared_ptr<const SamplerRiff>;

    /// Message thread. Null stops. @p restart begins at the first note when the song is stopped.
    void set(Shared riff, bool restart) {
        const juce::SpinLock::ScopedLockType held(lock_);
        wanted_ = riff;
        // What the audio thread gave back is freed here, not there.
        handed_ = std::move(riff);
        fresh_ = true;
        restart_ = restart_ || restart;
    }
    /// Message thread.
    const Shared& wanted() const {
        return wanted_;
    }
    /// How far into the riff it is, in beats, or -1 when none plays.
    double position() const {
        return position_.load(std::memory_order_relaxed);
    }

    /// The MIDI to play this block, which is @p context's own when there is no riff.
    const sdk::MidiInput* process(const sdk::ProcessContext& context, double sampleRate) {
        original_ = context.midiIn;
        if (context.isRendering)
            return original_;
        count_ = 0;
        panic_ = false;
        const bool had = riff_ != nullptr;
        bool restart = false;
        if (const juce::SpinLock::ScopedTryLockType held(lock_); held.isLocked() && fresh_) {
            std::swap(riff_, handed_);
            fresh_ = false;
            restart = std::exchange(restart_, false);
            release();
        }
        if (!riff_) {
            if (!had)
                return original_;
            position_.store(-1.0, std::memory_order_relaxed);
            keep(true);
            return this;
        }

        const bool playing = context.isPlaying && context.tempoMap != nullptr;
        // A note the song is holding would never hear its end once the riff has the sampler.
        panic_ = playing && (!had || !wasPlaying_);
        const int samples = context.numSamples();
        double from = restart && !playing ? 0.0 : clock_, to = from;
        if (playing) {
            from = context.tempoMap->beatsAtSeconds(context.timelineStartSeconds);
            to = context.tempoMap->beatsAtSeconds(context.timelineEndSeconds);
        } else {
            const double bpm = context.tempoMap != nullptr ? context.tempoMap->bpmAtSeconds(
                                                                 context.timelineStartSeconds)
                                                           : 120.0;
            to = from + samples / sampleRate * bpm / 60.0;
        }
        if (std::abs(from - clock_) > 1e-3)
            release();
        wasPlaying_ = playing;
        clock_ = to;
        keep(!playing);
        if (to > from)
            write(from, to, samples);
        const double length = riff_->beats;
        position_.store(to - std::floor(to / length) * length, std::memory_order_relaxed);
        return this;
    }

  private:
    static constexpr int kMaxEvents = 256;

    void push(const sdk::MidiEvent& event) {
        if (count_ < kMaxEvents)
            events_[static_cast<std::size_t>(count_++)] = event;
    }
    void release() {
        if (held_ >= 0)
            push(sdk::MidiEvent::noteOff(1, held_, 0, 0));
        held_ = -1;
    }
    /// The song's own notes give way to the riff. Keys and stones pressed while it is stopped do not.
    void keep(bool all) {
        for (int i = 0; original_ != nullptr && all && i < original_->size(); ++i)
            push(original_->event(i));
    }
    void write(double from, double to, int samples) {
        struct Edge {
            double beat;
            bool on;
            const SamplerRiff::Note* note;
        };
        std::array<Edge, 64> edges;
        std::size_t count = 0;
        const auto add = [&](double beat, bool on, const SamplerRiff::Note& note) {
            if (beat >= from && beat < to && count < edges.size())
                edges[count++] = {beat, on, &note};
        };
        const double length = riff_->beats;
        for (double turn = std::floor(from / length) - 1; turn * length < to; ++turn)
            for (const auto& note : riff_->notes) {
                add(turn * length + note.start, true, note);
                add(turn * length + note.start + note.length, false, note);
            }
        std::sort(edges.begin(), edges.begin() + static_cast<std::ptrdiff_t>(count),
                  [](const Edge& a, const Edge& b) {
                      return std::abs(a.beat - b.beat) > 1e-9 ? a.beat < b.beat : a.on < b.on;
                  });
        for (std::size_t i = 0; i < count; ++i) {
            const auto& [beat, on, note] = edges[i];
            const auto at = std::clamp(static_cast<int>((beat - from) / (to - from) * samples), 0,
                                       std::max(0, samples - 1));
            if (held_ >= 0 && (on || held_ == note->note))
                push(sdk::MidiEvent::noteOff(1, std::exchange(held_, -1), 0, at));
            if (on) {
                push(sdk::MidiEvent::controller(1, magda::mpe::kTimbreController,
                                                magda::mpe::kTimbreRest + note->accent, at));
                push(sdk::MidiEvent::noteOn(1, note->note, note->velocity, at));
                held_ = note->note;
            }
        }
    }

    int size() const override {
        return count_;
    }
    const sdk::MidiEvent& event(int index) const override {
        return events_[static_cast<std::size_t>(index)];
    }
    bool isAllNotesOff() const override {
        return panic_ || (original_ != nullptr && original_->isAllNotesOff());
    }

    juce::SpinLock lock_;
    Shared wanted_, handed_;
    bool fresh_ = false, restart_ = false;
    std::atomic<double> position_{-1.0};

    // Audio thread.
    Shared riff_;
    const sdk::MidiInput* original_ = nullptr;
    std::array<sdk::MidiEvent, kMaxEvents> events_;
    int count_ = 0, held_ = -1;
    double clock_ = 0;
    bool panic_ = false, wasPlaying_ = false;
};

}  // namespace magda::daw::audio

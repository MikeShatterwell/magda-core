// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "DeviceTestBlock.hpp"
#include "TestDeviceMidiBuffer.hpp"
#include "magda/daw/audio/plugins/sampler/SamplerRiff.hpp"

using magda::daw::audio::SamplerRiff;
using magda::daw::audio::SamplerRiffPlayer;

namespace {
constexpr double kRate = 48000.0;
constexpr int kBlock = 256;

/// 120 beats a minute, so a beat is 24000 samples.
struct Steady final : magda::sdk::TempoMap {
    double beatsAtSeconds(double seconds) const override {
        return seconds * 2.0;
    }
    double bpmAtSeconds(double) const override {
        return 120.0;
    }
};
struct Heard {
    int at, note, velocity;
    bool on;
    bool operator==(const Heard&) const = default;
};
struct Rig {
    SamplerRiffPlayer player;
    Steady tempo;
    juce::AudioBuffer<float> audio{2, kBlock};
    int at = 0;
    bool panicked = false;
    std::vector<int> accents;  // one before each note, 64 at rest

    /// Play @p blocks blocks and list what the sampler is given, at samples from the first.
    std::vector<Heard> run(int blocks, bool playing, double from = 0,
                           const magda::sdk::MidiInput* own = nullptr) {
        std::vector<Heard> heard;
        for (int i = 0; i < blocks; ++i, at += kBlock) {
            magda::test::DeviceTestBlock block(audio, kBlock);
            auto& context = block.context;
            context.tempoMap = &tempo;
            context.isPlaying = playing;
            context.timelineStartSeconds = from + (playing ? i * kBlock / kRate : 0);
            context.timelineEndSeconds = from + (playing ? (i + 1) * kBlock / kRate : 0);
            context.midiIn = i == 0 ? own : nullptr;
            const auto* midi = player.process(context, kRate);
            panicked |= midi != nullptr && midi->isAllNotesOff();
            for (int k = 0; midi != nullptr && k < midi->size(); ++k) {
                const auto& e = midi->event(k);
                if (e.isController()) {
                    accents.push_back(e.data2());
                    continue;
                }
                heard.push_back({i * kBlock + e.sample, e.noteNumber(), e.velocity(), e.isNoteOn()});
            }
        }
        return heard;
    }
};
std::shared_ptr<const SamplerRiff> twoNotes() {
    auto riff = std::make_shared<SamplerRiff>();
    riff->beats = 1;
    riff->notes = {{0, 0.25, 41, 7}, {0.5, 0.5, 44, 90, 30}};
    return riff;
}
}  // namespace

TEST_CASE("A riff loops on the exact sample while the song is stopped", "[devices][sampler]") {
    Rig rig;
    REQUIRE(rig.run(4, false).empty());
    CHECK(rig.player.position() == -1.0);
    rig.player.set(twoNotes(), true);
    // A little over one time round.
    const auto heard = rig.run(95, false);
    const std::vector<Heard> wanted{{0, 41, 7, true},      {6000, 41, 0, false},
                                    {12000, 44, 90, true}, {24000, 44, 0, false},
                                    {24000, 41, 7, true}};
    REQUIRE(heard.size() == wanted.size());
    for (size_t i = 0; i < wanted.size(); ++i) {
        CHECK(std::abs(heard[i].at - wanted[i].at) <= 1);
        CHECK(heard[i].note == wanted[i].note);
        CHECK(heard[i].on == wanted[i].on);
        CHECK((!heard[i].on || heard[i].velocity == wanted[i].velocity));
    }
    CHECK(rig.accents == std::vector<int>{64, 94, 64});
    CHECK(rig.player.position() == Catch::Approx(95.0 * kBlock / 24000 - 1));
    // Stopping lets go of the note it holds.
    rig.player.set({}, false);
    CHECK(rig.run(1, false) == std::vector<Heard>{{0, 41, 0, false}});
    CHECK(rig.run(200, false).empty());
    CHECK(rig.player.position() == -1.0);
}

TEST_CASE("A riff keeps the song's beats and takes the place of its notes", "[devices][sampler]") {
    Rig rig;
    magda::test::DeviceMidiBuffer own;
    own.events.push_back({juce::MidiMessage::noteOn(1, 60, juce::uint8(100)), 0});
    rig.player.set(twoNotes(), true);
    // The song is a quarter beat past a beat, so the next note is the second one.
    const auto heard = rig.run(40, true, 4.125, &own);
    REQUIRE(heard.size() == 1);
    CHECK(heard[0].note == 44);
    CHECK(std::abs(heard[0].at - 6000) <= 1);
    CHECK(rig.panicked);
    // A jump lets go of the held note.
    const auto after = rig.run(1, true, 8.2);
    REQUIRE(after.size() == 1);
    CHECK(after[0] == Heard{0, 44, 0, false});
    // Stopped, a pressed key is heard beside the riff, and without a riff all is as it was.
    const auto keys = rig.run(1, false, 8.2, &own);
    CHECK(keys == std::vector<Heard>{{0, 60, 100, true}});
    rig.player.set({}, false);
    rig.run(1, true, 9);
    CHECK(rig.run(1, true, 9, &own) == std::vector<Heard>{{0, 60, 100, true}});
}

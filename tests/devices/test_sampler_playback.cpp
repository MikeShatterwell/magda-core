// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

#include "DeviceTestBlock.hpp"
#include "TestDeviceMidiBuffer.hpp"
#include "plugins/MagdaSamplerPlugin.hpp"

/**
 * @file test_sampler_playback.cpp
 * @brief The sampler's one cross-thread boundary (#2384) and the zone map it carries (#3098).
 *
 * The audio thread reads a whole immutable map; a replaced one is freed on the message thread
 * once no voice reads it.
 */

using magda::daw::audio::SamplerPlayback;
using magda::daw::audio::SamplerSound;
using magda::daw::audio::SamplerSynth;
using magda::daw::audio::SamplerVoice;
using magda::daw::audio::SamplerZone;
using magda::daw::audio::SamplerZoneMap;

namespace {

/// A zone over @p frames of a ramp, frame n reading back as n + 1 (+ @p offset), so what a
/// voice read is readable off its output.
SamplerZone rampZone(int frames, double rate = 44100.0, float offset = 0.0f) {
    auto audio = std::make_shared<magda::daw::audio::SampleAudio>();
    audio->buffer.setSize(1, frames);
    audio->sourceRate = rate;
    for (int i = 0; i < frames; ++i)
        audio->buffer.setSample(0, i, static_cast<float>(i + 1) + offset);
    SamplerZone zone;
    zone.audio = std::move(audio);
    return zone;
}

/// A synthesiser playing @p map, with @p voices voices whose envelopes are open from the first
/// sample.
struct ZoneSynth {
    SamplerSynth synth;
    SamplerZoneMap map;

    explicit ZoneSynth(std::vector<SamplerZone> zones, double rate = 44100.0, int voices = 1) {
        for (size_t i = 0; i < zones.size(); ++i)
            zones[i].index = static_cast<int>(i);
        map.zones = std::move(zones);
        synth.setCurrentPlaybackSampleRate(rate);
        synth.addSound(new SamplerSound());
        for (int i = 0; i < voices; ++i) {
            auto* voice = new SamplerVoice(synth);
            voice->setADSR(0.0f, 0.1f, 1.0f, 0.1f);
            synth.addVoice(voice);
        }
        synth.setZoneMap(&map);
    }

    SamplerVoice& voice(int index = 0) {
        return *dynamic_cast<SamplerVoice*>(synth.getVoice(index));
    }

    juce::AudioBuffer<float> play(int note, float velocity, int frames, int channels = 1) {
        juce::AudioBuffer<float> output(channels, frames);
        output.clear();
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, note, velocity), 0);
        synth.renderNextBlock(output, midi, 0, frames);
        return output;
    }
};

}  // namespace

TEST_CASE("A sampler that has loaded nothing plays an empty map", "[devices][sampler][playback]") {
    const SamplerPlayback playback;
    CHECK(playback.acquire().zones.empty());
    CHECK(&playback.acquire() == &playback.current());
}

TEST_CASE("Each publication is a new generation the audio thread reads whole",
          "[devices][sampler][playback]") {
    SamplerPlayback playback;
    const auto first = playback.current().generation;

    SamplerZoneMap map;
    map.zones.push_back(rampZone(16));
    map.zones.back().settings.rootNote = 48;
    playback.publish(std::move(map));

    const auto& read = playback.acquire();
    CHECK(read.generation > first);
    REQUIRE(read.zones.size() == 1);
    CHECK(read.zones.front().settings.rootNote == 48);
}

TEST_CASE("A replaced map lives until the audio thread lets go of it",
          "[devices][sampler][playback]") {
    SamplerPlayback playback;
    SamplerZoneMap map;
    map.zones.push_back(rampZone(16));
    playback.publish(std::move(map));
    const auto* held = &playback.acquire();
    std::weak_ptr<const magda::daw::audio::SampleAudio> audio = held->zones.front().audio;

    // A voice still reads the map the edit replaced.
    playback.acknowledge(held->generation);
    playback.publish({});
    REQUIRE(playback.retiredCount() > 0);
    playback.releaseRetired();
    CHECK_FALSE(audio.expired());

    // A block that reads only the newest map frees the rest.
    playback.acknowledge(playback.acquire().generation);
    playback.releaseRetired();
    CHECK(playback.retiredCount() == 0);
    CHECK(audio.expired());
}

TEST_CASE("A note plays the zone whose key and velocity ranges hold it",
          "[devices][sampler][3098]") {
    auto low = rampZone(1024, 44100.0, 0.0f);
    low.settings.zones.keyLow = 0;
    low.settings.zones.keyHigh = 59;
    auto soft = rampZone(1024, 44100.0, 1000.0f);
    soft.settings.zones.keyLow = 60;
    soft.settings.zones.velocityHigh = 63;
    auto loud = rampZone(1024, 44100.0, 2000.0f);
    loud.settings.zones.keyLow = 60;
    loud.settings.zones.velocityLow = 64;
    for (auto* zone : {&low, &soft, &loud})
        zone->settings.rootNote = zone->settings.zones.keyLow;

    const auto firstFrame = [&](int note, float velocity) {
        ZoneSynth synth({low, soft, loud});
        synth.voice().setVelocityAmount(0.0f);
        return synth.play(note, velocity, 8).getSample(0, 0);
    };
    CHECK(firstFrame(0, 1.0f) == 1.0f);
    CHECK(firstFrame(60, 0.3f) == 1001.0f);
    CHECK(firstFrame(60, 0.9f) == 2001.0f);
}

TEST_CASE("Overlapping zones sound together, each on its own voice", "[devices][sampler][3098]") {
    ZoneSynth synth({rampZone(1024, 44100.0, 0.0f), rampZone(1024, 44100.0, 1000.0f)}, 44100.0, 4);
    CHECK(synth.play(60, 1.0f, 8).getSample(0, 0) == 1.0f + 1001.0f);
}

TEST_CASE("Round-robin zones take turns, as a rack's chains do", "[devices][sampler][3098]") {
    auto first = rampZone(1024, 44100.0, 0.0f);
    first.settings.zones.roundRobin = true;
    auto second = rampZone(1024, 44100.0, 1000.0f);
    second.settings.zones.roundRobin = true;
    ZoneSynth synth({first, second}, 44100.0, 4);
    // Each hit has ended before the next.
    for (int i = 0; i < 4; ++i)
        synth.voice(i).setADSR(0.0f, 0.1f, 1.0f, 0.001f);

    std::vector<float> heard;
    for (int hit = 0; hit < 4; ++hit) {
        juce::AudioBuffer<float> output(1, 256);
        output.clear();
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
        midi.addEvent(juce::MidiMessage::noteOff(1, 60), 4);
        synth.synth.renderNextBlock(output, midi, 0, 256);
        heard.push_back(output.getSample(0, 0));
    }
    CHECK(heard == std::vector<float>{1.0f, 1001.0f, 1.0f, 1001.0f});
}

TEST_CASE("A zone's velocity fade turns down the notes inside it", "[devices][sampler][3098]") {
    auto zone = rampZone(1024);
    zone.settings.zones.velocityFadeLow = 63;
    ZoneSynth synth({zone});
    synth.voice().setVelocityAmount(1.0f);
    const float soft = synth.play(60, 32.0f / 127.0f, 8).getSample(0, 0);
    ZoneSynth full({rampZone(1024)});
    const float unfaded = full.play(60, 32.0f / 127.0f, 8).getSample(0, 0);
    // Velocity 32 sits half way up a 63-step fade from 1.
    CHECK(soft == Catch::Approx(unfaded * 0.5f).margin(0.02f));
}

TEST_CASE("A zone's root, tune and gain shape what it plays", "[devices][sampler][3098]") {
    auto zone = rampZone(4096);
    zone.settings.rootNote = 48;
    zone.settings.gainDb = -6.0f;
    ZoneSynth octaveUp({zone});
    // An octave above the root reads every other frame, at the zone's gain.
    const auto output = octaveUp.play(60, 1.0f, 8);
    const float gain = juce::Decibels::decibelsToGain(-6.0f);
    CHECK(output.getSample(0, 1) == Catch::Approx(3.0f * gain));

    zone.settings.rootNote = 60;
    zone.settings.gainDb = 0.0f;
    zone.settings.tuneCents = 1200.0f;
    ZoneSynth tuned({zone});
    CHECK(tuned.play(60, 1.0f, 8).getSample(0, 1) == Catch::Approx(3.0f));
}

TEST_CASE("A zone of a list plays its own markers", "[devices][sampler][3098]") {
    auto zone = rampZone(1024);
    zone.settings.region.start = 100 / 44100.0;
    ZoneSynth synth({zone});
    // The parameters' markers are for the one-zone sampler; this zone ignores them.
    synth.voice().setParameterRegion({.start = 500 / 44100.0});
    CHECK(synth.play(60, 1.0f, 8).getSample(0, 0) == Catch::Approx(101.0f));

    zone.regionFromParameters = true;
    ZoneSynth fromParameters({zone});
    fromParameters.voice().setParameterRegion({.start = 500 / 44100.0});
    CHECK(fromParameters.play(60, 1.0f, 8).getSample(0, 0) == Catch::Approx(501.0f));
}

TEST_CASE("A playing note keeps the Sample Start it began with", "[devices][sampler][monolith]") {
    auto zone = rampZone(4096);
    zone.regionFromParameters = true;
    ZoneSynth synth({zone});
    synth.voice().setADSR(0.0f, 0.1f, 1.0f, 0.1f);
    synth.voice().setParameterRegion({.start = 100 / 44100.0});
    juce::AudioBuffer<float> output(1, 64);
    output.clear();
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    synth.synth.renderNextBlock(output, midi, 0, 64);
    CHECK(output.getSample(0, 0) == Catch::Approx(101.0f));

    // Automation steps on to the next note's slice while this note still sounds: the note
    // carries on from where it was instead of falling silent behind the new start.
    synth.voice().setParameterRegion({.start = 2000 / 44100.0});
    output.clear();
    juce::MidiBuffer none;
    synth.synth.renderNextBlock(output, none, 0, 64);
    CHECK(output.getSample(0, 0) == Catch::Approx(165.0f));
}

TEST_CASE("Velocity moves a note's start through the span its markers set",
          "[devices][sampler][monolith]") {
    auto zone = rampZone(12700);
    zone.regionFromParameters = true;
    const auto firstFrame = [&](int velocity, float amount,
                                magda::daw::audio::SamplerRegion markers = {}) {
        ZoneSynth synth({zone});
        synth.voice().setVelocityAmount(0.0f);
        synth.voice().setVelocityStart(amount);
        synth.voice().setParameterRegion(markers);
        return synth.play(60, static_cast<float>(velocity) / 127.0f, 8).getSample(0, 0);
    };

    // The 127 velocities share the file, each starting 100 frames after the one below it.
    CHECK(firstFrame(1, 1.0f) == 1.0f);
    CHECK(firstFrame(2, 1.0f) == Catch::Approx(101.0f));
    CHECK(firstFrame(64, 1.0f) == Catch::Approx(6301.0f));
    CHECK(firstFrame(127, 1.0f) == Catch::Approx(12601.0f));

    CHECK(firstFrame(127, 0.0f) == 1.0f);
    CHECK(firstFrame(127, 0.5f) == Catch::Approx(6301.0f));

    const magda::daw::audio::SamplerRegion slice{.start = 2540 / 44100.0, .end = 5080 / 44100.0};
    CHECK(firstFrame(1, 1.0f, slice) == Catch::Approx(2541.0f));
    CHECK(firstFrame(64, 1.0f, slice) == Catch::Approx(3801.0f));
}

TEST_CASE("A zone's own velocity range is what scans its region", "[devices][sampler][monolith]") {
    // Two halves of one file, each on half the velocities.
    auto soft = rampZone(12800);
    soft.settings.zones.velocityHigh = 63;
    soft.settings.region = {.start = 0.0, .end = 6300 / 44100.0};
    auto loud = soft;
    loud.settings.zones.velocityLow = 64;
    loud.settings.zones.velocityHigh = 127;
    loud.settings.region = {.start = 6400 / 44100.0, .end = 12800 / 44100.0};
    const auto firstFrame = [&](int velocity) {
        ZoneSynth synth({soft, loud});
        synth.voice().setVelocityAmount(0.0f);
        synth.voice().setVelocityStart(1.0f);
        return synth.play(60, static_cast<float>(velocity) / 127.0f, 8).getSample(0, 0);
    };

    CHECK(firstFrame(1) == 1.0f);
    CHECK(firstFrame(22) == Catch::Approx(2101.0f));
    // A zone's lowest velocity is its first frame.
    CHECK(firstFrame(64) == Catch::Approx(6401.0f));
    CHECK(firstFrame(96) == Catch::Approx(9601.0f));
}

TEST_CASE("A held note the mono voice falls back to starts where its own velocity put it",
          "[devices][sampler][monolith]") {
    ZoneSynth synth({rampZone(12700)});
    synth.synth.setVoiceMode(SamplerSynth::Mono);
    synth.voice().setVelocityAmount(0.0f);
    synth.voice().setVelocityStart(1.0f);

    juce::AudioBuffer<float> output(1, 64);
    output.clear();
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(2)), 0);
    midi.addEvent(juce::MidiMessage::noteOn(1, 62, static_cast<juce::uint8>(101)), 16);
    midi.addEvent(juce::MidiMessage::noteOff(1, 62), 32);
    synth.synth.renderNextBlock(output, midi, 0, 64);

    CHECK(output.getSample(0, 0) == Catch::Approx(101.0f));
    CHECK(output.getSample(0, 16) == Catch::Approx(10001.0f));
    CHECK(output.getSample(0, 32) == Catch::Approx(101.0f));
}

TEST_CASE("Vel Start scans a loaded sample by velocity", "[devices][sampler][monolith]") {
    using namespace magda::daw::audio;
    constexpr double kRate = 44100.0;
    constexpr int kBlock = 512;
    constexpr int kFrames = 44100;

    // A rising level, so where a note starts reads off its output.
    juce::TemporaryFile wav(".wav");
    {
        juce::AudioBuffer<float> rise(1, kFrames);
        for (int i = 0; i < kFrames; ++i)
            rise.setSample(0, i, static_cast<float>(i) / kFrames);
        juce::WavAudioFormat format;
        std::unique_ptr<juce::AudioFormatWriter> writer(
            format.createWriterFor(new juce::FileOutputStream(wav.getFile()), kRate, 1, 24, {}, 0));
        REQUIRE(writer != nullptr);
        REQUIRE(writer->writeFromAudioSampleBuffer(rise, 0, kFrames));
    }

    // The level a note is at once its attack has passed.
    constexpr int kSettled = 256;
    const auto level = [&wav](float velStart, int velocity) {
        MagdaSamplerPlugin sampler;
        sampler.loadSample(wav.getFile());
        sampler.setDisplayValue(MagdaSamplerPlugin::kVelAmount, 0.0f);
        sampler.setDisplayValue(MagdaSamplerPlugin::kVelStart, velStart);
        sampler.prepare({.sampleRate = kRate, .maximumBlockSize = kBlock});

        magda::test::DeviceMidiBuffer midi;
        midi.events.push_back(
            {juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(velocity)), 0});
        juce::AudioBuffer<float> audio(2, kBlock);
        audio.clear();
        magda::test::DeviceMidiBuffer out;
        magda::test::DeviceTestBlock block(audio);
        auto& context = block.context;
        context.midiIn = &midi;
        context.midiOut = &out;
        context.isPlaying = true;
        sampler.process(context);
        return audio.getSample(0, kSettled);
    };

    const float played = static_cast<float>(kSettled) / kFrames;
    CHECK(level(0.0f, 64) == Catch::Approx(played).margin(1e-3));
    CHECK(level(1.0f, 1) == Catch::Approx(played).margin(1e-3));
    CHECK(level(1.0f, 64) == Catch::Approx(63.0f / 127.0f + played).margin(1e-3));
    CHECK(level(1.0f, 127) == Catch::Approx(126.0f / 127.0f + played).margin(1e-3));
}

TEST_CASE("Short sampler notes render between their MIDI edges",
          "[devices][sampler][short-notes]") {
    using namespace magda::daw::audio;
    // Include an onset inside the block: JUCE's default batching treats the
    // first event differently from later events.
    for (const int onset : {0, 64}) {
        for (const int length : {1, 16, 31, 32, 128}) {
            CAPTURE(onset, length);
            ZoneSynth zones({rampZone(1024)});
            zones.voice().setADSR(0.001f, 0.1f, 1.0f, 0.1f);
            juce::AudioBuffer<float> output(1, 512);
            output.clear();
            juce::MidiBuffer midi;
            midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), onset);
            midi.addEvent(juce::MidiMessage::noteOff(1, 60), onset + length);
            zones.synth.renderNextBlock(output, midi, 0, 512);
            CHECK(output.getMagnitude(0, onset, length) > 0.0f);
            if (onset > 0)
                CHECK(output.getMagnitude(0, 0, onset) == 0.0f);
        }
    }
}

TEST_CASE("A note a fraction into its sample starts the sample that fraction late",
          "[devices][sampler][2741]") {
    using namespace magda::daw::audio;

    // Frame n reads back as n + 1, and the envelope is open from the first
    // sample, so what the voice read is readable off the output.
    const auto render = [](float fraction) {
        ZoneSynth zones({rampZone(1024)});

        juce::AudioBuffer<float> output(1, 256);
        output.clear();
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 64);
        const std::array<float, 1> fractions{fraction};
        zones.synth.beginBlock(fractions);
        zones.synth.renderNextBlock(output, midi, 0, 256);
        return output;
    };

    const auto onTheSample = render(0.0f);
    CHECK(onTheSample.getSample(0, 63) == 0.0f);
    CHECK(onTheSample.getSample(0, 64) == 1.0f);
    CHECK(onTheSample.getSample(0, 70) == 7.0f);

    // Half a sample late: the first output sample is half way from silence to
    // the first frame, and every one after sits half way between two frames.
    const auto halfLate = render(0.5f);
    CHECK(halfLate.getSample(0, 63) == 0.0f);
    CHECK(halfLate.getSample(0, 64) == 0.5f);
    CHECK(halfLate.getSample(0, 65) == 1.5f);
    CHECK(halfLate.getSample(0, 70) == 6.5f);
}

TEST_CASE("Two note-ons of one pitch inside one sample are two notes", "[devices][sampler][2741]") {
    using namespace magda::daw::audio;
    constexpr double kRate = 44100.0;
    constexpr int kBlock = 512;

    // A steady level, so where a note starts reads off the first samples.
    juce::TemporaryFile wav(".wav");
    {
        juce::AudioBuffer<float> level(1, static_cast<int>(kRate));
        for (int i = 0; i < level.getNumSamples(); ++i)
            level.setSample(0, i, 0.25f);
        juce::WavAudioFormat format;
        std::unique_ptr<juce::AudioFormatWriter> writer(
            format.createWriterFor(new juce::FileOutputStream(wav.getFile()), kRate, 1, 16, {}, 0));
        REQUIRE(writer != nullptr);
        REQUIRE(writer->writeFromAudioSampleBuffer(level, 0, level.getNumSamples()));
    }

    // Note-ons of middle C at each stamp, in samples, and what they render.
    const auto render = [&wav](std::vector<double> stamps) {
        MagdaSamplerPlugin sampler;
        sampler.loadSample(wav.getFile());
        sampler.prepare({.sampleRate = kRate, .maximumBlockSize = kBlock});

        magda::test::DeviceMidiBuffer midi;
        for (const auto stamp : stamps)
            midi.events.push_back(
                {juce::MidiMessage::noteOn(1, 60, 0.9f).withTimeStamp(stamp / kRate), 0});

        juce::AudioBuffer<float> audio(2, kBlock);
        audio.clear();
        magda::test::DeviceMidiBuffer out;
        magda::test::DeviceTestBlock block(audio);
        auto& context = block.context;
        context.midiIn = &midi;
        context.midiOut = &out;
        context.isPlaying = true;
        sampler.process(context);

        const auto* left = audio.getReadPointer(0);
        return std::vector<float>(left, left + kBlock);
    };

    REQUIRE(render({100.2}) != render({100.8}));

    // The second retriggers the pitch before the first has sounded, so what is
    // heard is the second, at its own fraction, rather than the first.
    CHECK(render({100.2, 100.8}) == render({100.8}));

    // The same instant twice is one note routed two ways.
    CHECK(render({100.2, 100.2}) == render({100.2}));
}

TEST_CASE("A held note loops between the loop markers past the sample's end",
          "[devices][sampler][loop]") {
    using namespace magda::daw::audio;
    constexpr double kRate = 44100.0;
    auto zone = rampZone(1024, kRate);
    zone.settings.region = {0.0, 1024 / kRate, true, 256 / kRate, 512 / kRate};
    ZoneSynth synth({zone}, kRate);
    const auto output = synth.play(60, 1.0f, 4096);

    // Frame n reads back as n + 1: past the loop end it wraps to the loop start.
    CHECK(output.getSample(0, 511) == 512.0f);
    CHECK(output.getSample(0, 512) == 257.0f);
    for (int i = 1024; i < 4096; ++i) {
        const float value = output.getSample(0, i);
        REQUIRE(value >= 257.0f);
        REQUIRE(value <= 512.0f);
    }
}

TEST_CASE("A note that starts inside or past the loop plays every pass of it",
          "[devices][sampler][loop]") {
    using namespace magda::daw::audio;
    constexpr double kRate = 44100.0;
    auto zone = rampZone(1024, kRate);
    zone.regionFromParameters = true;
    const auto held = [&](double startFrame) {
        ZoneSynth synth({zone}, kRate);
        synth.voice().setParameterRegion(
            {startFrame / kRate, 1024 / kRate, true, 256 / kRate, 512 / kRate});
        return synth.play(60, 1.0f, 2048);
    };

    // Inside the loop: the first pass runs from the start frame, later ones from the loop start.
    const auto inside = held(400);
    CHECK(inside.getSample(0, 0) == 401.0f);
    CHECK(inside.getSample(0, 112) == 257.0f);
    // Past the loop end: it wraps into the loop at once and sounds there.
    const auto past = held(800);
    for (const auto* output : {&inside, &past})
        for (int i = 112; i < 2048; ++i) {
            const float value = output->getSample(0, i);
            REQUIRE(value >= 257.0f);
            REQUIRE(value <= 512.0f);
        }
}

TEST_CASE("The pitch envelope bends a note by its amount", "[devices][sampler][3096]") {
    using namespace magda::daw::audio;
    constexpr double kRate = 44100.0;
    // A held envelope at full level: the bend is the amount, every frame.
    for (const auto [semitones, step] : {std::pair{0.0f, 1}, std::pair{12.0f, 2}}) {
        CAPTURE(semitones);
        ZoneSynth synth({rampZone(4096, kRate)}, kRate);
        synth.voice().setPitchEnvelope(0.0f, 0.1f, 1.0f, 0.1f, semitones);
        const auto output = synth.play(60, 1.0f, 512);

        for (int i : {0, 1, 100, 511})
            CHECK(output.getSample(0, i) == static_cast<float>(i * step + 1));
    }
}

TEST_CASE("A pitch envelope that decays to nothing returns the note to its pitch",
          "[devices][sampler][3096]") {
    using namespace magda::daw::audio;
    constexpr double kRate = 44100.0;
    ZoneSynth synth({rampZone(1 << 16, kRate)}, kRate);
    synth.voice().setPitchEnvelope(0.0f, 0.01f, 0.0f, 0.1f, -24.0f);
    const auto output = synth.play(60, 1.0f, 4096);

    // Two octaves down at the start reads a quarter frame per sample, then unbent after the decay.
    CHECK(output.getSample(0, 1) - output.getSample(0, 0) == Catch::Approx(0.25f).margin(0.01f));
    CHECK(output.getSample(0, 4000) - output.getSample(0, 3999) == Catch::Approx(1.0f));
}

namespace {

/// One voice holding @p note over a sine at @p hz, through @p filter, for @p frames.
juce::AudioBuffer<float> renderFilteredSine(
    const magda::daw::audio::SamplerVoice::FilterSettings& filter, float hz, int frames,
    int note = 60, float velocity = 1.0f, float envDecay = 1.0f) {
    using namespace magda::daw::audio;
    constexpr double kRate = 48000.0;
    auto zone = rampZone(frames * 4, kRate);
    auto audio = std::make_shared<SampleAudio>(*zone.audio);
    for (int i = 0; i < audio->buffer.getNumSamples(); ++i)
        audio->buffer.setSample(0, i,
                                std::sin(2.0f * juce::MathConstants<float>::pi * hz *
                                         static_cast<float>(i) / static_cast<float>(kRate)));
    zone.audio = audio;
    zone.settings.rootNote = note;
    ZoneSynth synth({zone}, kRate);
    auto& voice = synth.voice();
    voice.setFilterEnvelope(0.0f, envDecay, 0.0f, 0.1f);
    voice.setFilter(filter);
    voice.prepareFilter(kRate);
    return synth.play(note, velocity, frames, 2);
}

}  // namespace

TEST_CASE("Each low-pass filter type turns down a tone far above its cutoff",
          "[devices][sampler][3097]") {
    using Settings = magda::daw::audio::SamplerVoice::FilterSettings;
    const auto open = renderFilteredSine(Settings{}, 8000.0f, 9600);
    const float openLevel = open.getRMSLevel(0, 4800, 4800);
    REQUIRE(openLevel > 0.5f);

    // Every type but the comb, whose peaks run up the harmonics.
    for (int family = 0; family < static_cast<int>(magda::devices::faust::FilterFamily::Comb);
         ++family) {
        CAPTURE(family);
        Settings filter;
        filter.family = family;
        filter.cutoffHz = 200.0f;
        const auto filtered = renderFilteredSine(filter, 8000.0f, 9600);
        CHECK(filtered.getRMSLevel(0, 4800, 4800) < openLevel * 0.05f);
        // A mono sample still reaches both sides.
        CHECK(filtered.getRMSLevel(1, 4800, 4800) == filtered.getRMSLevel(0, 4800, 4800));
    }
}

TEST_CASE("A mode the filter type lacks plays as low-pass", "[devices][sampler][3097]") {
    magda::daw::audio::SamplerVoice::FilterSettings filter;
    filter.family = static_cast<int>(magda::devices::faust::FilterFamily::Ladder);
    filter.mode = 3;
    filter.cutoffHz = 5000.0f;
    const auto output = renderFilteredSine(filter, 200.0f, 9600);
    CHECK(output.getRMSLevel(0, 4800, 4800) > 0.5f);
}

TEST_CASE("The filter envelope opens the filter and closes it again", "[devices][sampler][3097]") {
    magda::daw::audio::SamplerVoice::FilterSettings filter;
    filter.family = static_cast<int>(magda::devices::faust::FilterFamily::SVF);
    filter.cutoffHz = 100.0f;
    filter.envelopeSemitones = 72.0f;
    const auto output = renderFilteredSine(filter, 4000.0f, 48000, 60, 1.0f, 0.05f);
    // Six octaves up at the peak passes 4 kHz; decayed to nothing, 100 Hz does not.
    CHECK(output.getRMSLevel(0, 0, 480) > 0.3f);
    CHECK(output.getRMSLevel(0, 24000, 4800) < 0.01f);
}

TEST_CASE("Key tracking and velocity move the cutoff", "[devices][sampler][3097]") {
    using Settings = magda::daw::audio::SamplerVoice::FilterSettings;
    Settings filter;
    filter.family = static_cast<int>(magda::devices::faust::FilterFamily::SVF);
    filter.cutoffHz = 500.0f;

    const auto level = [](const juce::AudioBuffer<float>& output) {
        return output.getRMSLevel(0, 4800, 4800);
    };
    const float untracked = level(renderFilteredSine(filter, 4000.0f, 9600, 84));
    filter.keyTrack = 1.0f;
    // Two octaves above middle C opens a fully tracking filter two octaves.
    const float tracked = level(renderFilteredSine(filter, 4000.0f, 9600, 84));
    CHECK(tracked > untracked * 4.0f);

    filter.keyTrack = 0.0f;
    filter.cutoffHz = 4000.0f;
    filter.velocity = 1.0f;
    const float loud = level(renderFilteredSine(filter, 2000.0f, 9600, 60, 1.0f));
    const float soft = level(renderFilteredSine(filter, 2000.0f, 9600, 60, 0.25f));
    CHECK(soft < loud * 0.2f);
}

TEST_CASE("A new sampler has its filter off", "[devices][sampler][3097]") {
    magda::daw::audio::MagdaSamplerPlugin sampler;
    CHECK(sampler.displayValue(magda::daw::audio::MagdaSamplerPlugin::kFilterType) == 0.0f);
}

TEST_CASE("More poles turn a tone above the cutoff down further", "[devices][sampler][3097]") {
    magda::daw::audio::SamplerVoice::FilterSettings filter;
    filter.family = static_cast<int>(magda::devices::faust::FilterFamily::SVF);
    filter.cutoffHz = 500.0f;
    float previous = 1.0f;
    for (int poles = 0; poles < 3; ++poles) {
        CAPTURE(poles);
        filter.poleIndex = poles;
        const float level = renderFilteredSine(filter, 2000.0f, 9600).getRMSLevel(0, 4800, 4800);
        // Two octaves up: about 24, 48 and 72 dB down.
        CHECK(level < previous * 0.2f);
        previous = level;
    }
}

TEST_CASE("Notch+ cuts its cutoff and lifts the peaks either side", "[devices][sampler][3097]") {
    magda::daw::audio::SamplerVoice::FilterSettings filter;
    filter.family = static_cast<int>(magda::devices::faust::FilterFamily::SVF);
    filter.mode = magda::devices::faust::kNotchPlusMode;
    filter.cutoffHz = 1000.0f;
    filter.resonance = 1.0f;
    const auto level = [&](float hz) {
        return renderFilteredSine(filter, hz, 9600).getRMSLevel(0, 4800, 4800);
    };
    const float open = 1.0f / std::sqrt(2.0f);
    CHECK(level(1000.0f) < open * 0.05f);
    CHECK(level(1414.2f) > open * 1.5f);
    CHECK(level(707.1f) > open * 1.5f);
}

TEST_CASE("The comb passes the cutoff's harmonics and cuts between them",
          "[devices][sampler][3097]") {
    magda::daw::audio::SamplerVoice::FilterSettings filter;
    filter.family = static_cast<int>(magda::devices::faust::FilterFamily::Comb);
    filter.cutoffHz = 1000.0f;
    const auto level = [&](float hz) {
        return renderFilteredSine(filter, hz, 9600).getRMSLevel(0, 4800, 4800);
    };
    CHECK(level(2000.0f) > 0.5f);
    CHECK(level(1500.0f) < 0.02f);

    // Minus moves the peaks onto the odd half-harmonics.
    filter.mode = 1;
    CHECK(level(1500.0f) > 0.5f);
    CHECK(level(2000.0f) < 0.02f);
}

namespace {

/// A recording of one constant level, with @p takes more performances at other levels.
SamplerZone levelRecording(int takes, float level = 0.1f) {
    const auto flat = [](float value) {
        auto audio = std::make_shared<magda::daw::audio::SampleAudio>();
        audio->buffer.setSize(1, 44100);
        audio->sourceRate = 44100.0;
        juce::FloatVectorOperations::fill(audio->buffer.getWritePointer(0), value, 44100);
        return audio;
    };
    SamplerZone zone;
    zone.audio = flat(level);
    zone.recording = true;
    for (int i = 0; i < takes; ++i)
        zone.takes.push_back(flat(level * static_cast<float>(i + 2)));
    return zone;
}

/// The level a note settles at when @p timbre comes before it.
float struck(ZoneSynth& synth, int velocity, int timbre = 64) {
    juce::AudioBuffer<float> output(1, 4096);
    output.clear();
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::controllerEvent(2, 74, timbre), 0);
    midi.addEvent(juce::MidiMessage::noteOn(2, 60, static_cast<juce::uint8>(velocity)), 0);
    synth.synth.renderNextBlock(output, midi, 0, 4096);
    return output.getSample(0, 4000);
}

}  // namespace

TEST_CASE("Each repeat of a recording's sound plays its next take", "[devices][sampler][takes]") {
    ZoneSynth synth({levelRecording(2)});
    synth.voice().setVelocityAmount(0.0f);
    synth.voice().setTouch(0.001f, 1.0f);
    const auto level = [&](int velocity) { return struck(synth, velocity); };

    CHECK(level(9) == Catch::Approx(0.1f).margin(1e-6));
    CHECK(level(9) == Catch::Approx(0.2f).epsilon(0.01));
    // Another sound counts for itself.
    CHECK(level(10) == Catch::Approx(0.1f).margin(1e-6));
    CHECK(level(9) == Catch::Approx(0.3f).epsilon(0.01));
    CHECK(level(9) == Catch::Approx(0.1f).epsilon(0.01));
    synth.synth.restartTakes();
    CHECK(level(9) == Catch::Approx(0.1f).margin(1e-6));

    synth.synth.restartTakes();
    synth.voice().setTouch(0.0f, 1.0f);
    for (int i = 0; i < 3; ++i)
        CHECK(level(9) == Catch::Approx(0.1f).margin(1e-6));
}

TEST_CASE("Repeats of a recording without takes still differ, and other samples never do",
          "[devices][sampler][takes]") {
    for (const bool recording : {true, false}) {
        auto zone = levelRecording(0);
        zone.recording = recording;
        ZoneSynth synth({zone});
        synth.voice().setVelocityAmount(0.0f);
        synth.voice().setTouch(0.5f, 1.0f);
        const float first = struck(synth, 9), second = struck(synth, 9);
        CHECK(first == Catch::Approx(0.1f).margin(1e-6));
        CHECK((std::abs(second - first) > 1e-3f) == recording);
        CHECK((std::abs(struck(synth, 50, 127) - 0.1f) > 1e-2f) == recording);
    }
}

TEST_CASE("A note's timbre is its accent", "[devices][sampler][takes]") {
    ZoneSynth synth({levelRecording(0)});
    synth.voice().setVelocityAmount(0.0f);
    synth.voice().setTouch(0.0f, 1.0f);
    CHECK(struck(synth, 1, 0) < 0.04f);
    CHECK(struck(synth, 1, 32) < 0.07f);
    CHECK(struck(synth, 1, 64) == Catch::Approx(0.1f).margin(1e-6));
    CHECK(struck(synth, 1, 127) > 0.14f);

    // A loud sound saturates instead of passing full scale.
    ZoneSynth loud({levelRecording(0, 0.95f)});
    loud.voice().setVelocityAmount(0.0f);
    loud.voice().setTouch(0.0f, 1.0f);
    CHECK(struck(loud, 1, 127) < 1.05f);

    synth.voice().setTouch(0.0f, 0.0f);
    CHECK(struck(synth, 1, 0) == Catch::Approx(0.1f).margin(1e-6));
}

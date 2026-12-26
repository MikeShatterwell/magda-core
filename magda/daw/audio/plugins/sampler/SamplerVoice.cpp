// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "plugins/sampler/SamplerVoice.hpp"

#include <algorithm>
#include <cmath>

#include "core/MpeWire.hpp"

namespace magda::daw::audio {

//==============================================================================
// SamplerPlayback
//==============================================================================

SamplerPlayback::SamplerPlayback() {
    publish({});
}

void SamplerPlayback::publish(SamplerZoneMap map) {
    map.generation = nextGeneration_++;
    auto next = std::make_shared<const SamplerZoneMap>(std::move(map));
    latest_.store(next.get(), std::memory_order_release);
    if (current_ != nullptr)
        retired_.push_back(std::move(current_));
    current_ = std::move(next);
    releaseRetired();
}

void SamplerPlayback::releaseRetired() {
    // Every block reads the latest map, so one acknowledged as no longer read never is again.
    const auto inUse = acknowledged_.load(std::memory_order_acquire);
    std::erase_if(retired_, [inUse](const auto& map) { return map->generation < inUse; });
}

//==============================================================================
// SamplerVoice Implementation
//==============================================================================

SamplerVoice::SamplerVoice() {
    adsrParams.attack = 0.001f;
    adsrParams.decay = 0.1f;
    adsrParams.sustain = 1.0f;
    adsrParams.release = 0.1f;
    adsr.setParameters(adsrParams);

    pitchEnvParams.attack = 0.001f;
    pitchEnvParams.decay = 0.2f;
    pitchEnvParams.sustain = 0.0f;
    pitchEnvParams.release = 0.1f;
    pitchEnv.setParameters(pitchEnvParams);

    filterEnvParams.attack = 0.001f;
    filterEnvParams.decay = 0.3f;
    filterEnvParams.sustain = 0.0f;
    filterEnvParams.release = 0.1f;
    filterEnv.setParameters(filterEnvParams);
}

namespace {
// No-op when nothing changed. updateVoiceParameters() calls this every block,
// and juce::ADSR::setParameters() recomputes releaseRate from `sustain`,
// clobbering the rate noteOff() derived from the live envelope level. Doing
// that every block while a voice is releasing stretches the release far past
// its set time, so only push to the ADSR when a value actually changes.
void setStagesIfChanged(juce::ADSR& envelope, juce::ADSR::Parameters& current, float attack,
                        float decay, float sustain, float release) {
    if (attack == current.attack && decay == current.decay && sustain == current.sustain &&
        release == current.release)
        return;
    current = {attack, decay, sustain, release};
    envelope.setParameters(current);
}
}  // namespace

void SamplerVoice::apply(const SamplerVoiceSettings& settings) {
    const auto& amp = settings.amp;
    setADSR(amp.attack, amp.decay, amp.sustain, amp.release);
    setPitchOffset(settings.pitchSemitones, settings.fineCents);
    const auto& pitch = settings.pitchEnvelope;
    setPitchEnvelope(pitch.attack, pitch.decay, pitch.sustain, pitch.release,
                     settings.pitchEnvelopeSemitones);
    setFilter(settings.filter);
    const auto& filter = settings.filterEnvelope;
    setFilterEnvelope(filter.attack, filter.decay, filter.sustain, filter.release);
    setParameterRegion(settings.parameterRegion);
    setVelocityAmount(settings.velocityAmount);
    setVelocityStart(settings.velocityStart);
    setTouch(settings.takes, settings.accent);
}

void SamplerVoice::setADSR(float attack, float decay, float sustain, float release) {
    setStagesIfChanged(adsr, adsrParams, attack, decay, sustain, release);
}

void SamplerVoice::setPitchEnvelope(float attack, float decay, float sustain, float release,
                                    float semitones) {
    setStagesIfChanged(pitchEnv, pitchEnvParams, attack, decay, sustain, release);
    pitchEnvSemitones = semitones;
}

void SamplerVoice::setFilterEnvelope(float attack, float decay, float sustain, float release) {
    setStagesIfChanged(filterEnv, filterEnvParams, attack, decay, sustain, release);
}

void SamplerVoice::prepareFilter(double sampleRate) {
    if (filter == nullptr)
        filter = std::make_unique<devices::faust::FilterBank>();
    // Fast enough to follow a pluck's filter envelope, slow enough not to zipper.
    constexpr float kVoiceSmoothingSeconds = 0.001f;
    filter->prepare(sampleRate, kVoiceSmoothingSeconds);
    activeFilterDsp = -1;
}

float SamplerVoice::filterCutoffHz(float envelopeLevel) const {
    const float semitones =
        filterSettings.keyTrack * static_cast<float>(playingNote - 60) +
        filterSettings.envelopeSemitones * envelopeLevel -
        filterSettings.velocity * (1.0f - noteVelocity) * kVelocityRangeSemitones;
    return filterSettings.cutoffHz * std::exp2(semitones / 12.0f);
}

void SamplerVoice::setPitchOffset(float semitones, float cents) {
    pitchSemitones = semitones;
    fineCents = cents;
}

double SamplerVoice::pitchRatioForNote(int midiNoteNumber) const {
    // (target freq / root freq) * (source SR / playback SR)
    double noteWithOffset = midiNoteNumber + pitchSemitones +
                            (fineCents + takeCents_ + zone_->settings.tuneCents) / 100.0;
    auto baseNote = static_cast<int>(std::floor(noteWithOffset));
    double noteHz = juce::MidiMessage::getMidiNoteInHertz(baseNote);
    double fractional = noteWithOffset - static_cast<double>(baseNote);
    if (fractional != 0.0)  // fractional semitones -> exponential
        noteHz *= std::pow(2.0, fractional / 12.0);

    double rootHz = juce::MidiMessage::getMidiNoteInHertz(zone_->settings.rootNote);
    return (noteHz / rootHz) * (zone_->audio->sourceRate / getSampleRate());
}

void SamplerVoice::beginGlide() {
    glideSamplesRemaining = static_cast<int>(glideSeconds * getSampleRate());
    if (glideSamplesRemaining > 0)
        glideIncrement = (targetPitchRatio - pitchRatio) / glideSamplesRemaining;
    else
        pitchRatio = targetPitchRatio;
}

void SamplerVoice::glideToNote(int midiNoteNumber) {
    if (zone_ == nullptr || !zone_->hasAudio())
        return;
    targetPitchRatio = pitchRatioForNote(midiNoteNumber);
    playingNote = midiNoteNumber;
    if (glideSeconds > 0.0)
        beginGlide();  // slur to the new pitch, no envelope/position change
    else {
        pitchRatio = targetPitchRatio;
        glideSamplesRemaining = 0;
    }
}

bool SamplerVoice::canPlaySound(juce::SynthesiserSound* sound) {
    return dynamic_cast<SamplerSound*>(sound) != nullptr;
}

void SamplerVoice::startNote(int midiNoteNumber, float velocity, juce::SynthesiserSound*,
                             int /*currentPitchWheelPosition*/) {
    // Started with no zone, it renders nothing and frees itself on its first block.
    if (zone_ == nullptr || !zone_->hasAudio())
        return;

    velocityGain = 1.0f - velAmount * (1.0f - velocity);
    zoneGain = juce::Decibels::decibelsToGain(zone_->settings.gainDb);
    noteVelocity = velocity;
    playingNote = midiNoteNumber;
    chooseTake();

    targetPitchRatio = pitchRatioForNote(midiNoteNumber);
    if (glideSeconds > 0.0 && glidePrimed)
        beginGlide();  // portamento from the previously played note
    else {
        pitchRatio = targetPitchRatio;
        glideSamplesRemaining = 0;
    }
    glidePrimed = true;

    // A note a fraction into its sample reads that far before the first frame
    // on it, so the sample begins at the note's own instant (#2741).
    const auto fraction = synth_ != nullptr ? synth_->eventFraction() : 0.0f;
    const double length = zone_->audio->lengthSeconds();
    const auto& markers = region();
    const double start = juce::jlimit(0.0, length, markers.start);
    const double end = markers.end > 0.0 ? juce::jlimit(start, length, markers.end) : length;
    // Sample Start is read once, here: a later change (automation stepping to the next note's
    // slice) must not move this note, or the frames it is playing fall behind the new first
    // frame and go silent. Velocity moves it toward the end by its share of the zone's range.
    noteStartFrame = (start + static_cast<double>(velStart) * velocityPosition_ * (end - start)) *
                     zone_->audio->sourceRate;
    sourceSamplePosition = noteStartFrame - fraction * pitchRatio;

    adsr.setSampleRate(getSampleRate());
    adsr.setParameters(adsrParams);
    adsr.noteOn();
    pitchEnv.setSampleRate(getSampleRate());
    pitchEnv.setParameters(pitchEnvParams);
    pitchEnv.noteOn();
    filterEnv.setSampleRate(getSampleRate());
    filterEnv.setParameters(filterEnvParams);
    filterEnv.noteOn();
    // A new note starts the filter from silence rather than the last note's ringing.
    if (filter != nullptr && filterSettings.family >= 0 &&
        filterSettings.family < devices::faust::kFilterFamilyCount)
        filter->reset(static_cast<devices::faust::FilterFamily>(filterSettings.family),
                      filterSettings.mode, filterSettings.poleIndex);
}

void SamplerVoice::chooseTake() {
    audio_ = zone_->audio.get();
    takeCents_ = 0.0f;
    float gain = 0.0f, tilt = 0.0f, accent = 0.0f;
    if (zone_->recording) {
        accent = strike_.accent * accentAmount_;
        if (strike_.turn > 0 && takesAmount_ > 0.0f) {
            const auto& takes = zone_->takes;
            const auto take = static_cast<std::size_t>(strike_.turn) % (takes.size() + 1);
            if (take > 0)
                audio_ = takes[take - 1].get();
            // Cents, dB and tilt of the repeats. A real take needs less help to sound new.
            static constexpr float kShades[][3] = {{-3.0f, -0.7f, 1.6f}, {2.4f, 0.4f, -1.8f},
                                                   {-1.4f, 0.6f, 0.9f},  {3.4f, -0.5f, -1.0f},
                                                   {-3.8f, 0.2f, -1.4f}, {1.2f, -0.9f, 2.0f},
                                                   {-0.8f, 0.8f, -0.6f}};
            const auto& shade =
                kShades[static_cast<std::size_t>(strike_.turn - 1) % std::size(kShades)];
            const float amount = 2.0f * takesAmount_ * (takes.empty() ? 1.0f : 0.5f);
            takeCents_ = shade[0] * amount;
            gain = shade[1] * amount;
            tilt = shade[2] * amount;
        }
    }
    touch_.start(accent, gain, tilt, getSampleRate());
}

void SamplerVoice::stopNote(float /*velocity*/, bool allowTailOff) {
    if (allowTailOff) {
        adsr.noteOff();
        pitchEnv.noteOff();
        filterEnv.noteOff();
    } else {
        adsr.reset();
        pitchEnv.reset();
        filterEnv.reset();
        clearCurrentNote();
    }
}

void SamplerVoice::renderNextBlock(juce::AudioBuffer<float>& outputBuffer, int startSample,
                                   int numSamples) {
    if (zone_ == nullptr || !zone_->hasAudio() || audio_ == nullptr) {
        clearCurrentNote();
        return;
    }

    const auto& audio = *audio_;
    const int totalSamples = audio.buffer.getNumSamples();
    const int outChannels = outputBuffer.getNumChannels();
    // The voice's filter is stereo, so a voice renders at most two channels.
    const int numChannels = juce::jmin(outChannels, audio.buffer.getNumChannels(), 2);
    const bool monoFanout = numChannels == 1 && outChannels > 1;

    // Markers past the end of the file clamp to it.
    const auto& markers = region();
    const double length = audio.lengthSeconds();
    const auto frames = [&](double seconds) {
        return juce::jlimit(0.0, length, seconds) * audio.sourceRate;
    };
    const double sampleEndSample = markers.end > 0.0 ? frames(markers.end) : 0.0;
    const double loopStartSample = frames(markers.loopStart);
    const double loopEndSample = frames(markers.loopEnd);
    const bool looping = markers.loop && loopEndSample > loopStartSample;

    const bool filtering = filter != nullptr && filterSettings.family >= 0 &&
                           filterSettings.family < devices::faust::kFilterFamilyCount;
    const auto family = static_cast<devices::faust::FilterFamily>(filterSettings.family);
    // A switch of type, mode or poles can land on a dsp with stale state.
    const int dsp = filtering ? devices::faust::filterDspFor(family, filterSettings.mode,
                                                             filterSettings.poleIndex)
                              : -1;
    if (filtering && dsp != activeFilterDsp)
        filter->reset(family, filterSettings.mode, filterSettings.poleIndex);
    activeFilterDsp = dsp;

    float* const* const out = outputBuffer.getArrayOfWritePointers();
    float dry[2][kFilterChunk];
    float wet[2][kFilterChunk];
    const float* const dryChannels[2] = {dry[0], dry[1]};
    float* const dryWrite[2] = {dry[0], dry[1]};
    float* const wetChannels[2] = {wet[0], wet[1]};
    double positions[kFilterChunk];
    float gains[kFilterChunk];
    // Behind the first frame is silence rather than trimmed material, and a note that falls
    // part way into its sample starts there.
    int firstFrame = juce::jmax(0, static_cast<int>(noteStartFrame));

    bool ended = false;
    for (int done = 0; done < numSamples && !ended;) {
        const int chunk = juce::jmin(kFilterChunk, numSamples - done);
        float filterEnvAtStart = 0.0f;
        int rendered = 0;
        for (; rendered < chunk; ++rendered) {
            float envLevel = adsr.getNextSample();
            const float pitchEnvLevel = pitchEnv.getNextSample();
            const float filterEnvLevel = filterEnv.getNextSample();
            if (rendered == 0)
                filterEnvAtStart = filterEnvLevel;

            if (!adsr.isActive()) {
                ended = true;
                break;
            }

            // Loop wrap before reading — ensure position is valid
            if (looping && sourceSamplePosition >= loopEndSample) {
                double loopLen = loopEndSample - loopStartSample;
                sourceSamplePosition =
                    loopStartSample + std::fmod(sourceSamplePosition - loopStartSample, loopLen);
                // Only the first pass starts at the note's frame: below it the loop is material,
                // or a note started inside or past the loop is silent on every pass.
                noteStartFrame = 0.0;
                firstFrame = 0;
            }

            // Stop at sample end (if set) or end of file — skip when looping
            if (!looping) {
                const int pos0 = static_cast<int>(std::floor(sourceSamplePosition));
                int endLimit =
                    (sampleEndSample > 0.0) ? static_cast<int>(sampleEndSample) : totalSamples - 1;
                if (pos0 >= endLimit) {
                    ended = true;
                    break;
                }
            }

            positions[rendered] = sourceSamplePosition;
            gains[rendered] = envLevel * velocityGain * zoneGain;

            sourceSamplePosition +=
                pitchEnvSemitones != 0.0f
                    ? pitchRatio * std::exp2(pitchEnvLevel * pitchEnvSemitones / 12.0f)
                    : pitchRatio;

            // Advance portamento toward the target pitch.
            if (glideSamplesRemaining > 0) {
                pitchRatio += glideIncrement;
                if (--glideSamplesRemaining == 0)
                    pitchRatio = targetPitchRatio;
            }
        }

        if (rendered > 0) {
            readFrames(audio, positions, rendered, firstFrame, dryWrite, numChannels);
            for (int ch = 0; ch < numChannels; ++ch)
                for (int i = 0; i < rendered; ++i)
                    dry[ch][i] *= gains[i];
            touch_.process(dryWrite, numChannels, rendered);
        }

        const float* const* voiceOut = dryChannels;
        if (filtering && rendered > 0) {
            if (numChannels == 1)
                std::copy_n(dry[0], rendered, dry[1]);
            filter->process(family, filterSettings.mode, filterSettings.poleIndex,
                            filterCutoffHz(filterEnvAtStart), filterSettings.resonance, dryChannels,
                            wetChannels, rendered);
            voiceOut = wetChannels;
        }

        // A mono source feeds every output channel.
        for (int ch = 0; ch < (monoFanout ? outChannels : numChannels); ++ch) {
            const float* voice = voiceOut[monoFanout ? 0 : ch];
            float* dest = out[ch] + startSample + done;
            for (int i = 0; i < rendered; ++i)
                dest[i] += voice[i];
        }
        done += rendered;
    }

    if (ended || !adsr.isActive())
        clearCurrentNote();
}

void SamplerVoice::readFrames(const SampleAudio& audio, const double* positions, int count,
                              int firstFrame, float* const* out, int numChannels) {
    const int totalSamples = audio.buffer.getNumSamples();
    for (int i = 0; i < count; ++i) {
        const auto whole = std::floor(positions[i]);
        const int pos0 = juce::jmin(totalSamples - 1, static_cast<int>(whole));
        const auto frac = static_cast<float>(positions[i] - whole);
        for (int ch = 0; ch < numChannels; ++ch) {
            const float* data = audio.buffer.getReadPointer(ch);
            const float s0 = pos0 >= firstFrame ? data[pos0] : 0.0f;
            const float s1 =
                (pos0 + 1 >= firstFrame && pos0 + 1 < totalSamples) ? data[pos0 + 1] : 0.0f;
            out[ch][i] = s0 + frac * (s1 - s0);
        }
    }
}

//==============================================================================
// SamplerTouch
//==============================================================================

void SamplerTouch::start(float accent, float gainDb, float tiltDb, double sampleRate) {
    on_ = accent != 0.0f || gainDb != 0.0f || tiltDb != 0.0f;
    state_ = {};
    if (!on_)
        return;
    const auto step = [sampleRate](float hz) {
        return 1.0f -
               std::exp(-juce::MathConstants<float>::twoPi * hz / static_cast<float>(sampleRate));
    };
    const float hard = juce::jmax(0.0f, accent), soft = juce::jmax(0.0f, -accent);
    low_ = juce::Decibels::decibelsToGain(gainDb - tiltDb * 0.5f);
    high_ = juce::Decibels::decibelsToGain(gainDb + tiltDb * 0.5f);
    tiltStep_ = step(900.0f);
    biteStep_ = step(2200.0f);
    bite_ = 0.6f * hard;
    drive_ = 1.5f * hard;
    punch_ = 0.4f * hard;
    punchFade_ = std::exp(-1.0f / (0.045f * static_cast<float>(sampleRate)));
    // Two gentle poles, from open at rest down to 1.2 kHz.
    darkStep_ = soft > 0.0f ? step(16000.0f * std::pow(1200.0f / 16000.0f, soft)) : 1.0f;
    level_ = juce::Decibels::decibelsToGain(-13.0f * soft);
}

void SamplerTouch::process(float* const* channels, int numChannels, int frames) {
    if (!on_)
        return;
    const float top = drive_ > 0.0f ? 1.0f / std::tanh(drive_) : 1.0f;
    float punch = punch_;
    for (int ch = 0; ch < numChannels; ++ch) {
        auto& [tilt, bite, darkA, darkB] = state_[static_cast<std::size_t>(ch)];
        punch = punch_;
        for (int i = 0; i < frames; ++i) {
            float x = channels[ch][i];
            tilt += tiltStep_ * (x - tilt);
            x = tilt * low_ + (x - tilt) * high_;
            if (drive_ > 0.0f) {
                bite += biteStep_ * (x - bite);
                x = (x + (x - bite) * bite_) * (1.0f + punch);
                x = std::tanh(drive_ * x) * top;
                punch *= punchFade_;
            } else if (darkStep_ < 1.0f) {
                darkA += darkStep_ * (x - darkA);
                darkB += darkStep_ * (darkA - darkB);
                x = darkB * level_;
            }
            channels[ch][i] = x;
        }
    }
    punch_ = punch;
}

//==============================================================================
// SamplerSynth (Poly / Mono / Legato + glide)
//==============================================================================

void SamplerSynth::apply(const SamplerVoiceSettings& settings) {
    voiceMode = juce::jlimit(0, 2, settings.voiceMode);
    glideSeconds = settings.glideSeconds;
    for (int i = 0; i < getNumVoices(); ++i)
        if (auto* voice = dynamic_cast<SamplerVoice*>(getVoice(i)))
            voice->apply(settings);
}

SamplerVoice* SamplerSynth::monoVoice() {
    for (int i = 0; i < getNumVoices(); ++i)
        if (auto* v = dynamic_cast<SamplerVoice*>(getVoice(i)))
            return v;
    return nullptr;
}

void SamplerSynth::handleMidiEvent(const juce::MidiMessage& message) {
    // Called in buffer order, which is the order beginBlock() was given.
    currentFraction_ = nextEvent_ < fractions_.size() ? fractions_[nextEvent_] : 0.0f;
    ++nextEvent_;
    if (message.isControllerOfType(magda::mpe::kTimbreController))
        timbre_[static_cast<std::size_t>(message.getChannel())] = message.getControllerValue();
    juce::Synthesiser::handleMidiEvent(message);
}

SamplerSynth::SamplerSynth() {
    // JUCE otherwise batches MIDI edges less than 32 samples apart. A short
    // note can then release an envelope that has never rendered, making the
    // whole note silent depending on its position within the block.
    setMinimumRenderingSubdivisionSize(1, true);

    // One entry per pitch at most: noteOn() removes a pitch before pushing it.
    heldNotes.reserve(128);
    // Past this many zones under one note and velocity, the rest stay silent.
    picked_.reserve(128);
    restartTakes();
}

void SamplerSynth::restartTakes() {
    turns_.fill(0);
    timbre_.fill(magda::mpe::kTimbreRest);
}

void SamplerSynth::pickZones(int note, float velocity) {
    picked_.clear();
    if (zoneMap_ == nullptr || note < 0 || note > 127)
        return;

    // As a rack routes its chains: every zone that answers plays, except that those set to
    // round robin take one note-on each between them, faded zones at a scaled velocity.
    const int midiVelocity = juce::jlimit(1, 127, juce::roundToInt(velocity * 127.0f));
    const auto gainOf = [note, midiVelocity](const SamplerZone& zone) {
        return zone.hasAudio() ? zone.settings.zones.gainFor(note, midiVelocity) : 0.0f;
    };

    int turns = 0;
    for (const auto& zone : zoneMap_->zones)
        if (gainOf(zone) > 0.0f && zone.settings.zones.roundRobin)
            ++turns;
    int turn = turns > 0 ? static_cast<int>(nextTurn_++ % static_cast<std::uint32_t>(turns)) : -1;

    for (const auto& zone : zoneMap_->zones) {
        const float gain = gainOf(zone);
        if (gain <= 0.0f || picked_.size() == picked_.capacity())
            continue;
        if (zone.settings.zones.roundRobin && turn-- != 0)
            continue;
        const auto& range = zone.settings.zones;
        const int steps = juce::jmax(1, range.velocityHigh - range.velocityLow + 1);
        const int step = juce::jlimit(0, steps - 1, midiVelocity - range.velocityLow);
        picked_.push_back({&zone, velocity * gain, static_cast<float>(step) / steps});
    }
}

void SamplerSynth::startZone(SamplerVoice* voice, const PickedZone& picked, int midiChannel,
                             int note, SamplerStrike strike) {
    auto sound = getSound(0);
    if (voice == nullptr || sound == nullptr)
        return;
    voice->assignZone(picked.zone, zoneMap_ != nullptr ? zoneMap_->generation : 0, picked.position,
                      strike);
    startVoice(voice, sound.get(), midiChannel, note, picked.velocity);
}

void SamplerSynth::noteOn(int midiChannel, int midiNoteNumber, float velocity) {
    const int rest = magda::mpe::kTimbreRest;
    const int timbre = timbre_[static_cast<std::size_t>(juce::jlimit(0, 16, midiChannel))];
    const float span = timbre < rest ? static_cast<float>(rest) : static_cast<float>(127 - rest);
    auto& turn =
        turns_[static_cast<std::size_t>(juce::jlimit(0, 127, juce::roundToInt(velocity * 127.0f)))];
    const SamplerStrike strike{turn, static_cast<float>(timbre - rest) / span};
    // 420 is whole rounds of one to four takes and of the seven shades.
    turn = (turn + 1) % 420;
    if (voiceMode == Poly) {
        pickZones(midiNoteNumber, velocity);
        const juce::ScopedLock sl(lock);
        auto sound = getSound(0);
        if (sound == nullptr)
            return;
        // A note still ringing is stopped first, as juce::Synthesiser::noteOn does.
        for (int i = 0; i < getNumVoices(); ++i) {
            auto* voice = getVoice(i);
            if (voice->getCurrentlyPlayingNote() == midiNoteNumber &&
                voice->isPlayingChannel(midiChannel))
                stopVoice(voice, 1.0f, true);
        }
        // Every zone that answers sounds, each on its own voice.
        for (const auto& picked : picked_)
            startZone(dynamic_cast<SamplerVoice*>(findFreeVoice(
                          sound.get(), midiChannel, midiNoteNumber, isNoteStealingEnabled())),
                      picked, midiChannel, midiNoteNumber, strike);
        return;
    }

    heldVelocity_[static_cast<size_t>(juce::jlimit(0, 127, midiNoteNumber))] = velocity;
    heldStrike_[static_cast<size_t>(juce::jlimit(0, 127, midiNoteNumber))] = strike;
    heldNotes.erase(std::remove(heldNotes.begin(), heldNotes.end(), midiNoteNumber),
                    heldNotes.end());
    const bool alreadySounding = !heldNotes.empty();
    heldNotes.push_back(midiNoteNumber);

    auto* v = monoVoice();
    if (v == nullptr)
        return;
    v->setGlideSeconds(glideSeconds);

    // One voice plays one zone: the first that answers.
    if (voiceMode == Legato && alreadySounding && v->isVoiceActive()) {
        v->glideToNote(midiNoteNumber);  // slur: no re-attack
        return;
    }
    pickZones(midiNoteNumber, velocity);
    if (!picked_.empty())
        startZone(v, picked_.front(), midiChannel, midiNoteNumber, strike);  // retrigger
}

void SamplerSynth::noteOff(int midiChannel, int midiNoteNumber, float velocity, bool allowTailOff) {
    if (voiceMode == Poly) {
        juce::Synthesiser::noteOff(midiChannel, midiNoteNumber, velocity, allowTailOff);
        return;
    }

    heldNotes.erase(std::remove(heldNotes.begin(), heldNotes.end(), midiNoteNumber),
                    heldNotes.end());

    auto* v = monoVoice();
    if (v == nullptr)
        return;

    if (heldNotes.empty()) {
        stopVoice(v, velocity, allowTailOff);  // release the last note
        return;
    }

    // Fall back to the most-recent still-held note.
    const int top = heldNotes.back();
    v->setGlideSeconds(glideSeconds);
    if (voiceMode == Legato && v->isVoiceActive()) {
        v->glideToNote(top);
    } else {
        pickZones(top, heldVelocity_[static_cast<size_t>(juce::jlimit(0, 127, top))]);
        if (!picked_.empty())
            startZone(v, picked_.front(), midiChannel, top,
                      heldStrike_[static_cast<size_t>(juce::jlimit(0, 127, top))]);
    }
}

void SamplerSynth::allNotesOff(int midiChannel, bool allowTailOff) {
    heldNotes.clear();
    juce::Synthesiser::allNotesOff(midiChannel, allowTailOff);
}

}  // namespace magda::daw::audio

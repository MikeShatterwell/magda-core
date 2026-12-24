// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "devices/faust/effects/Deharsh.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace magda::devices::faust {

namespace {

constexpr float kInvSqrt2 = 0.70710678118654752440f;
// Noise sits near 2.5 dB of local crest; resolved harmonics sit well past 6.
constexpr float kTonalCrestDb = 6.0f;

inline float sanitiseSample(float x) {
    return std::isfinite(x) ? x : 0.0f;
}

}  // namespace

Deharsh::Deharsh() {
    for (int i = 0; i < kDisplayBands; ++i) {
        displayReductionDb_[static_cast<size_t>(i)].store(0.0f, std::memory_order_relaxed);
        displayInputDb_[static_cast<size_t>(i)].store(-120.0f, std::memory_order_relaxed);
    }
    initEffect();
}

std::vector<SlotInfo> Deharsh::slotInfos() const {
    std::vector<SlotInfo> infos(kHostSlotCount);

    infos[kDepthSlot] = {
        .name = "Depth",
        .scale = sdk::ParameterScale::Linear,
        .minValue = 0.0f,
        .maxValue = 1.0f,
        .defaultValue = 0.45f,
    };
    infos[kMaxCutSlot] = {
        .name = "Max Cut",
        .unit = "dB",
        .scale = sdk::ParameterScale::Linear,
        .minValue = 0.0f,
        .maxValue = 24.0f,
        .defaultValue = 12.0f,
    };
    infos[kSharpnessSlot] = {
        .name = "Sharpness",
        .scale = sdk::ParameterScale::Linear,
        .minValue = 0.0f,
        .maxValue = 1.0f,
        .defaultValue = 0.6f,
    };
    infos[kLowCutSlot] = {
        .name = "Low Cut",
        .unit = "Hz",
        .scale = sdk::ParameterScale::Logarithmic,
        .minValue = 100.0f,
        .maxValue = 4000.0f,
        .defaultValue = 800.0f,
        .scaleAnchor = 800.0f,
    };
    infos[kHighCutSlot] = {
        .name = "High Cut",
        .unit = "Hz",
        .scale = sdk::ParameterScale::Logarithmic,
        .minValue = 2000.0f,
        .maxValue = 20000.0f,
        .defaultValue = 12000.0f,
        .scaleAnchor = 8000.0f,
    };
    infos[kAttackSlot] = {
        .name = "Attack",
        .unit = "ms",
        .scale = sdk::ParameterScale::Logarithmic,
        .minValue = 5.0f,
        .maxValue = 150.0f,
        .defaultValue = 15.0f,
        .scaleAnchor = 15.0f,
    };
    infos[kReleaseSlot] = {
        .name = "Release",
        .unit = "ms",
        .scale = sdk::ParameterScale::Logarithmic,
        .minValue = 20.0f,
        .maxValue = 600.0f,
        .defaultValue = 100.0f,
        .scaleAnchor = 100.0f,
    };
    infos[kChannelSlot] = {
        .name = "Channel",
        .scale = sdk::ParameterScale::Discrete,
        .minValue = 0.0f,
        .maxValue = static_cast<float>(kChannelModeCount - 1),
        .defaultValue = 0.0f,
        .choices = {"Stereo", "Mid", "Side"},
    };
    infos[kOutputSlot] = {
        .name = "Output",
        .unit = "dB",
        .scale = sdk::ParameterScale::Linear,
        .minValue = -24.0f,
        .maxValue = 12.0f,
        .defaultValue = 0.0f,
    };

    return infos;
}

std::string Deharsh::slotId(int slotIndex) const {
    static const char* kIds[kHostSlotCount] = {
        "magda_deharsh_depth",    "magda_deharsh_max_cut",  "magda_deharsh_sharpness",
        "magda_deharsh_low_cut",  "magda_deharsh_high_cut", "magda_deharsh_attack",
        "magda_deharsh_release",  "magda_deharsh_channel",  "magda_deharsh_output",
    };
    if (slotIndex < 0 || slotIndex >= kHostSlotCount)
        return {};
    return kIds[slotIndex];
}

void Deharsh::onPrepare(double, int) {
    prepared_ = stft_.prepare(kFftSize, kOverlap, kMaxChannels);
    onReset();
}

void Deharsh::onRelease() {
    prepared_ = false;
    onReset();
}

void Deharsh::onReset() {
    if (prepared_)
        stft_.reset();
    for (auto& ch : envGainDb_)
        ch.fill(0.0f);
    smoothInit_ = false;
    lastPeakRedDb_ = 0.0f;
    peakReductionDb_.store(0.0f, std::memory_order_relaxed);
    for (int i = 0; i < kDisplayBands; ++i) {
        displayReductionDb_[static_cast<size_t>(i)].store(0.0f, std::memory_order_relaxed);
        displayInputDb_[static_cast<size_t>(i)].store(-120.0f, std::memory_order_relaxed);
    }
}

void Deharsh::processAudio(sdk::ProcessContext& context) {
    const int numSamples = context.numSamples();
    const int hostChannels = context.audio.numChannels();
    if (!prepared_ || hostChannels <= 0 || numSamples <= 0)
        return;

    const int activeChannels = std::min(hostChannels, kMaxChannels);
    const float sr = static_cast<float>(std::max(8000.0, currentSampleRate()));
    const float depth = std::clamp(slotDisplayValue(kDepthSlot), 0.0f, 1.0f);
    const float maxCutDb = std::max(0.0f, slotDisplayValue(kMaxCutSlot));
    const float sharpness = std::clamp(slotDisplayValue(kSharpnessSlot), 0.0f, 1.0f);
    const float lowCutHz = slotDisplayValue(kLowCutSlot);
    const float highCutHz = std::max(lowCutHz * 1.15f, slotDisplayValue(kHighCutSlot));
    const float attackMs = std::max(1.0f, slotDisplayValue(kAttackSlot));
    const float releaseMs = std::max(5.0f, slotDisplayValue(kReleaseSlot));
    const auto channelMode = static_cast<ChannelMode>(std::clamp(
        static_cast<int>(std::lround(slotDisplayValue(kChannelSlot))), 0, kChannelModeCount - 1));
    const float targetOutGain = std::pow(10.0f, slotDisplayValue(kOutputSlot) / 20.0f);

    if (!smoothInit_) {
        smoothOutputGain_ = targetOutGain;
        smoothInit_ = true;
    }

    const float outSmoothC = std::exp(-1.0f / (0.008f * sr));
    const float hopRate = sr / static_cast<float>(std::max(1, stft_.hopSize()));
    const float atkC = std::exp(-1.0f / (attackMs * 0.001f * hopRate));
    const float relC = std::exp(-1.0f / (releaseMs * 0.001f * hopRate));
    const float binHz = sr / static_cast<float>(kFftSize);
    constexpr float kSineScale = 2.0f / (static_cast<float>(kFftSize) * 0.63661977f);

    // Local neighborhood radius: sharper = narrower baseline (8..24 bins).
    const int radius = static_cast<int>(std::lround(24.0f - sharpness * 16.0f));
    // Prominence threshold (dB above local spectral average before notching engages).
    const float prominenceThreshDb = 4.5f + sharpness * 4.5f;  // 4.5..9.0 dB
    const float lowBinF = lowCutHz / binHz;
    const float highBinF = highCutHz / binHz;

    auto processChannelStft = [&](int stftCh, int envSlot, float* buf, int chunk, bool active,
                                  bool publishDisplay) {
        stft_.process(stftCh, buf, buf, nullptr, chunk, [&](int, float* spec) {
            if (!active || depth <= 1.0e-4f || maxCutDb <= 1.0e-4f)
                return;

            // 1. Sine-referenced log-magnitude spectrum, with O(N) prefix sums of its dB and
            // power for the local averages over [k - radius, k + radius].
            std::array<float, kBins + 1> prefix{};
            std::array<double, kBins + 1> powerPrefix{};
            for (int k = 0; k < kBins; ++k) {
                const float mag =
                    std::max(std::hypot(spec[2 * k], spec[2 * k + 1]) * kSineScale, 1.0e-6f);
                magDb_[static_cast<size_t>(k)] = 20.0f * std::log10(mag);
                prefix[static_cast<size_t>(k + 1)] =
                    prefix[static_cast<size_t>(k)] + magDb_[static_cast<size_t>(k)];
                powerPrefix[static_cast<size_t>(k + 1)] =
                    powerPrefix[static_cast<size_t>(k)] + static_cast<double>(mag) * mag;
            }

            auto& envDb = envGainDb_[static_cast<size_t>(envSlot)];
            float frameMaxCut = 0.0f;

            for (int k = 0; k < kBins; ++k) {
                const int lo = std::max(0, k - radius);
                const int hi = std::min(kBins - 1, k + radius);
                const float localAvg =
                    (prefix[static_cast<size_t>(hi + 1)] - prefix[static_cast<size_t>(lo)]) /
                    static_cast<float>(hi - lo + 1);
                smoothDb_[static_cast<size_t>(k)] = localAvg;

                const float kf = static_cast<float>(k);
                const float loW = std::clamp((kf - (lowBinF - 1.0f)) * 0.5f, 0.0f, 1.0f);
                const float hiW = std::clamp(((highBinF + 1.0f) - kf) * 0.5f, 0.0f, 1.0f);
                const float bandW = loW * hiW;

                const float binLevel = magDb_[static_cast<size_t>(k)];
                float targetCutDb = 0.0f;
                // Ignore near-silence floor (<-60 dBFS) so noise floor never triggers notches.
                if (bandW > 1.0e-4f && binLevel > -60.0f) {
                    const double localPower = (powerPrefix[static_cast<size_t>(hi + 1)] -
                                               powerPrefix[static_cast<size_t>(lo)]) /
                                              static_cast<double>(hi - lo + 1);
                    const float localEnergyDb =
                        10.0f * static_cast<float>(std::log10(std::max(localPower, 1.0e-12)));
                    // The valleys between resolved harmonics drag the dB mean down, which made
                    // every harmonic of a clean note read as a resonance; charge that back twice.
                    const float tonal = std::max(0.0f, localEnergyDb - localAvg - kTonalCrestDb);
                    const float prominence = binLevel - localAvg - 2.0f * tonal;
                    const float excess = std::max(0.0f, prominence - prominenceThreshDb);
                    targetCutDb = std::min(maxCutDb, excess * depth * 1.5f) * bandW;
                }

                float& curCut = envDb[static_cast<size_t>(k)];
                const float c = targetCutDb > curCut ? atkC : relC;
                curCut = sanitiseSample(c * curCut + (1.0f - c) * targetCutDb);
                frameMaxCut = std::max(frameMaxCut, curCut);

                if (curCut > 0.01f) {
                    const float g = std::pow(10.0f, -curCut / 20.0f);
                    spec[2 * k] *= g;
                    spec[2 * k + 1] *= g;
                }
            }

            if (publishDisplay) {
                lastPeakRedDb_ = frameMaxCut;
                if (!context.isRendering) {
                    constexpr float kMinHz = 20.0f;
                    const float maxHz = std::min(20000.0f, sr * 0.45f);
                    const float logRatio = std::log(maxHz / kMinHz);
                    for (int b = 0; b < kDisplayBands; ++b) {
                        const float f0 =
                            kMinHz * std::exp(logRatio * static_cast<float>(b) /
                                              static_cast<float>(kDisplayBands));
                        const float f1 =
                            kMinHz * std::exp(logRatio * static_cast<float>(b + 1) /
                                              static_cast<float>(kDisplayBands));
                        const int b0 = std::clamp(static_cast<int>(f0 / binHz), 0, kBins - 1);
                        const int b1 =
                            std::clamp(std::max(b0, static_cast<int>(f1 / binHz)), 0, kBins - 1);
                        float maxCut = 0.0f;
                        float peakIn = -120.0f;
                        for (int k = b0; k <= b1; ++k) {
                            maxCut = std::max(maxCut, envDb[static_cast<size_t>(k)]);
                            peakIn = std::max(peakIn, magDb_[static_cast<size_t>(k)]);
                        }
                        displayReductionDb_[static_cast<size_t>(b)].store(
                            -maxCut, std::memory_order_relaxed);
                        displayInputDb_[static_cast<size_t>(b)].store(
                            peakIn, std::memory_order_relaxed);
                    }
                }
            }
        });
    };

    for (int offset = 0; offset < numSamples; offset += kMaxChunk) {
        const int chunk = std::min(kMaxChunk, numSamples - offset);

        if (activeChannels >= 2) {
            float* ch0 = context.audio.channel(0) + offset;
            float* ch1 = context.audio.channel(1) + offset;
            for (int i = 0; i < chunk; ++i) {
                const float l = sanitiseSample(ch0[i]);
                const float r = sanitiseSample(ch1[i]);
                midScratch_[static_cast<size_t>(i)] = kInvSqrt2 * (l + r);
                sideScratch_[static_cast<size_t>(i)] = kInvSqrt2 * (l - r);
            }

            const bool doMid =
                (channelMode == ChannelMode::Stereo || channelMode == ChannelMode::Mid);
            const bool doSide =
                (channelMode == ChannelMode::Stereo || channelMode == ChannelMode::Side);
            processChannelStft(0, 0, midScratch_.data(), chunk, doMid, doMid);
            processChannelStft(1, 1, sideScratch_.data(), chunk, doSide, !doMid && doSide);

            for (int i = 0; i < chunk; ++i) {
                smoothOutputGain_ =
                    outSmoothC * smoothOutputGain_ + (1.0f - outSmoothC) * targetOutGain;
                const float m = midScratch_[static_cast<size_t>(i)];
                const float s = sideScratch_[static_cast<size_t>(i)];
                ch0[i] = sanitiseSample(kInvSqrt2 * (m + s) * smoothOutputGain_);
                ch1[i] = sanitiseSample(kInvSqrt2 * (m - s) * smoothOutputGain_);
            }

            for (int ch = 2; ch < activeChannels; ++ch) {
                float* buf = context.audio.channel(ch) + offset;
                for (int i = 0; i < chunk; ++i)
                    buf[i] = sanitiseSample(buf[i]);
                stft_.process(ch, buf, buf, nullptr, chunk, [](int, float*) {});
                for (int i = 0; i < chunk; ++i)
                    buf[i] = sanitiseSample(buf[i] * smoothOutputGain_);
            }
        } else {
            float* ch0 = context.audio.channel(0) + offset;
            for (int i = 0; i < chunk; ++i)
                ch0[i] = sanitiseSample(ch0[i]);
            processChannelStft(0, 0, ch0, chunk, channelMode != ChannelMode::Side, true);
            for (int i = 0; i < chunk; ++i) {
                smoothOutputGain_ =
                    outSmoothC * smoothOutputGain_ + (1.0f - outSmoothC) * targetOutGain;
                ch0[i] = sanitiseSample(ch0[i] * smoothOutputGain_);
            }
        }
    }

    peakReductionDb_.store(lastPeakRedDb_, std::memory_order_relaxed);
}

}  // namespace magda::devices::faust

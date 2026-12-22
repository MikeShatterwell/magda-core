// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "devices/faust/effects/SpectralUnmasker.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace magda::devices::faust {

namespace {

constexpr float kInvSqrt2 = 0.70710678118654752440f;

inline float sanitiseSample(float x) {
    return std::isfinite(x) ? x : 0.0f;
}

}  // namespace

SpectralUnmasker::SpectralUnmasker() {
    for (int i = 0; i < kDisplayBands; ++i) {
        displayReductionDb_[static_cast<size_t>(i)].store(0.0f, std::memory_order_relaxed);
        displaySidechainDb_[static_cast<size_t>(i)].store(-120.0f, std::memory_order_relaxed);
    }
    initEffect();
}

std::vector<SlotInfo> SpectralUnmasker::slotInfos() const {
    std::vector<SlotInfo> infos(kHostSlotCount);

    infos[kAmountSlot] = {
        .name = "Amount",
        .scale = sdk::ParameterScale::Linear,
        .minValue = 0.0f,
        .maxValue = 1.0f,
        .defaultValue = 0.5f,
    };
    infos[kMaxDepthSlot] = {
        .name = "Max Depth",
        .unit = "dB",
        .scale = sdk::ParameterScale::Linear,
        .minValue = 0.0f,
        .maxValue = 24.0f,
        .defaultValue = 9.0f,
    };
    infos[kThresholdSlot] = {
        .name = "Threshold",
        .unit = "dB",
        .scale = sdk::ParameterScale::Linear,
        .minValue = -60.0f,
        .maxValue = 0.0f,
        .defaultValue = -36.0f,
    };
    infos[kLowCutSlot] = {
        .name = "Low Cut",
        .unit = "Hz",
        .scale = sdk::ParameterScale::Logarithmic,
        .minValue = 20.0f,
        .maxValue = 2000.0f,
        .defaultValue = 200.0f,
        .scaleAnchor = 200.0f,
    };
    infos[kHighCutSlot] = {
        .name = "High Cut",
        .unit = "Hz",
        .scale = sdk::ParameterScale::Logarithmic,
        .minValue = 1000.0f,
        .maxValue = 20000.0f,
        .defaultValue = 8000.0f,
        .scaleAnchor = 6000.0f,
    };
    infos[kAttackSlot] = {
        .name = "Attack",
        .unit = "ms",
        .scale = sdk::ParameterScale::Logarithmic,
        .minValue = 5.0f,
        .maxValue = 200.0f,
        .defaultValue = 15.0f,
        .scaleAnchor = 20.0f,
    };
    infos[kReleaseSlot] = {
        .name = "Release",
        .unit = "ms",
        .scale = sdk::ParameterScale::Logarithmic,
        .minValue = 20.0f,
        .maxValue = 1000.0f,
        .defaultValue = 120.0f,
        .scaleAnchor = 120.0f,
    };
    infos[kSmoothSlot] = {
        .name = "Smooth",
        .scale = sdk::ParameterScale::Linear,
        .minValue = 0.0f,
        .maxValue = 1.0f,
        .defaultValue = 0.5f,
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

std::string SpectralUnmasker::slotId(int slotIndex) const {
    static const char* kIds[kHostSlotCount] = {
        "magda_unmask_amount",  "magda_unmask_max_depth", "magda_unmask_threshold",
        "magda_unmask_low_cut", "magda_unmask_high_cut",  "magda_unmask_attack",
        "magda_unmask_release", "magda_unmask_smooth",    "magda_unmask_channel",
        "magda_unmask_output",
    };
    if (slotIndex < 0 || slotIndex >= kHostSlotCount)
        return {};
    return kIds[slotIndex];
}

void SpectralUnmasker::onPrepare(double, int) {
    const bool okMain = stft_.prepare(kFftSize, kOverlap, kMaxChannels);
    const bool okSc = scStft_.prepare(kFftSize, kOverlap, 1);
    prepared_ = okMain && okSc;
    onReset();
}

void SpectralUnmasker::onRelease() {
    prepared_ = false;
    onReset();
}

void SpectralUnmasker::onReset() {
    if (prepared_) {
        stft_.reset();
        scStft_.reset();
    }
    scEnv_.fill(0.0f);
    binGain_.fill(1.0f);
    smoothInit_ = false;
    lastAppliedPeakRedDb_ = 0.0f;
    peakReductionDb_.store(0.0f, std::memory_order_relaxed);
    sidechainPresent_.store(false, std::memory_order_relaxed);
    sidechainPeak_.store(0.0f, std::memory_order_relaxed);
    for (int i = 0; i < kDisplayBands; ++i) {
        displayReductionDb_[static_cast<size_t>(i)].store(0.0f, std::memory_order_relaxed);
        displaySidechainDb_[static_cast<size_t>(i)].store(-120.0f, std::memory_order_relaxed);
    }
}

void SpectralUnmasker::processAudio(sdk::ProcessContext& context) {
    const int numSamples = context.numSamples();
    const int hostChannels = context.audio.numChannels();
    if (!prepared_ || hostChannels <= 0 || numSamples <= 0)
        return;

    const int activeChannels = std::min(hostChannels, kMaxChannels);
    const float sr = static_cast<float>(std::max(8000.0, currentSampleRate()));
    const float amount = std::clamp(slotDisplayValue(kAmountSlot), 0.0f, 1.0f);
    const float maxDepthDb = std::max(0.0f, slotDisplayValue(kMaxDepthSlot));
    const float thresholdDb = slotDisplayValue(kThresholdSlot);
    const float lowCutHz = slotDisplayValue(kLowCutSlot);
    const float highCutHz = std::max(lowCutHz * 1.1f, slotDisplayValue(kHighCutSlot));
    const float attackMs = std::max(1.0f, slotDisplayValue(kAttackSlot));
    const float releaseMs = std::max(5.0f, slotDisplayValue(kReleaseSlot));
    const float smooth = std::clamp(slotDisplayValue(kSmoothSlot), 0.0f, 1.0f);
    const auto channelMode = static_cast<ChannelMode>(std::clamp(
        static_cast<int>(std::lround(slotDisplayValue(kChannelSlot))), 0, kChannelModeCount - 1));
    const float targetOutputGain = std::pow(10.0f, slotDisplayValue(kOutputSlot) / 20.0f);

    if (!smoothInit_) {
        smoothOutputGain_ = targetOutputGain;
        smoothInit_ = true;
    }

    const float outSmoothC = std::exp(-1.0f / (0.008f * sr));
    const float hopRate = sr / static_cast<float>(std::max(1, stft_.hopSize()));
    const float atkCoeff = std::exp(-1.0f / (attackMs * 0.001f * hopRate));
    const float relCoeff = std::exp(-1.0f / (releaseMs * 0.001f * hopRate));
    const float binHz = sr / static_cast<float>(kFftSize);
    constexpr float kSineScale = 2.0f / (static_cast<float>(kFftSize) * 0.63661977f);

    const bool hasSidechain =
        context.sidechain.has_value() && context.sidechain->numChannels() > 0;
    sidechainPresent_.store(hasSidechain, std::memory_order_relaxed);
    float blockScPeak = 0.0f;

    // Process in bounded chunks <= kMaxChunk so oversized host callbacks never allocate.
    for (int offset = 0; offset < numSamples; offset += kMaxChunk) {
        const int chunk = std::min(kMaxChunk, numSamples - offset);

        if (hasSidechain) {
            const float* sc0 = context.sidechain->channel(0) + offset;
            const float* sc1 = context.sidechain->numChannels() >= 2
                                   ? (context.sidechain->channel(1) + offset)
                                   : nullptr;
            for (int i = 0; i < chunk; ++i) {
                const float s0 = sanitiseSample(sc0[i]);
                const float s = sc1 ? 0.5f * (s0 + sanitiseSample(sc1[i])) : s0;
                scMono_[static_cast<size_t>(i)] = s;
                blockScPeak = std::max(blockScPeak, std::abs(s));
            }
        } else {
            std::fill_n(scMono_.begin(), chunk, 0.0f);
        }

        // 1. Sidechain STFT analysis -> per-hop smoothed gain curves.
        int hopCount = 0;
        const float lowBinF = lowCutHz / binHz;
        const float highBinF = highCutHz / binHz;

        scStft_.process(
            0, scMono_.data(), scDiscard_.data(), nullptr, chunk, [&](int, float* spec) {
                for (int k = 0; k < kBins; ++k) {
                    const float re = spec[2 * k];
                    const float im = spec[2 * k + 1];
                    const float mag = std::hypot(re, im) * kSineScale;
                    float& env = scEnv_[static_cast<size_t>(k)];
                    const float c = mag > env ? atkCoeff : relCoeff;
                    env = sanitiseSample(c * env + (1.0f - c) * mag);

                    // 2-bin smooth taper at Low/High cut boundaries.
                    const float kf = static_cast<float>(k);
                    const float loWeight = std::clamp((kf - (lowBinF - 1.0f)) * 0.5f, 0.0f, 1.0f);
                    const float hiWeight = std::clamp(((highBinF + 1.0f) - kf) * 0.5f, 0.0f, 1.0f);
                    const float bandWeight = loWeight * hiWeight;

                    if (amount <= 1.0e-4f || maxDepthDb <= 1.0e-4f || bandWeight <= 1.0e-4f) {
                        binGain_[static_cast<size_t>(k)] = 1.0f;
                        continue;
                    }

                    const float envDb = 20.0f * std::log10(std::max(env, 1.0e-6f));
                    const float over = std::max(0.0f, envDb - thresholdDb);
                    const float redDb = std::min(maxDepthDb, over * amount) * bandWeight;
                    binGain_[static_cast<size_t>(k)] = std::pow(10.0f, -redDb / 20.0f);
                }

                if (hopCount < kMaxHopsPerChunk) {
                    auto& dst = hopGains_[static_cast<size_t>(hopCount++)];
                    if (smooth > 1.0e-3f) {
                        const float wSide = 0.25f * smooth;
                        const float wCenter = 1.0f - 2.0f * wSide;
                        dst[0] = binGain_[0];
                        dst[kBins - 1] = binGain_[kBins - 1];
                        for (int k = 1; k < kBins - 1; ++k) {
                            dst[static_cast<size_t>(k)] =
                                wSide * binGain_[static_cast<size_t>(k - 1)] +
                                wCenter * binGain_[static_cast<size_t>(k)] +
                                wSide * binGain_[static_cast<size_t>(k + 1)];
                        }
                    } else {
                        dst = binGain_;
                    }

                    // Measure actual applied peak reduction from the final smoothed curve.
                    float minGain = 1.0f;
                    for (int k = 0; k < kBins; ++k)
                        minGain = std::min(minGain, dst[static_cast<size_t>(k)]);
                    lastAppliedPeakRedDb_ = -20.0f * std::log10(std::max(minGain, 1.0e-4f));

                    // Publish 64-band log-spaced display snapshot when not offline rendering.
                    if (!context.isRendering) {
                        constexpr float kMinHz = 20.0f;
                        const float maxHz = std::min(20000.0f, sr * 0.45f);
                        const float logRatio = std::log(maxHz / kMinHz);
                        for (int band = 0; band < kDisplayBands; ++band) {
                            const float f0 =
                                kMinHz * std::exp(logRatio * static_cast<float>(band) /
                                                  static_cast<float>(kDisplayBands));
                            const float f1 =
                                kMinHz * std::exp(logRatio * static_cast<float>(band + 1) /
                                                  static_cast<float>(kDisplayBands));
                            const int b0 = std::clamp(static_cast<int>(f0 / binHz), 0, kBins - 1);
                            const int b1 =
                                std::clamp(std::max(b0, static_cast<int>(f1 / binHz)), 0, kBins - 1);
                            float worstGain = 1.0f;
                            float peakSc = 0.0f;
                            for (int k = b0; k <= b1; ++k) {
                                worstGain = std::min(worstGain, dst[static_cast<size_t>(k)]);
                                peakSc = std::max(peakSc, scEnv_[static_cast<size_t>(k)]);
                            }
                            displayReductionDb_[static_cast<size_t>(band)].store(
                                20.0f * std::log10(std::max(worstGain, 1.0e-4f)),
                                std::memory_order_relaxed);
                            displaySidechainDb_[static_cast<size_t>(band)].store(
                                20.0f * std::log10(std::max(peakSc, 1.0e-6f)),
                                std::memory_order_relaxed);
                        }
                    }
                }
            });

        auto applyCurve = [&](int stftCh, float* buf, bool active) {
            int hopIdx = 0;
            stft_.process(stftCh, buf, buf, nullptr, chunk, [&](int, float* spec) {
                if (active && hopIdx < hopCount) {
                    const auto& gains = hopGains_[static_cast<size_t>(hopIdx++)];
                    for (int k = 0; k < kBins; ++k) {
                        const float g = gains[static_cast<size_t>(k)];
                        spec[2 * k] *= g;
                        spec[2 * k + 1] *= g;
                    }
                }
            });
        };

        // 2. Always process stereo pair in a consistent M/S STFT basis so mode switches never
        // corrupt overlap history (Stereo applies identical gains to both M and S).
        if (activeChannels >= 2) {
            float* ch0 = context.audio.channel(0) + offset;
            float* ch1 = context.audio.channel(1) + offset;
            for (int i = 0; i < chunk; ++i) {
                const float l = sanitiseSample(ch0[i]);
                const float r = sanitiseSample(ch1[i]);
                midScratch_[static_cast<size_t>(i)] = kInvSqrt2 * (l + r);
                sideScratch_[static_cast<size_t>(i)] = kInvSqrt2 * (l - r);
            }

            const bool carveMid =
                (channelMode == ChannelMode::Stereo || channelMode == ChannelMode::Mid);
            const bool carveSide =
                (channelMode == ChannelMode::Stereo || channelMode == ChannelMode::Side);
            applyCurve(0, midScratch_.data(), carveMid);
            applyCurve(1, sideScratch_.data(), carveSide);

            for (int i = 0; i < chunk; ++i) {
                smoothOutputGain_ =
                    outSmoothC * smoothOutputGain_ + (1.0f - outSmoothC) * targetOutputGain;
                const float m = midScratch_[static_cast<size_t>(i)];
                const float s = sideScratch_[static_cast<size_t>(i)];
                ch0[i] = sanitiseSample(kInvSqrt2 * (m + s) * smoothOutputGain_);
                ch1[i] = sanitiseSample(kInvSqrt2 * (m - s) * smoothOutputGain_);
            }

            // Extra channels (>2): keep latency matched.
            for (int ch = 2; ch < activeChannels; ++ch) {
                float* buf = context.audio.channel(ch) + offset;
                for (int i = 0; i < chunk; ++i)
                    buf[i] = sanitiseSample(buf[i]);
                applyCurve(ch, buf, channelMode == ChannelMode::Stereo);
                for (int i = 0; i < chunk; ++i)
                    buf[i] = sanitiseSample(buf[i] * smoothOutputGain_);
            }
        } else {
            float* ch0 = context.audio.channel(0) + offset;
            for (int i = 0; i < chunk; ++i)
                ch0[i] = sanitiseSample(ch0[i]);
            applyCurve(0, ch0, channelMode != ChannelMode::Side);
            for (int i = 0; i < chunk; ++i) {
                smoothOutputGain_ =
                    outSmoothC * smoothOutputGain_ + (1.0f - outSmoothC) * targetOutputGain;
                ch0[i] = sanitiseSample(ch0[i] * smoothOutputGain_);
            }
        }
    }

    peakReductionDb_.store(lastAppliedPeakRedDb_, std::memory_order_relaxed);
    sidechainPeak_.store(blockScPeak, std::memory_order_relaxed);
}

}  // namespace magda::devices::faust

// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "devices/faust/effects/MultibandDistortion.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace magda::devices::faust {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kHalfPi = 1.57079632679489661923f;
constexpr float kButterworthQ = 0.70710678118654752440f;

using SvfCoeffs = MultibandDistortion::SvfCoeffs;
using SvfState = MultibandDistortion::SvfState;

inline float sanitiseSample(float x) {
    return std::isfinite(x) ? x : 0.0f;
}

SvfCoeffs makeLowpassSvf(float fc, float q, float sr) {
    SvfCoeffs c;
    const float g = std::tan(kPi * std::clamp(fc, 10.0f, sr * 0.45f) / sr);
    const float k = 1.0f / std::max(0.1f, q);
    c.a1 = 1.0f / (1.0f + g * (g + k));
    c.a2 = g * c.a1;
    c.a3 = g * c.a2;
    c.m0 = 0.0f;
    c.m1 = 0.0f;
    c.m2 = 1.0f;
    return c;
}

SvfCoeffs makeHighpassSvf(float fc, float q, float sr) {
    SvfCoeffs c;
    const float g = std::tan(kPi * std::clamp(fc, 10.0f, sr * 0.45f) / sr);
    const float k = 1.0f / std::max(0.1f, q);
    c.a1 = 1.0f / (1.0f + g * (g + k));
    c.a2 = g * c.a1;
    c.a3 = g * c.a2;
    c.m0 = 1.0f;
    c.m1 = -k;
    c.m2 = -1.0f;
    return c;
}

SvfCoeffs makeAllpassSvf(float fc, float q, float sr) {
    SvfCoeffs c;
    const float g = std::tan(kPi * std::clamp(fc, 10.0f, sr * 0.45f) / sr);
    const float k = 1.0f / std::max(0.1f, q);
    c.a1 = 1.0f / (1.0f + g * (g + k));
    c.a2 = g * c.a1;
    c.a3 = g * c.a2;
    c.m0 = 1.0f;
    c.m1 = -2.0f * k;
    c.m2 = 0.0f;
    return c;
}

inline float tickSvf(float x, const SvfCoeffs& c, SvfState& s) {
    const float v3 = x - s.ic2eq;
    const float v1 = c.a1 * s.ic1eq + c.a2 * v3;
    const float v2 = s.ic2eq + c.a2 * s.ic1eq + c.a3 * v3;
    s.ic1eq = 2.0f * v1 - s.ic1eq;
    s.ic2eq = 2.0f * v2 - s.ic2eq;
    if (!std::isfinite(s.ic1eq) || !std::isfinite(s.ic2eq)) {
        s.ic1eq = 0.0f;
        s.ic2eq = 0.0f;
        return 0.0f;
    }
    return c.m0 * x + c.m1 * v1 + c.m2 * v2;
}

inline float tickDcBlock(float x, MultibandDistortion::DcBlockerState& s, float r) {
    const float y = x - s.x1 + r * s.y1;
    s.x1 = x;
    s.y1 = std::isfinite(y) ? y : 0.0f;
    return s.y1;
}

/// Memoryless nonlinear curve (calibrated for 2x oversampling; unity small-signal slope at 0 dB drive).
inline float evalNonlinear(float x, MultibandDistortion::DistMode mode, float driveGain) {
    const float driven = x * driveGain;
    switch (mode) {
        case MultibandDistortion::DistMode::Clean:
            return x;
        case MultibandDistortion::DistMode::Tube: {
            // True asymmetric triode bias (generates warm 2nd + 3rd harmonics; DC subtracted).
            constexpr float kBias = 0.25f;
            const float dcOffset = std::tanh(kBias);
            return std::tanh(driven + kBias) - dcOffset;
        }
        case MultibandDistortion::DistMode::Diode: {
            // Calibrated asymmetric diode clipper: sharper positive knee, softer negative knee.
            if (driven >= 0.0f)
                return std::tanh(driven * 1.35f) / 1.35f * 1.15f;
            return driven / (1.0f + std::abs(driven));
        }
        case MultibandDistortion::DistMode::HardClip: {
            // Hard wall with smooth cubic shoulder above 0.85 to tame Nyquist harshness.
            const float ax = std::abs(driven);
            if (ax <= 0.85f)
                return driven;
            if (ax >= 1.15f)
                return driven >= 0.0f ? 1.0f : -1.0f;
            const float t = (ax - 0.85f) / 0.30f;
            const float y = 0.85f + 0.15f * (2.0f * t - t * t);
            return driven >= 0.0f ? y : -y;
        }
        case MultibandDistortion::DistMode::Wavefold: {
            // Continuous periodic sine wavefolder (no clamp collapse at high drive).
            return std::sin(driven * kHalfPi);
        }
        case MultibandDistortion::DistMode::Bitcrush:
            return x;
    }
    return x;
}

}  // namespace

float MultibandDistortion::shapeSample(float x, DistMode mode, float driveGain, float& hold,
                                       float& phase) {
    if (mode != DistMode::Bitcrush)
        return evalNonlinear(x, mode, driveGain);

    const float driveNorm =
        std::clamp(std::log10(std::max(1.0f, driveGain)) / 1.8f, 0.0f, 1.0f);
    const float step = 1.0f / (1.0f + driveNorm * 14.0f);
    phase += step;
    if (phase >= 1.0f) {
        phase -= 1.0f;
        const float levels = std::pow(2.0f, 10.0f - driveNorm * 7.0f);
        const float limited = std::clamp(x * (1.0f + driveNorm * 2.0f), -1.0f, 1.0f);
        hold = std::round(limited * levels) / levels;
    }
    return hold;
}

MultibandDistortion::MultibandDistortion() {
    for (int b = 0; b < kBandCount; ++b) {
        bandInputPeak_[static_cast<size_t>(b)].store(0.0f, std::memory_order_relaxed);
        bandOutputPeak_[static_cast<size_t>(b)].store(0.0f, std::memory_order_relaxed);
    }
    initEffect();
}

std::vector<SlotInfo> MultibandDistortion::slotInfos() const {
    std::vector<SlotInfo> infos(kHostSlotCount);

    infos[kLowXoverSlot] = {
        .name = "Low Xover",
        .unit = "Hz",
        .scale = sdk::ParameterScale::Logarithmic,
        .minValue = 40.0f,
        .maxValue = 500.0f,
        .defaultValue = 140.0f,
        .scaleAnchor = 140.0f,
    };
    infos[kHighXoverSlot] = {
        .name = "High Xover",
        .unit = "Hz",
        .scale = sdk::ParameterScale::Logarithmic,
        .minValue = 600.0f,
        .maxValue = 12000.0f,
        .defaultValue = 2500.0f,
        .scaleAnchor = 2500.0f,
    };
    infos[kLowMonoSlot] = {
        .name = "Low Mono",
        .scale = sdk::ParameterScale::Boolean,
        .minValue = 0.0f,
        .maxValue = 1.0f,
        .defaultValue = 1.0f,
    };
    infos[kDisperserAmountSlot] = {
        .name = "Disperser Amount",
        .scale = sdk::ParameterScale::Linear,
        .minValue = 0.0f,
        .maxValue = static_cast<float>(kMaxDisperserStages),
        .defaultValue = 0.0f,
    };
    infos[kDisperserFreqSlot] = {
        .name = "Disperser Freq",
        .unit = "Hz",
        .scale = sdk::ParameterScale::Logarithmic,
        .minValue = 30.0f,
        .maxValue = 4000.0f,
        .defaultValue = 120.0f,
        .scaleAnchor = 150.0f,
    };
    infos[kDisperserPinchSlot] = {
        .name = "Disperser Pinch",
        .scale = sdk::ParameterScale::Logarithmic,
        .minValue = 0.2f,
        .maxValue = 4.0f,
        .defaultValue = 0.9f,
        .scaleAnchor = 1.0f,
    };

    static const char* kBandNames[kBandCount] = {"Low", "Mid", "High"};
    constexpr float kDefaultModes[kBandCount] = {0.0f, 1.0f, 2.0f};
    constexpr float kDefaultDrives[kBandCount] = {0.0f, 12.0f, 6.0f};

    for (int b = 0; b < kBandCount; ++b) {
        const std::string prefix = kBandNames[b];
        infos[bandSlot(b, kBandModeOffset)] = {
            .name = prefix + " Mode",
            .scale = sdk::ParameterScale::Discrete,
            .minValue = 0.0f,
            .maxValue = static_cast<float>(kDistModeCount - 1),
            .defaultValue = kDefaultModes[b],
            .choices = {"Clean", "Tube", "Diode", "HardClip", "Wavefold", "Bitcrush"},
        };
        infos[bandSlot(b, kBandDriveOffset)] = {
            .name = prefix + " Drive",
            .unit = "dB",
            .scale = sdk::ParameterScale::Linear,
            .minValue = 0.0f,
            .maxValue = 36.0f,
            .defaultValue = kDefaultDrives[b],
        };
        infos[bandSlot(b, kBandMixOffset)] = {
            .name = prefix + " Mix",
            .scale = sdk::ParameterScale::Linear,
            .minValue = 0.0f,
            .maxValue = 1.0f,
            .defaultValue = 1.0f,
        };
        infos[bandSlot(b, kBandLevelOffset)] = {
            .name = prefix + " Level",
            .unit = "dB",
            .scale = sdk::ParameterScale::Linear,
            .minValue = -24.0f,
            .maxValue = 12.0f,
            .defaultValue = 0.0f,
        };
    }

    infos[kMixSlot] = {
        .name = "Mix",
        .scale = sdk::ParameterScale::Linear,
        .minValue = 0.0f,
        .maxValue = 1.0f,
        .defaultValue = 1.0f,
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

std::string MultibandDistortion::slotId(int slotIndex) const {
    static const char* kIds[kHostSlotCount] = {
        "magda_mb_dist_low_xover",       "magda_mb_dist_high_xover",
        "magda_mb_dist_low_mono",        "magda_mb_dist_disperser_amount",
        "magda_mb_dist_disperser_freq",  "magda_mb_dist_disperser_pinch",
        "magda_mb_dist_low_mode",        "magda_mb_dist_low_drive",
        "magda_mb_dist_low_mix",         "magda_mb_dist_low_level",
        "magda_mb_dist_mid_mode",        "magda_mb_dist_mid_drive",
        "magda_mb_dist_mid_mix",         "magda_mb_dist_mid_level",
        "magda_mb_dist_high_mode",       "magda_mb_dist_high_drive",
        "magda_mb_dist_high_mix",        "magda_mb_dist_high_level",
        "magda_mb_dist_mix",             "magda_mb_dist_output",
    };
    if (slotIndex < 0 || slotIndex >= kHostSlotCount)
        return {};
    return kIds[slotIndex];
}

void MultibandDistortion::onPrepare(double, int) {
    onReset();
}

void MultibandDistortion::onRelease() {
    onReset();
}

void MultibandDistortion::onReset() {
    channels_.fill({});
    smoothInit_ = false;
    for (int b = 0; b < kBandCount; ++b) {
        bandInputPeak_[static_cast<size_t>(b)].store(0.0f, std::memory_order_relaxed);
        bandOutputPeak_[static_cast<size_t>(b)].store(0.0f, std::memory_order_relaxed);
    }
}

void MultibandDistortion::processAudio(sdk::ProcessContext& context) {
    const int numSamples = context.numSamples();
    const int hostChannels = context.audio.numChannels();
    if (hostChannels <= 0 || numSamples <= 0)
        return;

    const int activeChannels = std::min(hostChannels, kMaxChannels);
    const float sr = static_cast<float>(std::max(8000.0, currentSampleRate()));

    const float targetLowXover = slotDisplayValue(kLowXoverSlot);
    const float targetHighXover = std::max(targetLowXover * 1.25f, slotDisplayValue(kHighXoverSlot));
    const bool lowMono = slotDisplayValue(kLowMonoSlot) >= 0.5f && activeChannels >= 2;
    const float targetDispAmount =
        std::clamp(slotDisplayValue(kDisperserAmountSlot), 0.0f, static_cast<float>(kMaxDisperserStages));
    const float targetDispFreq = slotDisplayValue(kDisperserFreqSlot);
    const float targetDispPinch = slotDisplayValue(kDisperserPinchSlot);

    std::array<DistMode, kBandCount> modes{};
    std::array<float, kBandCount> targetDrives{};
    std::array<float, kBandCount> targetBandMixes{};
    std::array<float, kBandCount> targetLevels{};
    for (int b = 0; b < kBandCount; ++b) {
        const auto idx = static_cast<size_t>(b);
        modes[idx] = static_cast<DistMode>(std::clamp(
            static_cast<int>(std::lround(slotDisplayValue(bandSlot(b, kBandModeOffset)))), 0,
            kDistModeCount - 1));
        targetDrives[idx] =
            std::pow(10.0f, slotDisplayValue(bandSlot(b, kBandDriveOffset)) / 20.0f);
        targetBandMixes[idx] = std::clamp(slotDisplayValue(bandSlot(b, kBandMixOffset)), 0.0f, 1.0f);
        targetLevels[idx] =
            std::pow(10.0f, slotDisplayValue(bandSlot(b, kBandLevelOffset)) / 20.0f);
    }

    const float targetGlobalMix = std::clamp(slotDisplayValue(kMixSlot), 0.0f, 1.0f);
    const float targetOutputGain = std::pow(10.0f, slotDisplayValue(kOutputSlot) / 20.0f);

    if (!smoothInit_) {
        smoothLowXover_ = targetLowXover;
        smoothHighXover_ = targetHighXover;
        smoothDispAmount_ = targetDispAmount;
        smoothDispFreq_ = targetDispFreq;
        smoothDispPinch_ = targetDispPinch;
        smoothDrive_ = targetDrives;
        smoothBandMix_ = targetBandMixes;
        smoothLevel_ = targetLevels;
        smoothGlobalMix_ = targetGlobalMix;
        smoothOutputGain_ = targetOutputGain;
        smoothInit_ = true;
    }

    // Hoist Bitcrush parameters out of the inner per-sample loop.
    std::array<float, kBandCount> crushStep{};
    std::array<float, kBandCount> crushLevels{};
    std::array<float, kBandCount> crushPreGain{};
    // The hold was dialled in as a count of samples at 48 kHz; keep its frequency at any rate.
    const float crushRateScale = 48000.0f / sr;
    for (int b = 0; b < kBandCount; ++b) {
        const auto bi = static_cast<size_t>(b);
        const float driveNorm =
            std::clamp(std::log10(std::max(1.0f, targetDrives[bi])) / 1.8f, 0.0f, 1.0f);
        crushStep[bi] = std::min(1.0f, crushRateScale / (1.0f + driveNorm * 14.0f));
        crushLevels[bi] = std::pow(2.0f, 10.0f - driveNorm * 7.0f);
        crushPreGain[bi] = 1.0f + driveNorm * 2.0f;
    }

    if (!context.isRendering)
        preSpectrumTap_.writeDownmix(context.audio);

    const float paramSmoothC = std::exp(-1.0f / (0.008f * sr));
    const float filterSmoothC = std::exp(-16.0f / (0.015f * sr));
    const float dcR = std::exp(-2.0f * kPi * 12.0f / sr);

    SvfCoeffs dispAp = makeAllpassSvf(smoothDispFreq_, smoothDispPinch_, sr);
    SvfCoeffs lowLp = makeLowpassSvf(smoothLowXover_, kButterworthQ, sr);
    SvfCoeffs lowHp = makeHighpassSvf(smoothLowXover_, kButterworthQ, sr);
    SvfCoeffs highLp = makeLowpassSvf(smoothHighXover_, kButterworthQ, sr);
    SvfCoeffs highHp = makeHighpassSvf(smoothHighXover_, kButterworthQ, sr);
    SvfCoeffs lowAlignAp = makeAllpassSvf(smoothHighXover_, kButterworthQ, sr);

    std::array<float, kBandCount> blockInPeak{0.0f, 0.0f, 0.0f};
    std::array<float, kBandCount> blockOutPeak{0.0f, 0.0f, 0.0f};

    std::array<std::array<float, kBandCount>, kMaxChannels> bands{};

    for (int i = 0; i < numSamples; ++i) {
        if ((i & 15) == 0) {
            smoothLowXover_ =
                filterSmoothC * smoothLowXover_ + (1.0f - filterSmoothC) * targetLowXover;
            smoothHighXover_ = std::max(
                smoothLowXover_ * 1.25f,
                filterSmoothC * smoothHighXover_ + (1.0f - filterSmoothC) * targetHighXover);
            smoothDispFreq_ =
                filterSmoothC * smoothDispFreq_ + (1.0f - filterSmoothC) * targetDispFreq;
            smoothDispPinch_ =
                filterSmoothC * smoothDispPinch_ + (1.0f - filterSmoothC) * targetDispPinch;

            dispAp = makeAllpassSvf(smoothDispFreq_, smoothDispPinch_, sr);
            lowLp = makeLowpassSvf(smoothLowXover_, kButterworthQ, sr);
            lowHp = makeHighpassSvf(smoothLowXover_, kButterworthQ, sr);
            highLp = makeLowpassSvf(smoothHighXover_, kButterworthQ, sr);
            highHp = makeHighpassSvf(smoothHighXover_, kButterworthQ, sr);
            lowAlignAp = makeAllpassSvf(smoothHighXover_, kButterworthQ, sr);
        }

        smoothDispAmount_ =
            paramSmoothC * smoothDispAmount_ + (1.0f - paramSmoothC) * targetDispAmount;
        smoothGlobalMix_ =
            paramSmoothC * smoothGlobalMix_ + (1.0f - paramSmoothC) * targetGlobalMix;
        smoothOutputGain_ =
            paramSmoothC * smoothOutputGain_ + (1.0f - paramSmoothC) * targetOutputGain;
        for (int b = 0; b < kBandCount; ++b) {
            const auto bi = static_cast<size_t>(b);
            smoothDrive_[bi] = paramSmoothC * smoothDrive_[bi] + (1.0f - paramSmoothC) * targetDrives[bi];
            smoothBandMix_[bi] =
                paramSmoothC * smoothBandMix_[bi] + (1.0f - paramSmoothC) * targetBandMixes[bi];
            smoothLevel_[bi] = paramSmoothC * smoothLevel_[bi] + (1.0f - paramSmoothC) * targetLevels[bi];
        }

        const int stageLo =
            std::clamp(static_cast<int>(std::floor(smoothDispAmount_)), 0, kMaxDisperserStages);
        const int stageHi = std::min(stageLo + 1, kMaxDisperserStages);
        const float stageFrac = smoothDispAmount_ - static_cast<float>(stageLo);

        // 1. Disperser + LR4 crossover split per channel.
        for (int ch = 0; ch < activeChannels; ++ch) {
            const auto ci = static_cast<size_t>(ch);
            float x = sanitiseSample(context.audio.channel(ch)[i]);
            auto& st = channels_[ci];

            if (stageHi > 0) {
                float dispLo = x;
                for (int s = 0; s < stageHi; ++s) {
                    x = tickSvf(x, dispAp, st.disperser[static_cast<size_t>(s)]);
                    if (s + 1 == stageLo)
                        dispLo = x;
                }
                x = (stageLo == stageHi) ? x : (dispLo + stageFrac * (x - dispLo));
            }

            float lo = tickSvf(tickSvf(x, lowLp, st.lowSplitLp[0]), lowLp, st.lowSplitLp[1]);
            lo = tickSvf(lo, lowAlignAp, st.lowPhaseAlignAp);

            const float upper =
                tickSvf(tickSvf(x, lowHp, st.lowSplitHp[0]), lowHp, st.lowSplitHp[1]);
            const float mi =
                tickSvf(tickSvf(upper, highLp, st.highSplitLp[0]), highLp, st.highSplitLp[1]);
            const float hi =
                tickSvf(tickSvf(upper, highHp, st.highSplitHp[0]), highHp, st.highSplitHp[1]);

            bands[ci][0] = lo;
            bands[ci][1] = mi;
            bands[ci][2] = hi;
        }

        // Phase-aligned pre-shaping dry reference (before Low Mono & nonlinear distortion).
        std::array<float, kMaxChannels> alignedDry{};
        for (int ch = 0; ch < activeChannels; ++ch) {
            const auto ci = static_cast<size_t>(ch);
            alignedDry[ci] = bands[ci][0] + bands[ci][1] + bands[ci][2];
        }

        // Optional Low Mono collapse on stereo pair.
        if (lowMono) {
            const float monoLo = 0.5f * (bands[0][0] + bands[1][0]);
            bands[0][0] = monoLo;
            bands[1][0] = monoLo;
        }

        // 2. Per-band 2x oversampled nonlinear shaping + DC blocking + recombination.
        for (int ch = 0; ch < activeChannels; ++ch) {
            const auto ci = static_cast<size_t>(ch);
            auto& st = channels_[ci];
            float wetSum = 0.0f;

            for (int b = 0; b < kBandCount; ++b) {
                const auto bi = static_cast<size_t>(b);
                const float inSample = bands[ci][bi];
                blockInPeak[bi] = std::max(blockInPeak[bi], std::abs(inSample));

                float shaped = inSample;
                if (modes[bi] == DistMode::Bitcrush) {
                    st.crushPhase[bi] += crushStep[bi];
                    if (st.crushPhase[bi] >= 1.0f) {
                        st.crushPhase[bi] -= 1.0f;
                        const float lim = std::clamp(inSample * crushPreGain[bi], -1.0f, 1.0f);
                        st.crushHold[bi] = std::round(lim * crushLevels[bi]) / crushLevels[bi];
                    }
                    shaped = st.crushHold[bi];
                } else if (modes[bi] != DistMode::Clean) {
                    // 2x midpoint oversampling reduces foldback/clipping aliasing at zero latency.
                    const float midPt = 0.5f * (st.prevBandSample[bi] + inSample);
                    const float y0 = evalNonlinear(midPt, modes[bi], smoothDrive_[bi]);
                    const float y1 = evalNonlinear(inSample, modes[bi], smoothDrive_[bi]);
                    shaped = tickDcBlock(0.5f * (y0 + y1), st.dcBlock[bi], dcR);
                }
                st.prevBandSample[bi] = inSample;

                const float bandOut =
                    (inSample + smoothBandMix_[bi] * (shaped - inSample)) * smoothLevel_[bi];
                blockOutPeak[bi] = std::max(blockOutPeak[bi], std::abs(bandOut));
                wetSum += bandOut;
            }

            const float out =
                (alignedDry[ci] + smoothGlobalMix_ * (wetSum - alignedDry[ci])) * smoothOutputGain_;
            context.audio.channel(ch)[i] = sanitiseSample(out);
        }
    }

    for (int b = 0; b < kBandCount; ++b) {
        const auto bi = static_cast<size_t>(b);
        bandInputPeak_[bi].store(blockInPeak[bi], std::memory_order_relaxed);
        bandOutputPeak_[bi].store(blockOutPeak[bi], std::memory_order_relaxed);
    }

    if (!context.isRendering)
        postSpectrumTap_.writeDownmix(context.audio);
}

}  // namespace magda::devices::faust

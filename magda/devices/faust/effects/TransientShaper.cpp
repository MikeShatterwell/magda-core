// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "devices/faust/effects/TransientShaper.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace magda::devices::faust {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kButterworthQ = 0.70710678118654752440f;
constexpr float kSilenceFloor = 1.0e-4f;

using SvfCoeffs = TransientShaper::SvfCoeffs;
using SvfState = TransientShaper::SvfState;

inline float sanitiseSample(float x) {
    return std::isfinite(x) ? x : 0.0f;
}

SvfCoeffs makeLp(float fc, float sr) {
    SvfCoeffs c;
    const float g = std::tan(kPi * std::clamp(fc, 10.0f, sr * 0.45f) / sr);
    const float k = 1.0f / kButterworthQ;
    c.a1 = 1.0f / (1.0f + g * (g + k));
    c.a2 = g * c.a1;
    c.a3 = g * c.a2;
    c.m0 = 0.0f;
    c.m1 = 0.0f;
    c.m2 = 1.0f;
    return c;
}

SvfCoeffs makeHp(float fc, float sr) {
    SvfCoeffs c;
    const float g = std::tan(kPi * std::clamp(fc, 10.0f, sr * 0.45f) / sr);
    const float k = 1.0f / kButterworthQ;
    c.a1 = 1.0f / (1.0f + g * (g + k));
    c.a2 = g * c.a1;
    c.a3 = g * c.a2;
    c.m0 = 1.0f;
    c.m1 = -k;
    c.m2 = -1.0f;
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

inline float envStep(float x, float env, float atkC, float relC) {
    const float c = x > env ? atkC : relC;
    return c * env + (1.0f - c) * x;
}

/// Transparent soft-knee ceiling: linear below 0.85, smoothly saturates toward 1.0 above.
inline float softCeiling(float x) {
    const float ax = std::abs(x);
    if (ax <= 0.85f)
        return x;
    const float over = (ax - 0.85f) / 0.15f;
    const float shaped = 0.85f + 0.15f * std::tanh(over);
    return x >= 0.0f ? shaped : -shaped;
}

}  // namespace

TransientShaper::TransientShaper() {
    for (int b = 0; b < 2; ++b) {
        attackActivity_[static_cast<size_t>(b)].store(0.0f, std::memory_order_relaxed);
        sustainActivity_[static_cast<size_t>(b)].store(0.0f, std::memory_order_relaxed);
        appliedGainDb_[static_cast<size_t>(b)].store(0.0f, std::memory_order_relaxed);
        inputPeak_[static_cast<size_t>(b)].store(0.0f, std::memory_order_relaxed);
    }
    initEffect();
}

std::vector<SlotInfo> TransientShaper::slotInfos() const {
    std::vector<SlotInfo> infos(kHostSlotCount);

    infos[kSplitFreqSlot] = {
        .name = "Split Freq",
        .unit = "Hz",
        .scale = sdk::ParameterScale::Logarithmic,
        .minValue = 60.0f,
        .maxValue = 2000.0f,
        .defaultValue = 300.0f,
        .scaleAnchor = 300.0f,
    };
    infos[kLowAttackSlot] = {
        .name = "Low Attack",
        .unit = "dB",
        .scale = sdk::ParameterScale::Linear,
        .minValue = -18.0f,
        .maxValue = 18.0f,
        .defaultValue = 0.0f,
    };
    infos[kLowSustainSlot] = {
        .name = "Low Sustain",
        .unit = "dB",
        .scale = sdk::ParameterScale::Linear,
        .minValue = -18.0f,
        .maxValue = 18.0f,
        .defaultValue = 0.0f,
    };
    infos[kHighAttackSlot] = {
        .name = "High Attack",
        .unit = "dB",
        .scale = sdk::ParameterScale::Linear,
        .minValue = -18.0f,
        .maxValue = 18.0f,
        .defaultValue = 0.0f,
    };
    infos[kHighSustainSlot] = {
        .name = "High Sustain",
        .unit = "dB",
        .scale = sdk::ParameterScale::Linear,
        .minValue = -18.0f,
        .maxValue = 18.0f,
        .defaultValue = 0.0f,
    };
    infos[kSpeedSlot] = {
        .name = "Speed",
        .scale = sdk::ParameterScale::Logarithmic,
        .minValue = 0.25f,
        .maxValue = 4.0f,
        .defaultValue = 1.0f,
        .scaleAnchor = 1.0f,
    };
    infos[kSoftClipSlot] = {
        .name = "Soft Clip",
        .scale = sdk::ParameterScale::Boolean,
        .minValue = 0.0f,
        .maxValue = 1.0f,
        .defaultValue = 1.0f,
    };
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

std::string TransientShaper::slotId(int slotIndex) const {
    static const char* kIds[kHostSlotCount] = {
        "magda_transient_split_freq",   "magda_transient_low_attack",
        "magda_transient_low_sustain",  "magda_transient_high_attack",
        "magda_transient_high_sustain", "magda_transient_speed",
        "magda_transient_soft_clip",    "magda_transient_mix",
        "magda_transient_output",
    };
    if (slotIndex < 0 || slotIndex >= kHostSlotCount)
        return {};
    return kIds[slotIndex];
}

void TransientShaper::onPrepare(double, int) {
    onReset();
}

void TransientShaper::onRelease() {
    onReset();
}

void TransientShaper::onReset() {
    splits_.fill({});
    detectors_.fill({});
    smoothInit_ = false;
    for (int b = 0; b < 2; ++b) {
        attackActivity_[static_cast<size_t>(b)].store(0.0f, std::memory_order_relaxed);
        sustainActivity_[static_cast<size_t>(b)].store(0.0f, std::memory_order_relaxed);
        appliedGainDb_[static_cast<size_t>(b)].store(0.0f, std::memory_order_relaxed);
        inputPeak_[static_cast<size_t>(b)].store(0.0f, std::memory_order_relaxed);
    }
}

void TransientShaper::processAudio(sdk::ProcessContext& context) {
    const int numSamples = context.numSamples();
    const int hostChannels = context.audio.numChannels();
    if (hostChannels <= 0 || numSamples <= 0)
        return;

    const int activeChannels = std::min(hostChannels, kMaxChannels);
    const float sr = static_cast<float>(std::max(8000.0, currentSampleRate()));
    const float targetSplitFreq = slotDisplayValue(kSplitFreqSlot);
    const std::array<float, 2> atkDb{slotDisplayValue(kLowAttackSlot),
                                     slotDisplayValue(kHighAttackSlot)};
    const std::array<float, 2> susDb{slotDisplayValue(kLowSustainSlot),
                                     slotDisplayValue(kHighSustainSlot)};
    const float speed = std::clamp(slotDisplayValue(kSpeedSlot), 0.25f, 4.0f);
    const bool softClip = slotDisplayValue(kSoftClipSlot) >= 0.5f;
    const float targetMix = std::clamp(slotDisplayValue(kMixSlot), 0.0f, 1.0f);
    const float targetOutGain = std::pow(10.0f, slotDisplayValue(kOutputSlot) / 20.0f);

    if (!smoothInit_) {
        smoothSplitFreq_ = targetSplitFreq;
        smoothMix_ = targetMix;
        smoothOutputGain_ = targetOutGain;
        smoothInit_ = true;
    }

    const float paramSmoothC = std::exp(-1.0f / (0.008f * sr));
    const float splitSmoothC = std::exp(-16.0f / (0.015f * sr));

    // Common ripple-free RMS pre-smoother (3 ms) so fastEnv and slowAtkEnv converge to the exact
    // same steady-state value on sustained sine/bass notes (zero false steady-state attack boost).
    const float invSpd = 1.0f / speed;
    const float rmsC = std::exp(-1.0f / (0.003f * invSpd * sr));
    const float fastAtkC = std::exp(-1.0f / (0.0008f * invSpd * sr));
    const float slowAtkC = std::exp(-1.0f / (0.025f * invSpd * sr));
    const float medRelC = std::exp(-1.0f / (0.035f * invSpd * sr));
    const float slowRelC = std::exp(-1.0f / (0.220f * invSpd * sr));
    const float gainSmoothC = std::exp(-1.0f / (0.002f * sr));

    SvfCoeffs lp = makeLp(smoothSplitFreq_, sr);
    SvfCoeffs hp = makeHp(smoothSplitFreq_, sr);

    std::array<float, kMaxChannels> lowCh{};
    std::array<float, kMaxChannels> highCh{};
    std::array<float, 2> blockMaxAtk{0.0f, 0.0f};
    std::array<float, 2> blockMaxSus{0.0f, 0.0f};
    std::array<float, 2> blockPeak{0.0f, 0.0f};

    for (int i = 0; i < numSamples; ++i) {
        if ((i & 15) == 0) {
            smoothSplitFreq_ =
                splitSmoothC * smoothSplitFreq_ + (1.0f - splitSmoothC) * targetSplitFreq;
            lp = makeLp(smoothSplitFreq_, sr);
            hp = makeHp(smoothSplitFreq_, sr);
        }

        smoothMix_ = paramSmoothC * smoothMix_ + (1.0f - paramSmoothC) * targetMix;
        smoothOutputGain_ =
            paramSmoothC * smoothOutputGain_ + (1.0f - paramSmoothC) * targetOutGain;

        float lowDetPwr = 0.0f;
        float highDetPwr = 0.0f;

        for (int ch = 0; ch < activeChannels; ++ch) {
            const float x = sanitiseSample(context.audio.channel(ch)[i]);
            auto& sp = splits_[static_cast<size_t>(ch)];
            const float lo = tickSvf(tickSvf(x, lp, sp.lp[0]), lp, sp.lp[1]);
            const float hi = tickSvf(tickSvf(x, hp, sp.hp[0]), hp, sp.hp[1]);
            lowCh[static_cast<size_t>(ch)] = lo;
            highCh[static_cast<size_t>(ch)] = hi;
            lowDetPwr = std::max(lowDetPwr, lo * lo);
            highDetPwr = std::max(highDetPwr, hi * hi);
            blockPeak[0] = std::max(blockPeak[0], std::abs(lo));
            blockPeak[1] = std::max(blockPeak[1], std::abs(hi));
        }

        const std::array<float, 2> detPwr{lowDetPwr, highDetPwr};
        std::array<float, 2> bandGain{1.0f, 1.0f};

        for (int b = 0; b < 2; ++b) {
            const auto bi = static_cast<size_t>(b);
            auto& d = detectors_[bi];

            d.rmsPower = rmsC * d.rmsPower + (1.0f - rmsC) * detPwr[bi];
            const float level = std::sqrt(std::max(0.0f, d.rmsPower));

            d.fastEnv = envStep(level, d.fastEnv, fastAtkC, medRelC);
            d.slowAtkEnv = envStep(level, d.slowAtkEnv, slowAtkC, medRelC);
            d.slowRelEnv = envStep(level, d.slowRelEnv, fastAtkC, slowRelC);

            float atkDiff = 0.0f;
            float susDiff = 0.0f;
            if (d.fastEnv > kSilenceFloor) {
                atkDiff = std::max(0.0f, d.fastEnv - d.slowAtkEnv) / (d.fastEnv + kSilenceFloor);
            }
            if (d.slowRelEnv > kSilenceFloor) {
                susDiff =
                    std::max(0.0f, d.slowRelEnv - d.fastEnv) / (d.slowRelEnv + kSilenceFloor);
            }

            blockMaxAtk[bi] = std::max(blockMaxAtk[bi], atkDiff);
            blockMaxSus[bi] = std::max(blockMaxSus[bi], susDiff);

            const float targetDb =
                std::clamp(atkDb[bi] * atkDiff + susDb[bi] * susDiff, -24.0f, 24.0f);
            d.smoothGainDb = gainSmoothC * d.smoothGainDb + (1.0f - gainSmoothC) * targetDb;
            bandGain[bi] = std::pow(10.0f, d.smoothGainDb / 20.0f);
        }

        for (int ch = 0; ch < activeChannels; ++ch) {
            const auto ci = static_cast<size_t>(ch);
            // Phase-aligned dry reference from the LR4 sum: eliminates crossover cancellation at
            // intermediate Mix values.
            const float alignedDry = lowCh[ci] + highCh[ci];
            const float wet = lowCh[ci] * bandGain[0] + highCh[ci] * bandGain[1];
            float out = (alignedDry + smoothMix_ * (wet - alignedDry)) * smoothOutputGain_;
            if (softClip)
                out = softCeiling(out);
            context.audio.channel(ch)[i] = sanitiseSample(out);
        }
    }

    for (int b = 0; b < 2; ++b) {
        const auto bi = static_cast<size_t>(b);
        attackActivity_[bi].store(blockMaxAtk[bi], std::memory_order_relaxed);
        sustainActivity_[bi].store(blockMaxSus[bi], std::memory_order_relaxed);
        appliedGainDb_[bi].store(detectors_[bi].smoothGainDb, std::memory_order_relaxed);
        inputPeak_[bi].store(blockPeak[bi], std::memory_order_relaxed);
    }
}

}  // namespace magda::devices::faust

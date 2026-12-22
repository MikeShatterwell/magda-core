// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "devices/faust/effects/DynamicEq.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <string>

namespace magda::devices::faust {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kInvSqrt2 = 0.70710678118654752440f;
constexpr int kControlInterval = 8;  // Causal control update every 8 samples (~0.17 ms @ 48 kHz)

struct BandDefaults {
    float freq;
    float type;
    float q;
};

constexpr BandDefaults kBandDefaults[DynamicEq::kBandCount] = {
    {80.0f, 1.0f, 0.8f},     // Band 1: LowShelf (sub/kick pocket)
    {250.0f, 0.0f, 1.2f},    // Band 2: Bell (low-mid mud)
    {900.0f, 0.0f, 1.2f},    // Band 3: Bell (core midrange)
    {2500.0f, 0.0f, 1.4f},   // Band 4: Bell (vocal/choir/lead unmasking)
    {5500.0f, 0.0f, 1.6f},   // Band 5: Bell (harshness/pick fizz)
    {10000.0f, 2.0f, 0.8f},  // Band 6: HighShelf (air/cymbals)
};

inline float sanitiseSample(float x) {
    return std::isfinite(x) ? x : 0.0f;
}

inline float tickSvf(float x, const DynamicEq::SvfCoeffs& c, DynamicEq::SvfState& s) {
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

std::string bandIdPrefix(int band) {
    return "band" + std::to_string(band + 1);
}

std::string bandDisplayPrefix(int band) {
    return "Band " + std::to_string(band + 1);
}

}  // namespace

DynamicEq::SvfCoeffs DynamicEq::designSvf(BandType type, float freq, float gainDb, float q,
                                          float sampleRate) {
    SvfCoeffs c;
    const float safeSr = std::isfinite(sampleRate) ? std::max(8000.0f, sampleRate) : 48000.0f;
    const float fc = std::isfinite(freq) ? std::clamp(freq, 10.0f, safeSr * 0.45f) : 1000.0f;
    const float safeQ = std::isfinite(q) ? std::clamp(q, 0.1f, 20.0f) : 1.0f;
    const float safeGain =
        std::isfinite(gainDb) ? std::clamp(gainDb, -kMaxCombinedGainDb, kMaxCombinedGainDb) : 0.0f;
    const float gBase = std::tan(kPi * fc / safeSr);

    switch (type) {
        case BandType::Bell: {
            const float A = std::pow(10.0f, safeGain / 40.0f);
            const float g = gBase;
            const float k = 1.0f / (safeQ * A);
            c.a1 = 1.0f / (1.0f + g * (g + k));
            c.a2 = g * c.a1;
            c.a3 = g * c.a2;
            c.m0 = 1.0f;
            c.m1 = k * (A * A - 1.0f);
            c.m2 = 0.0f;
            break;
        }
        case BandType::LowShelf: {
            const float A = std::pow(10.0f, safeGain / 40.0f);
            const float g = gBase / std::sqrt(A);
            const float k = 1.0f / safeQ;
            c.a1 = 1.0f / (1.0f + g * (g + k));
            c.a2 = g * c.a1;
            c.a3 = g * c.a2;
            c.m0 = 1.0f;
            c.m1 = k * (A - 1.0f);
            c.m2 = A * A - 1.0f;
            break;
        }
        case BandType::HighShelf: {
            const float A = std::pow(10.0f, safeGain / 40.0f);
            const float g = gBase * std::sqrt(A);
            const float k = 1.0f / safeQ;
            c.a1 = 1.0f / (1.0f + g * (g + k));
            c.a2 = g * c.a1;
            c.a3 = g * c.a2;
            c.m0 = A * A;
            c.m1 = k * (1.0f - A) * A;
            c.m2 = 1.0f - A * A;
            break;
        }
        case BandType::Highpass: {
            const float g = gBase;
            const float k = 1.0f / safeQ;
            c.a1 = 1.0f / (1.0f + g * (g + k));
            c.a2 = g * c.a1;
            c.a3 = g * c.a2;
            c.m0 = 1.0f;
            c.m1 = -k;
            c.m2 = -1.0f;
            break;
        }
        case BandType::Lowpass: {
            const float g = gBase;
            const float k = 1.0f / safeQ;
            c.a1 = 1.0f / (1.0f + g * (g + k));
            c.a2 = g * c.a1;
            c.a3 = g * c.a2;
            c.m0 = 0.0f;
            c.m1 = 0.0f;
            c.m2 = 1.0f;
            break;
        }
        case BandType::Notch: {
            const float g = gBase;
            const float k = 1.0f / safeQ;
            c.a1 = 1.0f / (1.0f + g * (g + k));
            c.a2 = g * c.a1;
            c.a3 = g * c.a2;
            c.m0 = 1.0f;
            c.m1 = -k;
            c.m2 = 0.0f;
            break;
        }
    }
    return c;
}

DynamicEq::SvfCoeffs DynamicEq::designBandpass(float freq, float q, float sampleRate) {
    SvfCoeffs c;
    const float safeSr = std::isfinite(sampleRate) ? std::max(8000.0f, sampleRate) : 48000.0f;
    const float fc = std::isfinite(freq) ? std::clamp(freq, 10.0f, safeSr * 0.45f) : 1000.0f;
    const float safeQ = std::isfinite(q) ? std::clamp(q, 0.25f, 12.0f) : 1.0f;
    const float g = std::tan(kPi * fc / safeSr);
    const float k = 1.0f / safeQ;
    c.a1 = 1.0f / (1.0f + g * (g + k));
    c.a2 = g * c.a1;
    c.a3 = g * c.a2;
    c.m0 = 0.0f;
    c.m1 = k;
    c.m2 = 0.0f;
    return c;
}

float DynamicEq::svfMagnitudeDb(const SvfCoeffs& c, float hz, float sampleRate) {
    const double safeSr = std::max(8000.0, static_cast<double>(sampleRate));
    const double w = 2.0 * static_cast<double>(kPi) * std::clamp(static_cast<double>(hz), 1.0, safeSr * 0.49) / safeSr;
    const std::complex<double> z = std::polar(1.0, w);
    const std::complex<double> zm1 = 1.0 / z;
    const std::complex<double> t = (1.0 - zm1) / (1.0 + zm1);  // Bilinear integrator inverse
    // From Cytomic TPT SVF: recover g = a2 / a1, k = (1/a1 - 1)/g - g
    const double a1 = static_cast<double>(c.a1);
    if (a1 <= 1.0e-9)
        return 0.0f;
    const double g = static_cast<double>(c.a2) / a1;
    const double k = (g > 1.0e-9) ? ((1.0 / a1 - 1.0) / g - g) : 1.0;
    const std::complex<double> s = t / std::max(1.0e-9, g);
    const std::complex<double> den = s * s + k * s + 1.0;
    const std::complex<double> hBp = s / den;
    const std::complex<double> hLp = 1.0 / den;
    const std::complex<double> h =
        static_cast<double>(c.m0) + static_cast<double>(c.m1) * hBp + static_cast<double>(c.m2) * hLp;
    return static_cast<float>(20.0 * std::log10(std::max(std::abs(h), 1.0e-6)));
}

float DynamicEq::computeDynamicGainDb(float levelDb, float thresholdDb, float ratio, float kneeDb,
                                      float rangeDb) {
    if (!std::isfinite(levelDb) || !std::isfinite(rangeDb) || std::abs(rangeDb) < 1.0e-4f)
        return 0.0f;

    const float safeRatio = std::max(1.0f, ratio);
    const float safeKnee = std::max(0.0f, kneeDb);
    const float over = levelDb - thresholdDb;

    float excess = 0.0f;
    if (safeKnee > 0.0f) {
        const float halfKnee = safeKnee * 0.5f;
        if (over <= -halfKnee) {
            excess = 0.0f;
        } else if (over >= halfKnee) {
            excess = over;
        } else {
            const float x = over + halfKnee;
            excess = (x * x) / (2.0f * safeKnee);
        }
    } else if (over > 0.0f) {
        excess = over;
    }

    const float deltaMag = excess * (1.0f - 1.0f / safeRatio);
    if (rangeDb < 0.0f)
        return -std::min(deltaMag, -rangeDb);
    return std::min(deltaMag, rangeDb);
}

DynamicEq::DynamicEq() {
    for (int b = 0; b < kBandCount; ++b) {
        bandDynamicGainDb_[static_cast<size_t>(b)].store(0.0f, std::memory_order_relaxed);
        bandDetectorDb_[static_cast<size_t>(b)].store(-120.0f, std::memory_order_relaxed);
    }
    initEffect();
}

std::vector<SlotInfo> DynamicEq::slotInfos() const {
    std::vector<SlotInfo> infos(kHostSlotCount);

    for (int band = 0; band < kBandCount; ++band) {
        const auto& defaults = kBandDefaults[band];
        const std::string prefix = bandDisplayPrefix(band);

        infos[bandSlot(band, kBandEnabledOffset)] = {
            .name = prefix + " Enabled",
            .scale = sdk::ParameterScale::Boolean,
            .minValue = 0.0f,
            .maxValue = 1.0f,
            .defaultValue = 0.0f,
        };
        infos[bandSlot(band, kBandTypeOffset)] = {
            .name = prefix + " Type",
            .scale = sdk::ParameterScale::Discrete,
            .minValue = 0.0f,
            .maxValue = static_cast<float>(kBandTypeCount - 1),
            .defaultValue = defaults.type,
            .choices = {"Bell", "LowShelf", "HighShelf", "HP", "LP", "Notch"},
        };
        infos[bandSlot(band, kBandChannelOffset)] = {
            .name = prefix + " Channel",
            .scale = sdk::ParameterScale::Discrete,
            .minValue = 0.0f,
            .maxValue = static_cast<float>(kChannelModeCount - 1),
            .defaultValue = 0.0f,
            .choices = {"Stereo", "Mid", "Side"},
        };
        infos[bandSlot(band, kBandFreqOffset)] = {
            .name = prefix + " Freq",
            .unit = "Hz",
            .scale = sdk::ParameterScale::Logarithmic,
            .minValue = 20.0f,
            .maxValue = 20000.0f,
            .defaultValue = defaults.freq,
            .scaleAnchor = 1000.0f,
        };
        infos[bandSlot(band, kBandGainOffset)] = {
            .name = prefix + " Gain",
            .unit = "dB",
            .scale = sdk::ParameterScale::Linear,
            .minValue = -24.0f,
            .maxValue = 24.0f,
            .defaultValue = 0.0f,
        };
        infos[bandSlot(band, kBandQOffset)] = {
            .name = prefix + " Q",
            .scale = sdk::ParameterScale::Logarithmic,
            .minValue = 0.2f,
            .maxValue = 12.0f,
            .defaultValue = defaults.q,
            .scaleAnchor = 1.0f,
        };
        infos[bandSlot(band, kBandRangeOffset)] = {
            .name = prefix + " Range",
            .unit = "dB",
            .scale = sdk::ParameterScale::Linear,
            .minValue = -24.0f,
            .maxValue = 24.0f,
            .defaultValue = 0.0f,
        };
        infos[bandSlot(band, kBandThresholdOffset)] = {
            .name = prefix + " Threshold",
            .unit = "dB",
            .scale = sdk::ParameterScale::Linear,
            .minValue = -60.0f,
            .maxValue = 0.0f,
            .defaultValue = -18.0f,
        };
        infos[bandSlot(band, kBandAttackOffset)] = {
            .name = prefix + " Attack",
            .unit = "ms",
            .scale = sdk::ParameterScale::Logarithmic,
            .minValue = 0.5f,
            .maxValue = 200.0f,
            .defaultValue = 10.0f,
            .scaleAnchor = 10.0f,
        };
        infos[bandSlot(band, kBandReleaseOffset)] = {
            .name = prefix + " Release",
            .unit = "ms",
            .scale = sdk::ParameterScale::Logarithmic,
            .minValue = 5.0f,
            .maxValue = 1000.0f,
            .defaultValue = 100.0f,
            .scaleAnchor = 100.0f,
        };
        infos[bandSlot(band, kBandSourceOffset)] = {
            .name = prefix + " Source",
            .scale = sdk::ParameterScale::Discrete,
            .minValue = 0.0f,
            .maxValue = static_cast<float>(kDetectorSourceCount - 1),
            .defaultValue = 0.0f,
            .choices = {"Internal", "Sidechain"},
        };
    }

    infos[kKneeSlot] = {
        .name = "Knee",
        .unit = "dB",
        .scale = sdk::ParameterScale::Linear,
        .minValue = 0.0f,
        .maxValue = 24.0f,
        .defaultValue = 6.0f,
    };
    infos[kRatioSlot] = {
        .name = "Ratio",
        .scale = sdk::ParameterScale::Logarithmic,
        .minValue = 1.0f,
        .maxValue = 20.0f,
        .defaultValue = 4.0f,
        .scaleAnchor = 4.0f,
    };
    infos[kDetectorSlot] = {
        .name = "Detector",
        .scale = sdk::ParameterScale::Discrete,
        .minValue = 0.0f,
        .maxValue = static_cast<float>(kDetectorModeCount - 1),
        .defaultValue = 0.0f,
        .choices = {"RMS", "Peak"},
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

std::string DynamicEq::slotId(int slotIndex) const {
    if (slotIndex < 0 || slotIndex >= kHostSlotCount)
        return {};
    if (slotIndex == kKneeSlot)
        return "magda_dyneq_knee";
    if (slotIndex == kRatioSlot)
        return "magda_dyneq_ratio";
    if (slotIndex == kDetectorSlot)
        return "magda_dyneq_detector";
    if (slotIndex == kOutputSlot)
        return "magda_dyneq_output";

    static const char* kRoleSuffix[kSlotsPerBand] = {
        "enabled", "type",      "channel", "freq",    "gain",   "q",
        "range",   "threshold", "attack",  "release", "source",
    };
    return "magda_dyneq_" + bandIdPrefix(slotIndex / kSlotsPerBand) + "_" +
           kRoleSuffix[slotIndex % kSlotsPerBand];
}

DynamicEq::BandSnapshot DynamicEq::getBandSnapshot(int band) const {
    BandSnapshot s;
    if (band < 0 || band >= kBandCount)
        return s;

    s.enabled = slotDisplayValue(bandSlot(band, kBandEnabledOffset)) >= 0.5f;
    s.type = static_cast<BandType>(std::clamp(
        static_cast<int>(std::lround(slotDisplayValue(bandSlot(band, kBandTypeOffset)))), 0,
        kBandTypeCount - 1));
    s.channel = static_cast<ChannelMode>(std::clamp(
        static_cast<int>(std::lround(slotDisplayValue(bandSlot(band, kBandChannelOffset)))), 0,
        kChannelModeCount - 1));
    s.freq = slotDisplayValue(bandSlot(band, kBandFreqOffset));
    s.gainDb = slotDisplayValue(bandSlot(band, kBandGainOffset));
    s.q = slotDisplayValue(bandSlot(band, kBandQOffset));
    s.rangeDb = slotDisplayValue(bandSlot(band, kBandRangeOffset));
    s.thresholdDb = slotDisplayValue(bandSlot(band, kBandThresholdOffset));
    s.attackMs = slotDisplayValue(bandSlot(band, kBandAttackOffset));
    s.releaseMs = slotDisplayValue(bandSlot(band, kBandReleaseOffset));
    s.source = static_cast<DetectorSource>(std::clamp(
        static_cast<int>(std::lround(slotDisplayValue(bandSlot(band, kBandSourceOffset)))), 0,
        kDetectorSourceCount - 1));
    return s;
}

float DynamicEq::getBandDynamicGainDb(int band) const {
    if (band < 0 || band >= kBandCount)
        return 0.0f;
    return bandDynamicGainDb_[static_cast<size_t>(band)].load(std::memory_order_relaxed);
}

float DynamicEq::getBandDetectorDb(int band) const {
    if (band < 0 || band >= kBandCount)
        return -120.0f;
    return bandDetectorDb_[static_cast<size_t>(band)].load(std::memory_order_relaxed);
}

void DynamicEq::onPrepare(double, int) {
    onReset();
}

void DynamicEq::onRelease() {
    onReset();
}

void DynamicEq::onReset() {
    for (int b = 0; b < kBandCount; ++b) {
        const auto idx = static_cast<size_t>(b);
        bands_[idx] = {};
        bandDynamicGainDb_[idx].store(0.0f, std::memory_order_relaxed);
        bandDetectorDb_[idx].store(-120.0f, std::memory_order_relaxed);
    }
    outputInitialized_ = false;
    externalSidechainPresent_.store(false, std::memory_order_relaxed);
}

void DynamicEq::processAudio(sdk::ProcessContext& context) {
    const int numSamples = context.numSamples();
    const int hostChannels = context.audio.numChannels();
    if (hostChannels <= 0 || numSamples <= 0)
        return;

    const int activeChannels = std::min(hostChannels, kMaxChannels);
    const float sampleRate = static_cast<float>(std::max(8000.0, currentSampleRate()));
    const float kneeDb = slotDisplayValue(kKneeSlot);
    const float ratio = slotDisplayValue(kRatioSlot);
    const bool usePeak = slotDisplayValue(kDetectorSlot) >= 0.5f;
    const float targetOutputGain = std::pow(10.0f, slotDisplayValue(kOutputSlot) / 20.0f);

    if (!outputInitialized_) {
        smoothOutputGain_ = targetOutputGain;
        outputInitialized_ = true;
    }

    const bool hasSidechain =
        context.sidechain.has_value() && context.sidechain->numChannels() > 0;
    externalSidechainPresent_.store(hasSidechain, std::memory_order_relaxed);
    const int scChannels = hasSidechain ? context.sidechain->numChannels() : 0;

    // Sanitize main inputs before recursive SVFs (prevents upstream NaN/Inf poisoning).
    for (int ch = 0; ch < activeChannels; ++ch) {
        float* buf = context.audio.channel(ch);
        for (int i = 0; i < numSamples; ++i)
            buf[i] = sanitiseSample(buf[i]);
    }

    if (!context.isRendering)
        preSpectrumTap_.writeDownmix(context.audio);

    // Reset detector envelopes cleanly on Peak <-> RMS switch.
    if (usePeak != lastUsePeak_) {
        for (auto& rt : bands_) {
            rt.rmsPower = 0.0f;
            rt.detectorLevel = 0.0f;
        }
        lastUsePeak_ = usePeak;
    }

    const float rmsAvgCoeff = std::exp(-1.0f / (0.010f * sampleRate));  // 10 ms RMS integration
    const float paramSmoothCoeff =
        std::exp(-static_cast<float>(kControlInterval) / (0.012f * sampleRate));
    const float outSmoothCoeff = std::exp(-1.0f / (0.008f * sampleRate));

    std::array<BandSnapshot, kBandCount> snaps{};
    std::array<float, kBandCount> atkCoeff{};
    std::array<float, kBandCount> relCoeff{};
    std::array<bool, kBandCount> isDynamic{};

    for (int b = 0; b < kBandCount; ++b) {
        const auto idx = static_cast<size_t>(b);
        snaps[idx] = getBandSnapshot(b);
        auto& rt = bands_[idx];

        if (!snaps[idx].enabled) {
            rt = {};
            bandDynamicGainDb_[idx].store(0.0f, std::memory_order_relaxed);
            bandDetectorDb_[idx].store(-120.0f, std::memory_order_relaxed);
            continue;
        }

        const bool supportsDyn = snaps[idx].type == BandType::Bell ||
                                 snaps[idx].type == BandType::LowShelf ||
                                 snaps[idx].type == BandType::HighShelf;
        isDynamic[idx] = supportsDyn && std::abs(snaps[idx].rangeDb) >= 1.0e-4f;

        if (!rt.initialized) {
            rt.smoothFreq = snaps[idx].freq;
            rt.smoothGainDb = snaps[idx].gainDb;
            rt.smoothQ = snaps[idx].q;
            rt.appliedDynDb = 0.0f;
            rt.bpCoeffs = designBandpass(rt.smoothFreq, rt.smoothQ, sampleRate);
            rt.audioCoeffs =
                designSvf(snaps[idx].type, rt.smoothFreq, rt.smoothGainDb, rt.smoothQ, sampleRate);
            rt.subSampleCounter = 0;
            rt.initialized = true;
        }

        if (isDynamic[idx]) {
            const float atkS = std::max(0.0005f, snaps[idx].attackMs * 0.001f);
            const float relS = std::max(0.005f, snaps[idx].releaseMs * 0.001f);
            atkCoeff[idx] = std::exp(-1.0f / (atkS * sampleRate));
            relCoeff[idx] = std::exp(-1.0f / (relS * sampleRate));
        } else {
            rt.detectorSvf = {};
            rt.rmsPower = 0.0f;
            rt.detectorLevel = 0.0f;
            rt.appliedDynDb = 0.0f;
            bandDynamicGainDb_[idx].store(0.0f, std::memory_order_relaxed);
            bandDetectorDb_[idx].store(-120.0f, std::memory_order_relaxed);
        }
    }

    float* ch0 = context.audio.channel(0);
    float* ch1 = activeChannels >= 2 ? context.audio.channel(1) : nullptr;
    const float* sc0 = hasSidechain ? context.sidechain->channel(0) : nullptr;
    const float* sc1 = (hasSidechain && scChannels >= 2) ? context.sidechain->channel(1) : nullptr;

    // Causal per-sample processing with persistent kControlInterval coefficient updates.
    for (int i = 0; i < numSamples; ++i) {
        const float scL = sc0 ? sanitiseSample(sc0[i]) : 0.0f;
        const float scR = sc1 ? sanitiseSample(sc1[i]) : scL;

        for (int b = 0; b < kBandCount; ++b) {
            const auto idx = static_cast<size_t>(b);
            if (!snaps[idx].enabled)
                continue;

            const auto& snap = snaps[idx];
            auto& rt = bands_[idx];

            // 1. Causal detector update (uses current sample, stereo-linked without M/S cancellation).
            if (isDynamic[idx]) {
                float detL = 0.0f;
                float detR = 0.0f;
                if (snap.source == DetectorSource::Sidechain) {
                    if (hasSidechain) {
                        detL = tickSvf(scL, rt.bpCoeffs, rt.detectorSvf[0]);
                        detR = (sc1 != nullptr) ? tickSvf(scR, rt.bpCoeffs, rt.detectorSvf[1]) : detL;
                    }
                } else if (ch1 != nullptr) {
                    if (snap.channel == ChannelMode::Mid) {
                        const float m = kInvSqrt2 * (ch0[i] + ch1[i]);
                        detL = tickSvf(m, rt.bpCoeffs, rt.detectorSvf[0]);
                        detR = detL;
                    } else if (snap.channel == ChannelMode::Side) {
                        const float s = kInvSqrt2 * (ch0[i] - ch1[i]);
                        detL = tickSvf(s, rt.bpCoeffs, rt.detectorSvf[0]);
                        detR = detL;
                    } else {
                        detL = tickSvf(ch0[i], rt.bpCoeffs, rt.detectorSvf[0]);
                        detR = tickSvf(ch1[i], rt.bpCoeffs, rt.detectorSvf[1]);
                    }
                } else {
                    if (snap.channel == ChannelMode::Side) {
                        detL = 0.0f;
                        detR = 0.0f;
                    } else {
                        detL = tickSvf(ch0[i], rt.bpCoeffs, rt.detectorSvf[0]);
                        detR = detL;
                    }
                }

                float instLevel = 0.0f;
                if (usePeak) {
                    instLevel = std::max(std::abs(detL), std::abs(detR));
                } else {
                    // Calibrated RMS: smooth power symmetrically, then take sqrt before attack/release.
                    const float pwr = 0.5f * (detL * detL + detR * detR);
                    rt.rmsPower = rmsAvgCoeff * rt.rmsPower + (1.0f - rmsAvgCoeff) * pwr;
                    instLevel = std::sqrt(std::max(0.0f, rt.rmsPower));
                }

                const float envC = instLevel > rt.detectorLevel ? atkCoeff[idx] : relCoeff[idx];
                rt.detectorLevel = envC * rt.detectorLevel + (1.0f - envC) * instLevel;
            }

            // 2. Persistent causal control update every kControlInterval samples.
            if (rt.subSampleCounter == 0) {
                rt.smoothFreq =
                    paramSmoothCoeff * rt.smoothFreq + (1.0f - paramSmoothCoeff) * snap.freq;
                rt.smoothGainDb =
                    paramSmoothCoeff * rt.smoothGainDb + (1.0f - paramSmoothCoeff) * snap.gainDb;
                rt.smoothQ = paramSmoothCoeff * rt.smoothQ + (1.0f - paramSmoothCoeff) * snap.q;

                if (isDynamic[idx]) {
                    rt.bpCoeffs = designBandpass(rt.smoothFreq, rt.smoothQ, sampleRate);
                    const float levelDb = 20.0f * std::log10(std::max(rt.detectorLevel, 1.0e-6f));
                    const float rawDynDb =
                        computeDynamicGainDb(levelDb, snap.thresholdDb, ratio, kneeDb, snap.rangeDb);
                    const float combined =
                        std::clamp(rt.smoothGainDb + rawDynDb, -kMaxCombinedGainDb, kMaxCombinedGainDb);
                    rt.appliedDynDb = combined - rt.smoothGainDb;
                    rt.audioCoeffs =
                        designSvf(snap.type, rt.smoothFreq, combined, rt.smoothQ, sampleRate);
                } else {
                    rt.appliedDynDb = 0.0f;
                    rt.audioCoeffs =
                        designSvf(snap.type, rt.smoothFreq, rt.smoothGainDb, rt.smoothQ, sampleRate);
                }
            }
            if (++rt.subSampleCounter >= kControlInterval)
                rt.subSampleCounter = 0;

            // 3. Apply SVF to audio channels (Stereo, Mid, or Side).
            const auto& ac = rt.audioCoeffs;
            if (ch1 != nullptr && snap.channel == ChannelMode::Mid) {
                const float mid = kInvSqrt2 * (ch0[i] + ch1[i]);
                const float side = kInvSqrt2 * (ch0[i] - ch1[i]);
                const float midOut = tickSvf(mid, ac, rt.audioSvf[0]);
                ch0[i] = kInvSqrt2 * (midOut + side);
                ch1[i] = kInvSqrt2 * (midOut - side);
            } else if (ch1 != nullptr && snap.channel == ChannelMode::Side) {
                const float mid = kInvSqrt2 * (ch0[i] + ch1[i]);
                const float side = kInvSqrt2 * (ch0[i] - ch1[i]);
                const float sideOut = tickSvf(side, ac, rt.audioSvf[1]);
                ch0[i] = kInvSqrt2 * (mid + sideOut);
                ch1[i] = kInvSqrt2 * (mid - sideOut);
            } else if (ch1 == nullptr && snap.channel == ChannelMode::Side) {
                // Mono bus has no Side component: leave untouched.
            } else {
                for (int ch = 0; ch < activeChannels; ++ch) {
                    float* buf = context.audio.channel(ch);
                    buf[i] = tickSvf(buf[i], ac, rt.audioSvf[static_cast<size_t>(ch)]);
                }
            }
        }

        // Smooth per-sample output gain.
        smoothOutputGain_ = outSmoothCoeff * smoothOutputGain_ + (1.0f - outSmoothCoeff) * targetOutputGain;
        for (int ch = 0; ch < activeChannels; ++ch) {
            float* buf = context.audio.channel(ch);
            buf[i] = sanitiseSample(buf[i] * smoothOutputGain_);
        }
    }

    // Publish block-end UI telemetry atomics once per block.
    for (int b = 0; b < kBandCount; ++b) {
        const auto idx = static_cast<size_t>(b);
        if (snaps[idx].enabled && isDynamic[idx]) {
            const float detDb = 20.0f * std::log10(std::max(bands_[idx].detectorLevel, 1.0e-6f));
            bandDynamicGainDb_[idx].store(bands_[idx].appliedDynDb, std::memory_order_relaxed);
            bandDetectorDb_[idx].store(detDb, std::memory_order_relaxed);
        }
    }

    if (!context.isRendering)
        postSpectrumTap_.writeDownmix(context.audio);
}

}  // namespace magda::devices::faust

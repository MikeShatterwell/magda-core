// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <magda/sdk/tap/SampleRing.hpp>

#include "devices/faust/CompiledEffect.hpp"

namespace magda::devices::faust {

/**
 * @brief Built-in 6-band Dynamic EQ with per-band Mid/Side and external sidechain ducking.
 *
 * Uses Cytomic TPT State-Variable Filters (unconditionally stable under fast gain modulation)
 * driven by per-band causal stereo-linked bandpass RMS/Peak envelope followers.
 * Fixed-size audio-thread state (zero allocations in processAudio).
 */
class DynamicEq : public CompiledEffect {
  public:
    static constexpr const char* xmlTypeName = "magda_dyneq";

    DynamicEq();

    static constexpr int kBandCount = 6;
    static constexpr int kMaxChannels = 16;
    static constexpr int kSlotsPerBand = 11;
    static constexpr int kKneeSlot = kBandCount * kSlotsPerBand;  // 66
    static constexpr int kRatioSlot = kKneeSlot + 1;              // 67
    static constexpr int kDetectorSlot = kKneeSlot + 2;           // 68
    static constexpr int kOutputSlot = kKneeSlot + 3;             // 69
    static constexpr int kHostSlotCount = kOutputSlot + 1;        // 70
    static constexpr float kMaxCombinedGainDb = 36.0f;

    enum class BandType {
        Bell = 0,
        LowShelf = 1,
        HighShelf = 2,
        Highpass = 3,
        Lowpass = 4,
        Notch = 5
    };
    static constexpr int kBandTypeCount = 6;

    enum class ChannelMode { Stereo = 0, Mid = 1, Side = 2 };
    static constexpr int kChannelModeCount = 3;

    enum class DetectorSource { Internal = 0, Sidechain = 1 };
    static constexpr int kDetectorSourceCount = 2;

    enum class DetectorMode { Rms = 0, Peak = 1 };
    static constexpr int kDetectorModeCount = 2;

    static constexpr int kBandEnabledOffset = 0;
    static constexpr int kBandTypeOffset = 1;
    static constexpr int kBandChannelOffset = 2;
    static constexpr int kBandFreqOffset = 3;
    static constexpr int kBandGainOffset = 4;
    static constexpr int kBandQOffset = 5;
    static constexpr int kBandRangeOffset = 6;
    static constexpr int kBandThresholdOffset = 7;
    static constexpr int kBandAttackOffset = 8;
    static constexpr int kBandReleaseOffset = 9;
    static constexpr int kBandSourceOffset = 10;

    struct BandSnapshot {
        bool enabled = false;
        BandType type = BandType::Bell;
        ChannelMode channel = ChannelMode::Stereo;
        float freq = 1000.0f;
        float gainDb = 0.0f;
        float q = 1.2f;
        float rangeDb = 0.0f;
        float thresholdDb = -18.0f;
        float attackMs = 10.0f;
        float releaseMs = 100.0f;
        DetectorSource source = DetectorSource::Internal;
    };

    /// Cytomic TPT SVF coefficients.
    struct SvfCoeffs {
        float a1 = 0.0f;
        float a2 = 0.0f;
        float a3 = 0.0f;
        float m0 = 1.0f;
        float m1 = 0.0f;
        float m2 = 0.0f;
    };

    struct SvfState {
        float ic1eq = 0.0f;
        float ic2eq = 0.0f;
    };

    static SvfCoeffs designSvf(BandType type, float freq, float gainDb, float q, float sampleRate);
    static SvfCoeffs designBandpass(float freq, float q, float sampleRate);
    static float computeDynamicGainDb(float levelDb, float thresholdDb, float ratio, float kneeDb,
                                      float rangeDb);
    /// Magnitude response (in dB) of a Cytomic SVF at @p hz for accurate UI curve plotting.
    static float svfMagnitudeDb(const SvfCoeffs& c, float hz, float sampleRate);

    static constexpr int bandSlot(int band, int offset) {
        return band * kSlotsPerBand + offset;
    }

    BandSnapshot getBandSnapshot(int band) const;
    float getBandDynamicGainDb(int band) const;
    float getBandDetectorDb(int band) const;
    bool isExternalSidechainPresent() const {
        return externalSidechainPresent_.load(std::memory_order_relaxed);
    }
    double getSampleRate() const {
        return currentSampleRate();
    }
    float getOutputDb() const {
        return slotDisplayValue(kOutputSlot);
    }
    const engine::SampleRing& getPreSpectrumTapBuffer() const {
        return preSpectrumTap_;
    }
    const engine::SampleRing& getPostSpectrumTapBuffer() const {
        return postSpectrumTap_;
    }

    std::string devicePluginId() const override {
        return xmlTypeName;
    }
    std::string deviceName() const override {
        return "Dynamic EQ";
    }
    std::string deviceShortName() const override {
        return "DynEQ";
    }

  protected:
    std::vector<SlotInfo> slotInfos() const override;
    const char* slotIdPrefix() const override {
        return "magda_dyneq_";
    }
    std::string slotId(int slotIndex) const override;
    sdk::SidechainPort sidechainPort() const override {
        return sdk::monoAudioSidechain;
    }
    void onPrepare(double sampleRate, int maximumBlockSize) override;
    void onRelease() override;
    void onReset() override;
    void processAudio(sdk::ProcessContext& context) override;

  private:
    struct BandRuntime {
        std::array<SvfState, kMaxChannels> audioSvf{};
        std::array<SvfState, 2> detectorSvf{};  // Stereo-linked detector pair
        float rmsPower = 0.0f;                  // Calibrated RMS mean-square pre-smoother
        float detectorLevel = 0.0f;             // Smoothed linear envelope (RMS or Peak)
        float appliedDynDb = 0.0f;              // Current causal dynamic gain (dB)
        float smoothFreq = 1000.0f;
        float smoothGainDb = 0.0f;
        float smoothQ = 1.2f;
        SvfCoeffs audioCoeffs{};
        SvfCoeffs bpCoeffs{};
        int subSampleCounter = 0;
        bool initialized = false;
    };

    engine::SampleRing preSpectrumTap_{8192};
    engine::SampleRing postSpectrumTap_{8192};

    std::array<BandRuntime, kBandCount> bands_{};
    float smoothOutputGain_ = 1.0f;
    bool outputInitialized_ = false;
    bool lastUsePeak_ = false;

    std::array<std::atomic<float>, kBandCount> bandDynamicGainDb_{};
    std::array<std::atomic<float>, kBandCount> bandDetectorDb_{};
    std::atomic<bool> externalSidechainPresent_{false};
};

}  // namespace magda::devices::faust

// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <magda/sdk/tap/SampleRing.hpp>

#include "devices/faust/CompiledEffect.hpp"

namespace magda::devices::faust {

/**
 * @brief 3-band Linkwitz-Riley (LR4) Multiband Distortion with built-in All-Pass Disperser.
 *
 * Hardened for real-time audio:
 *  - Zero audio-thread allocations (fixed kMaxChannels state).
 *  - Phase-aligned parallel Mix (blends against pre-shaping crossover sum; zero crossover null).
 *  - 2x oversampled nonlinear shaping (Tube, Diode, HardClip, Wavefold) + DC blocking.
 *  - Continuous fractional crossfade between adjacent Disperser stages.
 *  - Per-band input/output peak & pre/post spectrum telemetry for custom UI.
 */
class MultibandDistortion : public CompiledEffect {
  public:
    static constexpr const char* xmlTypeName = "magda_mb_dist";

    MultibandDistortion();

    static constexpr int kBandCount = 3;
    static constexpr int kMaxChannels = 16;
    static constexpr int kMaxDisperserStages = 16;

    static constexpr int kLowXoverSlot = 0;
    static constexpr int kHighXoverSlot = 1;
    static constexpr int kLowMonoSlot = 2;
    static constexpr int kDisperserAmountSlot = 3;
    static constexpr int kDisperserFreqSlot = 4;
    static constexpr int kDisperserPinchSlot = 5;

    static constexpr int kBandBaseSlot = 6;
    static constexpr int kSlotsPerBand = 4;  // Mode, Drive, Mix, Level
    static constexpr int kBandModeOffset = 0;
    static constexpr int kBandDriveOffset = 1;
    static constexpr int kBandMixOffset = 2;
    static constexpr int kBandLevelOffset = 3;

    static constexpr int kMixSlot = kBandBaseSlot + kBandCount * kSlotsPerBand;  // 18
    static constexpr int kOutputSlot = kMixSlot + 1;                             // 19
    static constexpr int kHostSlotCount = kOutputSlot + 1;                       // 20

    enum class DistMode {
        Clean = 0,
        Tube = 1,
        Diode = 2,
        HardClip = 3,
        Wavefold = 4,
        Bitcrush = 5,
    };
    static constexpr int kDistModeCount = 6;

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

    struct DcBlockerState {
        float x1 = 0.0f;
        float y1 = 0.0f;
    };

    struct ChannelState {
        std::array<SvfState, kMaxDisperserStages> disperser{};
        std::array<SvfState, 2> lowSplitLp{};
        std::array<SvfState, 2> lowSplitHp{};
        std::array<SvfState, 2> highSplitLp{};
        std::array<SvfState, 2> highSplitHp{};
        SvfState lowPhaseAlignAp{};
        std::array<DcBlockerState, kBandCount> dcBlock{};
        std::array<float, kBandCount> prevBandSample{};  // For 2x midpoint oversampling
        std::array<float, kBandCount> crushHold{};
        std::array<float, kBandCount> crushPhase{};
    };

    static constexpr int bandSlot(int band, int offset) {
        return kBandBaseSlot + band * kSlotsPerBand + offset;
    }

    /// Memoryless waveshaper core (used by both audio path and UI transfer-curve plot).
    static float shapeSample(float x, DistMode mode, float driveGain, float& hold, float& phase);

    // Lock-free UI telemetry.
    float getBandInputPeak(int band) const {
        return (band >= 0 && band < kBandCount)
                   ? bandInputPeak_[static_cast<size_t>(band)].load(std::memory_order_relaxed)
                   : 0.0f;
    }
    float getBandOutputPeak(int band) const {
        return (band >= 0 && band < kBandCount)
                   ? bandOutputPeak_[static_cast<size_t>(band)].load(std::memory_order_relaxed)
                   : 0.0f;
    }
    double getSampleRate() const {
        return currentSampleRate();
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
        return "Multiband Distortion";
    }
    std::string deviceShortName() const override {
        return "MB Dist";
    }

  protected:
    std::vector<SlotInfo> slotInfos() const override;
    const char* slotIdPrefix() const override {
        return "magda_mb_dist_";
    }
    std::string slotId(int slotIndex) const override;
    void onPrepare(double sampleRate, int maximumBlockSize) override;
    void onRelease() override;
    void onReset() override;
    void processAudio(sdk::ProcessContext& context) override;

  private:
    std::array<ChannelState, kMaxChannels> channels_{};

    float smoothLowXover_ = 140.0f;
    float smoothHighXover_ = 2500.0f;
    float smoothDispAmount_ = 0.0f;
    float smoothDispFreq_ = 120.0f;
    float smoothDispPinch_ = 0.9f;
    std::array<float, kBandCount> smoothDrive_{1.0f, 4.0f, 2.0f};
    std::array<float, kBandCount> smoothBandMix_{1.0f, 1.0f, 1.0f};
    std::array<float, kBandCount> smoothLevel_{1.0f, 1.0f, 1.0f};
    float smoothGlobalMix_ = 1.0f;
    float smoothOutputGain_ = 1.0f;
    bool smoothInit_ = false;

    engine::SampleRing preSpectrumTap_{8192};
    engine::SampleRing postSpectrumTap_{8192};
    std::array<std::atomic<float>, kBandCount> bandInputPeak_{};
    std::array<std::atomic<float>, kBandCount> bandOutputPeak_{};
};

}  // namespace magda::devices::faust

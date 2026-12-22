// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <vector>

#include "devices/faust/CompiledEffect.hpp"
#include "devices/spectral/Stft.hpp"

namespace magda::devices::faust {

/**
 * @brief STFT Spectral Unmasker (sidechain-driven spectral ducker).
 *
 * Hardened for real-time audio:
 *  - Zero allocations in processAudio (preallocated bounded chunking & fixed hop buffer).
 *  - Consistent M/S STFT basis on the stereo pair so Stereo / Mid / Side mode switches never
 *    corrupt overlap history or cause image jumps.
 *  - Smooth 2-bin frequency boundary taper + persistent smoothed telemetry + 64-band UI snapshot.
 */
class SpectralUnmasker : public CompiledEffect {
  public:
    static constexpr const char* xmlTypeName = "magda_unmask";

    SpectralUnmasker();

    static constexpr int kFftSize = 1024;
    static constexpr int kOverlap = 4;
    static constexpr int kBins = kFftSize / 2 + 1;
    static constexpr int kMaxChannels = 8;
    static constexpr int kMaxChunk = 1024;
    static constexpr int kMaxHopsPerChunk = kMaxChunk / (kFftSize / kOverlap) + 2;
    static constexpr int kDisplayBands = 64;

    static constexpr int kAmountSlot = 0;
    static constexpr int kMaxDepthSlot = 1;
    static constexpr int kThresholdSlot = 2;
    static constexpr int kLowCutSlot = 3;
    static constexpr int kHighCutSlot = 4;
    static constexpr int kAttackSlot = 5;
    static constexpr int kReleaseSlot = 6;
    static constexpr int kSmoothSlot = 7;
    static constexpr int kChannelSlot = 8;
    static constexpr int kOutputSlot = 9;
    static constexpr int kHostSlotCount = 10;

    enum class ChannelMode { Stereo = 0, Mid = 1, Side = 2 };
    static constexpr int kChannelModeCount = 3;

    // Lock-free UI telemetry.
    float getPeakReductionDb() const {
        return peakReductionDb_.load(std::memory_order_relaxed);
    }
    bool isSidechainPresent() const {
        return sidechainPresent_.load(std::memory_order_relaxed);
    }
    float getSidechainPeak() const {
        return sidechainPeak_.load(std::memory_order_relaxed);
    }
    float getDisplayReductionDb(int band) const {
        return (band >= 0 && band < kDisplayBands)
                   ? displayReductionDb_[static_cast<size_t>(band)].load(std::memory_order_relaxed)
                   : 0.0f;
    }
    float getDisplaySidechainDb(int band) const {
        return (band >= 0 && band < kDisplayBands)
                   ? displaySidechainDb_[static_cast<size_t>(band)].load(std::memory_order_relaxed)
                   : -120.0f;
    }
    double getSampleRate() const {
        return currentSampleRate();
    }

    int latencySamples() const override {
        return prepared_ ? stft_.latencySamples() : 0;
    }

    std::string devicePluginId() const override {
        return xmlTypeName;
    }
    std::string deviceName() const override {
        return "Spectral Unmasker";
    }
    std::string deviceShortName() const override {
        return "Unmask";
    }

  protected:
    std::vector<SlotInfo> slotInfos() const override;
    const char* slotIdPrefix() const override {
        return "magda_unmask_";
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
    spectral::Stft stft_;
    spectral::Stft scStft_;
    bool prepared_ = false;

    std::array<float, kMaxChunk> scMono_{};
    std::array<float, kMaxChunk> scDiscard_{};
    std::array<float, kMaxChunk> midScratch_{};
    std::array<float, kMaxChunk> sideScratch_{};
    std::array<float, kBins> scEnv_{};
    std::array<float, kBins> binGain_{};
    std::array<std::array<float, kBins>, kMaxHopsPerChunk> hopGains_{};

    float smoothOutputGain_ = 1.0f;
    bool smoothInit_ = false;
    float lastAppliedPeakRedDb_ = 0.0f;

    std::atomic<float> peakReductionDb_{0.0f};
    std::atomic<bool> sidechainPresent_{false};
    std::atomic<float> sidechainPeak_{0.0f};
    std::array<std::atomic<float>, kDisplayBands> displayReductionDb_{};
    std::array<std::atomic<float>, kDisplayBands> displaySidechainDb_{};
};

}  // namespace magda::devices::faust

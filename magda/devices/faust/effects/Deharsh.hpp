// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>

#include "devices/faust/CompiledEffect.hpp"
#include "devices/spectral/Stft.hpp"

namespace magda::devices::faust {

/**
 * @brief Self-adaptive STFT Dynamic Resonance Suppressor (Soothe2-style).
 *
 * Compares each STFT bin against its smoothed local spectral neighborhood and dynamically notches
 * narrowband harsh resonances (guitar fizz, piercing synth comb peaks, shrill vocal/string spikes)
 * without dulling broadband tone. Zero audio-thread allocations, consistent M/S STFT basis.
 */
class Deharsh : public CompiledEffect {
  public:
    static constexpr const char* xmlTypeName = "magda_deharsh";

    Deharsh();

    static constexpr int kFftSize = 1024;
    static constexpr int kOverlap = 4;
    static constexpr int kBins = kFftSize / 2 + 1;
    static constexpr int kMaxChannels = 8;
    static constexpr int kMaxChunk = 1024;
    static constexpr int kDisplayBands = 64;

    static constexpr int kDepthSlot = 0;
    static constexpr int kMaxCutSlot = 1;
    static constexpr int kSharpnessSlot = 2;
    static constexpr int kLowCutSlot = 3;
    static constexpr int kHighCutSlot = 4;
    static constexpr int kAttackSlot = 5;
    static constexpr int kReleaseSlot = 6;
    static constexpr int kChannelSlot = 7;
    static constexpr int kOutputSlot = 8;
    static constexpr int kHostSlotCount = 9;

    enum class ChannelMode { Stereo = 0, Mid = 1, Side = 2 };
    static constexpr int kChannelModeCount = 3;

    float getPeakReductionDb() const {
        return peakReductionDb_.load(std::memory_order_relaxed);
    }
    float getDisplayReductionDb(int band) const {
        return (band >= 0 && band < kDisplayBands)
                   ? displayReductionDb_[static_cast<size_t>(band)].load(std::memory_order_relaxed)
                   : 0.0f;
    }
    float getDisplayInputDb(int band) const {
        return (band >= 0 && band < kDisplayBands)
                   ? displayInputDb_[static_cast<size_t>(band)].load(std::memory_order_relaxed)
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
        return "Resonance Suppressor";
    }
    std::string deviceShortName() const override {
        return "DeHarsh";
    }

  protected:
    std::vector<SlotInfo> slotInfos() const override;
    const char* slotIdPrefix() const override {
        return "magda_deharsh_";
    }
    std::string slotId(int slotIndex) const override;
    void onPrepare(double sampleRate, int maximumBlockSize) override;
    void onRelease() override;
    void onReset() override;
    void processAudio(sdk::ProcessContext& context) override;

  private:
    spectral::Stft stft_;
    bool prepared_ = false;

    std::array<float, kMaxChunk> midScratch_{};
    std::array<float, kMaxChunk> sideScratch_{};
    std::array<std::array<float, kBins>, 2> envGainDb_{};
    std::array<float, kBins> magDb_{};
    std::array<float, kBins> smoothDb_{};

    float smoothOutputGain_ = 1.0f;
    bool smoothInit_ = false;
    float lastPeakRedDb_ = 0.0f;

    std::atomic<float> peakReductionDb_{0.0f};
    std::array<std::atomic<float>, kDisplayBands> displayReductionDb_{};
    std::array<std::atomic<float>, kDisplayBands> displayInputDb_{};
};

}  // namespace magda::devices::faust

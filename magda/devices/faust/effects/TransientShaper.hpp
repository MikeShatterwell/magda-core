// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>

#include "devices/faust/CompiledEffect.hpp"

namespace magda::devices::faust {

/**
 * @brief Dual-Band Transient Shaper (SPL Transient Designer / Smack Attack style).
 *
 * Splits the signal with a phase-coherent 24 dB/oct Linkwitz-Riley (LR4) crossover and shapes
 * Attack and Sustain independently on Low and High bands via converged fast/slow differential
 * envelope detectors (zero false attack boost on sustained steady tones). Parallel Mix blends
 * against the phase-aligned crossover sum (zero crossover cancellation).
 */
class TransientShaper : public CompiledEffect {
  public:
    static constexpr const char* xmlTypeName = "magda_transient";

    TransientShaper();

    static constexpr int kMaxChannels = 16;

    static constexpr int kSplitFreqSlot = 0;
    static constexpr int kLowAttackSlot = 1;
    static constexpr int kLowSustainSlot = 2;
    static constexpr int kHighAttackSlot = 3;
    static constexpr int kHighSustainSlot = 4;
    static constexpr int kSpeedSlot = 5;
    static constexpr int kSoftClipSlot = 6;
    static constexpr int kMixSlot = 7;
    static constexpr int kOutputSlot = 8;
    static constexpr int kHostSlotCount = 9;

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

    struct BandDetector {
        float rmsPower = 0.0f;     // Ripple-free common RMS pre-envelope
        float fastEnv = 0.0f;      // Fast attack, medium release
        float slowAtkEnv = 0.0f;   // Slow attack, same release -> converges to fastEnv on steady tones
        float slowRelEnv = 0.0f;   // Fast attack, long release -> tracks sustain/tail
        float smoothGainDb = 0.0f;
    };

    struct ChannelSplitState {
        std::array<SvfState, 2> lp{};
        std::array<SvfState, 2> hp{};
    };

    // Lock-free UI telemetry (band 0 = Low, band 1 = High).
    float getAttackActivity(int band) const {
        return (band == 0 || band == 1)
                   ? attackActivity_[static_cast<size_t>(band)].load(std::memory_order_relaxed)
                   : 0.0f;
    }
    float getSustainActivity(int band) const {
        return (band == 0 || band == 1)
                   ? sustainActivity_[static_cast<size_t>(band)].load(std::memory_order_relaxed)
                   : 0.0f;
    }
    float getAppliedGainDb(int band) const {
        return (band == 0 || band == 1)
                   ? appliedGainDb_[static_cast<size_t>(band)].load(std::memory_order_relaxed)
                   : 0.0f;
    }
    float getInputPeak(int band) const {
        return (band == 0 || band == 1)
                   ? inputPeak_[static_cast<size_t>(band)].load(std::memory_order_relaxed)
                   : 0.0f;
    }

    std::string devicePluginId() const override {
        return xmlTypeName;
    }
    std::string deviceName() const override {
        return "Transient Shaper";
    }
    std::string deviceShortName() const override {
        return "Transient";
    }

  protected:
    std::vector<SlotInfo> slotInfos() const override;
    const char* slotIdPrefix() const override {
        return "magda_transient_";
    }
    std::string slotId(int slotIndex) const override;
    void onPrepare(double sampleRate, int maximumBlockSize) override;
    void onRelease() override;
    void onReset() override;
    void processAudio(sdk::ProcessContext& context) override;

  private:
    std::array<ChannelSplitState, kMaxChannels> splits_{};
    std::array<BandDetector, 2> detectors_{};

    float smoothSplitFreq_ = 300.0f;
    float smoothMix_ = 1.0f;
    float smoothOutputGain_ = 1.0f;
    bool smoothInit_ = false;

    std::array<std::atomic<float>, 2> attackActivity_{};
    std::array<std::atomic<float>, 2> sustainActivity_{};
    std::array<std::atomic<float>, 2> appliedGainDb_{};
    std::array<std::atomic<float>, 2> inputPeak_{};
};

}  // namespace magda::devices::faust

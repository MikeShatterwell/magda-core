// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <atomic>
#include <vector>

#include "analysis/AudioTapBuffer.hpp"
#include "plugins/MagdaDevice.hpp"

namespace magda::daw::audio {

/**
 * @brief Transparent stereo tap for the goniometer and correlation meter.
 *
 * Writes left/right interleaved into one ring so a reader always gets matched pairs.
 */
class StereoScopePlugin : public MagdaDevice {
  public:
    StereoScopePlugin() : tap_(32768) {}

    static const char* getPluginName() {
        return "Stereo Scope";
    }
    static constexpr const char* xmlTypeName = "stereoscope";

    DeviceProperties properties() const override {
        return {
            .pluginId = xmlTypeName,
            .name = getPluginName(),
            .shortName = "Stereo",
        };
    }

    /** @brief Message thread. Copies the latest @p numFrames L/R pairs; returns the write count. */
    std::size_t readLatestFrames(float* interleaved, int numFrames) const {
        return tap_.readLatest(interleaved, numFrames * 2);
    }

    void prepare(const DevicePrepareContext& context) override {
        scratch_.assign(static_cast<size_t>(juce::jmax(0, context.maximumBlockSize)) * 2, 0.0f);
    }
    void release() override {}
    void reset() override {}

    void process(DeviceProcessContext& context) override {
        const int n = context.numSamples();
        const int numCh = context.audio.numChannels();
        if (n <= 0 || numCh <= 0 || context.isRendering)
            return;
        if (static_cast<int>(scratch_.size()) < n * 2)
            return;

        const float* left = context.audio.channel(0);
        const float* right = context.audio.channel(numCh > 1 ? 1 : 0);
        for (int i = 0; i < n; ++i) {
            scratch_[static_cast<size_t>(i) * 2] = left[i];
            scratch_[static_cast<size_t>(i) * 2 + 1] = right[i];
        }
        tap_.write(scratch_.data(), n * 2);
    }

  private:
    AudioTapBuffer tap_;
    std::vector<float> scratch_;  // audio-thread interleave scratch, sized in prepare()

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(StereoScopePlugin)
};

}  // namespace magda::daw::audio

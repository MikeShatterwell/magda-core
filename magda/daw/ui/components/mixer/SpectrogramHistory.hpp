// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_dsp/juce_dsp.h>
#include <juce_graphics/juce_graphics.h>

#include <array>
#include <cmath>

namespace magda {

// Message-thread analysis of the existing interleaved stereo history. Sample
// positions set the time axis independently of the UI timer's refresh rate.
class SpectrogramHistory {
  public:
    static constexpr int order = 12, size = 1 << order, frames = 12288;
    static constexpr int columns = 240, rows = 192;
    int seconds() const { return seconds_; }
    void setSeconds(int duration) {
        if (duration == seconds_ || (duration != 4 && duration != 8 && duration != 16))
            return;
        seconds_ = duration;
        clear();
    }
    static constexpr float floorDb = -90.f;

    SpectrogramHistory() {
        for (int i = 0; i < size; ++i)
            window_[i] = 0.5f - 0.5f * std::cos(juce::MathConstants<float>::twoPi * i / size);
        clear();
    }

    void clear() {
        image.clear(image.getBounds(), colour(floorDb));
        for (auto& column : levels_)
            column.fill(floorDb);
        next_ = 0;
        lastFrame_ = 0;
    }

    static juce::Colour colour(float db) {
        static const juce::Colour stops[] = {juce::Colour(0xff0c141d), juce::Colour(0xff203455),
            juce::Colour(0xff235884), juce::Colour(0xff169698), juce::Colour(0xff67d8ab),
            juce::Colour(0xffffbf61), juce::Colour(0xffffeee0)};
        const float t = juce::jlimit(0.f, 6.f, (db - floorDb) / 15.f);
        const auto i = juce::jmin(5, static_cast<int>(t));
        return stops[i].interpolatedWith(stops[i + 1], t - i);
    }

    float frequency(float y) const {
        return 20.f * std::pow(topHz_ / 20.f, 1.f - y);
    }
    float yFor(float hz) const {
        return std::log(topHz_ / hz) / std::log(topHz_ / 20.f);
    }
    float level(int x, int y) const {
        return levels_[(next_ + juce::jlimit(0, columns - 1, x)) % columns]
                      [juce::jlimit(0, rows - 1, y)];
    }

    bool update(const float* stereo, size_t frame, double rate) {
        if (!stereo || !frame || !std::isfinite(rate) || rate < 1000)
            return false;
        if (rate != rate_ || frame < lastFrame_) {
            clear();
            rate_ = rate;
            topHz_ = static_cast<float>(juce::jmin(20000.0, rate / 2.0));
            for (int y = 0; y <= rows; ++y)
                bins_[y] = juce::jlimit(1, size / 2, juce::roundToInt(
                    frequency(static_cast<float>(y) / rows) * size / rate));
        }
        const auto hop = static_cast<size_t>(juce::roundToInt(rate * seconds_ / columns));
        if (!lastFrame_ || frame - lastFrame_ > frames - size + hop) {
            // Never reconnect sessions or replay stale frames after a long UI stall.
            if (lastFrame_)
                clear();
            lastFrame_ = frame;
            append(stereo + 2 * (frames - size));
            return true;
        }
        bool changed = false;
        while (frame - lastFrame_ >= hop) {
            lastFrame_ += hop;
            append(stereo + 2 * (frames - size - (frame - lastFrame_)));
            changed = true;
        }
        return changed;
    }

    // Incremental column writes need a persistent CPU surface. Discarding a
    // Direct2D backing texture on every map loses all but the newest column.
    juce::Image image{juce::Image::RGB, columns, rows, true, juce::SoftwareImageType{}};

  private:
    void append(const float* stereo) {
        for (int ch = 0; ch < 2; ++ch) {
            for (int i = 0; i < size; ++i)
                buffer_[i] = stereo[2 * i + ch] * window_[i];
            fft_.performFrequencyOnlyForwardTransform(buffer_.data(), true);
            for (int i = 0; i <= size / 2; ++i) {
                const float magnitude = buffer_[i] * (4.f / size);
                const float power = magnitude * magnitude * 0.5f;
                powers_[i] = ch == 0 ? power : powers_[i] + power;
            }
        }
        image.moveImageSection(0, 0, 1, 0, columns - 1, rows);
        juce::Image::BitmapData pixels(image, juce::Image::BitmapData::readWrite);
        for (int y = 0; y < rows; ++y) {
            float peak = 0.f;
            for (int i = bins_[y + 1]; i <= bins_[y]; ++i)
                peak = juce::jmax(peak, powers_[i]);
            const float db = std::isfinite(peak)
                ? juce::jmax(floorDb, 10.f * std::log10(juce::jmax(peak, 1.e-9f))) : floorDb;
            levels_[next_][y] = db;
            pixels.setPixelColour(columns - 1, y, colour(db));
        }
        next_ = (next_ + 1) % columns;
    }

    juce::dsp::FFT fft_{order};
    std::array<float, size> window_{};
    std::array<float, size * 2> buffer_{};
    std::array<float, size / 2 + 1> powers_{};
    std::array<int, rows + 1> bins_{};
    std::array<std::array<float, rows>, columns> levels_{};
    int seconds_ = 8;
    int next_ = 0;
    size_t lastFrame_ = 0;
    double rate_ = 0.0;
    float topHz_ = 20000.f;
};
}  // namespace magda

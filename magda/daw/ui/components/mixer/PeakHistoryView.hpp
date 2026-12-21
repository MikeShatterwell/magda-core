// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <cmath>

#include "../../themes/ActiveTheme.hpp"
#include "../../themes/Skeuo.hpp"

namespace magda {

/**
 * @brief Scrolling level waveform for a mixer strip, fed from the meter peaks.
 *
 * Left channel draws above the centre line and right below, newest at the right edge.
 */
class PeakHistoryView : public juce::Component {
  public:
    static constexpr int kHeight = 30;

    PeakHistoryView() {
        setInterceptsMouseClicks(false, false);
        left_.fill(0.0f);
        right_.fill(0.0f);
    }

    /** @brief Append one meter reading (linear gain) and scroll. */
    void push(float leftPeak, float rightPeak) {
        const float l = toHeight(leftPeak);
        const float r = toHeight(rightPeak);
        const bool wasSilent = silent_;
        silent_ = l <= 0.0f && r <= 0.0f && ++quietTicks_ > kPoints;
        if (l > 0.0f || r > 0.0f)
            quietTicks_ = 0;
        left_[static_cast<size_t>(head_)] = l;
        right_[static_cast<size_t>(head_)] = r;
        head_ = (head_ + 1) % kPoints;
        if (isShowing() && !(silent_ && wasSilent))
            repaint();
    }

    void setTraceColour(juce::Colour colour) {
        colour_ = colour;
        repaint();
    }

    void paint(juce::Graphics& g) override {
        const auto area = getLocalBounds().toFloat().reduced(1.0f);
        daw::ui::skeuo::fillInset(g, area, juce::Colour(0xFF12181C), 2.0f);

        const auto plot = area.reduced(2.0f, 2.0f);
        const float mid = plot.getCentreY();
        const float half = plot.getHeight() * 0.5f;
        const float step = plot.getWidth() / static_cast<float>(kPoints - 1);

        juce::Path shape;
        shape.startNewSubPath(plot.getX(), mid);
        for (int i = 0; i < kPoints; ++i)
            shape.lineTo(plot.getX() + step * static_cast<float>(i), mid - at(left_, i) * half);
        for (int i = kPoints - 1; i >= 0; --i)
            shape.lineTo(plot.getX() + step * static_cast<float>(i), mid + at(right_, i) * half);
        shape.closeSubPath();

        g.setColour(colour_.withAlpha(0.85f));
        g.fillPath(shape);
        g.setColour(colour_.brighter(0.4f).withAlpha(0.55f));
        g.fillRect(plot.getX(), mid - 0.5f, plot.getWidth(), 1.0f);
    }

  private:
    static constexpr int kPoints = 72;  // ~2.4 s at the mixer's 30 Hz meter rate
    static constexpr float kFloorDb = -54.0f;

    static float toHeight(float gain) {
        if (gain <= 1.0e-4f)
            return 0.0f;
        const float db = 20.0f * std::log10(gain);
        return juce::jlimit(0.0f, 1.0f, (db - kFloorDb) / -kFloorDb);
    }

    float at(const std::array<float, kPoints>& values, int age) const {
        return values[static_cast<size_t>((head_ + age) % kPoints)];
    }

    std::array<float, kPoints> left_{};
    std::array<float, kPoints> right_{};
    int head_ = 0;
    int quietTicks_ = 0;
    bool silent_ = false;
    juce::Colour colour_{0xFF8FD0A0};
};

}  // namespace magda

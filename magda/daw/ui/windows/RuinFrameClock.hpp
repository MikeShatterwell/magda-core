// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace magda {
// On some Windows systems a 16 ms JUCE timer lands on every other display
// frame. Prefer the display clock and fall back if a peer stops reporting it.
class RuinFrameClock final : private juce::Timer {
  public:
    RuinFrameClock(juce::Component& owner, std::function<void()> refresh)
        : tick(std::move(refresh)), sync(&owner, [this](double seconds) {
              if (!isTimerRunning())
                  return;
              lastBlank = juce::Time::getMillisecondCounterHiRes();
              // Accumulate the fractional interval on high-refresh monitors.
              if (seconds + 0.001 < next && next - seconds < 0.1)
                  return;
              next = (std::abs(next - seconds) > 0.03 ? seconds : next) + 1.0 / 60.0;
              tick();
          }) {}

    void start() {
        next = lastBlank = 0;
        startTimerHz(60);
    }

    void stop() {
        stopTimer();
    }

  private:
    void timerCallback() override {
        if (juce::Time::getMillisecondCounterHiRes() - lastBlank > 50.0)
            tick();
    }

    double next = 0, lastBlank = 0;
    std::function<void()> tick;
    juce::VBlankAttachment sync;
};
}  // namespace magda

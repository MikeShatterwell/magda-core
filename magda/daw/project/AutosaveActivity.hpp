// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_core/juce_core.h>

namespace magda {
// Message-thread only. The desktop's project and its floating views share one
// input clock. Hover and transport telemetry must not keep a save waiting.
struct AutosaveActivity {
    void noteInput(juce::int64 now) {
        quietAt = now + 1000;
    }

    void beginCapture(juce::int64 now, juce::int64 remaining) {
        // Spend at most six seconds of the existing deferral budget, even
        // when a continuous gesture spans the whole capture.
        deadline = now + juce::jlimit<juce::int64>(0, 6000, remaining);
    }

    int waitMs(juce::int64 now) const {
        return static_cast<int>(juce::jlimit<juce::int64>(0, 200, juce::jmin(quietAt, deadline) - now));
    }

  private:
    juce::int64 quietAt = 0, deadline = 0;
};

inline AutosaveActivity autosaveActivity;
}  // namespace magda

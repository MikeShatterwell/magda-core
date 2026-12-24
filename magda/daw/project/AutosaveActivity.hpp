// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_core/juce_core.h>

namespace magda {
// Message-thread only. The desktop's project and its floating views share one
// input clock. Hover and transport telemetry must not keep a save waiting.
struct AutosaveActivity {
    void noteInput(juce::int64 now) {
        quietAt = now + 2500;
    }

    void beginCapture(juce::int64 now, juce::int64 remaining) {
        // Wait for a pause for as long as the save may be deferred. One read
        // can hold the message thread for 330 ms (18 plug-ins, 2026-12-23).
        deadline = now + juce::jmax<juce::int64>(0, remaining);
    }

    // Forced reads mid-gesture are spread out: single hitches, not one long stall.
    int gapMs(juce::int64 now) const {
        return now < quietAt ? 500 : 32;
    }

    int waitMs(juce::int64 now) const {
        return static_cast<int>(juce::jlimit<juce::int64>(0, 200, juce::jmin(quietAt, deadline) - now));
    }

  private:
    juce::int64 quietAt = 0, deadline = 0;
};

inline AutosaveActivity autosaveActivity;
}  // namespace magda

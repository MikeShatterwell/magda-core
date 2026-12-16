// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace magda::interaction {
// Screen coordinates stay stable while the component scrolls under the pointer.
// Latch ownership at press time, since mouse-up may have no button flags.
class ArrangementPan {
  public:
    bool begin(juce::ModifierKeys mods, juce::Point<int> screen, juce::Point<int> scroll) {
        active_ = mods.isMiddleButtonDown();
        origin_ = screen + scroll;
        return active_;
    }
    bool active() const { return active_; }
    juce::Point<int> position(juce::Point<int> screen) const { return origin_ - screen; }
    bool finish() {
        const bool owned = active_;
        active_ = false;
        return owned;
    }

  private:
    bool active_ = false;
    juce::Point<int> origin_;
};
}  // namespace magda::interaction

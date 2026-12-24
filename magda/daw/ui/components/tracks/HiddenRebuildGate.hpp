// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <utility>

#include "../../utils/ParkedWatcher.hpp"

namespace magda {

/**
 * @brief Holds a view's rebuild back while it is parked, and runs it once when it is shown.
 *
 * The Ruin workspace hides the old UI from its root while every panel in it stays subscribed
 * to the model, so each structural edit used to rebuild rows nobody could see.
 */
class HiddenRebuildGate final {
  public:
    /// onParked hears each change after the rebuild, so it finds the view current on show.
    HiddenRebuildGate(juce::Component& owner, std::function<void()> rebuild,
                      std::function<void(bool)> onParked = {})
        : rebuild_(std::move(rebuild)), onParked_(std::move(onParked)), parked_(owner, [this] {
              const bool parked = parked_.isParked();
              if (!parked)
                  flush();
              if (onParked_)
                  onParked_(parked);
          }) {}

    bool isParked() const {
        return parked_.isParked();
    }

    /// True when the caller must skip its rebuild: it runs on show, or on flush().
    bool defer() {
        pending_ = parked_.isParked();
        return pending_;
    }

    /// For a reader that needs the view current while it is still parked.
    void flush() {
        if (!std::exchange(pending_, false))
            return;
        rebuild_();
    }

    bool pending() const {
        return pending_;
    }

  private:
    std::function<void()> rebuild_;
    std::function<void(bool)> onParked_;
    ParkedWatcher parked_;
    bool pending_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(HiddenRebuildGate)
};

}  // namespace magda

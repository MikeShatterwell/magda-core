// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <utility>
#include <vector>

namespace magda {

/**
 * @brief Tells a view when it is parked (hidden inside a real window) and when it is shown again.
 *
 * JUCE reports only a component's own visibility, and the Ruin workspace hides the old UI from
 * its root. A component on no desktop is never parked, so a test or an offscreen render is not.
 */
class ParkedWatcher final : private juce::ComponentListener {
  public:
    ParkedWatcher(juce::Component& owner, std::function<void()> onChange)
        : owner_(owner), onChange_(std::move(onChange)) {
        owner_.addComponentListener(this);
        watchAncestors();
        parked_ = isParked();
    }

    ~ParkedWatcher() override {
        owner_.removeComponentListener(this);
        for (auto* ancestor : ancestors_)
            ancestor->removeComponentListener(this);
    }

    bool isParked() const {
        if (owner_.getPeer() == nullptr)
            return false;
        for (const auto* c = &owner_; c != nullptr; c = c->getParentComponent())
            if (!c->isVisible())
                return true;
        return false;
    }

  private:
    void componentVisibilityChanged(juce::Component&) override {
        update();
    }

    // The owner hears of a change anywhere above it, after every ancestor has been told.
    void componentParentHierarchyChanged(juce::Component& component) override {
        if (&component != &owner_)
            return;
        watchAncestors();
        update();
    }

    void componentBeingDeleted(juce::Component& component) override {
        std::erase(ancestors_, &component);
    }

    void update() {
        if (const bool parked = isParked(); parked != std::exchange(parked_, parked))
            onChange_();
    }

    void watchAncestors() {
        for (auto* ancestor : ancestors_)
            ancestor->removeComponentListener(this);
        ancestors_.clear();
        for (auto* c = owner_.getParentComponent(); c != nullptr; c = c->getParentComponent()) {
            c->addComponentListener(this);
            ancestors_.push_back(c);
        }
    }

    juce::Component& owner_;
    std::function<void()> onChange_;
    std::vector<juce::Component*> ancestors_;
    bool parked_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ParkedWatcher)
};

}  // namespace magda

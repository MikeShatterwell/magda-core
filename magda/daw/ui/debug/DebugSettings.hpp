// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <functional>
#include <utility>
#include <vector>

namespace magda::daw::ui {

/**
 * @brief Singleton for runtime-adjustable debug settings
 */
class DebugSettings {
  public:
    static DebugSettings& getInstance() {
        static DebugSettings instance;
        return instance;
    }

    // Bottom panel height
    int getBottomPanelHeight() const {
        return bottomPanelHeight_;
    }
    void setBottomPanelHeight(int height) {
        bottomPanelHeight_ = height;
        notifyListeners();
    }

    // Device slot width
    int getDeviceSlotWidth() const {
        return deviceSlotWidth_;
    }
    void setDeviceSlotWidth(int width) {
        deviceSlotWidth_ = width;
        notifyListeners();
    }

    // Button font size
    float getButtonFontSize() const {
        return buttonFontSize_;
    }
    void setButtonFontSize(float size) {
        buttonFontSize_ = size;
        notifyListeners();
    }

    // Param label font size
    float getParamLabelFontSize() const {
        return paramLabelFontSize_;
    }
    void setParamLabelFontSize(float size) {
        paramLabelFontSize_ = size;
        notifyListeners();
    }

    // Param value font size
    float getParamValueFontSize() const {
        return paramValueFontSize_;
    }
    void setParamValueFontSize(float size) {
        paramValueFontSize_ = size;
        notifyListeners();
    }

    // Listener for settings changes
    using Listener = std::function<void()>;
    using ListenerId = int;
    ListenerId addListener(const Listener& listener) {
        const ListenerId id = nextListenerId_++;
        listeners_.push_back({id, listener});
        return id;
    }
    void removeListener(ListenerId id) {
        std::erase_if(listeners_, [id](const Entry& entry) { return entry.first == id; });
    }

    void notifyListeners() {
        // Walked by id: a listener may remove another, which must then not be called.
        std::vector<ListenerId> ids;
        for (const auto& entry : listeners_)
            ids.push_back(entry.first);
        for (const auto id : ids) {
            const auto found = std::ranges::find(listeners_, id, &Entry::first);
            if (found == listeners_.end())
                continue;
            const Listener listener = found->second;
            listener();
        }
    }

  private:
    DebugSettings() = default;

    int bottomPanelHeight_ = 315;
    int deviceSlotWidth_ = 235;
    float buttonFontSize_ = 10.0f;
    float paramLabelFontSize_ = 10.0f;
    float paramValueFontSize_ = 12.0f;

    using Entry = std::pair<ListenerId, Listener>;
    std::vector<Entry> listeners_;
    ListenerId nextListenerId_ = 1;
};

}  // namespace magda::daw::ui

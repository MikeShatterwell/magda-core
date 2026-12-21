// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>

#include "core/Config.hpp"
#include "ui/components/common/FloatingHostWindow.hpp"
#include "ui/panels/content/PluginBrowserContent.hpp"

namespace magda {

/// The plugin gallery in a window of its own, sized for browsing rather than for a side panel.
class PluginGalleryWindow final : public daw::ui::FloatingHostWindow {
    /// The drag container cards are dragged out of, onto tracks in the main window.
    struct Content final : juce::Component, juce::DragAndDropContainer {
        Content() {
            addAndMakeVisible(browser);
        }
        void resized() override {
            browser.setBounds(getLocalBounds());
        }
        daw::ui::PluginBrowserContent browser{true};
    };

  public:
    explicit PluginGalleryWindow(juce::Component& mainWindow)
        : FloatingHostWindow("Instruments and plugins", juce::DocumentWindow::closeButton) {
        setResizable(true, true);
        setResizeLimits(420, 320, 12000, 8000);
        content_ = new Content();
        setContentOwned(content_, false);
        const auto saved = juce::String(Config::getInstance().getPluginGalleryWindowState());
        if (saved.isEmpty() || !restoreWindowStateFromString(saved))
            centreAroundComponent(&mainWindow, juce::jlimit(640, 1180, mainWindow.getWidth() * 2 / 3),
                                  juce::jlimit(420, 760, mainWindow.getHeight() * 3 / 4));
        floatOverMainWindow(*this);
    }

    ~PluginGalleryWindow() override {
        Config::getInstance().setPluginGalleryWindowState(getWindowStateAsString().toStdString());
    }

    std::function<void()> onVisibilityChanged;

    void open() {
        setVisible(true);
        toFront(true);
        content_->browser.onActivated();
        content_->browser.onPanelExpanded();
        if (onVisibilityChanged)
            onVisibilityChanged();
    }

    void close() {
        auto& config = Config::getInstance();
        config.setPluginGalleryWindowState(getWindowStateAsString().toStdString());
        config.save();
        setVisible(false);
        if (onVisibilityChanged)
            onVisibilityChanged();
    }

    void closeButtonPressed() override {
        close();
    }

    bool keyPressed(const juce::KeyPress& key) override {
        if (key == juce::KeyPress::escapeKey) {
            close();
            return true;
        }
        return FloatingHostWindow::keyPressed(key);
    }

  private:
    Content* content_ = nullptr;
};

}  // namespace magda

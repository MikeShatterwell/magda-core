// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>

#include "core/Config.hpp"
#include "ui/components/common/FloatingHostWindow.hpp"

namespace magda {

/// The master analyzer as a widget that stays up over every view. It borrows the panel.
class AnalyzerWidgetWindow final : public daw::ui::FloatingHostWindow {
  public:
    AnalyzerWidgetWindow(juce::Component& panel, juce::Component& mainWindow,
                         std::function<void()> closed)
        : FloatingHostWindow("Master analyzer", juce::DocumentWindow::closeButton),
          closed_(std::move(closed)) {
        setResizable(true, true);
        setResizeLimits(236, 220, 6000, 6000);
        setContentNonOwned(&panel, false);
        const auto saved = juce::String(Config::getInstance().getAnalyzerWindowState());
        if (saved.isEmpty() || !restoreWindowStateFromString(saved)) {
            const auto host = mainWindow.getScreenBounds();
            const int width = 430, height = juce::jlimit(360, 720, host.getHeight() - 160);
            setBounds(host.getRight() - width - 28, host.getY() + 96, width, height);
        }
        floatOverMainWindow(*this);
    }

    ~AnalyzerWidgetWindow() override {
        Config::getInstance().setAnalyzerWindowState(getWindowStateAsString().toStdString());
        clearContentComponent();
    }

    void closeButtonPressed() override {
        juce::MessageManager::callAsync(closed_);
    }

  private:
    std::function<void()> closed_;
};

}  // namespace magda

// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <vector>

namespace magda {

namespace daw::ui {
class SpectrumAnalyzerUI;
class SpectrumTelemetrySource;
}  // namespace daw::ui

/**
 * @brief Master-bus spectrum, goniometer and phase-correlation meter beside the master strip.
 */
class MasterAnalyzerPanel : public juce::Component, private juce::Timer {
  public:
    static constexpr int kWidth = 236;

    MasterAnalyzerPanel();
    ~MasterAnalyzerPanel() override;

    /** @brief Add the master's spectrum and stereo taps when they are missing. */
    static void ensureDevices();

    /** @brief Point the spectrum at whichever device the engine renders now. */
    void refreshSources();

    void paint(juce::Graphics& g) override;
    void resized() override;
    void visibilityChanged() override;

  private:
    void timerCallback() override;
    void paintScope(juce::Graphics& g);
    void paintCorrelation(juce::Graphics& g);

    std::unique_ptr<daw::ui::SpectrumAnalyzerUI> spectrum_;
    std::shared_ptr<daw::ui::SpectrumTelemetrySource> spectrumSource_;

    juce::Rectangle<int> spectrumTitle_, scopeTitle_, scopeArea_, correlationArea_;
    juce::Image trail_;            // goniometer dots, faded each tick
    std::vector<float> frames_;    // latest interleaved L/R pairs
    std::size_t lastWrite_ = 0;
    float correlation_ = 0.0f;
    float width_ = 0.0f;
    float scale_ = 1.0f;
    bool hasSignal_ = false;
    int ticksSinceCheck_ = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MasterAnalyzerPanel)
};

}  // namespace magda

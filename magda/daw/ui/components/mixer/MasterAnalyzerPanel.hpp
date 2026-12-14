// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../../themes/ControlState.hpp"

#include <memory>
#include <vector>

namespace magda {

class SpectrogramHistory;
namespace daw::audio { class MagdaDevice; }

namespace daw::ui {
class SpectrumAnalyzerUI;
class SpectrumTelemetrySource;
}  // namespace daw::ui

/**
 * @brief Master-bus spectrum, goniometer and phase-correlation meter beside the master strip.
 */
class MasterAnalyzerPanel : public juce::Component, public juce::TooltipClient, private juce::Timer {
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
    juce::String getTooltip() override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;

  private:
    void timerCallback() override;
    void paintHistory(juce::Graphics& g);
    std::unique_ptr<SpectrogramHistory> history_;
    StateSwitchButton hold_{"Hold"};
    juce::TextButton clear_{"Clear"};
    juce::Point<int> probe_{-1, -1};
    juce::Rectangle<int> historyTitle_, plot_, legend_;
    std::weak_ptr<daw::audio::MagdaDevice> lastDevice_;
    void paintScope(juce::Graphics& g);
    void paintCorrelation(juce::Graphics& g);

    std::unique_ptr<daw::ui::SpectrumAnalyzerUI> spectrum_;
    std::shared_ptr<daw::ui::SpectrumTelemetrySource> spectrumSource_;

    juce::Rectangle<int> spectrumTitle_, scopeTitle_, scopeArea_, correlationArea_;
    juce::Image trail_;            // goniometer dots, faded each tick
    std::vector<float> frames_;    // latest interleaved L/R pairs
    std::size_t lastWrite_ = 0;
    float peakL_=0, peakR_=0, rms_=0, crest_=0, maxPeak_=0;
    float correlation_ = 0.0f;
    float width_ = 0.0f;
    float scale_ = 1.0f;
    bool hasSignal_ = false;
    bool showGrid_ = true, holdStereo_ = false, autoScale_ = true;
    float persistence_ = .88f;
    int ticksSinceCheck_ = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MasterAnalyzerPanel)
};

}  // namespace magda

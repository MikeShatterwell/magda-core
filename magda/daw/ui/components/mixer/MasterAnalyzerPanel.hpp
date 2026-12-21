// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <magda/sdk/telemetry/Telemetry.hpp>
#include "../../themes/ControlState.hpp"

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace magda {

class SpectrogramHistory;
namespace daw::audio { class MagdaDevice; }

namespace daw::ui {
class SpectrumAnalyzerUI;
class SpectrumTelemetrySource;
class LevelsTelemetrySource;
}  // namespace daw::ui

/**
 * @brief Master-bus spectrum, spectrogram, goniometer, phase correlation and loudness.
 *
 * Lays itself out for whatever it is given: one column in the narrow dock, two in a wide
 * floating widget. Each section can be switched off from the strip along the top.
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

    /// Asked to move between the floating widget and the dock.
    std::function<void()> onToggleFloating;
    void setFloating(bool floating);

    void paint(juce::Graphics& g) override;
    void resized() override;
    void visibilityChanged() override;
    void lookAndFeelChanged() override;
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
    void paintLevels(juce::Graphics& g);
    bool shows(int section) const {
        return (sections_ & (1 << section)) != 0;
    }

    enum { kSpectrum, kHistory, kStereo, kLevels, kSectionCount };
    std::array<juce::TextButton, kSectionCount> sectionButtons_;
    juce::TextButton float_;
    int sections_ = 15;
    juce::Rectangle<int> spectrumZone_, historyZone_, stereoZone_, levelsZone_, levelsTitle_,
        levelsArea_;
    std::shared_ptr<daw::ui::LevelsTelemetrySource> levels_;
    sdk::LevelsSnapshot loudness_;
    float meterL_ = 0, meterR_ = 0;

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

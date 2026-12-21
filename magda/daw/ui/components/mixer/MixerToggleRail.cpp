// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "../../themes/RuinPaint.hpp"
#include "MixerToggleRail.hpp"

#include <BinaryData.h>

#include "../../themes/ActiveTheme.hpp"
#include "../../themes/FontManager.hpp"
#include "MixAnalysisModal.hpp"
#include "core/Config.hpp"

namespace magda {

namespace {
/// A 14px glyph in a 28px button: the size of the arrangement corner's.
constexpr float kIconPadding = 7.0f;
}  // namespace

MixerToggleRail::MixerToggleRail() {
    auto& cfg = Config::getInstance();

    setupAnalyzeButton();
    MixAnalysisService::getInstance().addListener(this);

    setupButton(sendsButton_, "MixerShowSends", BinaryData::iconsendsboldm_svg,
                BinaryData::iconsendsboldm_svgSize, "Show sends", cfg.getMixerShowSends(),
                [](bool v) { Config::getInstance().setMixerShowSends(v); });

    setupButton(routingButton_, "MixerShowRouting", BinaryData::inputoutput_svg,
                BinaryData::inputoutput_svgSize, "Show I/O routing", cfg.getMixerShowRouting(),
                [](bool v) { Config::getInstance().setMixerShowRouting(v); });

    setupButton(monitorButton_, "MixerShowMonitor", BinaryData::recordmonitor_svg,
                BinaryData::recordmonitor_svgSize, "Show record/monitor row",
                cfg.getMixerShowMonitor(),
                [](bool v) { Config::getInstance().setMixerShowMonitor(v); });

    setupButton(oscilloscopeButton_, "MixerShowOscilloscope", BinaryData::oscilloscope3_svg,
                BinaryData::oscilloscope3_svgSize, "Show mini oscilloscope",
                cfg.getMixerShowOscilloscope(),
                [](bool v) { Config::getInstance().setMixerShowOscilloscope(v); });

    setupButton(spectrumButton_, "MixerShowSpectrum", BinaryData::iconspectrumboldm_svg,
                BinaryData::iconspectrumboldm_svgSize, "Show mini spectrum",
                cfg.getMixerShowSpectrum(),
                [](bool v) { Config::getInstance().setMixerShowSpectrum(v); });

    setupButton(fxChainButton_, "MixerShowFxChain", BinaryData::iconinsertsboldm_svg,
                BinaryData::iconinsertsboldm_svgSize, "Show mini FX chain",
                cfg.getMixerShowFxChain(),
                [](bool v) { Config::getInstance().setMixerShowFxChain(v); });

    setupButton(waveformButton_, "MixerShowWaveform", BinaryData::sinewave_svg,
                BinaryData::sinewave_svgSize, "Show a scrolling level waveform on every strip",
                cfg.getMixerShowWaveform(),
                [](bool v) { Config::getInstance().setMixerShowWaveform(v); });

    setupButton(analyzerButton_, "MixerShowAnalyzer", BinaryData::analysis2_svg,
                BinaryData::analysis2_svgSize,
                "Show the master analyzer: spectrum, stereo field and phase correlation",
                cfg.getMixerShowAnalyzer(),
                [](bool v) { Config::getInstance().setMixerShowAnalyzer(v); });
    rows_ = {{fxChainButton_.get(), "Inserts"},    {sendsButton_.get(), "Sends"},
             {oscilloscopeButton_.get(), "Scope"}, {spectrumButton_.get(), "Spectrum"},
             {waveformButton_.get(), "History"},   {analyzerButton_.get(), "Analyzer"},
             {analyzeButton_.get(), "Analyze"},    {routingButton_.get(), "Routing"},
             {monitorButton_.get(), "Monitor"}};
}

void MixerToggleRail::paint(juce::Graphics& g) {
    ruin::fillAll(g, ActiveTheme::getColour(ActiveTheme::PANEL_BACKGROUND));
    g.setColour(ActiveTheme::getBorderColour());
    g.fillRect(getWidth() - 1, 0, 1, getHeight());
    if (!showsLabels())
        return;
    for (const auto& [button, label] : rows_) {
        auto row = button->getBounds().withRight(getWidth() - 4);
        const bool action = button == analyzeButton_.get();
        const auto accent =
            ActiveTheme::getColour(action ? ActiveTheme::ACCENT_INFO : ActiveTheme::ACCENT_PRIMARY);
        if (button->isActive() || action) {
            g.setColour(accent.withAlpha(button->isActive() ? 0.15f : 0.07f));
            ruin::fillRoundedRectangle(g, row.toFloat(), 3);
        }
        g.setColour(button->isActive() || action ? ActiveTheme::getTextColour()
                                                 : ActiveTheme::getSecondaryTextColour());
        g.setFont(FontManager::getInstance().getUIFont(13));
        ruin::drawText(g, label, row.withLeft(button->getRight() + 5), juce::Justification::centredLeft);
    }
}

void MixerToggleRail::mouseUp(const juce::MouseEvent& e) {
    if (!showsLabels() || e.mouseWasDraggedSinceMouseDown() || e.mods.isPopupMenu())
        return;
    for (auto& [button, label] : rows_)
        if (button->getBounds().withRight(getWidth() - 4).contains(e.getPosition())) {
            button->triggerClick();
            return;
        }
}

void MixerToggleRail::resized() {
    if (rows_.empty())
        return;
    // Reserve the width presets before spacing the nine rows. The analyze action
    // previously sat at half height and covered the sixth toggle on short mixers.
    const int available = juce::jmax(0, getHeight() - presetHeight() - 10);
    const int stride = juce::jmin(35, available / 9);
    const int size = juce::jlimit(0, 28, stride - 2);
    const int spare = available - 9 * stride;
    for (size_t i = 0; i < rows_.size(); ++i) {
        const int y = 5 + static_cast<int>(i) * stride + (stride - size) / 2 +
                      (i >= 7   ? spare
                       : i == 6 ? juce::jmin(16, spare / 2)
                                : 0);
        auto* button = rows_[i].first;
        button->setIconPadding(juce::jmax(1.f, (size - 14) * 0.5f));
        button->setBounds(showsLabels() ? 5 : (getWidth() - size) / 2, y, size, size);
    }
}

void MixerToggleRail::setupButton(std::unique_ptr<SvgButton>& btn, const juce::String& name,
                                  const char* svgData, size_t svgSize, const juce::String& tooltip,
                                  bool initialState, std::function<void(bool)> setter) {
    btn = std::make_unique<SvgButton>(name, svgData, svgSize);
    btn->setIconPadding(kIconPadding);
    btn->setOriginalColor(juce::Colour(0xFFB3B3B3));
    btn->setHoverColor(ActiveTheme::getColour(ActiveTheme::TEXT_PRIMARY));
    btn->setPressedColor(ActiveTheme::getColour(ActiveTheme::ACCENT_PRIMARY));
    btn->setBorderColor(ActiveTheme::getColour(ActiveTheme::BORDER));
    btn->setNormalColor(ActiveTheme::TEXT_SECONDARY);
    btn->setTintedChip(ActiveTheme::ACCENT_PRIMARY);
    btn->setBorderThickness(1.0f);
    btn->setTooltip(tooltip);
    btn->setWantsKeyboardFocus(false);
    applyToggleState(btn.get(), initialState);

    btn->onClick = [this, raw = btn.get(), setter = std::move(setter)]() {
        bool newState = !raw->isActive();
        setter(newState);
        applyToggleState(raw, newState);
        repaint();
        Config::getInstance().save();
        if (onToggleChanged)
            onToggleChanged();
    };

    addAndMakeVisible(*btn);
}

void MixerToggleRail::applyToggleState(SvgButton* btn, bool on) {
    if (btn == nullptr)
        return;
    btn->setActive(on);
    btn->repaint();
}

// ---------------------------------------------------------------------------
// Analyze action button (whole-mix measured analysis -> modal)
// ---------------------------------------------------------------------------

MixerToggleRail::~MixerToggleRail() {
    MixAnalysisService::getInstance().removeListener(this);
}

void MixerToggleRail::setupAnalyzeButton() {
    analyzeButton_ = std::make_unique<SvgButton>("MixAnalyze", BinaryData::iconcheckmixboldm_svg,
                                                 BinaryData::iconcheckmixboldm_svgSize);
    analyzeButton_->setIconPadding(kIconPadding);
    analyzeButton_->setOriginalColor(juce::Colour(0xFFB3B3B3));
    analyzeButton_->setNormalColor(ActiveTheme::getColour(ActiveTheme::TEXT_SECONDARY));
    analyzeButton_->setHoverColor(ActiveTheme::getColour(ActiveTheme::TEXT_PRIMARY));
    analyzeButton_->setActiveColor(ActiveTheme::getColour(ActiveTheme::ACCENT_INFO));
    analyzeButton_->setActiveBackgroundColor(
        ActiveTheme::getColour(ActiveTheme::ACCENT_INFO).withAlpha(0.25f));
    analyzeButton_->setBorderColor(ActiveTheme::getColour(ActiveTheme::BORDER));
    analyzeButton_->setBorderThickness(1.0f);
    analyzeButton_->setTooltip("Analyze the mix");
    analyzeButton_->setWantsKeyboardFocus(false);
    // One action: analyse the selection via an offline render. (Live capture is
    // implemented in MixAnalysisService/MixAnalysisModal but deliberately not
    // exposed yet -- postponed to keep the first ship's test surface small;
    // re-enable by offering a Live/Offline menu here.)
    analyzeButton_->onClick = [this]() { openModal(MixAnalysisService::Mode::Offline); };
    addAndMakeVisible(*analyzeButton_);
    updateAnalyzeButtonMode();
}

void MixerToggleRail::openModal(MixAnalysisService::Mode mode) {
    auto content = std::make_unique<MixAnalysisModal>(mode);
    juce::CallOutBox::launchAsynchronously(std::move(content), analyzeButton_->getScreenBounds(),
                                           nullptr);
}

void MixerToggleRail::updateAnalyzeButtonMode() {
    if (!analyzeButton_)
        return;
    auto& svc = MixAnalysisService::getInstance();
    if (svc.isBusy()) {
        // Analyzing: a stop glyph (clicking reopens the modal to stop there).
        analyzeButton_->updateSvgData(BinaryData::server_stop_svg, BinaryData::server_stop_svgSize);
        analyzeButton_->setActive(true);
        analyzeButton_->setTooltip("Analyzing... (click to view / stop)");
    } else if (svc.isCapturing()) {
        analyzeButton_->updateSvgData(BinaryData::analysis2_svg, BinaryData::analysis2_svgSize);
        analyzeButton_->setActive(true);
        analyzeButton_->setTooltip("Listening... (click to view / stop)");
    } else {
        analyzeButton_->updateSvgData(BinaryData::iconcheckmixboldm_svg,
                                      BinaryData::iconcheckmixboldm_svgSize);
        analyzeButton_->setActive(false);
        analyzeButton_->setTooltip("Analyze the mix");
        // Dim to the disengaged-toggle look until there's an analysis to show;
        // brighten once data exists (matches the other rail buttons' on/off weight).
        const auto base = ActiveTheme::getColour(ActiveTheme::TEXT_SECONDARY);
        const bool hasData = svc.latest().has_value();
        analyzeButton_->setNormalColor(hasData ? base : base.withAlpha(0.3f));
    }
    analyzeButton_->repaint();
    repaint();
}

void MixerToggleRail::mixAnalysisChanged() {
    updateAnalyzeButtonMode();
}

}  // namespace magda

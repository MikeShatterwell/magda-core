// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "../../themes/RuinPaint.hpp"
#include "../../themes/StudioIcons.hpp"
#include "MasterAnalyzerPanel.hpp"
#include "SpectrogramHistory.hpp"

#include <cmath>

#include "../../../engine/AudioEngine.hpp"
#include "../../themes/ActiveTheme.hpp"
#include "../../themes/FontManager.hpp"
#include "../../themes/Skeuo.hpp"
#include "audio/plugins/StereoScopePlugin.hpp"
#include "components/chain/custom_ui/DeviceTelemetrySources.hpp"
#include "components/chain/custom_ui/SpectrumAnalyzerUI.hpp"
#include "core/ChainNodePath.hpp"
#include "core/Config.hpp"
#include "core/DeviceStateCommands.hpp"
#include "core/TrackManager.hpp"

namespace magda {

namespace {

constexpr const char* kSpectrumId = "spectrumanalyzer";
constexpr const char* kStereoId = daw::audio::StereoScopePlugin::xmlTypeName;
constexpr int kScopeFrames = 1024;
constexpr int kTitleHeight = 25;
constexpr const char* kLevelsId = "levels";
constexpr int kCorrelationHeight = 42;
constexpr int kLevelsHeight = 118;
constexpr int kHeaderHeight = 24;
constexpr int kWideWidth = 560;

/// The device the engine renders for one of the master's mixer-analysis slots.
std::shared_ptr<daw::audio::MagdaDevice> renderedMasterDevice(const char* pluginId) {
    auto& tracks = TrackManager::getInstance();
    const auto deviceId = tracks.findMixerAnalysisDevice(MASTER_TRACK_ID, pluginId);
    auto* engine = tracks.getAudioEngine();
    if (deviceId == INVALID_DEVICE_ID || engine == nullptr)
        return {};
    return engine->renderedDevice(ChainNodePath::mixerAnalysisDevice(MASTER_TRACK_ID, deviceId));
}

void paintTitle(juce::Graphics& g, juce::Rectangle<int> area, const juce::String& text) {
    g.setFont(FontManager::getInstance().getUIFontBold(13.0f));
    g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_SECONDARY));
    ruin::drawText(g, text, area.reduced(4, 0), juce::Justification::centredLeft, false);
}

}  // namespace

MasterAnalyzerPanel::MasterAnalyzerPanel() {
    frames_.assign(SpectrogramHistory::frames * 2, 0.f);
    history_ = std::make_unique<SpectrogramHistory>();
    for (auto* button : {static_cast<juce::TextButton*>(&hold_), &clear_}) {
        button->setWantsKeyboardFocus(false);
        button->setMouseCursor(juce::MouseCursor::PointingHandCursor);
        addAndMakeVisible(button);
    }
    hold_.setClickingTogglesState(true);
    hold_.setTooltip("Freeze the spectrogram while audio continues");
    hold_.onClick = [this] {
        hold_.setTooltip(hold_.getToggleState() ? "Resume live history" : "Freeze spectrogram");
        repaint();
    };
    clear_.setTooltip("Clear spectrogram history");
    clear_.onClick = [this] { history_->clear(); repaint(); };

    sections_ = Config::getInstance().getAnalyzerSections() & 15;
    if (sections_ == 0)
        sections_ = 15;
    const char* names[] = {"Spectrum", "History", "Stereo", "Levels"};
    const char* tips[] = {"Show the master spectrum", "Show the spectrogram history",
                          "Show the stereo field and phase correlation",
                          "Show peak, RMS and loudness (LUFS)"};
    for (int i = 0; i < kSectionCount; ++i) {
        auto& button = sectionButtons_[static_cast<size_t>(i)];
        button.setButtonText(names[i]);
        button.setTooltip(tips[i]);
        button.setClickingTogglesState(true);
        button.setToggleState(shows(i), juce::dontSendNotification);
        button.setWantsKeyboardFocus(false);
        button.setMouseCursor(juce::MouseCursor::PointingHandCursor);
        button.onClick = [this, i] {
            auto& clicked = sectionButtons_[static_cast<size_t>(i)];
            const int next = sections_ ^ (1 << i);
            if (next == 0) {  // one section always stays
                clicked.setToggleState(true, juce::dontSendNotification);
                return;
            }
            sections_ = next;
            auto& config = Config::getInstance();
            config.setAnalyzerSections(sections_);
            config.save();
            resized();
            repaint();
        };
        addAndMakeVisible(button);
    }
    float_.setWantsKeyboardFocus(false);
    float_.setMouseCursor(juce::MouseCursor::PointingHandCursor);
    float_.onClick = [this] {
        if (onToggleFloating)
            onToggleFloating();
    };
    addAndMakeVisible(float_);
    setFloating(false);
    lookAndFeelChanged();

    spectrum_ = std::make_unique<daw::ui::SpectrumAnalyzerUI>();
    spectrum_->setCompact(true);
    spectrum_->setTrackId(MASTER_TRACK_ID);
    spectrum_->setPersistGlobalDefaults(false);
    spectrum_->onSettingsEdited = [](const juce::NamedValueSet& settings) {
        const auto deviceId =
            TrackManager::getInstance().findMixerAnalysisDevice(MASTER_TRACK_ID, kSpectrumId);
        if (deviceId != INVALID_DEVICE_ID)
            writeDeviceSettings(ChainNodePath::mixerAnalysisDevice(MASTER_TRACK_ID, deviceId),
                                settings);
    };
    spectrum_->onControlsExpandedChanged = [this] { resized(); };
    addAndMakeVisible(*spectrum_);
}

MasterAnalyzerPanel::~MasterAnalyzerPanel() {
    stopTimer();
}

void MasterAnalyzerPanel::ensureDevices() {
    auto& tracks = TrackManager::getInstance();
    auto ensure = [&tracks](const char* pluginId, const char* name) {
        if (tracks.findMixerAnalysisDevice(MASTER_TRACK_ID, pluginId) != INVALID_DEVICE_ID)
            return;
        DeviceInfo device;
        device.name = name;
        device.manufacturer = "MAGDA";
        device.pluginId = pluginId;
        device.deviceType = DeviceType::Analysis;
        device.format = PluginFormat::Internal;
        tracks.addDeviceToMixerAnalysis(MASTER_TRACK_ID, device);
    };
    ensure(kSpectrumId, "Spectrum Analyzer");
    ensure(kStereoId, "Stereo Scope");
    ensure(kLevelsId, "Levels");
}

void MasterAnalyzerPanel::setFloating(bool floating) {
    float_.setButtonText(floating ? "Dock" : "Float");
    float_.setTooltip(floating ? "Dock the analyzer at the right edge of the window"
                               : "Float the analyzer as a widget that stays up over every view");
}

void MasterAnalyzerPanel::lookAndFeelChanged() {
    for (auto& button : sectionButtons_) {
        button.setColour(juce::TextButton::buttonColourId,
                         ActiveTheme::getColour(ActiveTheme::SURFACE));
        button.setColour(juce::TextButton::buttonOnColourId,
                         ActiveTheme::getColour(ActiveTheme::ACCENT_PRIMARY));
        button.setColour(juce::TextButton::textColourOnId, juce::Colours::black);
        button.setColour(juce::TextButton::textColourOffId, ActiveTheme::getSecondaryTextColour());
    }
    float_.setColour(juce::TextButton::buttonColourId, ActiveTheme::getColour(ActiveTheme::SURFACE));
    float_.setColour(juce::TextButton::textColourOffId, ActiveTheme::getTextColour());
}

void MasterAnalyzerPanel::refreshSources() {
    if (spectrumSource_ == nullptr)
        spectrumSource_ = std::make_shared<daw::ui::DeviceSpectrumTelemetry>(
            [] { return renderedMasterDevice(kSpectrumId); });
    if (levels_ == nullptr)
        levels_ = std::make_shared<daw::ui::DeviceLevelsTelemetry>(
            [] { return renderedMasterDevice(kLevelsId); });
    spectrum_->setTelemetrySource(spectrumSource_);
    spectrum_->refreshSettingsFromSource();
}

void MasterAnalyzerPanel::visibilityChanged() {
    // Runs while the panel is wanted; a tick is a no-op until the mixer itself is on screen.
    if (isVisible())
        startTimerHz(30);
    else
        stopTimer();
    if (levels_ != nullptr)
        levels_->setActive(isVisible() && shows(kLevels));
}

void MasterAnalyzerPanel::resized() {
    auto area = getLocalBounds().reduced(7, 4);
    auto header = area.removeFromTop(kHeaderHeight);
    float_.setBounds(header.removeFromRight(46).reduced(1, 2));
    const int chip = header.getWidth() / kSectionCount;
    for (auto& button : sectionButtons_)
        button.setBounds(header.removeFromLeft(chip).reduced(1, 2));
    area.removeFromTop(3);

    const bool spectrum = shows(kSpectrum), history = shows(kHistory), stereo = shows(kStereo),
               levels = shows(kLevels);
    spectrumTitle_ = historyTitle_ = plot_ = legend_ = scopeTitle_ = scopeArea_ =
        correlationArea_ = levelsTitle_ = levelsArea_ = spectrumZone_ = historyZone_ =
            stereoZone_ = levelsZone_ = {};
    spectrum_->setVisible(spectrum);
    hold_.setVisible(history);
    clear_.setVisible(history);
    if (levels_ != nullptr)
        levels_->setActive(isVisible() && levels);
    trail_ = {};

    const int stereoFixed = stereo ? kTitleHeight + kCorrelationHeight + 4 : 0;
    const int levelsFixed = levels ? kTitleHeight + kLevelsHeight : 0;
    const bool frequency = spectrum || history;
    const bool wide = area.getWidth() >= kWideWidth && frequency && (stereo || levels);

    auto meters = area;
    if (wide) {
        meters = area.removeFromRight(juce::jlimit(250, 400, area.getWidth() * 2 / 5));
        area.removeFromRight(10);
    } else if (frequency) {
        // The scope is square, so it takes a share of the height only up to the width.
        const int flexible = area.getHeight() - stereoFixed - levelsFixed;
        const int side = stereo ? juce::jlimit(0, area.getWidth(), flexible * 3 / 10) : 0;
        meters = area.removeFromBottom(stereoFixed + levelsFixed + side);
    } else {
        area = {};
    }

    if (spectrum) {
        spectrumZone_ = area;
        spectrumTitle_ = area.removeFromTop(kTitleHeight);
        const int height = history ? juce::jmin(area.getHeight() - 70,
                                                area.getHeight() * 9 / 20 +
                                                    spectrum_->compactExtraHeight())
                                   : area.getHeight();
        spectrum_->setBounds(area.removeFromTop(juce::jmax(0, height)));
        area.removeFromTop(4);
        spectrumZone_.setBottom(area.getY());
    }
    if (history) {
        historyZone_ = area;
        historyTitle_ = area.removeFromTop(kTitleHeight);
        clear_.setBounds(historyTitle_.removeFromRight(45).reduced(1, 2));
        hold_.setBounds(historyTitle_.removeFromRight(70).reduced(1, 2));
        legend_ = area.removeFromBottom(20);
        plot_ = area.withTrimmedLeft(31);
    }
    if (levels) {
        levelsZone_ = meters.removeFromBottom(levelsFixed);
        levelsTitle_ = levelsZone_.withHeight(kTitleHeight);
        levelsArea_ = levelsZone_.withTrimmedTop(kTitleHeight);
    }
    if (stereo) {
        stereoZone_ = meters;
        scopeTitle_ = meters.removeFromTop(kTitleHeight);
        correlationArea_ = meters.removeFromBottom(kCorrelationHeight);
        meters.removeFromBottom(4);
        const int side = juce::jmax(0, juce::jmin(meters.getWidth(), meters.getHeight()));
        scopeArea_ = meters.withSizeKeepingCentre(side, side);
    }
}

juce::String MasterAnalyzerPanel::getTooltip() {
    const auto pos = getMouseXYRelative();
    if (spectrumZone_.contains(pos))
        return "Master spectrum. Right-click for resolution, slope and peak settings.";
    if (historyZone_.contains(pos))
        return "New audio enters on the right. Hover for Hz, dBFS and age. Right-click for history settings.";
    if (levelsZone_.contains(pos))
        return "Sample peaks and stereo RMS in dBFS, crest in dB, loudness in LUFS: momentary, short-term and integrated. Double-click to reset the held figures.";
    if (stereoZone_.contains(pos))
        return "Vertical means mono. Horizontal indicates opposite polarity. Right-click for scale and trails.";
    return {};
}

void MasterAnalyzerPanel::mouseDown(const juce::MouseEvent& e) {
    if (e.getNumberOfClicks() == 2 && levelsZone_.contains(e.getPosition())) {
        maxPeak_ = 0;
        if (levels_ != nullptr)
            levels_->requestReset();
        repaint();
        return;
    }
    if (!e.mods.isPopupMenu())
        return;
    if (spectrumZone_.contains(e.getPosition())) {
        spectrum_->mouseDown(e.getEventRelativeTo(spectrum_.get()));
        return;
    }
    if (!historyZone_.contains(e.getPosition()) && !stereoZone_.contains(e.getPosition()) &&
        !levelsZone_.contains(e.getPosition()))
        return;
    juce::PopupMenu menu;
    if (historyZone_.contains(e.getPosition())) {
        menu.addSectionHeader("Spectrogram");
        menu.addItem(1, "Hold history",true,hold_.getToggleState());
        menu.addItem(2, "Clear history");
        menu.addItem(3, "Show grid", true, showGrid_);
        menu.addSectionHeader("Time window");
        for (int seconds : {4, 8, 16})
            menu.addItem(10 + seconds, juce::String(seconds) + " seconds",
                         !hold_.getToggleState(), history_->seconds() == seconds);
    } else {
        menu.addSectionHeader("Stereo field");
        menu.addItem(30, "Freeze stereo meters",true,holdStereo_);
        menu.addItem(31, "Automatic scale", true, autoScale_);
        menu.addItem(32, "Clear trails and meters");
        menu.addItem(36,"Reset peak hold");
        menu.addSectionHeader("Trail length");
        menu.addItem(33, "Short", true, persistence_ == .65f);
        menu.addItem(34, "Medium", true, persistence_ == .88f);
        menu.addItem(35, "Long", true, persistence_ == .97f);
    }
    studio_icons::style(menu, [](int id) -> studio_icons::Mark {
        using G = studio_icons::Glyph;
        switch (id) {
            case 1:
            case 30:
                return {G::pause, true};
            case 2:
            case 32:
                return {G::trash};
            case 3:
                return {G::grid, true};
            case 31:
                return {G::expand, true};
            case 36:
                return {G::refresh};
            case 33:
            case 34:
            case 35:
                return {G::audio};
            default:
                return G::clock;
        }
    });
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(
        {e.getScreenX(), e.getScreenY(), 1, 1}),
        [safe = juce::Component::SafePointer<MasterAnalyzerPanel>(this)](int id) {
            if (!safe || !id)
                return;
            switch (id) {
                case 1: safe->hold_.triggerClick(); return;
                case 2: safe->clear_.triggerClick(); return;
                case 3: safe->showGrid_ = !safe->showGrid_; break;
                case 30: safe->holdStereo_ = !safe->holdStereo_; break;
                case 31:
                    safe->autoScale_ = !safe->autoScale_;
                    safe->scale_ = 1.f;
                    safe->trail_ = {};
                    break;
                case 36:
                    safe->maxPeak_ = 0;
                    if (safe->levels_ != nullptr)
                        safe->levels_->requestReset();
                    break;
                case 32:
                    safe->maxPeak_=safe->peakL_=safe->peakR_=safe->rms_=safe->crest_=0;
                    safe->trail_ = {};
                    safe->width_ = safe->correlation_ = 0.f;
                    safe->hasSignal_ = false;
                    break;
                case 33: safe->persistence_ = .65f; break;
                case 34: safe->persistence_ = .88f; break;
                case 35: safe->persistence_ = .97f; break;
                default: safe->history_->setSeconds(id - 10); break;
            }
            safe->repaint();
        });
}

void MasterAnalyzerPanel::mouseMove(const juce::MouseEvent& e) {
    probe_ = e.getPosition();
    setMouseCursor(plot_.contains(probe_) ? juce::MouseCursor::CrosshairCursor
                                         : juce::MouseCursor::NormalCursor);
    repaint(plot_.getUnion(legend_));
}

void MasterAnalyzerPanel::mouseExit(const juce::MouseEvent&) {
    probe_ = {-1, -1};
    repaint(plot_.getUnion(legend_));
}

void MasterAnalyzerPanel::paintHistory(juce::Graphics& g) {
    using H = SpectrogramHistory;
    if (plot_.isEmpty())
        return;
    g.drawImage(history_->image, plot_.toFloat(), juce::RectanglePlacement::stretchToFit);
    g.setFont(FontManager::getInstance().getUIFont(11.5f));
    int nextY = plot_.getY() - 1;
    for (int hz : {20000, 10000, 5000, 2000, 1000, 500, 200, 100, 50, 20}) {
        const float fraction = history_->yFor(static_cast<float>(hz));
        if (fraction < 0.f)
            continue;
        const int y = plot_.getY() + juce::roundToInt(fraction * (plot_.getHeight() - 1));
        if (y < nextY)
            continue;
        nextY = y + 14;
        g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_SECONDARY));
        ruin::drawText(g, hz >= 1000 ? juce::String(hz / 1000) + "k" : juce::String(hz),
                   plot_.getX() - 31, y - 7, 27, 14, juce::Justification::centredRight);
        g.setColour(juce::Colours::white.withAlpha(0.09f));
        if (showGrid_)
            g.drawHorizontalLine(y, static_cast<float>(plot_.getX()), static_cast<float>(plot_.getRight()));
    }
    for (int i = 1; showGrid_ && i < 4; ++i)
        g.drawVerticalLine(plot_.getX() + i * plot_.getWidth() / 4,
                           static_cast<float>(plot_.getY()), static_cast<float>(plot_.getBottom()));
    g.setColour(ActiveTheme::getTextColour());
    if (plot_.contains(probe_)) {
        const float x = static_cast<float>(probe_.x - plot_.getX()) / plot_.getWidth();
        const float y = static_cast<float>(probe_.y - plot_.getY()) / plot_.getHeight();
        const float db = history_->level(static_cast<int>(x * H::columns), static_cast<int>(y * H::rows));
        ruin::drawText(g, juce::String(history_->frequency(y), 0) + " Hz    " +
                   juce::String(db, 1) + " dBFS    -" + juce::String((1.f - x) * history_->seconds(), 2) + " s",
                   legend_, juce::Justification::centred);
        g.setColour(juce::Colours::white.withAlpha(.65f));
        g.drawVerticalLine(probe_.x, static_cast<float>(plot_.getY()), static_cast<float>(plot_.getBottom()));
        g.drawHorizontalLine(probe_.y, static_cast<float>(plot_.getX()), static_cast<float>(plot_.getRight()));
    } else {
        auto area = legend_;
        ruin::drawText(g, juce::String(history_->seconds()) + " s", area.removeFromLeft(31), juce::Justification::centredLeft);
        ruin::drawText(g, "-90", area.removeFromLeft(25), juce::Justification::centred);
        ruin::drawText(g, "0 dBFS", area.removeFromRight(44), juce::Justification::centredRight);
        for (int x = 0; x < area.getWidth(); ++x) {
            g.setColour(H::colour(H::floorDb * (1.f - static_cast<float>(x) / area.getWidth())));
            g.fillRect(area.getX() + x, area.getCentreY() - 2, 1, 5);
        }
    }
}

void MasterAnalyzerPanel::timerCallback() {
    if (!isShowing())
        return;
    // A project load replaces the master's chain, and its session-only taps with it.
    if (++ticksSinceCheck_ >= 30) {
        ticksSinceCheck_ = 0;
        auto& tracks = TrackManager::getInstance();
        if (tracks.findMixerAnalysisDevice(MASTER_TRACK_ID, kLevelsId) == INVALID_DEVICE_ID ||
            tracks.findMixerAnalysisDevice(MASTER_TRACK_ID, kStereoId) == INVALID_DEVICE_ID ||
            tracks.findMixerAnalysisDevice(MASTER_TRACK_ID, kSpectrumId) == INVALID_DEVICE_ID) {
            ensureDevices();
            refreshSources();
        }
    }

    auto stereo =
        std::dynamic_pointer_cast<daw::audio::StereoScopePlugin>(renderedMasterDevice(kStereoId));
    const auto written = stereo != nullptr ? stereo->readLatestFrames(frames_.data(), SpectrogramHistory::frames)
                                           : std::size_t{0};
    const bool fresh = stereo != nullptr && written != lastWrite_;
    lastWrite_ = written;

    if (lastDevice_.lock() != stereo) {
        history_->clear();
        maxPeak_=0;lastDevice_ = stereo;
        repaint();
    }
    if (fresh && spectrumSource_ && !hold_.getToggleState() &&
        history_->update(frames_.data(), written / 2, spectrumSource_->sampleRate()))
        repaint(plot_.getUnion(legend_));
    if (levels_ != nullptr && shows(kLevels)) {
        levels_->setActive(true);
        loudness_ = levels_->snapshot();
    }
    if (holdStereo_)
        return;
    const auto* recent = frames_.data() + 2 * (SpectrogramHistory::frames - kScopeFrames);

    double sumLR = 0.0, sumLL = 0.0, sumRR = 0.0, sumMid = 0.0, sumSide = 0.0;
    float peak = 0.0f;peakL_=peakR_=0;
    if (fresh) {
        for (int i = 0; i < kScopeFrames; ++i) {
            const float l = recent[static_cast<size_t>(i) * 2];
            const float r = recent[static_cast<size_t>(i) * 2 + 1];
            peakL_=std::max(peakL_,std::abs(l));peakR_=std::max(peakR_,std::abs(r));
            sumLR += static_cast<double>(l) * r;
            sumLL += static_cast<double>(l) * l;
            sumRR += static_cast<double>(r) * r;
            sumMid += static_cast<double>(l + r) * (l + r);
            sumSide += static_cast<double>(l - r) * (l - r);
            peak = juce::jmax(peak, std::abs(l), std::abs(r));
        }
    }

    maxPeak_=std::max(peak,maxPeak_);
    meterL_ = std::max(peakL_, meterL_ * 0.86f);
    meterR_ = std::max(peakR_, meterR_ * 0.86f);
    rms_=static_cast<float>(std::sqrt((sumLL+sumRR)/(2.0*kScopeFrames)));
    crest_=rms_>1e-7f?juce::Decibels::gainToDecibels(peak/rms_):0.f;
    hasSignal_ = fresh && sumLL + sumRR > 1.0e-7;
    const float targetCorrelation =
        hasSignal_ ? static_cast<float>(sumLR / std::sqrt(juce::jmax(1.0e-12, sumLL * sumRR)))
                   : 0.0f;
    const float targetWidth =
        hasSignal_ ? static_cast<float>(sumSide / juce::jmax(1.0e-12, sumMid + sumSide)) : 0.0f;
    correlation_ += (targetCorrelation - correlation_) * 0.25f;
    width_ += (targetWidth - width_) * 0.25f;
    if (hasSignal_ && autoScale_)
        scale_ += (juce::jlimit(0.08f, 1.0f, peak) - scale_) * 0.15f;

    repaint(levelsZone_);
    if (scopeArea_.isEmpty())
        return;
    if (trail_.isNull())
        trail_ = juce::Image(juce::Image::ARGB, scopeArea_.getWidth(), scopeArea_.getHeight(),
                             true, juce::SoftwareImageType{});
    trail_.multiplyAllAlphas(persistence_);
    if (hasSignal_) {
        juce::Graphics dots(trail_);
        const float centre = static_cast<float>(trail_.getWidth()) * 0.5f;
        const float gain = centre * 0.42f / scale_;
        dots.setColour(ActiveTheme::getColour(ActiveTheme::ACCENT_PRIMARY)
                           .interpolatedWith(juce::Colours::white, 0.45f));
        for (int i = 0; i < kScopeFrames; ++i) {
            const float l = recent[static_cast<size_t>(i) * 2];
            const float r = recent[static_cast<size_t>(i) * 2 + 1];
            // Mid up, side across: mono is a vertical line, left leans to the upper left.
            const float x = centre + (r - l) * gain;
            const float y = centre - (l + r) * gain;
            dots.fillRect(x - 1.0f, y - 1.0f, 2.0f, 2.0f);
        }
    }
    repaint(scopeArea_.getUnion(correlationArea_));
}

void MasterAnalyzerPanel::paintScope(juce::Graphics& g) {
    const auto area = scopeArea_.toFloat();
    daw::ui::skeuo::fillInset(g, area, juce::Colour(0xFF10161A), 3.0f);

    const auto centre = area.getCentre();
    const float reach = area.getWidth() * 0.44f;
    g.setColour(juce::Colours::white.withAlpha(0.10f));
    g.drawLine(centre.x - reach, centre.y - reach, centre.x + reach, centre.y + reach, 1.0f);
    g.drawLine(centre.x + reach, centre.y - reach, centre.x - reach, centre.y + reach, 1.0f);
    g.setColour(juce::Colours::white.withAlpha(0.06f));
    g.drawLine(centre.x, area.getY() + 4.0f, centre.x, area.getBottom() - 4.0f, 1.0f);
    g.drawLine(area.getX() + 4.0f, centre.y, area.getRight() - 4.0f, centre.y, 1.0f);

    // The grid colour also sets the opacity used for image drawing.
    g.setOpacity(1.0f);
    if (trail_.isValid())
        g.drawImageAt(trail_, scopeArea_.getX(), scopeArea_.getY());

    g.setFont(FontManager::getInstance().getUIFont(11.5f));
    g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_SECONDARY));
    const auto labels = scopeArea_.reduced(5, 3);
    ruin::drawText(g, "L", labels, juce::Justification::topLeft, false);
    ruin::drawText(g, "R", labels, juce::Justification::topRight, false);
    ruin::drawText(g, "M", labels, juce::Justification::centredTop, false);
    ruin::drawText(g, "S", labels, juce::Justification::centredRight, false);
}

void MasterAnalyzerPanel::paintCorrelation(juce::Graphics& g) {
    auto area = correlationArea_;
    auto captions = area.removeFromBottom(12);
    auto header = area.removeFromTop(12);
    const auto bar = area.toFloat().reduced(0.0f, 1.0f);
    daw::ui::skeuo::fillInset(g, bar, juce::Colour(0xFF10161A), 2.0f);

    const float mid = bar.getCentreX();
    const float reach = bar.getWidth() * 0.5f - 2.0f;
    const float tip = mid + juce::jlimit(-1.0f, 1.0f, correlation_) * reach;
    const auto colour =
        ActiveTheme::getColour(correlation_ < -0.05f   ? ActiveTheme::LEVEL_METER_RED
                               : correlation_ < 0.35f ? ActiveTheme::LEVEL_METER_YELLOW
                                                      : ActiveTheme::LEVEL_METER_GREEN);
    if (hasSignal_ || std::abs(correlation_) > 0.01f) {
        g.setColour(colour.withAlpha(0.85f));
        g.fillRect(juce::Rectangle<float>::leftTopRightBottom(
            juce::jmin(mid, tip), bar.getY() + 2.0f, juce::jmax(mid, tip), bar.getBottom() - 2.0f));
        g.setColour(juce::Colours::white);
        g.fillRect(tip - 1.0f, bar.getY() + 1.0f, 2.0f, bar.getHeight() - 2.0f);
    }
    g.setColour(juce::Colours::white.withAlpha(0.35f));
    g.fillRect(mid - 0.5f, bar.getY(), 1.0f, bar.getHeight());

    g.setFont(FontManager::getInstance().getUIFont(11.5f));
    g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_SECONDARY));
    ruin::drawText(g, "-1", captions, juce::Justification::centredLeft, false);
    ruin::drawText(g, "0", captions, juce::Justification::centred, false);
    ruin::drawText(g, "+1", captions, juce::Justification::centredRight, false);
    ruin::drawText(g, "PHASE " + juce::String(correlation_, 2), header, juce::Justification::centredLeft,
               false);
    ruin::drawText(g, "WIDTH " + juce::String(juce::roundToInt(width_ * 100.0f)) + "%", header,
               juce::Justification::centredRight, false);
}

void MasterAnalyzerPanel::paintLevels(juce::Graphics& g) {
    auto area = levelsArea_;
    const auto textColour = ActiveTheme::getTextColour();
    const auto dim = ActiveTheme::getSecondaryTextColour();
    const auto red = ActiveTheme::getColour(ActiveTheme::LEVEL_METER_RED);
    auto& fonts = FontManager::getInstance();

    // Peak bars over -60..0 dBFS, with the held maximum as a tick.
    constexpr float kFloorDb = -60.0f;
    const auto position = [](float gain) {
        return juce::jlimit(0.0f, 1.0f, 1.0f - juce::Decibels::gainToDecibels(gain, kFloorDb) / kFloorDb);
    };
    auto bars = area.removeFromTop(30);
    const float levels[] = {meterL_, meterR_};
    const char* names[] = {"L", "R"};
    for (int i = 0; i < 2; ++i) {
        auto row = bars.removeFromTop(13);
        bars.removeFromTop(3);
        g.setFont(fonts.getUIFont(11.0f));
        g.setColour(dim);
        ruin::drawText(g, names[i], row.removeFromLeft(14), juce::Justification::centredLeft, false);
        const auto bar = row.toFloat();
        daw::ui::skeuo::fillInset(g, bar, juce::Colour(0xFF10161A), 2.0f);
        const auto inner = bar.reduced(1.5f);
        const float fill = position(levels[i]);
        if (fill > 0.0f) {
            g.setGradientFill(juce::ColourGradient::horizontal(
                ActiveTheme::getColour(ActiveTheme::LEVEL_METER_GREEN), inner.getX(),
                ActiveTheme::getColour(ActiveTheme::LEVEL_METER_YELLOW), inner.getRight()));
            g.fillRect(inner.withWidth(inner.getWidth() * fill));
        }
        if (levels[i] >= 1.0f) {
            g.setColour(red);
            g.fillRect(inner.withLeft(inner.getRight() - 4.0f));
        }
        if (maxPeak_ > 1.0e-4f) {
            g.setColour(maxPeak_ >= 1.0f ? red : juce::Colours::white);
            g.fillRect(inner.getX() + inner.getWidth() * position(maxPeak_) - 1.0f, inner.getY(),
                       2.0f, inner.getHeight());
        }
    }
    area.removeFromTop(4);

    const auto field = [&](juce::Rectangle<int> cell, const char* title, const juce::String& text,
                           bool alarm) {
        g.setFont(fonts.getUIFont(10.5f));
        g.setColour(dim);
        ruin::drawText(g, title, cell.removeFromTop(16), juce::Justification::centred, false);
        g.setFont(fonts.getUIFontBold(13.0f));
        g.setColour(alarm ? red : textColour);
        ruin::drawText(g, text, cell, juce::Justification::centred, false);
    };
    const auto db = [](float gain) {
        return gain > 1.0e-7f ? juce::String(juce::Decibels::gainToDecibels(gain), 1)
                              : juce::String("--");
    };
    const auto lufs = [this](float value) {
        return loudness_.valid && value > sdk::kSilenceLufs + 1.0f ? juce::String(value, 1)
                                                                    : juce::String("--");
    };

    auto peaks = area.removeFromTop(40);
    int cell = peaks.getWidth() / 5;
    field(peaks.removeFromLeft(cell), "L", db(peakL_), peakL_ >= 1.0f);
    field(peaks.removeFromLeft(cell), "R", db(peakR_), peakR_ >= 1.0f);
    field(peaks.removeFromLeft(cell), "RMS", db(rms_), false);
    field(peaks.removeFromLeft(cell), "CREST",
          crest_ > 1.0e-7f ? juce::String(crest_, 1) : juce::String("--"), false);
    field(peaks, "MAX", db(maxPeak_), maxPeak_ >= 1.0f);

    auto loud = area.removeFromTop(40);
    cell = loud.getWidth() / 4;
    const bool truePeak = loudness_.valid && loudness_.truePeakValid;
    const float peakDb = truePeak ? loudness_.truePeakDb : loudness_.samplePeakDb;
    field(loud.removeFromLeft(cell), "LUFS M", lufs(loudness_.momentaryLufs), false);
    field(loud.removeFromLeft(cell), "LUFS S", lufs(loudness_.shortTermLufs), false);
    field(loud.removeFromLeft(cell), "LUFS I", lufs(loudness_.integratedLufs), false);
    field(loud, truePeak ? "TRUE PK" : "PEAK",
          loudness_.valid && peakDb > sdk::kSilenceDb + 1.0f ? juce::String(peakDb, 1)
                                                             : juce::String("--"),
          loudness_.valid && peakDb >= 0.0f);
}

void MasterAnalyzerPanel::paint(juce::Graphics& g) {
    const auto bounds = getLocalBounds().toFloat();
    daw::ui::skeuo::fillRaised(g, bounds, ActiveTheme::getColour(ActiveTheme::PANEL_BACKGROUND));
    g.setColour(ActiveTheme::getColour(ActiveTheme::BORDER));
    g.fillRect(0, 0, 1, getHeight());

    if (shows(kSpectrum))
        paintTitle(g, spectrumTitle_, "Master spectrum");
    if (shows(kHistory)) {
        paintTitle(g, historyTitle_, "Spectrogram");
        paintHistory(g);
    }
    if (shows(kStereo)) {
        paintTitle(g, scopeTitle_, holdStereo_ ? "Stereo field    HOLD" : "Stereo field");
        paintScope(g);
        paintCorrelation(g);
    }
    if (shows(kLevels)) {
        paintTitle(g, levelsTitle_, "Levels and loudness");
        paintLevels(g);
    }
}

}  // namespace magda

// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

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
#include "core/DeviceStateCommands.hpp"
#include "core/TrackManager.hpp"

namespace magda {

namespace {

constexpr const char* kSpectrumId = "spectrumanalyzer";
constexpr const char* kStereoId = daw::audio::StereoScopePlugin::xmlTypeName;
constexpr int kScopeFrames = 1024;
constexpr int kTitleHeight = 25;
constexpr int kCorrelationHeight = 88;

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
    g.drawText(text, area.reduced(4, 0), juce::Justification::centredLeft, false);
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
}

void MasterAnalyzerPanel::refreshSources() {
    if (spectrumSource_ == nullptr)
        spectrumSource_ = std::make_shared<daw::ui::DeviceSpectrumTelemetry>(
            [] { return renderedMasterDevice(kSpectrumId); });
    spectrum_->setTelemetrySource(spectrumSource_);
    spectrum_->refreshSettingsFromSource();
}

void MasterAnalyzerPanel::visibilityChanged() {
    // Runs while the panel is wanted; a tick is a no-op until the mixer itself is on screen.
    if (isVisible())
        startTimerHz(30);
    else
        stopTimer();
}

void MasterAnalyzerPanel::resized() {
    auto area = getLocalBounds().reduced(7, 4);
    const int available = juce::jmax(0, area.getHeight() - 3 * kTitleHeight - kCorrelationHeight - 28);
    const int side = juce::jmin(area.getWidth(), available / 3);
    const int spectrumHeight = juce::jmin(available / 2,
        juce::jmin(220, available / 3) + spectrum_->compactExtraHeight());
    spectrumTitle_ = area.removeFromTop(kTitleHeight);
    spectrum_->setBounds(area.removeFromTop(spectrumHeight));
    area.removeFromTop(4);
    historyTitle_ = area.removeFromTop(kTitleHeight);
    clear_.setBounds(historyTitle_.removeFromRight(45).reduced(1, 2));
    hold_.setBounds(historyTitle_.removeFromRight(70).reduced(1, 2));
    correlationArea_ = area.removeFromBottom(kCorrelationHeight);
    area.removeFromBottom(4);
    scopeArea_ = area.removeFromBottom(side).withSizeKeepingCentre(side, side);
    scopeTitle_ = area.removeFromBottom(kTitleHeight);
    legend_ = area.removeFromBottom(20);
    plot_ = area.withTrimmedLeft(31);
    trail_ = {};
}

juce::String MasterAnalyzerPanel::getTooltip() {
    const auto pos = getMouseXYRelative();
    if (pos.y < historyTitle_.getY())
        return "Master spectrum. Right-click for resolution, slope and peak settings.";
    if (pos.y < scopeTitle_.getY())
        return "New audio enters on the right. Hover for Hz, dBFS and age. Right-click for history settings.";
    if (correlationArea_.contains(pos))
        return "Sample peaks and stereo RMS in dBFS, crest in dB. MAX holds the highest observed peak. Double-click to reset.";
    return "Vertical means mono. Horizontal indicates opposite polarity. Right-click for scale and trails.";
}

void MasterAnalyzerPanel::mouseDown(const juce::MouseEvent& e) {
    if(e.getNumberOfClicks()==2 && correlationArea_.contains(e.getPosition())){maxPeak_=0;repaint();return;}
    if (!e.mods.isPopupMenu())
        return;
    if (e.y < historyTitle_.getY()) {
        spectrum_->mouseDown(e.getEventRelativeTo(spectrum_.get()));
        return;
    }
    juce::PopupMenu menu;
    if (e.y < scopeTitle_.getY()) {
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
                case 36: safe->maxPeak_=0;break;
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
        g.drawText(hz >= 1000 ? juce::String(hz / 1000) + "k" : juce::String(hz),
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
        g.drawText(juce::String(history_->frequency(y), 0) + " Hz    " +
                   juce::String(db, 1) + " dBFS    -" + juce::String((1.f - x) * history_->seconds(), 2) + " s",
                   legend_, juce::Justification::centred);
        g.setColour(juce::Colours::white.withAlpha(.65f));
        g.drawVerticalLine(probe_.x, static_cast<float>(plot_.getY()), static_cast<float>(plot_.getBottom()));
        g.drawHorizontalLine(probe_.y, static_cast<float>(plot_.getX()), static_cast<float>(plot_.getRight()));
    } else {
        auto area = legend_;
        g.drawText(juce::String(history_->seconds()) + " s", area.removeFromLeft(31), juce::Justification::centredLeft);
        g.drawText("-90", area.removeFromLeft(25), juce::Justification::centred);
        g.drawText("0 dBFS", area.removeFromRight(44), juce::Justification::centredRight);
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
        if (tracks.findMixerAnalysisDevice(MASTER_TRACK_ID, kStereoId) == INVALID_DEVICE_ID ||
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
    g.drawText("L", labels, juce::Justification::topLeft, false);
    g.drawText("R", labels, juce::Justification::topRight, false);
    g.drawText("M", labels, juce::Justification::centredTop, false);
    g.drawText("S", labels, juce::Justification::centredRight, false);
}

void MasterAnalyzerPanel::paintCorrelation(juce::Graphics& g) {
    auto area = correlationArea_;
    auto meters=area.removeFromBottom(46);
    g.setFont(12.f);
    auto field=[&](juce::Rectangle<int> cell,juce::String title,float value,bool db=true){
        g.setColour(ActiveTheme::getSecondaryTextColour());
        g.drawText(title,cell.removeFromTop(19),juce::Justification::centred);
        g.setColour(db&&value>=1.f?ActiveTheme::getColour(ActiveTheme::LEVEL_METER_RED):ActiveTheme::getTextColour());
        auto text=value>1e-7f?juce::String(db?juce::Decibels::gainToDecibels(value):value,1):juce::String("--");
        g.drawText(text,cell,juce::Justification::centred);
    };
    int cell=meters.getWidth()/5;
    field(meters.removeFromLeft(cell),"L",peakL_);
    field(meters.removeFromLeft(cell),"R",peakR_);
    field(meters.removeFromLeft(cell),"RMS",rms_);
    field(meters.removeFromLeft(cell),"CREST",crest_,false);
    field(meters,"MAX",maxPeak_);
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
    g.drawText("-1", captions, juce::Justification::centredLeft, false);
    g.drawText("0", captions, juce::Justification::centred, false);
    g.drawText("+1", captions, juce::Justification::centredRight, false);
    g.drawText("PHASE " + juce::String(correlation_, 2), header, juce::Justification::centredLeft,
               false);
    g.drawText("WIDTH " + juce::String(juce::roundToInt(width_ * 100.0f)) + "%", header,
               juce::Justification::centredRight, false);
}

void MasterAnalyzerPanel::paint(juce::Graphics& g) {
    const auto bounds = getLocalBounds().toFloat();
    daw::ui::skeuo::fillRaised(g, bounds, ActiveTheme::getColour(ActiveTheme::PANEL_BACKGROUND));
    g.setColour(ActiveTheme::getColour(ActiveTheme::BORDER));
    g.fillRect(0, 0, 1, getHeight());

    paintTitle(g, spectrumTitle_, "Master spectrum");
    paintTitle(g, historyTitle_, "Spectrogram");
    paintHistory(g);
    paintTitle(g, scopeTitle_, holdStereo_ ? "Stereo field    HOLD" : "Stereo field");
    paintScope(g);
    paintCorrelation(g);
}

}  // namespace magda

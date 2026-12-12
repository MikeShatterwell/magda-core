// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "MasterAnalyzerPanel.hpp"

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
constexpr int kTitleHeight = 16;
constexpr int kCorrelationHeight = 34;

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
    g.setFont(FontManager::getInstance().getUIFont(10.0f));
    g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_SECONDARY));
    g.drawText(text, area.reduced(4, 0), juce::Justification::centredLeft, false);
}

}  // namespace

MasterAnalyzerPanel::MasterAnalyzerPanel() {
    frames_.assign(static_cast<size_t>(kScopeFrames) * 2, 0.0f);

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
    auto area = getLocalBounds().reduced(4, 4);
    spectrumTitle_ = area.removeFromTop(kTitleHeight);
    const int spectrumHeight =
        juce::jlimit(70, 190, area.getHeight() / 3) + spectrum_->compactExtraHeight();
    spectrum_->setBounds(area.removeFromTop(spectrumHeight));
    area.removeFromTop(6);

    scopeTitle_ = area.removeFromTop(kTitleHeight);
    correlationArea_ = area.removeFromBottom(kCorrelationHeight);
    area.removeFromBottom(4);
    const int side = juce::jmax(20, juce::jmin(area.getWidth(), area.getHeight()));
    scopeArea_ = area.withSizeKeepingCentre(side, side).withY(area.getY());
    trail_ = {};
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
    const auto written = stereo != nullptr ? stereo->readLatestFrames(frames_.data(), kScopeFrames)
                                           : std::size_t{0};
    const bool fresh = stereo != nullptr && written != lastWrite_;
    lastWrite_ = written;

    double sumLR = 0.0, sumLL = 0.0, sumRR = 0.0, sumMid = 0.0, sumSide = 0.0;
    float peak = 0.0f;
    if (fresh) {
        for (int i = 0; i < kScopeFrames; ++i) {
            const float l = frames_[static_cast<size_t>(i) * 2];
            const float r = frames_[static_cast<size_t>(i) * 2 + 1];
            sumLR += static_cast<double>(l) * r;
            sumLL += static_cast<double>(l) * l;
            sumRR += static_cast<double>(r) * r;
            sumMid += static_cast<double>(l + r) * (l + r);
            sumSide += static_cast<double>(l - r) * (l - r);
            peak = juce::jmax(peak, std::abs(l), std::abs(r));
        }
    }

    hasSignal_ = fresh && sumLL + sumRR > 1.0e-7;
    const float targetCorrelation =
        hasSignal_ ? static_cast<float>(sumLR / std::sqrt(juce::jmax(1.0e-12, sumLL * sumRR)))
                   : 0.0f;
    const float targetWidth =
        hasSignal_ ? static_cast<float>(sumSide / juce::jmax(1.0e-12, sumMid + sumSide)) : 0.0f;
    correlation_ += (targetCorrelation - correlation_) * 0.25f;
    width_ += (targetWidth - width_) * 0.25f;
    if (hasSignal_)
        scale_ += (juce::jlimit(0.08f, 1.0f, peak) - scale_) * 0.15f;

    if (scopeArea_.isEmpty())
        return;
    if (trail_.isNull())
        trail_ = juce::Image(juce::Image::ARGB, scopeArea_.getWidth(), scopeArea_.getHeight(),
                             true);
    trail_.multiplyAllAlphas(0.88f);
    if (hasSignal_) {
        juce::Graphics dots(trail_);
        const float centre = static_cast<float>(trail_.getWidth()) * 0.5f;
        const float gain = centre * 0.42f / scale_;
        dots.setColour(ActiveTheme::getColour(ActiveTheme::ACCENT_PRIMARY)
                           .interpolatedWith(juce::Colours::white, 0.45f));
        for (int i = 0; i < kScopeFrames; ++i) {
            const float l = frames_[static_cast<size_t>(i) * 2];
            const float r = frames_[static_cast<size_t>(i) * 2 + 1];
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

    if (trail_.isValid())
        g.drawImageAt(trail_, scopeArea_.getX(), scopeArea_.getY());

    g.setFont(FontManager::getInstance().getUIFont(9.0f));
    g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_SECONDARY));
    const auto labels = scopeArea_.reduced(5, 3);
    g.drawText("L", labels, juce::Justification::topLeft, false);
    g.drawText("R", labels, juce::Justification::topRight, false);
    g.drawText("M", labels, juce::Justification::centredTop, false);
    g.drawText("S", labels, juce::Justification::centredRight, false);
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

    g.setFont(FontManager::getInstance().getUIFont(9.0f));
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

    paintTitle(g, spectrumTitle_, "MASTER SPECTRUM");
    paintTitle(g, scopeTitle_, "STEREO FIELD");
    paintScope(g);
    paintCorrelation(g);
}

}  // namespace magda

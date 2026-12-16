// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <magda/sdk/analysis/TrackMeasurer.hpp>
#include "components/chain/custom_ui/DeviceTelemetrySources.hpp"
#include "components/chain/custom_ui/LevelsUI.hpp"
#include "core/TrackManager.hpp"
#include "engine/AudioEngine.hpp"

namespace magda {

// Keep the timeline and transport usable while measuring an external reference.
// No reference audio enters the project, mixer or offline export.
class MasterDesk final : public juce::Component {
    daw::ui::LevelsUI live;
    juce::TextButton choose{"Load reference"}, chain{"Master FX"}, deliver{"Export"};
    juce::Label result;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::ThreadPool workers{1};

    static juce::String measure(const juce::File& file) {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
        if (!reader || reader->numChannels < 1 || reader->numChannels > 2 ||
            reader->lengthInSamples <= 0 || reader->sampleRate <= 0)
            return "Choose a readable mono or stereo recording";
        constexpr int block = 2048;
        sdk::TrackMeasurer meter;
        meter.prepare(reader->sampleRate, block, true);
        juce::AudioBuffer<float> audio(2, block);
        for (juce::int64 pos = 0; pos < reader->lengthInSamples; pos += block) {
            if (auto* job = juce::ThreadPoolJob::getCurrentThreadPoolJob(); job && job->shouldExit())
                return {};
            const int n = int(juce::jmin<juce::int64>(block, reader->lengthInSamples - pos));
            if (!reader->read(&audio, 0, n, pos, true, true))
                return "Could not read the full reference";
            const float* channels[]{audio.getReadPointer(0), audio.getReadPointer(1)};
            meter.process({channels, int(reader->numChannels), n});
        }
        auto s = meter.read();
        if (!s.valid || !std::isfinite(s.integratedLufs) || s.integratedLufs <= -100)
            return "No measurable programme in this file";
        return juce::String(s.integratedLufs, 1) + " LUFS-I     " +
               juce::String(s.truePeakValid ? s.truePeakDb : s.samplePeakDb, 1) +
               (s.truePeakValid ? " dBTP" : " dBFS") + "     " + file.getFileName();
    }

  public:
    MasterDesk() {
        addAndMakeVisible(live);
        addAndMakeVisible(result);
        result.setText("Compare a file with the live master", juce::dontSendNotification);
        for (auto* b : {&choose, &chain, &deliver}) {
            addAndMakeVisible(b);
            b->setWantsKeyboardFocus(false);
        }
        live.setTelemetrySource(std::make_shared<daw::ui::DeviceLevelsTelemetry>([]()
            -> std::shared_ptr<daw::audio::MagdaDevice> {
            auto& tracks = TrackManager::getInstance();
            auto id = tracks.findMixerAnalysisDevice(MASTER_TRACK_ID, "levels");
            if (auto* engine = tracks.getAudioEngine(); engine && id != INVALID_DEVICE_ID)
                return engine->renderedDevice(ChainNodePath::mixerAnalysisDevice(MASTER_TRACK_ID, id));
            return {};
        }));
        choose.onClick = [this] {
            chooser = std::make_unique<juce::FileChooser>("Measure reference", juce::File{},
                                                        "*.wav;*.aif;*.aiff;*.flac;*.mp3");
            chooser->launchAsync(juce::FileBrowserComponent::openMode |
                                 juce::FileBrowserComponent::canSelectFiles,
                                 [safe = juce::Component::SafePointer<MasterDesk>(this)](const auto& fc) {
                auto file = fc.getResult();
                if (!safe || !file.existsAsFile())
                    return;
                safe->choose.setEnabled(false);
                safe->result.setText("Measuring " + file.getFileName(), juce::dontSendNotification);
                safe->workers.addJob([safe, file] {
                    auto text = measure(file);
                    juce::MessageManager::callAsync([safe, text] {
                        if (safe) {
                            safe->result.setText(text, juce::dontSendNotification);
                            safe->result.setTooltip(text);
                            safe->choose.setEnabled(true);
                        }
                    });
                });
            });
        };
    }
    ~MasterDesk() override { workers.removeAllJobs(true, -1); }
    void connect(std::function<void()> fx, std::function<void()> exportMix) {
        chain.onClick = std::move(fx);
        deliver.onClick = std::move(exportMix);
    }
    void visibilityChanged() override {
        if (!isVisible())
            return;
        auto& tracks = TrackManager::getInstance();
        if (tracks.findMixerAnalysisDevice(MASTER_TRACK_ID, "levels") == INVALID_DEVICE_ID) {
            DeviceInfo device;
            device.name = "Levels";
            device.manufacturer = "MAGDA";
            device.pluginId = "levels";
            device.deviceType = DeviceType::Analysis;
            device.format = PluginFormat::Internal;
            tracks.addDeviceToMixerAnalysis(MASTER_TRACK_ID, device);
        }
    }
    void resized() override {
        auto area = getLocalBounds().reduced(6, 2);
        auto tools = area.removeFromTop(30);
        deliver.setBounds(tools.removeFromRight(78).reduced(2));
        chain.setBounds(tools.removeFromRight(96).reduced(2));
        choose.setBounds(tools.removeFromLeft(130).reduced(2));
        result.setBounds(tools);
        live.setBounds(area);
    }
};
}  // namespace magda

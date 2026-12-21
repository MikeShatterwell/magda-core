// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../audio/plugins/StereoScopePlugin.hpp"
#include "../../core/TrackManager.hpp"
#include "../../engine/ProcessCpuMeter.hpp"
#include "../../engine/host/RenderLoadShares.hpp"
#include "../components/chain/custom_ui/DeviceTelemetrySources.hpp"
#include "../components/mixer/MasterAnalyzerPanel.hpp"
#include "../components/mixer/SpectrogramHistory.hpp"
#include "RuinPrompts.hpp"
#include "RuinSettings.hpp"

namespace magda::ruin_analysis {
// One passive reader per monitor. Use the same transient analysis slots and
// sample clock as the existing engine. No extra audio callback or recording.
class Reader {
    static std::shared_ptr<daw::audio::MagdaDevice> device(const char* type) {
        auto& tracks = TrackManager::getInstance();
        auto id = tracks.findMixerAnalysisDevice(MASTER_TRACK_ID, type);
        auto* engine = tracks.getAudioEngine();
        return engine && id != INVALID_DEVICE_ID
                   ? engine->renderedDevice(ChainNodePath::mixerAnalysisDevice(MASTER_TRACK_ID, id))
                   : nullptr;
    }
    using Stereo = daw::audio::StereoScopePlugin;
    using History = SpectrogramHistory;
    std::array<float, 2 * History::frames> samples{};
    std::weak_ptr<Stereo> previous;
    History history;
    daw::ui::DeviceSpectrumTelemetry spectrum{[] { return device("spectrumanalyzer"); }};
    daw::ui::DeviceLevelsTelemetry levels{[] { return device("levels"); }};
    RenderLoadShares shares;
    ProcessCpuMeter cpu;
    bool measuring = false;
    size_t visualWrite = 0;
    int check = 0;
    void load(juce::var& msg, AudioEngine& engine) {
        using namespace ruin_settings;
        put(msg, "cpu", cpu.sample());
        const auto* render = engine.renderLoad();
        if (!render)
            return;
        shares.update(*render);
        const auto cores = static_cast<double>(std::max(juce::SystemStats::getNumCpus(), 1));
        juce::Array<Value> entries;
        auto item = [&](const juce::String& name, TrackId id, LoadShare share, bool child) {
            auto v = object();
            put(v, "name", name);
            put(v, "track", id);
            put(v, "child", child);
            put(v, "callback", share.callback / cores);
            put(v, "ahead", share.ahead / cores);
            entries.add(v);
        };
        auto add = [&](const TrackInfo& track) {
            item(track.name, track.id, shares.track(track.id), false);
            for (const auto& d : loadDevicesOf(track))
                item(d.name, track.id, shares.device(track.id, d.segment, d.id), true);
        };
        const auto& tracks = TrackManager::getInstance();
        for (const auto& track : tracks.getTracks())
            if (track.id != MASTER_TRACK_ID)
                add(track);
        if (const auto* master = tracks.getTrack(MASTER_TRACK_ID))
            add(*master);
        put(msg, "entries", entries);
    }

  public:
    ~Reader() {
        if (measuring && (ruin_prompts::enabled || !Config::getInstance().getMixerShowAnalyzer()))
            levels.setActive(false);
    }
    void reset() {
        history.clear();
        visualWrite = 0;
        levels.requestReset();
    }
    juce::var read(AudioEngine& engine, int mode, int seconds) {
        using namespace ruin_settings;
        auto msg = object();
        put(msg, "kind", "analysis");
        put(msg, "mode", mode);
        if (mode == 2) {
            load(msg, engine);
            return msg;
        }
        if (++check == 1)
            MasterAnalyzerPanel::ensureDevices();
        if (check >= 12)
            check = 0;
        if (!measuring) {
            measuring = true;
            levels.setActive(true);
        }
        const auto loudness = levels.snapshot();
        if (loudness.valid) {
            if (loudness.momentaryLufs > sdk::kSilenceLufs + 1.f)
                put(msg, "momentary", loudness.momentaryLufs);
            if (loudness.shortTermLufs > sdk::kSilenceLufs + 1.f)
                put(msg, "short", loudness.shortTermLufs);
            if (loudness.integratedLufs > sdk::kSilenceLufs + 1.f)
                put(msg, "integrated", loudness.integratedLufs);
            const float peak = loudness.truePeakValid ? loudness.truePeakDb : loudness.samplePeakDb;
            if (peak > sdk::kSilenceDb + 1.f)
                put(msg, "peak", peak);
            put(msg, "truePeak", loudness.truePeakValid);
        }
        auto stereo = std::dynamic_pointer_cast<Stereo>(device(Stereo::xmlTypeName));
        if (!stereo)
            return msg;
        if (previous.lock() != stereo) {
            history.clear();
            visualWrite = 0;
            previous = stereo;
        }
        history.setSeconds(seconds);
        const auto written = stereo->readLatestFrames(samples.data(), History::frames);
        if (!written)
            return msg;
        if (mode == 3) {
            // A stopped audio device can keep the last block indefinitely.
            if (visualWrite == written)
                return msg;
            visualWrite = written;
            // Phase-lock the scope to a rising mid-channel crossing, keeping
            // both channels aligned. Send a bounded slice on the UI thread.
            constexpr size_t count = 256;
            size_t start = samples.size() - 2 * count;
            for (size_t i = start; i > start - 1024; i -= 2) {
                if (samples[i] + samples[i + 1] >= 0 && samples[i - 2] + samples[i - 1] < 0) {
                    start = i;
                    break;
                }
            }
            juce::Array<Value> wave;
            wave.ensureStorageAllocated(count * 2);
            for (size_t i = start; i < start + 2 * count; ++i)
                wave.add(juce::roundToInt(juce::jlimit(-1.f, 1.f, samples[i]) * 32767.f));
            put(msg, "wave", wave);
        } else {
            visualWrite = 0;
        }
        history.update(samples.data(), written / 2, spectrum.sampleRate());
        put(msg, "high", history.frequency(0));
        juce::Array<Value> values;
        if (mode == 1) {
            // Peak per frequency/time cell, oldest column first.
            for (int x = 0; x < History::columns; x += 4)
                for (int y = 0; y < History::rows; y += 8) {
                    float db = History::floorDb;
                    for (int dx = 0; dx < 4; ++dx)
                        for (int dy = 0; dy < 8; ++dy)
                            db = std::max(db, history.level(x + dx, y + dy));
                    values.add(juce::roundToInt(db));
                }
        } else {
            for (int y = History::rows - 1; y > 0; y -= 2)
                values.add(std::max(history.level(History::columns - 1, y),
                                    history.level(History::columns - 1, y - 1)));
            if (mode == 3) {
                put(msg, "values", values);
                return msg;
            }
            double ll = 0, lr = 0, rr = 0;
            juce::Array<Value> dots;
            for (size_t i = samples.size() - 2048; i < samples.size(); i += 2) {
                const double l = samples[i], r = samples[i + 1];
                ll += l * l;
                rr += r * r;
                lr += l * r;
                if (i % 16 == 0) {
                    dots.add(l - r);
                    dots.add(l + r);
                }
            }
            if (ll * rr > 1.e-15)
                put(msg, "correlation", lr / std::sqrt(ll * rr));
            put(msg, "dots", dots);
        }
        put(msg, "values", values);
        return msg;
    }
};
}  // namespace magda::ruin_analysis

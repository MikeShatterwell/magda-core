// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <juce_dsp/juce_dsp.h>

#include <mutex>
#include <vector>

#include "../../../engine/exec/TrackTaps.hpp"
#include "RuinSettings.hpp"

namespace magda::ruin_explore {
using namespace ruin_settings;
using Tap = engine::TrackTaps;
using Window = std::array<float, 2 * Tap::frames>;

class Analysis {
    static constexpr int order = 12, N = 1 << order;
    static_assert(N == Tap::frames);
    juce::dsp::FFT fft{order};
    juce::dsp::WindowingFunction<float> hann{N, juce::dsp::WindowingFunction<float>::hann, false};
    std::array<std::array<float, 2 * N>, 2> bins{};
    double rate = 0;
    void transform(const Window& audio) {
        for (size_t c = 0; c < 2; ++c) {
            for (size_t i = 0; i < N; ++i) {
                const auto v = audio[2 * i + c];
                bins[c][i] = std::isfinite(v) ? std::clamp(v, -64.f, 64.f) : 0.f;
            }
            hann.multiplyWithWindowingTable(bins[c].data(), N);
            fft.performRealOnlyForwardTransform(bins[c].data(), true);
        }
    }
    // Logarithmic from 20 Hz to 20 kHz, the axis every Sound panel shares.
    std::pair<int, int> range(int band, int count) const {
        auto at = [&](int i) {
            return std::clamp(int(std::round(20. * std::pow(1000., double(i) / count) * N / rate)),
                              1, N / 2);
        };
        const int first = at(band);
        return {first, std::max(first + 1, at(band + 1))};
    }
    double power(size_t c, int i) const {
        const double re = bins[c][size_t(2 * i)], im = bins[c][size_t(2 * i + 1)];
        return re * re + im * im;
    }

  public:
    static constexpr int bands = 64, regions = 20;
    // 0 dB is a full-scale sine in both channels, as the master spectrum reads.
    Value track(int id, const Window& audio, double sampleRate) {
        rate = sampleRate;
        transform(audio);
        auto out = object();
        juce::Array<Value> levels;
        for (int k = 0; k < bands; ++k) {
            const auto [first, last] = range(k, bands);
            double peak = 0;
            for (int i = first; i < last; ++i)
                peak = std::max(peak, power(0, i) + power(1, i));
            peak *= 8. / (double(N) * N);
            levels.add(juce::roundToInt(10. * std::log10(std::max(peak, 1.e-9))));
        }
        put(out, "id", id);
        put(out, "bands", levels);
        return out;
    }
    // Correlation by region: 1 is mono, 0 is unrelated, -1 cancels in mono.
    juce::Array<Value> stereo(const Window& audio, double sampleRate) {
        rate = sampleRate;
        transform(audio);
        juce::Array<Value> out;
        for (int k = 0; k < regions; ++k) {
            const auto [first, last] = range(k, regions);
            double ll = 0, rr = 0, lr = 0;
            for (int i = first; i < last; ++i) {
                ll += power(0, i);
                rr += power(1, i);
                lr += double(bins[0][size_t(2 * i)]) * bins[1][size_t(2 * i)] +
                      double(bins[0][size_t(2 * i + 1)]) * bins[1][size_t(2 * i + 1)];
            }
            const bool heard = (ll + rr) * 8. / (double(N) * N) > 1.e-8;
            out.add(!heard          ? Value()
                    : ll * rr <= 0. ? Value(0.)
                                    : Value(std::clamp(lr / std::sqrt(ll * rr), -1., 1.)));
        }
        return out;
    }
};

// Transforms stay off the audio and message threads. One replaceable result.
class Reader : private juce::Thread {
    Analysis analysis;
    std::mutex guard;
    Value pending;
    Window master{};
    double masterRate = 0;
    std::vector<int> watched;
    void run() override {
        Window window;
        std::array<uint32_t, Tap::capacity> seen{};
        while (!threadShouldExit()) {
            auto result = object();
            juce::Array<Value> tracks;
            const double rate = engine::trackTaps.rate.load();
            for (int i = 0; i < engine::trackTaps.count.load() && rate > 1000; ++i) {
                int id = 0;
                const auto end = engine::trackTaps.read(i, id, window);
                // A stopped device leaves its last block behind. Report only new audio.
                if (end && std::exchange(seen[size_t(i)], end) != end)
                    tracks.add(analysis.track(id, window, rate));
            }
            double at = 0;
            {
                std::lock_guard lock(guard);
                at = std::exchange(masterRate, 0);
                if (at > 0)
                    window = master;
            }
            put(result, "kind", "spectra");
            put(result, "tracks", tracks);
            if (at > 0)
                put(result, "stereo", analysis.stereo(window, at));
            {
                std::lock_guard lock(guard);
                pending = std::move(result);
            }
            wait(50);
        }
    }

  public:
    Reader() : Thread("MAGDA sound explorer") {
        startThread(Priority::low);
    }
    ~Reader() override {
        signalThreadShouldExit();
        notify();
        waitForThreadToExit(-1);
        engine::trackTaps.watch({});
    }
    void watch(std::vector<int> ids) {
        // Another window that closed may have cleared the shared taps.
        if (ids == watched && engine::trackTaps.count == std::min(int(ids.size()), Tap::capacity))
            return;
        watched = std::move(ids);
        engine::trackTaps.watch(watched);
    }
    void listen(const float* newest, double rate) {
        std::unique_lock lock(guard, std::try_to_lock);
        if (!lock || rate <= 1000)
            return;
        std::copy_n(newest, master.size(), master.begin());
        masterRate = rate;
    }
    Value poll() {
        std::unique_lock lock(guard, std::try_to_lock);
        return lock ? std::exchange(pending, Value{}) : Value{};
    }
};
}  // namespace magda::ruin_explore

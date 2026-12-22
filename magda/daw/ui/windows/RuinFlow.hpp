// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <juce_dsp/juce_dsp.h>

#include <mutex>
#include <thread>

#include "../../../engine/exec/SignalTap.hpp"
#include "RuinSettings.hpp"

namespace magda::ruin_flow {
using namespace ruin_settings;
using Tap = engine::SignalTap;
class Analysis {
    static constexpr int N = Tap::frames;
    juce::dsp::FFT fft{12};
    juce::dsp::WindowingFunction<float> hann{N, juce::dsp::WindowingFunction<float>::hann};
    std::array<float, 2 * N> scratch{};
    static double db(double v) {
        return std::clamp(20. * std::log10(std::max(v, 1.e-6)), -120., 120.);
    }
    static float clean(float x) {
        return std::isfinite(x) ? std::clamp(x, -64.f, 64.f) : 0.f;
    }
    Value channel(const Tap::Window& data, int start) {
        auto out = object();
        const auto& left = data.channels[start];
        const auto& right = data.channels[start + 1];
        double ll = 0, rr = 0, lr = 0;
        juce::Array<Value> wave, space;
        for (int i = 0; i < N; ++i) {
            const auto l = clean(left[i]), r = clean(right[i]);
            ll += l * l;
            rr += r * r;
            lr += l * r;
            if (i % 16 == 0) {
                space.add((l - r) * .5f);
                space.add((l + r) * .5f);
            }
            if (i < N / 2 && i % 8 == 0) {
                float lo = 64, hi = -64;
                for (int j = i; j < i + 8; ++j) {
                    const auto x = clean(left[j]), y = clean(right[j]);
                    lo = std::min({lo, x, y});
                    hi = std::max({hi, x, y});
                }
                wave.add(lo);
                wave.add(hi);
            }
        }
        put(out, "wave", wave);
        put(out, "space", space);
        put(out, "rms", db(std::sqrt((ll + rr) / (2 * N))));
        put(out, "correlation", std::clamp(lr / std::sqrt(std::max(1.e-20, ll * rr)), -1., 1.));
        put(out, "side",
            std::sqrt(std::clamp((ll + rr - 2 * lr) / std::max(1.e-20, 2 * (ll + rr)), 0., 1.)));
        for (int side = 0; side < 2; ++side) {
            for (int i = 0; i < N; ++i)
                scratch[i] = .5f * (clean(left[i]) + (side ? -1.f : 1.f) * clean(right[i]));
            hann.multiplyWithWindowingTable(scratch.data(), N);
            fft.performFrequencyOnlyForwardTransform(scratch.data(), true);
            juce::Array<Value> bins;
            // Logarithmic display, 12 columns per octave. No invented sub-bin peaks.
            for (int k = 0; k < 120; ++k) {
                auto bin = [&](int j) {
                    return std::clamp(int(std::round(20. * std::exp2(j / 12.) * N / data.rate)), 1,
                                      N / 2 + 1);
                };
                const int first = bin(k),
                          end = std::min(N / 2 + 1, std::max(first + 1, bin(k + 1)));
                float peak = 0;
                for (int j = first; j < end; ++j)
                    peak = std::max(peak, scratch[j]);
                bins.add(db(2. * peak / N));
            }
            put(out, side ? "sides" : "mid", bins);
        }
        return out;
    }

  public:
    Value read(const Tap::Window& data) {
        auto result = object();
        put(result, "kind", "flow");
        put(result, "note", data.note);
        put(result, "velocity", data.velocity);
        put(result, "rate", data.rate);
        put(result, "before", channel(data, 0));
        put(result, "after", channel(data, 2));
        return result;
    }
};

// Only the primary workspace can own the tap. FFT, windows and packet creation
// stay off both the audio and message threads. One replaceable result, no queue.
class Reader : private juce::Thread {
    Tap::Window window;
    Analysis analysis;
    std::mutex guard;
    Value pending;
    unsigned pendingVersion = 0;
    Value selection;
    void run() override {
        while (!threadShouldExit()) {
            const auto version = engine::signalTap.epoch.load();
            if (engine::signalTap.target.load() == Tap::off) {
                wait(-1);
                continue;
            }
            if (engine::signalTap.take(window)) {
                auto data = analysis.read(window);
                std::lock_guard lock(guard);
                pending = std::move(data);
                pendingVersion = version;
            }
            wait(12);
        }
    }

  public:
    Reader() : Thread("MAGDA signal flow") {
        startThread(Priority::low);
    }
    ~Reader() override {
        engine::signalTap.select(Tap::off);
        signalThreadShouldExit();
        notify();
        waitForThreadToExit(-1);
    }
    void watch(const Value& v) {
        const auto key =
            v.isObject() ? Tap::address(int(v["track"]), int(v["id"]), bool(v["post"])) : Tap::off;
        if (key == engine::signalTap.target.load() && selection["project"] == v["project"])
            return;
        selection = v;
        engine::signalTap.select(key);
        notify();
    }
    Value poll() {
        std::unique_lock lock(guard, std::try_to_lock);
        if (!lock || !pending.isObject() || pendingVersion != engine::signalTap.epoch.load())
            return {};
        auto result = std::exchange(pending, Value{});
        put(result, "source", selection);
        return result;
    }
};
}  // namespace magda::ruin_flow

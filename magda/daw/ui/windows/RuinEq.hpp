// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <juce_dsp/juce_dsp.h>

#include "../../api/remote_api.hpp"
#include "../../audio/plugins/compiled/MagdaDynamicEqCompiledPlugin.hpp"
#include "../../audio/plugins/compiled/MagdaEqCompiledPlugin.hpp"
#include "../../engine/AudioEngine.hpp"
#include "RuinSettings.hpp"

namespace magda::ruin_eq {
// The sound into and out of the equalizer on show, from the taps the device already keeps.
class Reader {
    static constexpr int order = 12, size = 1 << order, columns = 128;
    static constexpr float quiet = -100.f;
    juce::dsp::FFT fft{order};
    juce::dsp::WindowingFunction<float> hann{size_t(size),
                                             juce::dsp::WindowingFunction<float>::hann};
    std::array<float, 2 * size> work{};
    struct Line {
        std::array<float, columns> db;
        size_t seen = 0;
        int idle = 0;
        Line() {
            db.fill(quiet);
        }
    };
    std::array<Line, 2> lines;
    juce::var selection;
    std::optional<ChainNodePath> path;

    template <typename Ring> bool update(Line& line, const Ring& ring, double rate) {
        const auto written = ring.writePosition();
        const bool fresh = written != line.seen && written >= size_t(size);
        // A stopped engine leaves its last block in the tap. Let the line fall instead.
        line.idle = fresh ? 0 : line.idle + 1;
        if (!fresh && line.idle < 8)
            return false;
        if (fresh) {
            work.fill(0.f);
            line.seen = ring.readLatest(work.data(), size);
            hann.multiplyWithWindowingTable(work.data(), size_t(size));
            fft.performFrequencyOnlyForwardTransform(work.data(), true);
        }
        bool moved = false;
        for (int k = 0; k < columns; ++k) {
            float to = quiet;
            if (fresh) {
                const double hz = 20. * std::pow(1000., k / double(columns - 1));
                const double half = std::pow(1000., .5 / (columns - 1));
                const double place = std::min(hz * size / rate, size / 2. - 1.);
                const int first = int(std::ceil(place / half));
                const int last = std::min(int(place * half), size / 2);
                float peak = 0.f;
                if (first > last) {
                    // Below one bin a column, read between the two nearest.
                    const auto low = size_t(place);
                    peak = work[low] + float(place - double(low)) * (work[low + 1] - work[low]);
                } else {
                    for (int i = first; i <= last; ++i)
                        peak = std::max(peak, work[size_t(i)]);
                }
                // Three dB for each octave round 1 kHz, so that a full mix reads about level.
                const auto tilt = float(3. * std::log2(hz / 1000.));
                to = std::max(quiet,
                              20.f * std::log10(std::max(2.f * peak / size, 1.e-6f)) + tilt);
            }
            auto& now = line.db[size_t(k)];
            const float next = now + (to > now ? .6f : .1f) * (to - now);
            moved |= std::abs(next - now) > .05f;
            now = next;
        }
        return moved;
    }

  public:
    void watch(const juce::var& device) {
        if (!device.isObject()) {
            path.reset();
            selection = juce::var();
            return;
        }
        auto next = remote::toChainNodePath(remote::devicePathFromJson(device));
        if (next != path)
            lines = {};
        path = std::move(next);
        selection = device;
    }
    /// Nothing while neither line has moved.
    template <typename Device> juce::var measure(const Device& eq) {
        const double rate = eq.getSampleRate();
        if (rate <= 0)
            return {};
        bool moved = update(lines[0], eq.getPreSpectrumTapBuffer(), rate);
        moved |= update(lines[1], eq.getPostSpectrumTapBuffer(), rate);
        if (!moved)
            return {};
        auto out = ruin_settings::object();
        ruin_settings::put(out, "device", selection);
        for (size_t i = 0; i < lines.size(); ++i) {
            juce::Array<juce::var> row;
            for (const float db : lines[i].db)
                row.add(std::round(db * 10.f) / 10.f);
            ruin_settings::put(out, i == 0 ? "before" : "after", row);
        }
        return out;
    }
    juce::var read(AudioEngine& engine) {
        if (!path)
            return {};
        const auto device = engine.renderedDevice(*path);
        using namespace daw::audio::compiled;
        if (const auto eq = std::dynamic_pointer_cast<MagdaEqCompiledPlugin>(device))
            return measure(*eq);
        if (const auto eq = std::dynamic_pointer_cast<MagdaDynamicEqCompiledPlugin>(device))
            return measure(*eq);
        return {};
    }
};
}  // namespace magda::ruin_eq

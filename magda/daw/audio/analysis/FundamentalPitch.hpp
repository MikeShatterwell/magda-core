// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <numbers>
#include <numeric>
#include <optional>
#include <span>
#include <vector>

namespace magda::fundamental {
struct Pitch {
    /// MIDI note number with the cents as its fraction. 60 is C at 261.63 Hz.
    double note = 0;
    /// The share of the sound that agrees on this pitch, 0 to 1.
    double agreement = 0;
};

namespace detail {
constexpr double kLowest = 28, kHighest = 2100;
constexpr double kRate = 11025, kWindow = 0.1, kHop = 0.04, kListen = 3.0;

inline double toNote(double hz) {
    return 69 + 12 * std::log2(hz / 440);
}

/// Averages neighbours down to a rate that is quick to search.
inline std::vector<float> reduce(std::span<const float> in, double rate, double target,
                                 double& reduced) {
    const auto by = std::max<size_t>(1, static_cast<size_t>(rate / target));
    reduced = rate / static_cast<double>(by);
    std::vector<float> out(in.size() / by);
    for (size_t i = 0; i < out.size(); ++i) {
        float sum = 0;
        for (size_t k = 0; k < by; ++k)
            sum += in[i * by + k];
        out[i] = sum / static_cast<float>(by);
    }
    return out;
}

/// The share of the energy of a Hann-windowed @p frame in one partial, by Goertzel's filter.
inline double partial(std::span<const float> frame, double cycles, double energy) {
    const double turn = 2 * std::cos(2 * std::numbers::pi * cycles);
    double a = 0, b = 0;
    for (const float v : frame) {
        const double next = v + turn * a - b;
        b = a;
        a = next;
    }
    const auto n = static_cast<double>(frame.size());
    return 8 * (a * a + b * b - turn * a * b) / (n * energy);
}

/// The period of one frame by YIN's normalised difference, or 0 when it has none.
inline double period(std::span<const float> x, size_t window, size_t shortest,
                     std::vector<float>& scratch) {
    const size_t longest = x.size() - window;
    scratch.assign(longest + 1, 1);
    double sum = 0;
    for (size_t lag = 1; lag <= longest; ++lag) {
        // Eight running sums let the compiler use vector instructions.
        std::array<float, 8> part{};
        for (size_t i = 0; i + part.size() <= window; i += part.size())
            for (size_t k = 0; k < part.size(); ++k) {
                const float gap = x[i + k] - x[i + k + lag];
                part[k] += gap * gap;
            }
        const float d = std::accumulate(part.begin(), part.end(), 0.f);
        sum += d;
        scratch[lag] = sum > 0 ? static_cast<float>(d * lag / sum) : 1;
    }
    const auto dip = [&](size_t lag) {
        return lag > 1 && lag < longest && scratch[lag] <= scratch[lag - 1] &&
               scratch[lag] < scratch[lag + 1];
    };
    const auto exact = [&](size_t lag) {
        const double a = scratch[lag - 1], b = scratch[lag], c = scratch[lag + 1];
        const double curve = a - 2 * b + c;
        return lag + (curve > 0 ? (a - c) / (2 * curve) : 0);
    };
    float best = 1;
    for (size_t lag = shortest; lag < longest; ++lag)
        if (dip(lag))
            best = std::min(best, scratch[lag]);
    if (best > 0.3f)
        return 0;
    size_t found = 0;
    for (size_t lag = shortest; lag < longest && found == 0; ++lag)
        if (dip(lag) && scratch[lag] < best + 0.08f)
            found = lag;
    if (found == 0)
        return 0;
    // Several periods together measure a high note far finer than one can.
    double one = exact(found);
    for (int count = 2; count * one + 1 < longest; ++count) {
        const auto near = static_cast<size_t>(std::lround(count * one));
        size_t at = near;
        for (size_t lag = near - 1; lag <= near + 1; ++lag)
            if (scratch[lag] < scratch[at])
                at = lag;
        if (!dip(at) || scratch[at] > scratch[found] + 0.08f)
            break;
        one = exact(at) / count;
    }
    return one;
}
struct Reading {
    double note, weight;
};

/// The pitch most of the readings share, when enough of the sound agrees on it.
inline std::optional<Pitch> agree(std::vector<Reading>& readings, double total, double enough) {
    std::ranges::sort(readings, {}, &Reading::note);
    double best = 0, note = 0;
    for (size_t i = 0; i < readings.size(); ++i) {
        double weight = 0, sum = 0;
        for (size_t k = i; k < readings.size() && readings[k].note < readings[i].note + 0.7; ++k) {
            weight += readings[k].weight;
            sum += readings[k].weight * readings[k].note;
        }
        if (weight > best) {
            best = weight;
            note = sum / weight;
        }
    }
    if (best <= 0 || best < total * enough)
        return std::nullopt;
    return Pitch{note, best / total};
}

/// The tone a drum rings at. Its overtones share no period, so this looks for one
/// partial that dominates the low end instead.
inline std::optional<Pitch> ring(std::span<const float> sound, double rate, float peak) {
    double at = 0;
    const auto low = reduce(sound, rate, 2700, at);
    const auto frame = static_cast<size_t>(at * 0.3), hop = static_cast<size_t>(at * 0.075);
    std::vector<Reading> readings;
    std::vector<float> shaped(frame);
    std::vector<double> power;
    double total = 0;
    for (size_t start = 0; start + frame / 2 <= low.size() && start < at * 1.5; start += hop) {
        double energy = 0;
        for (size_t i = 0; i < frame; ++i) {
            const double v = start + i < low.size() ? low[start + i] : 0;
            shaped[i] =
                static_cast<float>(v * (0.5 - 0.5 * std::cos(2 * std::numbers::pi * i / frame)));
            energy += shaped[i] * shaped[i];
        }
        const double level = std::sqrt(energy / frame);
        // Rumble under a hi-hat is not its note.
        if (level < peak * 0.015)
            continue;
        const double weight = std::sqrt(level);
        total += weight;
        constexpr double step = 2.5;
        power.clear();
        for (double hz = kLowest; hz < 900; hz += step)
            power.push_back(partial(shaped, hz / at, energy) * 3 / 8);
        const auto top = static_cast<size_t>(std::ranges::max_element(power) - power.begin());
        if (power[top] < 0.33 || top == 0 || top + 1 == power.size())
            continue;
        const double a = power[top - 1], b = power[top], c = power[top + 1];
        const double curve = a - 2 * b + c;
        const double offset = curve < 0 ? (a - c) / (2 * curve) : 0;
        readings.push_back({toNote(kLowest + (top + offset) * step), weight});
    }
    return agree(readings, total, 0.55);
}
/// A drum's overtones pull its period away from the tone one hears, so a sound that dies
/// away like a drum is held to its lowest strong partial. Anything sustained is left alone.
inline Pitch settle(Pitch found, std::span<const float> sound, double rate) {
    const auto loudness = [&](double from, double to) {
        const auto a = std::min(sound.size(), static_cast<size_t>(from * rate));
        const auto b = std::min(sound.size(), static_cast<size_t>(to * rate));
        double sum = 0;
        for (size_t i = a; i < b; ++i)
            sum += sound[i] * sound[i];
        return std::sqrt(sum / ((to - from) * rate));
    };
    if (loudness(0.6, 0.9) > 0.3 * loudness(0, 0.3))
        return found;
    const auto skip = std::min(sound.size() / 4, static_cast<size_t>(rate * 0.03));
    const auto frame = std::min(sound.size() - skip, static_cast<size_t>(rate * 0.35));
    std::vector<float> shaped(frame);
    double energy = 0;
    for (size_t i = 0; i < frame; ++i) {
        const double turn = 2 * std::numbers::pi * static_cast<double>(i) / frame;
        shaped[i] = static_cast<float>(sound[skip + i] * (0.5 - 0.5 * std::cos(turn)));
        energy += shaped[i] * shaped[i];
    }
    if (energy <= 0)
        return found;
    const auto share = [&](double note) {
        return partial(shaped, 440 * std::exp2((note - 69) / 12) / rate, energy) * 3 / 8;
    };
    constexpr double fine = 0.05;
    const double bottom = toNote(kLowest);
    std::vector<double> power;
    for (double note = bottom; note < 81; note += fine)
        power.push_back(share(note));
    const double strongest = *std::ranges::max_element(power);
    if (strongest < 0.12)
        return found;
    double own = 0, lowest = 0;
    for (size_t i = 1; i + 1 < power.size(); ++i) {
        const double note = bottom + static_cast<double>(i) * fine;
        if (std::abs(note - found.note) < 1)
            own = std::max(own, power[i]);
        if (lowest == 0 && power[i] > strongest * 0.35 && power[i] >= power[i - 1] &&
            power[i] > power[i + 1])
            lowest = note;
    }
    const double gap = std::abs(lowest - found.note);
    // Near the period it is the same tone, read better. Far off, it wins only when
    // nothing sounds at the period itself.
    if (lowest > 0 && gap > 0.2 && (gap < 2.5 || own < 0.02))
        found.note = lowest;
    return found;
}
}  // namespace detail

/// The one pitch @p mono holds through most of its sound. Noise, chords, melodies and
/// long glides have none.
inline std::optional<Pitch> detect(std::span<const float> mono, double rate) {
    using namespace detail;
    if (rate < 8000 || mono.size() < rate * 0.05)
        return std::nullopt;
    double at = 0;
    auto sound = reduce(mono, rate, kRate, at);
    float peak = 0;
    for (const float v : sound)
        peak = std::max(peak, std::abs(v));
    if (!(peak > 1e-4f))
        return std::nullopt;
    const auto onset =
        static_cast<size_t>(std::find_if(sound.begin(), sound.end(),
                                         [&](float v) { return std::abs(v) > peak * 0.05f; }) -
                            sound.begin());
    const auto window = static_cast<size_t>(at * kWindow * 0.55);
    const auto longest = static_cast<size_t>(at / kLowest) + 2;
    const auto frame = window + longest;
    const auto hop = static_cast<size_t>(at * kHop);
    const auto end = std::min(sound.size(), onset + static_cast<size_t>(at * kListen));
    sound.resize(std::max(end, onset + frame), 0.f);

    std::vector<Reading> readings;
    std::vector<float> scratch, hann(frame), shaped(frame);
    for (size_t i = 0; i < frame; ++i)
        hann[i] = static_cast<float>(0.5 - 0.5 * std::cos(2 * std::numbers::pi * i / frame));
    double total = 0;
    for (size_t start = onset; start + frame <= sound.size(); start += hop) {
        const std::span<const float> x(sound.data() + start, frame);
        double energy = 0;
        for (const float v : x)
            energy += v * v;
        const double level = std::sqrt(energy / frame);
        if (level < peak * 0.01)
            continue;
        // Loudness counts, but a kick's click must not outvote the note it settles on.
        const double weight = std::sqrt(level);
        total += weight;
        const double lag =
            period(x, window, std::max<size_t>(2, static_cast<size_t>(at / kHighest)), scratch);
        if (lag <= 0)
            continue;
        // A chord repeats at a pitch nobody plays, so the pitch itself has to be there.
        std::ranges::transform(x, hann, shaped.begin(), std::multiplies<>());
        std::array<double, 13> share{};
        int step = 0;
        for (int k = 1; k < static_cast<int>(share.size()) && k / lag < 0.48; ++k) {
            share[k] = partial(shaped, k / lag, energy);
            if (share[k] > 0.02)
                step = std::gcd(step, k);
        }
        // Every partial being a multiple of one means the search caught several periods.
        step = std::max(step, 1);
        double present = 0;
        for (int k = step; k <= 3 * step && k < static_cast<int>(share.size()); k += step)
            present += share[k];
        if (present > 0.12)
            readings.push_back({toNote(at * step / lag), weight});
    }
    if (const auto held = agree(readings, total, 0.45))
        return settle(*held, std::span(sound).subspan(onset), at);
    return ring(std::span(sound).subspan(onset), at, peak);
}
}  // namespace magda::fundamental

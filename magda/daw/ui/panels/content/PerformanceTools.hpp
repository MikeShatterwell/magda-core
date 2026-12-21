// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>

#include "core/ClipInfo.hpp"
namespace magda::performance {
enum Tool {
    Strum = 41001,
    Reverse,
    Arp,
    Humanize,
    Flam,
    Swing,
    Double,
    Triple,
    Quad,
    Chop8,
    Chop16,
    Chop32,
    Crescendo,
    Decrescendo,
    Accent,
    Tighten
};
inline void addMenu(juce::PopupMenu& menu, bool chords = true) {
    if (chords) {
        menu.addItem(Strum, "Strum up");
        menu.addItem(Reverse, "Strum down");
        menu.addItem(Arp, "Arpeggiate chord");
    }
    menu.addItem(Humanize, "Humanize timing and velocity");
    menu.addItem(Flam, "Flam");
    menu.addItem(Swing, "Swing sixteenths (60%)");
    menu.addItem(Tighten, "Quantize halfway to 1/16");
    juce::PopupMenu dynamics;
    dynamics.addItem(Crescendo, "Crescendo");
    dynamics.addItem(Decrescendo, "Decrescendo");
    dynamics.addItem(Accent, "Accent each beat");
    menu.addSubMenu("Velocity", dynamics);
    juce::PopupMenu chop;
    chop.addItem(Chop8, "1/8 notes");
    chop.addItem(Chop16, "1/16 notes");
    chop.addItem(Chop32, "1/32 notes");
    menu.addSubMenu("Quick chop", chop);
    juce::PopupMenu ratchet;
    ratchet.addItem(Double, "Two hits");
    ratchet.addItem(Triple, "Three hits");
    ratchet.addItem(Quad, "Four hits");
    menu.addSubMenu("Ratchet", ratchet);
}
inline std::vector<MidiNote> transform(std::vector<MidiNote> notes, int tool, double start,
                                       double end, juce::Random& random) {
    std::stable_sort(notes.begin(), notes.end(), [tool](const auto& a, const auto& b) {
        if (a.startBeat != b.startBeat)
            return a.startBeat < b.startBeat;
        return tool == Reverse ? a.noteNumber > b.noteNumber : a.noteNumber < b.noteNumber;
    });
    std::vector<MidiNote> result;
    for (size_t first = 0; first < notes.size();) {
        size_t last = first + 1;
        while (last < notes.size() && notes[last].startBeat - notes[first].startBeat < 0.001)
            ++last;
        for (size_t i = first; i < last; ++i) {
            auto n = notes[i];
            if (n.keyswitch || n.hasExpression() || n.startBeat < start ||
                n.startBeat + n.lengthBeats > end + 1e-6 || n.lengthBeats < 0.01) {
                result.push_back(n);
                continue;
            }
            if (tool == Chop8 || tool == Chop16 || tool == Chop32) {
                const double size = tool == Chop8 ? 0.5 : tool == Chop16 ? 0.25 : 0.125;
                const double finish = n.startBeat + n.lengthBeats;
                if (n.lengthBeats > size + 1.e-6) {
                    n.chordGroup = 0;
                    while (finish - n.startBeat > size + 1.e-6) {
                        n.lengthBeats = size;
                        result.push_back(n);
                        n.id = INVALID_EVENT_ID;
                        n.startBeat += size;
                    }
                    n.lengthBeats = finish - n.startBeat;
                }
            } else if (tool == Crescendo || tool == Decrescendo) {
                const double span = notes.back().startBeat - notes.front().startBeat;
                if (span > 1.e-6) {
                    const double t = (n.startBeat - notes.front().startBeat) / span;
                    const double gain = 0.35 + 0.65 * (tool == Crescendo ? t : 1.0 - t);
                    n.velocity = juce::jlimit(1, 127, juce::roundToInt(n.velocity * gain));
                }
            } else if (tool == Accent) {
                const double beat = n.startBeat - start;
                const bool onBeat = std::abs(beat - std::round(beat)) < 0.04;
                n.velocity = juce::jlimit(1, 127, n.velocity + (onBeat ? 12 : -12));
            } else if (tool == Tighten) {
                const double grid = start + std::round((n.startBeat - start) * 4) / 4;
                n.startBeat =
                    std::min(std::max(start, end - n.lengthBeats), (grid + n.startBeat) * 0.5);
            } else if (tool == Humanize) {
                n.velocity = juce::jlimit(1, 127, n.velocity + random.nextInt(17) - 8);
                n.startBeat = juce::jlimit(start, std::max(start, end - n.lengthBeats),
                                           n.startBeat + 0.04 * (random.nextDouble() - 0.5));
            } else if (tool == Swing) {
                double step = std::round((n.startBeat - start) * 4);
                if (std::fmod(step, 2.0) == 1.0 &&
                    std::abs(n.startBeat - start - step / 4) < 0.001) {
                    const auto shift = std::min(0.05, n.lengthBeats * 0.5);
                    n.startBeat += shift;
                    n.lengthBeats -= shift;
                }
            } else if (tool == Strum || tool == Reverse || tool == Arp) {
                double gap = n.lengthBeats / static_cast<double>(last - first);
                if (tool != Arp)
                    gap = std::min(0.035, gap);
                double shift = gap * static_cast<double>(i - first);
                n.startBeat += shift;
                n.lengthBeats = tool == Arp ? gap : n.lengthBeats - shift;
            } else if (tool == Flam || tool == Double || tool == Triple || tool == Quad) {
                int hits = tool == Triple ? 3 : tool == Quad ? 4 : 2;
                const double gap =
                    tool == Flam ? std::min(0.045, n.lengthBeats / 3) : n.lengthBeats / hits;
                for (int j = 0; j < hits - 1; ++j) {
                    auto hit = n;
                    hit.id = INVALID_EVENT_ID;
                    hit.chordGroup = 0;
                    hit.startBeat += gap * j;
                    hit.lengthBeats = gap * 0.86;
                    if (tool == Flam)
                        hit.velocity = std::max(1, n.velocity / 2);
                    result.push_back(hit);
                }
                n.startBeat += gap * (hits - 1);
                n.lengthBeats -= gap * (hits - 1);
            }
            result.push_back(n);
        }
        first = last;
    }
    return result;
}
}  // namespace magda::performance

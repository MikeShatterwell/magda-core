// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ClipNotePainter.hpp"

#include <cmath>

namespace magda::daw::ui {

void paintClipMidiNotes(juce::Graphics& g, const ClipInfo& clip, juce::Rectangle<int> area,
                        juce::Colour ink, double beats, double offset) {
    if (area.isEmpty() || clip.midiNotes.empty() || !(beats > 0) || !std::isfinite(beats))
        return;
    juce::Graphics::ScopedSaveState state(g);
    if (!g.reduceClipRegion(area))
        return;

    // Use the same source window for fitting and painting. Never fit to the dirty rectangle.
    const auto period = clip.loopLengthBeats > 0 ? clip.loopLengthBeats : beats;
    auto visit = [&](auto emit) {
        for (const auto& n : clip.midiNotes) {
            double start = n.startBeat, end = start + n.lengthBeats;
            if (clip.loopEnabled) {
                start = juce::jmax(start, clip.loopStartBeats);
                end = juce::jmin(end, clip.loopStartBeats + period);
            }
            if (end <= start)
                continue;
            const auto length = end - start;
            start -= offset;
            if (clip.loopEnabled) {
                start = wrapPhase(start - clip.loopStartBeats, period);
                if (start + length > period)
                    start -= period; // A sustained note crosses the left trim.
            }
            while (start < beats) {
                if (start + length > 0)
                    emit(n, juce::jmax(0., start), juce::jmin(beats, start + length));
                if (!clip.loopEnabled || start + period <= start)
                    break;
                start += period;
            }
        }
    };
    int low = 128, high = -1, lowBody = 128, highSwitch = -1;
    visit([&](const MidiNote& n, double, double) {
        low = juce::jmin(low, int(n.noteNumber));
        high = juce::jmax(high, int(n.noteNumber));
        if (n.noteNumber < 12)
            highSwitch = juce::jmax(highSwitch, int(n.noteNumber));
        else
            lowBody = juce::jmin(lowBody, int(n.noteNumber));
    });
    if (low > high)
        return;

    // Keep a detached bottom octave visible without compressing the played register.
    const bool rail = highSwitch >= 0 && lowBody <= high && lowBody - highSwitch >= 12 &&
                      area.getHeight() >= 16;
    if (rail)
        low = lowBody;
    const int w = area.getWidth(), h = area.getHeight() - (rail ? 6 : 0);
    const int span = juce::jmax(6, high - low);
    const int height = juce::jmin(h, juce::jlimit(3, 8, h / (span + 1)));
    const double scale = w / beats;
    visit([&](const MidiNote& n, double start, double end) {
        const double row = .5 + (.5 * (high + low) - n.noteNumber) / span;
        const int y = area.getY() + juce::roundToInt(row * (h - height));
        const int x = juce::jmin(w - juce::jmin(3, w), juce::roundToInt(start * scale));
        const int width = juce::jmax(3, juce::roundToInt(end * scale) - x - 1);
        const float v = juce::jlimit(1, 127, int(n.velocity)) / 127.f;
        const juce::Rectangle<int> bar(area.getX() + x, y, width, height);
        if (rail && n.noteNumber < 12) {
            g.setColour(ink.interpolatedWith(juce::Colour(0xffffb571), .8f)
                            .withAlpha(ink.getFloatAlpha()));
            g.fillRect(bar.getX(), area.getBottom() - 3, width, 3);
            return;
        }
        g.setColour(juce::Colours::black.withAlpha(.38f * ink.getFloatAlpha()));
        g.fillRect(bar.translated(0, 1));
        g.setColour(ink.withMultipliedAlpha(.68f + .32f * v));
        g.fillRect(bar);
    });
}

}  // namespace magda::daw::ui

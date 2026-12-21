// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_graphics/juce_graphics.h>

namespace magda::ruin {
// Shared canvas entry points. A mask preserves the caller's current gradient, theme
// colour and opacity without putting any of those values into the glyph cache.
void drawText(juce::Graphics&, const juce::String&, juce::Rectangle<float>, juce::Justification,
              bool ellipsis = true);
inline void drawText(juce::Graphics& g, const juce::String& s, juce::Rectangle<int> r,
                     juce::Justification j, bool ellipsis = true) {
    drawText(g, s, r.toFloat(), j, ellipsis);
}
inline void drawText(juce::Graphics& g, const juce::String& s, int x, int y, int w, int h,
                     juce::Justification j, bool ellipsis = true) {
    drawText(g, s, juce::Rectangle<int>(x, y, w, h), j, ellipsis);
}
void drawFittedText(juce::Graphics&, const juce::String&, juce::Rectangle<int>, juce::Justification,
                    int lines, float minScale = 0.f);
inline void drawFittedText(juce::Graphics& g, const juce::String& s, int x, int y, int w, int h,
                           juce::Justification j, int lines, float minScale = 0.f) {
    drawFittedText(g, s, {x, y, w, h}, j, lines, minScale);
}
void fillRoundedRectangle(juce::Graphics&, juce::Rectangle<float>, float);
inline void fillRoundedRectangle(juce::Graphics& g, float x, float y, float w, float h,
                                 float radius) {
    fillRoundedRectangle(g, {x, y, w, h}, radius);
}
void fillAll(juce::Graphics&, juce::Colour);
}  // namespace magda::ruin

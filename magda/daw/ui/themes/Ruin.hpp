// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>

namespace magda::ruin {
// All calls are optional. Returning false delegates drawing to the existing JUCE path.
bool available();
bool browserFilters(juce::Rectangle<int>, std::array<juce::Rectangle<int>, 4>&);
juce::String colour(juce::Colour value);
juce::String escape(const juce::String& text);
bool draw(juce::Graphics&, juce::Rectangle<int>, const juce::String& classes,
          const juce::String& content = {}, const juce::String& style = {});
bool label(juce::Graphics&, juce::Rectangle<int>, const juce::String&, juce::Colour,
           float pixels, bool bold = false, bool centred = false);
bool face(juce::Graphics&, juce::Rectangle<int>, juce::Colour fill, juce::Colour edge, int radius);
bool pair(juce::Graphics&, juce::Rectangle<int>, const juce::String& name,
          const juce::String& detail, juce::Colour detailColour);
bool command(juce::Graphics&, juce::Rectangle<int>, const juce::String& category,
             const juce::String& title, const juce::String& shortcut);
bool row(juce::Graphics&, juce::Rectangle<int>, const juce::String& name,
         const juce::String& detail, bool emphasis = false, const juce::String& alias = {});
}  // namespace magda::ruin

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <span>

#include "Ruin.hpp"

namespace magda::ruin {
using Rect = juce::Rectangle<int>;
enum class Axis { row, column };

// Fixed logical pixels or a negative flex weight. All slots are returned in parent coordinates.
bool flow(Rect bounds, Axis axis, std::span<const int> sizes, std::span<Rect> slots, int gap = 0);

enum class Surface { panel, rail, well, raised, clip, note, selection, meter, fader };
void surface(juce::Graphics&, Rect, Surface, juce::Colour fill,
             juce::Colour edge = juce::Colours::transparentBlack, int radius = 0);
bool text(juce::Graphics&, const juce::String&, Rect, juce::Justification, juce::Colour);
bool toggle(juce::Graphics&, Rect, bool on, juce::Colour track, juce::Colour thumb);
bool menu(juce::Graphics&, Rect, bool separator, bool enabled, bool highlighted, bool ticked,
          bool submenu, const juce::String&, const juce::String&, const juce::Drawable*,
          const juce::Colour*);
bool dial(juce::Graphics&, Rect, float position, float start, float end, juce::Colour accent,
          juce::Colour base);

// Native peers supply input, editing, focus and accessibility. All MAGDA skins inherit this
// adapter, including local styles used by detached panels and embedded device editors.
class Controls : public juce::LookAndFeel_V4 {
  public:
    using juce::LookAndFeel_V4::LookAndFeel_V4;
    void drawButtonBackground(juce::Graphics&, juce::Button&, const juce::Colour&, bool,
                              bool) override;
    void drawButtonText(juce::Graphics&, juce::TextButton&, bool, bool) override;
    void drawLabel(juce::Graphics&, juce::Label&) override;
    void drawTickBox(juce::Graphics&, juce::Component&, float, float, float, float, bool, bool,
                     bool, bool) override;
    void drawToggleButton(juce::Graphics&, juce::ToggleButton&, bool, bool) override;
    void fillTextEditorBackground(juce::Graphics&, int, int, juce::TextEditor&) override;
    void drawTextEditorOutline(juce::Graphics&, int, int, juce::TextEditor&) override;
    void drawComboBox(juce::Graphics&, int, int, bool, int, int, int, int,
                      juce::ComboBox&) override;
    void drawMenuBarBackground(juce::Graphics&, int, int, bool, juce::MenuBarComponent&) override;
    void drawMenuBarItem(juce::Graphics&, int, int, int, const juce::String&, bool, bool, bool,
                         juce::MenuBarComponent&) override;
    void drawPopupMenuBackground(juce::Graphics&, int, int) override;
    void drawPopupMenuItem(juce::Graphics&, const Rect&, bool, bool, bool, bool, bool,
                           const juce::String&, const juce::String&, const juce::Drawable*,
                           const juce::Colour*) override;
    void drawScrollbar(juce::Graphics&, juce::ScrollBar&, int, int, int, int, bool, int, int, bool,
                       bool) override;
    void drawProgressBar(juce::Graphics&, juce::ProgressBar&, int, int, double,
                         const juce::String&) override;
    void drawLinearSlider(juce::Graphics&, int, int, int, int, float, float, float,
                          juce::Slider::SliderStyle, juce::Slider&) override;
    void drawRotarySlider(juce::Graphics&, int, int, int, int, float, float, float,
                          juce::Slider&) override;
};
}  // namespace magda::ruin

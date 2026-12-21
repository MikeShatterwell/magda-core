// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "ActiveTheme.hpp"
#include "FontManager.hpp"

namespace magda {
inline void drawStateSwitch(juce::Graphics& g, juce::Rectangle<float> bounds, bool on,
                            bool enabled = true) {
    const auto fg = ActiveTheme::getTextColour();
    const auto track = on ? ActiveTheme::getAccentColour()
                          : ActiveTheme::getPanelBackgroundColour().interpolatedWith(fg, .26f);
    const float alpha = enabled ? 1.f : .45f;
    const float radius = bounds.getHeight() * .5f;
    g.setColour(track.withMultipliedAlpha(alpha));
    g.fillRoundedRectangle(bounds, radius);
    const float inset = radius < 5.f ? 1.f : 1.5f;
    const float diameter = bounds.getHeight() - 2.f * inset;
    g.setColour((on ? track.contrasting() : fg).withMultipliedAlpha(alpha));
    g.fillEllipse((on ? bounds.getRight() - diameter - inset : bounds.getX() + inset),
                  bounds.getY() + inset, diameter, diameter);
}

// Persistent controls keep a stable label. The thumb position conveys state
// even when the project uses a low-saturation accent.
class StateSwitchButton final : public juce::TextButton {
  public:
    explicit StateSwitchButton(const juce::String& label) : juce::TextButton(label) {
        setClickingTogglesState(true);
    }
    void paintButton(juce::Graphics& g, bool hover, bool down) override {
        auto area = getLocalBounds().toFloat();
        g.setColour(
            (getToggleState() ? ActiveTheme::getAccentColour() : ActiveTheme::getTextColour())
                .withAlpha(down               ? .26f
                           : hover            ? .18f
                           : getToggleState() ? .13f
                                              : .05f));
        g.fillRoundedRectangle(area, 4.f);
        drawStateSwitch(g, area.removeFromRight(29).withSizeKeepingCentre(20, 11), getToggleState(),
                        isEnabled());
        g.setColour(ActiveTheme::getTextColour().withMultipliedAlpha(isEnabled() ? 1.f : .45f));
        g.setFont(FontManager::getInstance().getUIFont(13.f).boldened());
        g.drawText(getButtonText(), area, juce::Justification::centred);
    }
};
}  // namespace magda

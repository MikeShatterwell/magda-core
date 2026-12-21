// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "RuinControls.hpp"

#include <juce_gui_basics/juce_gui_basics.h>

/** @brief Lighting helpers for hardware-style surfaces: lit from above, shadowed below. */
namespace magda::daw::ui::skeuo {

/** @brief Shade an already filled shape so it reads as raised. */
inline void shadeRaised(juce::Graphics& g, juce::Rectangle<float> r, float radius = 0.0f,
                        float strength = 1.0f) {
    if (r.getWidth() < 2.0f || r.getHeight() < 2.0f)
        return;
    juce::ColourGradient gloss(juce::Colours::white.withAlpha(0.13f * strength), r.getX(),
                               r.getY(), juce::Colours::black.withAlpha(0.20f * strength),
                               r.getX(), r.getBottom(), false);
    gloss.addColour(0.45, juce::Colours::white.withAlpha(0.02f * strength));
    gloss.addColour(0.55, juce::Colours::black.withAlpha(0.03f * strength));
    g.setGradientFill(gloss);
    g.fillRoundedRectangle(r, radius);
    const float inset = radius * 0.6f;
    g.setColour(juce::Colours::white.withAlpha(0.16f * strength));
    g.fillRect(r.getX() + inset, r.getY(), r.getWidth() - inset * 2.0f, 1.0f);
    g.setColour(juce::Colours::black.withAlpha(0.30f * strength));
    g.fillRect(r.getX() + inset, r.getBottom() - 1.0f, r.getWidth() - inset * 2.0f, 1.0f);
}

/** @brief Shade an already filled shape so it reads as a sunken well. */
inline void shadeInset(juce::Graphics& g, juce::Rectangle<float> r, float radius = 0.0f,
                       float strength = 1.0f) {
    if (r.getWidth() < 2.0f || r.getHeight() < 2.0f)
        return;
    const float depth = juce::jmin(5.0f, r.getHeight() * 0.5f);
    g.setGradientFill(juce::ColourGradient(juce::Colours::black.withAlpha(0.32f * strength),
                                           r.getX(), r.getY(), juce::Colours::transparentBlack,
                                           r.getX(), r.getY() + depth, false));
    g.fillRoundedRectangle(r.withHeight(depth + radius), radius);
    const float inset = radius * 0.6f;
    g.setColour(juce::Colours::white.withAlpha(0.07f * strength));
    g.fillRect(r.getX() + inset, r.getBottom() - 1.0f, r.getWidth() - inset * 2.0f, 1.0f);
}

/** @brief Fill and shade a raised surface. */
inline void fillRaised(juce::Graphics& g, juce::Rectangle<float> r, juce::Colour base,
                       float radius = 0.0f, float strength = 1.0f) {
    if (ruin::available())
        return ruin::surface(g, r.toNearestInt(), ruin::Surface::raised, base,
                             juce::Colours::transparentBlack, juce::roundToInt(radius));
    g.setColour(base);
    g.fillRoundedRectangle(r, radius);
    shadeRaised(g, r, radius, strength);
}

/** @brief Fill and shade a sunken well. */
inline void fillInset(juce::Graphics& g, juce::Rectangle<float> r, juce::Colour base,
                      float radius = 0.0f, float strength = 1.0f) {
    if (ruin::available())
        return ruin::surface(g, r.toNearestInt(), ruin::Surface::well, base,
                             juce::Colours::transparentBlack, juce::roundToInt(radius));
    g.setColour(base);
    g.fillRoundedRectangle(r, radius);
    shadeInset(g, r, radius, strength);
}

/** @brief Vertical slot a fader cap travels in. */
inline void paintFaderGroove(juce::Graphics& g, juce::Rectangle<float> bounds) {
    const auto slot = bounds.withSizeKeepingCentre(4.0f, bounds.getHeight());
    g.setColour(juce::Colours::black.withAlpha(0.75f));
    g.fillRoundedRectangle(slot, 2.0f);
    g.setColour(juce::Colours::white.withAlpha(0.10f));
    g.fillRect(slot.getRight(), slot.getY() + 2.0f, 1.0f, slot.getHeight() - 4.0f);
}

/** @brief Ridged fader cap with a marker line across its middle. */
inline void paintFaderCap(juce::Graphics& g, juce::Rectangle<float> cap, juce::Colour body,
                          juce::Colour marker) {
    g.setColour(juce::Colours::black.withAlpha(0.45f));
    g.fillRoundedRectangle(cap.translated(0.0f, 2.0f), 2.5f);
    juce::ColourGradient metal(body.brighter(0.55f), cap.getX(), cap.getY(), body.darker(0.55f),
                               cap.getX(), cap.getBottom(), false);
    metal.addColour(0.5, body);
    g.setGradientFill(metal);
    g.fillRoundedRectangle(cap, 2.5f);
    const float cy = cap.getCentreY();
    for (float dy : {-5.0f, -3.0f, 3.0f, 5.0f}) {
        if (std::abs(dy) + 1.5f > cap.getHeight() * 0.5f)
            continue;
        g.setColour(juce::Colours::black.withAlpha(0.35f));
        g.fillRect(cap.getX() + 2.0f, cy + dy, cap.getWidth() - 4.0f, 1.0f);
        g.setColour(juce::Colours::white.withAlpha(0.18f));
        g.fillRect(cap.getX() + 2.0f, cy + dy + 1.0f, cap.getWidth() - 4.0f, 1.0f);
    }
    g.setColour(marker);
    g.fillRect(cap.getX() + 1.0f, cy - 1.0f, cap.getWidth() - 2.0f, 2.0f);
    g.setColour(juce::Colours::black.withAlpha(0.6f));
    g.drawRoundedRectangle(cap.reduced(0.5f), 2.5f, 1.0f);
}

/** @brief Domed knob with a drop shadow and a pointer at @p angle (radians, 0 = up). */
inline void paintKnob(juce::Graphics& g, juce::Rectangle<float> disc, float angle,
                      juce::Colour body, juce::Colour pointer) {
    const auto centre = disc.getCentre();
    const float radius = disc.getWidth() * 0.5f;
    g.setColour(juce::Colours::black.withAlpha(0.40f));
    g.fillEllipse(disc.translated(0.0f, radius * 0.18f).expanded(0.5f));
    g.setGradientFill(juce::ColourGradient(body.brighter(0.75f), centre.x, disc.getY(),
                                           body.darker(0.65f), centre.x, disc.getBottom(), false));
    g.fillEllipse(disc);
    const auto cap = disc.reduced(juce::jmax(1.5f, radius * 0.22f));
    g.setGradientFill(juce::ColourGradient(body.brighter(0.25f), centre.x, cap.getY(),
                                           body.darker(0.25f), centre.x, cap.getBottom(), false));
    g.fillEllipse(cap);
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    g.drawEllipse(disc.reduced(0.5f), 1.0f);
    const auto tip = centre.getPointOnCircumference(radius * 0.88f, angle);
    const auto base = centre.getPointOnCircumference(radius * 0.30f, angle);
    g.setColour(pointer);
    g.drawLine({base, tip}, juce::jmax(1.5f, radius * 0.16f));
}

/** @brief Round indicator lamp: glowing when lit, dark glass when off. */
inline void paintLed(juce::Graphics& g, juce::Rectangle<float> r, juce::Colour colour, bool lit) {
    if (lit) {
        g.setColour(colour.withAlpha(0.28f));
        g.fillEllipse(r.expanded(2.0f));
    }
    const auto body = lit ? colour : colour.withSaturation(0.25f).withBrightness(0.22f);
    g.setGradientFill(juce::ColourGradient(body.brighter(lit ? 0.6f : 0.2f), r.getCentreX(),
                                           r.getY(), body.darker(0.3f), r.getCentreX(),
                                           r.getBottom(), false));
    g.fillEllipse(r);
    g.setColour(juce::Colours::black.withAlpha(0.5f));
    g.drawEllipse(r.reduced(0.25f), 0.8f);
    g.setColour(juce::Colours::white.withAlpha(lit ? 0.55f : 0.18f));
    g.fillEllipse(r.getX() + r.getWidth() * 0.25f, r.getY() + r.getHeight() * 0.15f,
                  r.getWidth() * 0.35f, r.getHeight() * 0.28f);
}

/** @brief Dark gaps every @p pitch pixels, turning a solid bar into LED segments. */
inline void paintSegmentGaps(juce::Graphics& g, juce::Rectangle<int> r, bool vertical,
                             int pitch = 3) {
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    if (vertical) {
        for (int y = r.getBottom() - pitch; y > r.getY(); y -= pitch)
            g.fillRect(r.getX(), y, r.getWidth(), 1);
    } else {
        for (int x = r.getX() + pitch - 1; x < r.getRight(); x += pitch)
            g.fillRect(x, r.getY(), 1, r.getHeight());
    }
}

}  // namespace magda::daw::ui::skeuo

// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "RuinControls.hpp"
#include <juce_gui_basics/juce_gui_basics.h>

#include "ActiveTheme.hpp"
#include "FontManager.hpp"
#include "Ruin.hpp"

namespace magda::daw::ui {

/**
 * @brief LookAndFeel for small toggle buttons with compact font and minimal rounding
 */
class SmallButtonLookAndFeel : public ::magda::ruin::Controls {
  public:
    explicit SmallButtonLookAndFeel(float fontSize = 9.0f) : fontSize_(fontSize) {}
    ~SmallButtonLookAndFeel() override = default;

    void drawButtonBackground(juce::Graphics& g, juce::Button& button, const juce::Colour& bgColour,
                              bool shouldDrawButtonAsHighlighted,
                              bool shouldDrawButtonAsDown) override {
        auto bounds = button.getLocalBounds().toFloat().reduced(0.5f);
        // Slightly rounded corners
        float cornerRadius = 3.0f;

        auto baseColour = bgColour;
        if (shouldDrawButtonAsDown)
            baseColour = baseColour.darker(0.2f);
        else if (shouldDrawButtonAsHighlighted)
            baseColour = baseColour.brighter(0.1f);

        // Buttons can opt into a visible border by setting ComboBox::outlineColourId;
        // otherwise the border is a subtle shade of the fill.
        const auto borderColour = button.isColourSpecified(juce::ComboBox::outlineColourId)
                                      ? button.findColour(juce::ComboBox::outlineColourId)
                                      : baseColour.darker(0.15f);
        if (ruin::face(g, button.getLocalBounds(), baseColour, borderColour, 3))
            return;
        g.setColour(baseColour);
        g.fillRoundedRectangle(bounds, cornerRadius);
        g.setColour(borderColour);
        g.drawRoundedRectangle(bounds, cornerRadius, 1.0f);
    }

    void drawButtonText(juce::Graphics& g, juce::TextButton& button, bool /*isMouseOverButton*/,
                        bool /*isButtonDown*/) override {
        const auto ink = button.findColour(button.getToggleState() ? juce::TextButton::textColourOnId
                                                                   : juce::TextButton::textColourOffId)
                             .withMultipliedAlpha(button.isEnabled() ? 1.0f : 0.5f);
        if (ruin::label(g, button.getLocalBounds(), button.getButtonText(), ink,
                        fontSize_ * 0.9f, true, true))
            return;
        auto font = FontManager::getInstance().getUIFontBold(fontSize_);
        g.setFont(font);
        g.setColour(ink);

        auto bounds = button.getLocalBounds().toFloat();
        g.drawText(button.getButtonText(), bounds, juce::Justification::centred, false);
    }

    // Published so a caller sizing a button measures the same font this draws.
    float getFontSize() const {
        return fontSize_;
    }

    static SmallButtonLookAndFeel& getInstance() {
        static SmallButtonLookAndFeel instance;
        return instance;
    }

  private:
    float fontSize_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SmallButtonLookAndFeel)
};

/**
 * @brief LookAndFeel for flat tab-style toggle buttons with no rounding
 */
class FlatTabButtonLookAndFeel : public ::magda::ruin::Controls {
  public:
    FlatTabButtonLookAndFeel() = default;
    ~FlatTabButtonLookAndFeel() override = default;

    void drawButtonBackground(juce::Graphics& g, juce::Button& button, const juce::Colour& bgColour,
                              bool shouldDrawButtonAsHighlighted,
                              bool shouldDrawButtonAsDown) override {
        auto bounds = button.getLocalBounds().toFloat();

        auto baseColour = bgColour;
        if (shouldDrawButtonAsDown)
            baseColour = baseColour.darker(0.2f);
        else if (shouldDrawButtonAsHighlighted)
            baseColour = baseColour.brighter(0.1f);

        if (ruin::face(g, button.getLocalBounds(), baseColour, ActiveTheme::getBorderColour(), 0))
            return;
        g.setColour(baseColour);
        g.fillRect(bounds);

        g.setColour(ActiveTheme::getColour(ActiveTheme::BORDER));
        g.drawRect(bounds, 0.5f);
    }

    void drawButtonText(juce::Graphics& g, juce::TextButton& button, bool /*isMouseOverButton*/,
                        bool /*isButtonDown*/) override {
        auto font = FontManager::getInstance().getUIFontBold(9.0f);
        g.setFont(font);
        g.setColour(button
                        .findColour(button.getToggleState() ? juce::TextButton::textColourOnId
                                                            : juce::TextButton::textColourOffId)
                        .withMultipliedAlpha(button.isEnabled() ? 1.0f : 0.5f));

        g.drawText(button.getButtonText(), button.getLocalBounds().toFloat(),
                   juce::Justification::centred, false);
    }

    static FlatTabButtonLookAndFeel& getInstance() {
        static FlatTabButtonLookAndFeel instance;
        return instance;
    }

  private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(FlatTabButtonLookAndFeel)
};

}  // namespace magda::daw::ui

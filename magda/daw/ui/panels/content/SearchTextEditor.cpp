// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "../../themes/RuinPaint.hpp"
#include "SearchTextEditor.hpp"

#include "../../themes/ActiveTheme.hpp"
#include "../../themes/FontManager.hpp"
#include "../../themes/Ruin.hpp"

namespace magda::daw::ui {

SearchTextEditor::SearchTextEditor(juce::String placeholder)
    : placeholder_(std::move(placeholder)) {
    setSelectAllWhenFocused(true);
    setBorder({1, 1, 1, 25});
    clear_.setButtonText(juce::String::charToString(0xd7));
    clear_.setTooltip("Clear search   Esc");
    clear_.setWantsKeyboardFocus(false);
    clear_.setColour(juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
    clear_.onClick = [this] {
        setText({});
        grabKeyboardFocus();
    };
    addChildComponent(clear_);

    setIndents(28, 0);
    setJustification(juce::Justification::centredLeft);
    setFont(FontManager::getInstance().getUIFont(13.0f));
    applyThemeColours();
}

bool SearchTextEditor::handleFocusShortcut(const juce::KeyPress& key) {
    if (key != juce::KeyPress('f', juce::ModifierKeys::commandModifier, 0))
        return false;
    grabKeyboardFocus();
    return true;
}

bool SearchTextEditor::keyPressed(const juce::KeyPress& key) {
    if (key == juce::KeyPress::escapeKey && !isEmpty()) {
        setText({});
        return true;
    }
    if (onResultKey && onResultKey(key))
        return true;
    return juce::TextEditor::keyPressed(key);
}

void SearchTextEditor::paintOverChildren(juce::Graphics& g) {
    juce::TextEditor::paintOverChildren(g);

    const auto box = getLocalBounds().toFloat();
    const auto dim = ActiveTheme::getSecondaryTextColour();

    const auto icon =
        juce::Rectangle<float>(box.getX() + 10.0f, box.getCentreY() - 6.0f, 12.0f, 12.0f);
    juce::Path glass;
    glass.addEllipse(icon.getX(), icon.getY(), 9.0f, 9.0f);
    glass.startNewSubPath(icon.getX() + 7.8f, icon.getY() + 7.8f);
    glass.lineTo(icon.getRight(), icon.getBottom());
    g.setColour(dim);
    g.strokePath(glass, juce::PathStrokeType(1.4f, juce::PathStrokeType::curved,
                                             juce::PathStrokeType::rounded));

    if (isEmpty() && box.getWidth() > 160.0f) {
        const auto font = FontManager::getInstance().getMonoFont(10.0f);
#if JUCE_MAC
        const juce::String hint = juce::String::fromUTF8("\xe2\x8c\x98"
                                                         "F");
#else
        const juce::String hint = "Ctrl F";
#endif
        const float w = juce::GlyphArrangement::getStringWidth(font, hint) + 10.0f;
        if (juce::GlyphArrangement::getStringWidth(getFont(), placeholder_) + w + 44.0f >
            box.getWidth())
            return;
        const auto badge =
            juce::Rectangle<float>(box.getRight() - w - 8.0f, box.getCentreY() - 8.0f, w, 16.0f);
        if (ruin::face(g, badge.toNearestInt(), juce::Colours::transparentBlack,
                       ActiveTheme::getBorderColour(), 3) &&
            ruin::label(g, badge.toNearestInt(), hint, dim, 10.f, false, true))
            return;
        g.setColour(ActiveTheme::getBorderColour());
        g.drawRoundedRectangle(badge, 3.0f, 1.0f);
        g.setColour(dim);
        g.setFont(font);
        ruin::drawText(g, hint, badge, juce::Justification::centred, false);
    }
}

void SearchTextEditor::lookAndFeelChanged() {
    juce::TextEditor::lookAndFeelChanged();
    applyThemeColours();
}

void SearchTextEditor::applyThemeColours() {
    setTextToShowWhenEmpty(placeholder_, ActiveTheme::getSecondaryTextColour());
    setColour(backgroundColourId, ActiveTheme::getColour(ActiveTheme::SURFACE));
    setColour(textColourId, ActiveTheme::getTextColour());
    setColour(highlightColourId,
              ActiveTheme::getColour(ActiveTheme::ACCENT_PRIMARY).withAlpha(0.45f));
    setColour(highlightedTextColourId, ActiveTheme::getTextColour());
    setColour(outlineColourId, ActiveTheme::getBorderColour());
    applyColourToAllText(ActiveTheme::getTextColour());
}

}  // namespace magda::daw::ui

// SPDX-License-Identifier: GPL-3.0-or-later
#include "RuinControls.hpp"

#include "ActiveTheme.hpp"

namespace magda::ruin {
using namespace juce;
void Controls::drawButtonBackground(juce::Graphics& g, juce::Button& button,
                                    const juce::Colour& base, bool hover, bool down) {
    const auto fill = down ? base.darker(.22f) : hover ? base.brighter(.12f) : base;
    const auto border = button.hasKeyboardFocus(false) ? ActiveTheme::getAccentColour()
                                                       : ActiveTheme::getBorderColour();
    if (button.getConnectedEdgeFlags() != 0 || base.isTransparent() ||
        !ruin::face(g, button.getLocalBounds(),
                    fill.withMultipliedAlpha(button.isEnabled() ? 1.f : .5f), border, 5))
        juce::LookAndFeel_V4::drawButtonBackground(g, button, base, hover, down);
}

void Controls::drawButtonText(juce::Graphics& g, juce::TextButton& button, bool hover, bool down) {
    const auto ink = button.findColour(button.getToggleState() ? juce::TextButton::textColourOnId
                                                               : juce::TextButton::textColourOffId);
    const float size = getTextButtonFont(button, button.getHeight()).getHeight() * .86f;
    if (!ruin::label(g, button.getLocalBounds().reduced(3, 0), button.getButtonText(),
                     ink.withMultipliedAlpha(button.isEnabled() ? 1.f : .5f), size, false, true))
        juce::LookAndFeel_V4::drawButtonText(g, button, hover, down);
}

bool text(Graphics& g, const String& value, Rect bounds, Justification alignment, Colour ink) {
    if (!available() || value.isEmpty() || !alignment.testFlags(Justification::verticallyCentred) ||
        value.length() > 512 || value.getNumBytesAsUTF8() != static_cast<size_t>(value.length()) ||
        value.containsAnyOf("\r\n\t"))
        return false;
    const auto& font = g.getCurrentFont();
    const char* cls = alignment.testFlags(Justification::right)                 ? "line end"
                      : alignment.testFlags(Justification::horizontallyCentred) ? "line centre"
                                                                                : "line";
    return draw(g, bounds, cls, "<div class='title'>" + escape(value) + "</div>",
                "color:" + colour(ink) + ";font-size:" + String(font.getHeight() * .86f, 1) +
                    "px;font-weight:" + (font.isBold() ? "650" : "450"));
}

bool toggle(Graphics& g, Rect r, bool on, Colour track, Colour thumb) {
    if (r.getHeight() < 6 || r.getWidth() < r.getHeight())
        return false;
    const auto d = String(r.getHeight() - 4) + "px";
    return draw(g, r, on ? "switch on" : "switch",
                "<div style='background:" + colour(thumb) + ";width:" + d + ";height:" + d +
                    "'></div>",
                "background:" + colour(track));
}

bool menu(Graphics& g, Rect area, bool separator, bool enabled, bool highlighted, bool ticked,
          bool submenu, const String& name, const String& shortcut, const Drawable* icon,
          const Colour* ink) {
    if (!available())
        return false;
    auto fg = (ink ? *ink : ActiveTheme::getTextColour()).withMultipliedAlpha(enabled ? 1.f : .45f);
    auto accent = ActiveTheme::getAccentColour();
    if (separator) {
        surface(g, area.reduced(8, 0).withSizeKeepingCentre(jmax(1, area.getWidth() - 16), 1),
                Surface::rail, ActiveTheme::getBorderColour());
        return true;
    }
    const auto content = name + shortcut;
    if (content.getNumBytesAsUTF8() != static_cast<size_t>(content.length()) ||
        content.containsAnyOf("\r\n\t") || content.length() > 512 || area.getWidth() < 72)
        return false;
    const bool switchItem = icon && icon->getName() == "studio-switch";
    auto row = area.reduced(7, 0);
    auto iconArea = row.removeFromLeft(jmin(24, area.getHeight())).reduced(2);
    const auto mark = row.removeFromRight(switchItem ? 32 : submenu ? 12 : 0);
    if (highlighted && enabled)
        surface(g, area.reduced(2, 1), Surface::selection, accent.withAlpha(.22f),
                Colours::transparentBlack, 4);
    if (icon && !switchItem)
        icon->drawWithin(g, iconArea.toFloat(), RectanglePlacement::centred, enabled ? 1.f : .45f);
    if (switchItem)
        toggle(g, mark.withSizeKeepingCentre(32, 17), ticked, ticked ? accent : fg.withAlpha(.2f),
               ticked ? accent.contrasting() : fg);
    else if (ticked) {
        auto box = icon ? iconArea.withSizeKeepingCentre(9, 9).translated(6, 5) : iconArea;
        Path tick;
        tick.startNewSubPath(0, 5);
        tick.lineTo(4, 9);
        tick.lineTo(13, 0);
        g.setColour(accent);
        g.strokePath(tick, PathStrokeType(1.8f),
                     tick.getTransformToScaleToFit(box.reduced(2).toFloat(), true));
    }
    if (submenu) {
        g.setColour(fg);
        const float x = mark.getCentreX() - 2.f, y = static_cast<float>(mark.getCentreY());
        g.drawLine(x, y - 4, x + 4, y, 1.5f);
        g.drawLine(x + 4, y, x, y + 4, 1.5f);
    }
    return draw(g, row.reduced(3, 0), "line menu",
                "<div class='title'>" + escape(name) + "</div><div class='key'>" +
                    escape(shortcut) + "</div>",
                "color:" + colour(fg) + ";--muted:" + colour(fg.withMultipliedAlpha(.72f)) +
                    ";font-size:" + String(jlimit(9, 13, area.getHeight() - 5)) + "px");
}

void Controls::drawLabel(Graphics& g, Label& l) {
    const auto font = getLabelFont(l);
    const auto r = getLabelBorderSize(l).subtractedFrom(l.getLocalBounds());
    const auto bg = l.findColour(Label::backgroundColourId),
               edge = l.findColour(Label::outlineColourId);
    if (!available() || l.isBeingEdited() || r.getHeight() > font.getHeight() * 1.95f ||
        font.isItalic() || !l.getJustificationType().testFlags(Justification::verticallyCentred))
        return LookAndFeel_V4::drawLabel(g, l);
    Graphics::ScopedSaveState save(g);
    g.setFont(font);
    const auto value = l.getText();
    if (value.isEmpty() || value.containsAnyOf("\r\n\t") || value.length() > 512 ||
        value.getNumBytesAsUTF8() != static_cast<size_t>(value.length()))
        return LookAndFeel_V4::drawLabel(g, l);
    if (!bg.isTransparent() || !edge.isTransparent())
        surface(g, l.getLocalBounds(), Surface::panel, bg, edge);
    if (!text(g, value, r, l.getJustificationType(),
              l.findColour(Label::textColourId).withMultipliedAlpha(l.isEnabled() ? 1.f : .5f)))
        LookAndFeel_V4::drawLabel(g, l);
}

void Controls::drawTickBox(Graphics& g, Component& c, float x, float y, float w, float h,
                           bool ticked, bool enabled, bool hover, bool down) {
    if (!available())
        return LookAndFeel_V4::drawTickBox(g, c, x, y, w, h, ticked, enabled, hover, down);
    const auto accent = ActiveTheme::getAccentColour().withMultipliedAlpha(enabled ? 1.f : .5f);
    const auto r = Rectangle<float>(x, y, w, h).toNearestInt().reduced(1);
    surface(g, r, Surface::well, ticked ? accent : ActiveTheme::getPanelBackgroundColour(),
            hover || down || ticked ? accent : ActiveTheme::getBorderColour(), 3);
    if (ticked) {
        auto tick = getTickShape(12.f);
        g.setColour(accent.contrasting());
        g.fillPath(tick, tick.getTransformToScaleToFit(r.reduced(2).toFloat(), true));
    }
}

void Controls::drawToggleButton(Graphics& g, ToggleButton& b, bool hover, bool down) {
    if (!available() || b.getHeight() > 38 || b.getWidth() < 22)
        return LookAndFeel_V4::drawToggleButton(g, b, hover, down);
    const int side = jmin(18, b.getHeight() - 2);
    drawTickBox(g, b, 2.f, (b.getHeight() - side) * .5f, (float)side, (float)side,
                b.getToggleState(), b.isEnabled(), hover, down);
    auto r = b.getLocalBounds().withTrimmedLeft(side + 6);
    g.setFont(FontOptions(14.f));
    auto fg =
        b.findColour(ToggleButton::textColourId).withMultipliedAlpha(b.isEnabled() ? 1.f : .5f);
    if (!text(g, b.getButtonText(), r, Justification::centredLeft, fg)) {
        g.setColour(fg);
        g.drawFittedText(b.getButtonText(), r, Justification::centredLeft, 2);
    }
}

void Controls::fillTextEditorBackground(Graphics& g, int w, int h, TextEditor& e) {
    if (!available())
        return LookAndFeel_V4::fillTextEditorBackground(g, w, h, e);
    surface(g, {0, 0, w, h}, Surface::panel, e.findColour(TextEditor::backgroundColourId));
}
void Controls::drawTextEditorOutline(Graphics& g, int w, int h, TextEditor& e) {
    if (!available())
        return LookAndFeel_V4::drawTextEditorOutline(g, w, h, e);
    auto edge = e.findColour(e.hasKeyboardFocus(true) && !e.isReadOnly()
                                 ? TextEditor::focusedOutlineColourId
                                 : TextEditor::outlineColourId);
    if (!edge.isTransparent())
        surface(g, {0, 0, w, h}, Surface::panel, Colours::transparentBlack, edge);
}
void Controls::drawComboBox(Graphics& g, int w, int h, bool down, int x, int y, int bw, int bh,
                            ComboBox& b) {
    if (!available())
        return LookAndFeel_V4::drawComboBox(g, w, h, down, x, y, bw, bh, b);
    const auto edge = down || b.hasKeyboardFocus(true) ? ActiveTheme::getAccentColour()
                                                       : b.findColour(ComboBox::outlineColourId);
    surface(g, {0, 0, w, h}, Surface::well, b.findColour(ComboBox::backgroundColourId), edge, 3);
    g.setColour(
        b.findColour(ComboBox::arrowColourId).withMultipliedAlpha(b.isEnabled() ? 1.f : .4f));
    const float cx = w - jlimit(7.f, 14.f, h * .42f), cy = h * .5f;
    g.drawLine(cx - 3, cy - 1.5f, cx, cy + 1.5f, 1.3f);
    g.drawLine(cx, cy + 1.5f, cx + 3, cy - 1.5f, 1.3f);
}
void Controls::drawMenuBarBackground(Graphics& g, int w, int h, bool hover, MenuBarComponent& b) {
    if (!available())
        return LookAndFeel_V4::drawMenuBarBackground(g, w, h, hover, b);
    surface(g, {0, 0, w, h}, Surface::panel, ActiveTheme::getPanelBackgroundColour());
}
void Controls::drawMenuBarItem(Graphics& g, int w, int h, int index, const String& name, bool hover,
                               bool open, bool overBar, MenuBarComponent& b) {
    if (!available())
        return LookAndFeel_V4::drawMenuBarItem(g, w, h, index, name, hover, open, overBar, b);
    if (open || hover)
        surface(g, {0, 0, w, h}, Surface::selection, ActiveTheme::getAccentColour().withAlpha(.23f),
                Colours::transparentBlack, 3);
    if (!label(g, {0, 0, w, h}, name, ActiveTheme::getTextColour(), jmin(13.f, h * .66f), false,
               true))
        LookAndFeel_V4::drawMenuBarItem(g, w, h, index, name, hover, open, overBar, b);
}
void Controls::drawPopupMenuBackground(Graphics& g, int w, int h) {
    if (!available())
        return LookAndFeel_V4::drawPopupMenuBackground(g, w, h);
    surface(g, {0, 0, w, h}, Surface::panel, ActiveTheme::getPanelBackgroundColour(),
            ActiveTheme::getBorderColour());
}
void Controls::drawPopupMenuItem(Graphics& g, const Rect& r, bool separator, bool enabled,
                                 bool hover, bool ticked, bool submenu, const String& name,
                                 const String& shortcut, const Drawable* icon, const Colour* ink) {
    if (!menu(g, r, separator, enabled, hover, ticked, submenu, name, shortcut, icon, ink))
        LookAndFeel_V4::drawPopupMenuItem(g, r, separator, enabled, hover, ticked, submenu, name,
                                          shortcut, icon, ink);
}
void Controls::drawScrollbar(Graphics& g, ScrollBar& b, int x, int y, int w, int h, bool vertical,
                             int start, int length, bool hover, bool down) {
    if (!available())
        return LookAndFeel_V4::drawScrollbar(g, b, x, y, w, h, vertical, start, length, hover,
                                             down);
    const auto track = b.findColour(ScrollBar::backgroundColourId);
    if (!track.isTransparent())
        surface(g, {x, y, w, h}, Surface::panel, track);
    if (length <= 0)
        return;
    const int inset = jmin(2, (vertical ? w : h) / 4);
    const auto thumb = vertical ? Rect(x + inset, start, w - 2 * inset, length)
                                : Rect(start, y + inset, length, h - 2 * inset);
    surface(g, thumb, Surface::fader,
            b.findColour(ScrollBar::thumbColourId)
                .brighter(down    ? .24f
                          : hover ? .12f
                                  : 0.f),
            Colours::transparentBlack, 5);
}

void Controls::drawProgressBar(Graphics& g, ProgressBar& p, int w, int h, double value,
                               const String& name) {
    if (!available() || !(value >= 0 && value <= 1))
        return LookAndFeel_V4::drawProgressBar(g, p, w, h, value, name);
    surface(g, {0, 0, w, h}, Surface::well, p.findColour(ProgressBar::backgroundColourId),
            ActiveTheme::getBorderColour(), 4);
    surface(g, {1, 1, roundToInt((w - 2) * value), h - 2}, Surface::meter,
            p.findColour(ProgressBar::foregroundColourId), Colours::transparentBlack, 3);
    if (name.isNotEmpty() && !label(g, {0, 0, w, h}, name, ActiveTheme::getTextColour(),
                                    jmin(13.f, h * .75f), true, true)) {
        g.setColour(ActiveTheme::getTextColour());
        g.drawText(name, Rect(0, 0, w, h), Justification::centred);
    }
}

void Controls::drawLinearSlider(Graphics& g, int x, int y, int w, int h, float pos, float lo,
                                float hi, Slider::SliderStyle style, Slider& slider) {
    if (!available() || (style != Slider::LinearVertical && style != Slider::LinearHorizontal))
        return LookAndFeel_V4::drawLinearSlider(g, x, y, w, h, pos, lo, hi, style, slider);
    const bool vert = style == Slider::LinearVertical;
    const auto r = Rect(x, y, w, h);
    auto track = r.withSizeKeepingCentre(vert ? 4 : w, vert ? h : 4);
    auto fill = track;
    if (vert)
        fill.setTop(jlimit(y, y + h, roundToInt(pos)));
    else
        fill.setRight(jlimit(x, x + w, roundToInt(pos)));
    const auto accent = slider.findColour(Slider::trackColourId);
    surface(g, track, Surface::well, slider.findColour(Slider::backgroundColourId),
            Colours::transparentBlack, 2);
    surface(g, fill, Surface::meter, accent, Colours::transparentBlack, 2);
    const int diameter = jmax(4, 2 * getSliderThumbRadius(slider));
    const auto cap = r.withSizeKeepingCentre(diameter, diameter)
                         .withCentre({vert ? r.getCentreX() : roundToInt(pos),
                                      vert ? roundToInt(pos) : r.getCentreY()});
    surface(g, cap, Surface::fader, slider.findColour(Slider::thumbColourId),
            slider.hasKeyboardFocus(false) ? ActiveTheme::getAccentColour()
                                           : ActiveTheme::getBorderColour(),
            diameter / 2);
}

bool dial(Graphics& g, Rect area, float position, float start, float end, Colour accent,
          Colour base) {
    const auto side = jmin(area.getWidth(), area.getHeight()) - 4;
    if (!available() || side < 8)
        return false;
    const auto circle = area.withSizeKeepingCentre(side, side);
    surface(g, circle, Surface::raised, base, ActiveTheme::getBorderColour(), side / 2);
    // The indicator rotates independently so parameter changes reuse the same cached dial.
    auto c = circle.toFloat().getCentre();
    const float angle = start + position * (end - start), radius = side * .5f - 1;
    Path arc;
    arc.addCentredArc(c.x, c.y, radius, radius, 0.f, start, angle, true);
    g.setColour(accent);
    g.strokePath(arc, PathStrokeType(2.f, PathStrokeType::curved, PathStrokeType::rounded));
    g.drawLine({c.getPointOnCircumference(radius * .27f, angle),
                c.getPointOnCircumference(radius * .82f, angle)},
               1.8f);
    return true;
}
void Controls::drawRotarySlider(Graphics& g, int x, int y, int w, int h, float pos, float start,
                                float end, Slider& s) {
    if (!dial(g, {x, y, w, h}, pos, start, end, s.findColour(Slider::rotarySliderFillColourId),
              s.findColour(Slider::rotarySliderOutlineColourId)))
        LookAndFeel_V4::drawRotarySlider(g, x, y, w, h, pos, start, end, s);
}
}  // namespace magda::ruin

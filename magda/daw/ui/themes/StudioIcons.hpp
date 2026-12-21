// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "RuinControls.hpp"
#include <juce_gui_basics/juce_gui_basics.h>

#include "ActiveTheme.hpp"
#include "FontManager.hpp"

namespace magda::studio_icons {
enum class Glyph {
    file,
    folder,
    save,
    close,
    exportFile,
    importFile,
    clock,
    settings,
    power,
    undo,
    redo,
    cut,
    copy,
    paste,
    trash,
    select,
    range,
    link,
    split,
    zoomIn,
    zoomOut,
    search,
    expand,
    layout,
    window,
    detach,
    stack,
    grid,
    piano,
    track,
    arrange,
    mixer,
    audio,
    automation,
    plugin,
    rack,
    ai,
    play,
    pause,
    stop,
    record,
    loop,
    prev,
    next,
    marker,
    plus,
    minus,
    mute,
    solo,
    notes,
    route,
    info,
    book,
    refresh,
    snap,
    pen,
    up,
    down,
    meter,
    pin,
    beat,
    fold,
    key,
    back,
    count
};

inline std::unique_ptr<juce::Drawable> icon(Glyph glyph, bool toggle = false) {
    // Original 24-unit SVG artwork. Keep the stroke themed on light and dark surfaces.
    static constexpr const char* paths[] =
        {
            "M5 3H14L19 8V21H5ZM14 3V8H19M9 14H15M12 11V17",              // file
            "M3 18V5H10L12 8H21V11M3 19L6 11H22L19 19Z",                  // folder
            "M4 3H16L21 8V21H4ZM8 3V9H16V3M8 21V14H17V21",                // save
            "M5 5L19 19M5 19L19 5",                                       // close
            "M4 13V20H20V13M12 15V3M6 9L12 3L18 9",                       // exportFile
            "M4 14V20H20V14M12 3V15M6 9L12 15L18 9",                      // importFile
            "M12 3A9 9 0 1 1 3 12M12 7V12L16 14M3 4V10H9M3 10Q5 3 12 3",  // clock
            "M3 6H8M12 6H21M3 12H14M18 12H21M3 18H6M10 18H21M8 4H12V8H8ZM14 10H18V14H14ZM6 "
            "16H10V20H6Z",                           // settings
            "M12 2V11M6 5A9 9 0 1 0 18 5",           // power
            "M9 5L3 11L9 17M3 11H14Q21 11 21 19",    // undo
            "M15 5L21 11L15 17M21 11H10Q3 11 3 19",  // redo
            "M8 8L20 20M8 16L20 4M9 6A3 3 0 1 1 3 6A3 3 0 1 1 9 6M9 18A3 3 0 1 1 3 18A3 3 0 1 1 9 "
            "18",                                                                          // cut
            "M8 8H21V21H8ZM4 16H3V3H16V4",                                                 // copy
            "M8 5H4V21H20V5H16M8 3H16V7H8ZM8 12H16M8 16H14",                               // paste
            "M3 6H21M9 6V3H15V6M6 6L7 21H17L18 6M10 10V17M14 10V17",                       // trash
            "M3 8V3H8M16 3H21V8M21 16V21H16M8 21H3V16M8 12L11 15L17 9",                    // select
            "M4 4V20M20 4V20M4 12H20M8 8L4 12L8 16M16 8L20 12L16 16",                      // range
            "M10 8L13 5Q19 0 22 7Q22 10 16 14M14 16L11 19Q5 24 2 17Q2 14 8 10M8 16L16 8",  // link
            "M8 5H3V19H8M16 5H21V19H16M12 2V22",                                           // split
            "M17 10A7 7 0 1 1 3 10A7 7 0 1 1 17 10M15 15L21 21M7 10H13M10 7V13",           // zoomIn
            "M17 10A7 7 0 1 1 3 10A7 7 0 1 1 17 10M15 15L21 21M7 10H13",   // zoomOut
            "M17 10A7 7 0 1 1 3 10A7 7 0 1 1 17 10M15 15L21 21",           // search
            "M3 9V3H9M15 3H21V9M21 15V21H15M9 21H3V15",                    // expand
            "M3 4H21V20H3ZM10 4V20M10 12H21",                              // layout
            "M3 4H21V20H3ZM3 9H21",                                        // window
            "M10 4H3V21H20V14M14 3H21V10M21 3L10 14",                      // detach
            "M3 8L12 3L21 8L12 13ZM3 12L12 17L21 12M3 16L12 21L21 16",     // stack
            "M3 3H10V10H3ZM14 3H21V10H14ZM3 14H10V21H3ZM14 14H21V21H14Z",  // grid
            "M2 5H22V19H2ZM6 5V13H9V5M15 5V13H18V5M7.5 13V19M16.5 13V19",  // piano
            "M3 5H21V19H3ZM8 5V19M11 12H13L15 9L17 15L19 12",              // track
            "M3 4H21V20H3ZM7 4V20M10 8H16M13 12H19M10 16H14",              // arrange
            "M5 3V10M5 14V21M12 3V14M12 18V21M19 3V6M19 10V21M3 10H7V14H3ZM10 14H14V18H10ZM17 "
            "6H21V10H17Z",                                                        // mixer
            "M2 10V14M6 6V18M10 3V21M14 8V16M18 5V19M22 10V14",                   // audio
            "M3 15H7V19H3ZM17 5H21V9H17ZM7 17C15 17 9 7 17 7",                    // automation
            "M8 3V8M16 3V8M5 8H19V11Q19 17 12 17Q5 17 5 11ZM12 17V21",            // plugin
            "M3 4H21V10H3ZM3 14H21V20H3ZM7 7H8M7 17H8M13 7H17M13 17H17",          // rack
            "M10 4Q11 12 18 13Q11 14 10 21Q9 14 2 13Q9 12 10 4ZM19 2V8M16 5H22",  // ai
            "M6 3L21 12L6 21Z",                                                   // play
            "M6 4H9V20H6ZM15 4H18V20H15Z",                                        // pause
            "M5 5H19V19H5Z",                                                      // stop
            "M21 12A9 9 0 1 1 3 12A9 9 0 1 1 21 12M16 12A4 4 0 1 1 8 12A4 4 0 1 1 16 12",  // record
            "M3 12V8Q3 6 6 6H20L16 2M21 12V16Q21 18 18 18H4L8 22",                         // loop
            "M5 5V19M19 5L8 12L19 19Z",                                                    // prev
            "M19 5V19M5 5L16 12L5 19Z",                                                    // next
            "M5 21V3H19L16 8L19 13H5",                                                     // marker
            "M4 12H20M12 4V20",                                                            // plus
            "M4 12H20",                                                                    // minus
            "M3 9H7L12 5V19L7 15H3ZM16 9L22 15M16 15L22 9",                                // mute
            "M19 7C19 2 5 2 5 8C5 14 19 10 19 16C19 22 5 22 5 17",                         // solo
            "M8 17V6L20 3V14M8 10L20 7M8 17A3 3 0 1 1 2 17A3 3 0 1 1 8 17M20 14A3 3 0 1 1 14 14A3 "
            "3 0 1 1 20 14",                                                            // notes
            "M3 10H8V15H3ZM16 3H21V8H16ZM16 16H21V21H16ZM8 12H12V5H16M12 12V18H16",     // route
            "M21 12A9 9 0 1 1 3 12A9 9 0 1 1 21 12M12 11V17M12 7V7.5",                  // info
            "M12 6Q7 3 2 5V19Q7 17 12 20Q17 17 22 19V5Q17 3 12 6V20",                   // book
            "M20 9Q17 1 9 4Q3 6 3 12M20 4V9H15M4 15Q7 23 15 20Q21 18 21 12M4 20V15H9",  // refresh
            "M4 4V14A8 8 0 0 0 20 14V4H15V14A3 3 0 0 1 9 14V4ZM4 9H9M15 9H20",          // snap
            "M4 16L17 3L21 7L8 20L3 21ZM14 6L18 10",                                    // pen
            "M5 12L12 5L19 12M12 5V20",                                                 // up
            "M5 12L12 19L19 12M12 19V4",                                                // down
            "M3 19V13H6V19ZM11 19V5H14V19ZM19 19V9H22V19Z",                             // meter
            "M9 3H15V9L19 13V15H5V13L9 9ZM12 15V22",                                    // pin
            "M4 20L9 4H15L20 20ZM12 15L20 4M8 15H16",                                   // beat
            "M5 3L12 10L19 3M5 21L12 14L19 21",                                         // fold
            "M13 11A5 5 0 1 0 13 9L22 9V13H19V16H16V13H13Z",                            // key
            "M9 5L2 12L9 19M3 12H21",                                                   // back
        };
    static_assert(std::size(paths) == static_cast<size_t>(Glyph::count));
    juce::String xml =
        juce::String(
            R"(<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24"><path fill="none" stroke="#)") +
        ActiveTheme::getTextColour().toDisplayString(false) +
        R"(" stroke-width="1.9" stroke-linejoin="round" stroke-linecap="round" d=")" +
        paths[static_cast<size_t>(glyph)] + R"("/></svg>)";
    auto image = juce::Drawable::createFromImageData(xml.toRawUTF8(), xml.getNumBytesAsUTF8());
    if (image)
        image->setName(toggle ? "studio-switch" : "studio-action");
    return image;
}

class MenuStyle final : public ::magda::ruin::Controls, private juce::DeletedAtShutdown {
    inline static MenuStyle* instance = nullptr;

  public:
    static MenuStyle& get() {
        if (!instance)
            instance = new MenuStyle;
        return *instance;
    }
    ~MenuStyle() override {
        instance = nullptr;
    }
    juce::Font getPopupMenuFont() override {
        return FontManager::getInstance().getUIFont(14).boldened();
    }
    void getIdealPopupMenuItemSize(const juce::String& text, bool separator, int, int& width,
                                   int& height) override {
        width = separator ? 1
                          : juce::jmax(200, juce::GlyphArrangement::getStringWidthInt(
                                                getPopupMenuFont(), text) +
                                                106);
        height = separator ? 7 : 32;
    }
    void drawPopupMenuBackground(juce::Graphics& g, int w, int h) override {
        if (ruin::available())
            return Controls::drawPopupMenuBackground(g, w, h);
        g.fillAll(ActiveTheme::getPanelBackgroundColour());
        g.setColour(ActiveTheme::getBorderColour());
        g.drawRect(0, 0, w, h);
    }
    void drawPopupMenuSectionHeader(juce::Graphics& g, const juce::Rectangle<int>& bounds,
                                    const juce::String& text) override {
        g.setColour(ActiveTheme::getTextColour().withMultipliedAlpha(.7f));
        g.setFont(FontManager::getInstance().getUIFont(12).boldened());
        g.drawText(text.toUpperCase(), bounds.reduced(12, 0), juce::Justification::centredLeft);
    }
    void drawPopupMenuItem(juce::Graphics& g, const juce::Rectangle<int>& area, bool separator,
                           bool enabled, bool highlighted, bool ticked, bool submenu,
                           const juce::String& text, const juce::String& shortcut,
                           const juce::Drawable* image, const juce::Colour* colour) override {
        if (ruin::menu(g, area, separator, enabled, highlighted, ticked, submenu, text, shortcut,
                       image, colour))
            return;
        auto fg = colour ? *colour : ActiveTheme::getTextColour();
        auto accent = ActiveTheme::getAccentColour();
        if (separator) {
            g.setColour(fg.withAlpha(.13f));
            g.fillRect(area.getX() + 12, area.getCentreY(), area.getWidth() - 24, 1);
            return;
        }
        if (highlighted && enabled) {
            g.setColour(accent.withAlpha(.2f));
            g.fillRoundedRectangle(area.reduced(4, 1).toFloat(), 5);
        }
        float opacity = enabled ? 1.f : .42f;
        auto row = area.reduced(12, 0);
        auto symbol = row.removeFromLeft(19);
        if (image)
            image->drawWithin(g, symbol.toFloat().withSizeKeepingCentre(18, 18),
                              juce::RectanglePlacement::centred, opacity);
        row.removeFromLeft(10);
        fg = fg.withMultipliedAlpha(opacity);
        if (image && image->getName() == "studio-switch") {
            auto track = row.removeFromRight(34).toFloat().withSizeKeepingCentre(34, 19);
            g.setColour(ticked ? accent.withMultipliedAlpha(opacity)
                               : fg.withMultipliedAlpha(.25f));
            g.fillRoundedRectangle(track, 9.5f);
            g.setColour(ticked ? accent.contrasting().withAlpha(opacity) : fg);
            g.fillEllipse(track.getX() + (ticked ? 17.f : 2.f), track.getY() + 2, 15, 15);
            row.removeFromRight(10);
        } else if (submenu || ticked) {
            auto mark = row.removeFromRight(18).toFloat();
            juce::Path shape;
            if (submenu) {
                shape.startNewSubPath(0, 0);
                shape.lineTo(5, 5);
                shape.lineTo(0, 10);
                g.setColour(fg);
                g.strokePath(
                    shape, juce::PathStrokeType(1.8f),
                    shape.getTransformToScaleToFit(mark.withSizeKeepingCentre(6, 10), true));
            } else {
                g.setColour(fg);
                shape = getTickShape(16.f);
                g.fillPath(shape, shape.getTransformToScaleToFit(mark.withSizeKeepingCentre(16, 16),
                                                                 true));
            }
        }
        if (shortcut.isNotEmpty()) {
            auto font = FontManager::getInstance().getUIFont(13);
            g.setFont(font);
            g.setColour(fg.withMultipliedAlpha(.72f));
            g.drawText(
                shortcut,
                row.removeFromRight(juce::GlyphArrangement::getStringWidthInt(font, shortcut) + 3),
                juce::Justification::centredRight);
            row.removeFromRight(14);
        }
        g.setFont(getPopupMenuFont());
        g.setColour(fg);
        g.drawText(text, row, juce::Justification::centredLeft);
    }
};

struct Mark {
    Glyph glyph;
    bool toggle;
    Mark(Glyph g, bool sw = false) : glyph(g), toggle(sw) {}
};

template <typename Fn>
void style(juce::PopupMenu& menu, const Fn& resolve, std::initializer_list<Glyph> branches = {}) {
    menu.setLookAndFeel(&MenuStyle::get());
    juce::PopupMenu::MenuItemIterator it(menu);
    auto branch = branches.begin();
    while (it.next()) {
        auto& item = it.getItem();
        if (item.isSectionHeader || item.isSeparator || item.customComponent)
            continue;
        Mark mark = item.subMenu ? Mark(branch != branches.end() ? *branch++ : Glyph::folder)
                                 : Mark(resolve(item.itemID));
        if (item.subMenu)
            style(*item.subMenu, resolve);
        if (!item.image)
            item.image = icon(mark.glyph, mark.toggle);
        if (item.text.containsChar('\t')) {
            item.shortcutKeyDescription =
                item.text.fromFirstOccurrenceOf("\t", false, false).trim();
            item.text = item.text.upToFirstOccurrenceOf("\t", false, false).trimEnd();
        }
    }
}
}  // namespace magda::studio_icons

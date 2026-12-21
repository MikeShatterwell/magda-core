// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "../../themes/RuinPaint.hpp"
#include "PluginGalleryView.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>

#include "PluginBrowserOrder.hpp"
#include "SoundSearch.hpp"
#include "core/ChainWalk.hpp"
#include "core/TrackManager.hpp"
#include "ui/themes/ActiveTheme.hpp"
#include "ui/themes/FontManager.hpp"
#include "ui/themes/Ruin.hpp"
#include "ui/themes/SmallComboBoxLookAndFeel.hpp"
#include "ui/windows/PluginThumbnails.hpp"

namespace magda::daw::ui {

namespace {

using Section = PluginGalleryView::Section;
using G = studio_icons::Glyph;

constexpr int kGap = 12;
constexpr int kTextHeight = 46;
constexpr int kRailWidth = 196;
constexpr int kHeaderHeight = 50;
constexpr int kDetailHeight = 62;
constexpr int kRailRowHeight = 27;

juce::String keyOf(const PluginBrowserInfo& plugin) {
    return plugin.uniqueId.isNotEmpty() ? plugin.uniqueId : plugin.name;
}

/// What a card selection is remembered by across a rebuild of the list.
juce::String identityOf(const PluginGalleryItem& item) {
    return keyOf(item.plugin) + "|" + item.plugin.format + "|" + juce::String(item.deviceId);
}

Section kindOf(const PluginBrowserInfo& plugin) {
    const auto folder = categoryFolderFor(plugin);
    if (folder == "Instrument")
        return Section::Instruments;
    if (folder == "MIDI FX")
        return Section::MidiFx;
    if (folder == "Analyzer")
        return Section::Analyzers;
    if (folder == "Tools")
        return Section::Tools;
    return Section::AudioFx;
}

G glyphFor(Section section) {
    switch (section) {
        case Section::Favorites:
            return G::pin;
        case Section::Recent:
            return G::clock;
        case Section::InProject:
            return G::track;
        case Section::Instruments:
            return G::piano;
        case Section::AudioFx:
            return G::audio;
        case Section::MidiFx:
            return G::notes;
        case Section::Analyzers:
            return G::meter;
        case Section::Tools:
            return G::rack;
        case Section::Maker:
            return G::plugin;
        default:
            return G::grid;
    }
}

juce::String makerOf(const PluginBrowserInfo& plugin) {
    return plugin.manufacturer.trim().isEmpty() ? juce::String("Unknown")
                                                : plugin.manufacturer.trim();
}

juce::String monogram(const juce::String& name) {
    auto words = juce::StringArray::fromTokens(name, " -_.", "");
    words.removeEmptyStrings();
    juce::String letters;
    for (const auto& word : words)
        if (letters.length() < 2 && juce::CharacterFunctions::isLetterOrDigit(word[0]))
            letters << juce::String::charToString(word[0]).toUpperCase();
    if (letters.length() < 2 && words.size() == 1)
        letters = words[0].substring(0, 2);
    return letters;
}

juce::String badgeOf(const PluginBrowserInfo& plugin) {
    if (plugin.parentId.isNotEmpty())
        return "PRESET";
    return plugin.format == "Internal" ? juce::String("MAGDA") : plugin.format.toUpperCase();
}

juce::String kindLabel(const PluginBrowserInfo& plugin) {
    auto folder = categoryFolderFor(plugin);
    const auto sub = categorySubfolderFor(plugin);
    return sub.isNotEmpty() && sub != "Other" ? folder + " / " + sub : folder;
}

float hueOf(const PluginBrowserInfo& plugin) {
    const auto seed = plugin.isExternal ? makerOf(plugin) : effectiveSubcategoryForPlugin(plugin);
    return static_cast<float>(static_cast<juce::uint32>(seed.hashCode()) % 360u) / 360.0f;
}

/// Artwork for a plugin whose editor has not been photographed: a tinted plate with a motif
/// for its kind and the plugin's initials.
void paintGeneratedArt(juce::Graphics& g, juce::Rectangle<float> art,
                       const PluginBrowserInfo& plugin) {
    const float hue = hueOf(plugin);
    const auto top = juce::Colour::fromHSV(hue, 0.52f, 0.46f, 1.0f);
    const auto bottom = juce::Colour::fromHSV(hue + 0.06f, 0.62f, 0.17f, 1.0f);
    g.setGradientFill(juce::ColourGradient(top, art.getTopLeft(), bottom, art.getBottomRight(),
                                           false));
    g.fillRect(art);

    const auto seed = static_cast<juce::uint32>(plugin.name.hashCode());
    const float h = art.getHeight();
    g.setColour(juce::Colours::white.withAlpha(0.11f));
    switch (kindOf(plugin)) {
        case Section::Instruments: {
            const juce::Point<float> centre(art.getRight() - h * 0.28f, art.getCentreY());
            for (int i = 1; i <= 4; ++i) {
                const float r = h * 0.2f * static_cast<float>(i);
                g.drawEllipse(centre.x - r, centre.y - r, r * 2.0f, r * 2.0f, 1.4f);
            }
            break;
        }
        case Section::MidiFx: {
            const float step = h / 6.0f;
            for (int row = 1; row < 6; ++row)
                for (int col = 0; col * step < art.getWidth() * 0.5f; ++col)
                    if (((seed >> ((row * 5 + col) % 31)) & 1u) != 0)
                        ruin::fillRoundedRectangle(g, art.getRight() - step * (col + 1.2f),
                                               art.getY() + step * row - 3.0f, step * 0.8f, 6.0f,
                                               2.0f);
            break;
        }
        case Section::Analyzers: {
            const float bar = art.getWidth() * 0.5f / 12.0f;
            for (int i = 0; i < 12; ++i) {
                const float level = 0.2f + 0.6f * static_cast<float>((seed >> (i * 2)) & 3u) / 3.0f;
                g.fillRect(art.getCentreX() + bar * i + 1.0f, art.getBottom() - h * level,
                           bar - 2.0f, h * level);
            }
            break;
        }
        case Section::Tools: {
            for (int i = 0; i < 3; ++i)
                g.drawRoundedRectangle(art.getCentreX(), art.getY() + h * (0.16f + 0.25f * i),
                                       art.getWidth() * 0.44f, h * 0.18f, 3.0f, 1.4f);
            break;
        }
        default: {
            juce::Path wave;
            const float cycles = 1.5f + static_cast<float>(seed % 3u);
            for (int x = 0; x <= 48; ++x) {
                const float t = static_cast<float>(x) / 48.0f;
                const float y = art.getCentreY() +
                                std::sin(t * cycles * juce::MathConstants<float>::twoPi) * h *
                                    0.26f * (0.35f + t * 0.65f);
                const float px = art.getX() + art.getWidth() * (0.38f + 0.62f * t);
                x == 0 ? wave.startNewSubPath(px, y) : wave.lineTo(px, y);
            }
            g.strokePath(wave, juce::PathStrokeType(2.0f));
            break;
        }
    }

    g.setColour(juce::Colours::white.withAlpha(0.9f));
    g.setFont(FontManager::getInstance().getUIFontBold(h * 0.44f));
    ruin::drawText(g, monogram(plugin.name), art.reduced(h * 0.14f, h * 0.08f),
               juce::Justification::bottomLeft, false);
}

}  // namespace

//==============================================================================
class PluginGalleryView::Canvas final : public juce::Component, public juce::TooltipClient {
  public:
    explicit Canvas(PluginGalleryView& owner) : owner_(owner) {
        setWantsKeyboardFocus(true);
    }

    int columns() const {
        return juce::jmax(1, (getWidth() - kGap) / (cardWidth_ + kGap));
    }
    float cellWidth() const {
        const int n = columns();
        return static_cast<float>(getWidth() - kGap * (n + 1)) / static_cast<float>(n);
    }
    int artHeight() const {
        return juce::roundToInt(cellWidth() * 0.58f);
    }
    int cellHeight() const {
        return artHeight() + kTextHeight;
    }
    juce::Rectangle<int> cardBounds(int index) const {
        const int n = columns();
        const float w = cellWidth();
        return {kGap + juce::roundToInt((w + kGap) * static_cast<float>(index % n)),
                kGap + (cellHeight() + kGap) * (index / n), juce::roundToInt(w), cellHeight()};
    }
    int indexAt(juce::Point<int> position) const {
        const int count = static_cast<int>(owner_.shown_.size());
        const int row = (position.y - kGap) / (cellHeight() + kGap);
        for (int i = row * columns(); i < juce::jmin(count, (row + 1) * columns()); ++i)
            if (i >= 0 && cardBounds(i).contains(position))
                return i;
        return -1;
    }
    /// Sizes the canvas to hold every card at @p width.
    void layout(int width, int cardWidth) {
        cardWidth_ = cardWidth;
        // Keeping the height while the width is set leaves the viewport's scroll position alone.
        setSize(width, juce::jmax(1, getHeight()));
        const int count = static_cast<int>(owner_.shown_.size());
        const int rows = (count + columns() - 1) / columns();
        setSize(width, juce::jmax(1, kGap + rows * (cellHeight() + kGap)));
        repaint();
    }

    juce::Rectangle<int> starBounds(int index) const {
        return cardBounds(index).removeFromTop(30).removeFromRight(30);
    }
    juce::Rectangle<int> addBounds(int index) const {
        auto art = cardBounds(index).withHeight(artHeight());
        return art.removeFromBottom(30).removeFromLeft(64).translated(8, -6);
    }

    juce::String getTooltip() override {
        if (!juce::isPositiveAndBelow(hover_, static_cast<int>(owner_.shown_.size())))
            return {};
        const auto& item = owner_.shown_[static_cast<size_t>(hover_)];
        if (item.inProject())
            return item.plugin.name + " on " + item.trackName + "\nDouble-click to open it.";
        return item.plugin.name + "  " + makerOf(item.plugin) +
               "\nDouble-click to add, Shift+double-click for a new track, or drag to a track.";
    }

    void paint(juce::Graphics& g) override {
        const int count = static_cast<int>(owner_.shown_.size());
        if (count == 0) {
            g.setColour(ActiveTheme::getSecondaryTextColour());
            g.setFont(FontManager::getInstance().getUIFont(14.0f));
            ruin::drawFittedText(g, owner_.emptyMessage(), owner_.viewport_.getViewArea().reduced(30),
                             juce::Justification::centred, 3);
            return;
        }
        const auto clip = g.getClipBounds();
        const int first = juce::jmax(0, (clip.getY() - kGap) / (cellHeight() + kGap)) * columns();
        for (int i = first; i < count; ++i) {
            const auto bounds = cardBounds(i);
            if (bounds.getY() > clip.getBottom())
                break;
            if (bounds.intersects(clip))
                paintCard(g, i, bounds);
        }
    }

    void mouseMove(const juce::MouseEvent& e) override {
        setHover(indexAt(e.getPosition()));
    }
    void mouseExit(const juce::MouseEvent&) override {
        setHover(-1);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        grabKeyboardFocus();
        const int index = indexAt(e.getPosition());
        owner_.select(index);
        if (index < 0)
            return;
        const auto& item = owner_.shown_[static_cast<size_t>(index)];
        if (e.mods.isPopupMenu()) {
            if (!item.inProject() && owner_.host_.contextMenu)
                owner_.host_.contextMenu(item.plugin, e.getScreenPosition());
            return;
        }
        if (!item.inProject() && starBounds(index).contains(e.getPosition())) {
            if (owner_.host_.toggleFavorite)
                owner_.host_.toggleFavorite(PluginBrowserInfo(item.plugin));
            return;
        }
        if (!item.inProject() && addBounds(index).contains(e.getPosition()))
            owner_.activate(PluginGalleryItem(item), e.mods.isShiftDown());
    }
    void mouseDoubleClick(const juce::MouseEvent& e) override {
        const int index = indexAt(e.getPosition());
        if (index < 0 || e.mods.isPopupMenu() || starBounds(index).contains(e.getPosition()) ||
            addBounds(index).contains(e.getPosition()))
            return;
        owner_.activate(PluginGalleryItem(owner_.shown_[static_cast<size_t>(index)]),
                        e.mods.isShiftDown());
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        const int index = indexAt(e.getMouseDownPosition());
        if (index < 0 || e.getDistanceFromDragStart() < 8 || e.mods.isPopupMenu())
            return;
        const auto& item = owner_.shown_[static_cast<size_t>(index)];
        auto* container = juce::DragAndDropContainer::findParentDragContainerFor(this);
        if (item.inProject() || container == nullptr || container->isDragAndDropActive() ||
            !owner_.host_.dragDescription)
            return;
        container->startDragging(owner_.host_.dragDescription(item.plugin), this,
                                 juce::ScaledImage(createComponentSnapshot(cardBounds(index))),
                                 true);
    }

  private:
    void setHover(int index) {
        if (index == hover_)
            return;
        for (int i : {hover_, index})
            if (i >= 0)
                repaint(cardBounds(i).expanded(3));
        hover_ = index;
        setMouseCursor(index >= 0 ? juce::MouseCursor::PointingHandCursor
                                  : juce::MouseCursor::NormalCursor);
    }

    void paintCard(juce::Graphics& g, int index, juce::Rectangle<int> bounds) {
        const auto& item = owner_.shown_[static_cast<size_t>(index)];
        const auto& plugin = item.plugin;
        const bool selected = index == owner_.selected_;
        const bool hovered = index == hover_;
        const auto card = bounds.toFloat();
        auto& fonts = FontManager::getInstance();

        const auto surface = ActiveTheme::getColour(hovered ? ActiveTheme::SURFACE_HOVER
                                                           : ActiveTheme::SURFACE);
        if (!ruin::face(g, bounds, surface, ActiveTheme::getBorderColour(), 8)) {
            g.setColour(surface);
            ruin::fillRoundedRectangle(g, card, 8.0f);
        }

        const auto art = card.withHeight(static_cast<float>(artHeight()));
        {
            juce::Graphics::ScopedSaveState state(g);
            juce::Path top;
            top.addRoundedRectangle(art.getX(), art.getY(), art.getWidth(), art.getHeight(), 8.0f,
                                    8.0f, true, true, false, false);
            g.reduceClipRegion(top);
            const auto picture = plugin_thumbs::get(pictureName(plugin));
            if (picture.isValid()) {
                g.setColour(juce::Colours::black);
                g.fillRect(art);
                g.setOpacity(1.0f);
                // A wide strip, like a built-in device, is shown whole; an editor fills the card.
                const float shape = static_cast<float>(picture.getWidth()) /
                                    static_cast<float>(picture.getHeight()) * art.getHeight() /
                                    art.getWidth();
                g.drawImage(picture, art,
                            shape > 1.5f || shape < 0.6f
                                ? juce::RectanglePlacement::centred
                                : juce::RectanglePlacement::centred |
                                      juce::RectanglePlacement::fillDestination);
            } else {
                paintGeneratedArt(g, art, plugin);
            }
            if (item.inProject()) {
                g.setColour(item.trackColour);
                g.fillRect(art.withTop(art.getBottom() - 4.0f));
            }
        }

        const auto badge = badgeOf(plugin);
        const auto badgeFont = fonts.getUIFontBold(9.5f);
        const float badgeWidth =
            static_cast<float>(juce::GlyphArrangement::getStringWidthInt(badgeFont, badge)) + 12.0f;
        const juce::Rectangle<float> pill(art.getRight() - badgeWidth - 7.0f,
                                          art.getBottom() - 25.0f, badgeWidth, 17.0f);
        g.setColour(juce::Colours::black.withAlpha(0.62f));
        ruin::fillRoundedRectangle(g, pill, 8.5f);
        g.setColour(juce::Colours::white.withAlpha(0.9f));
        g.setFont(badgeFont);
        ruin::drawText(g, badge, pill, juce::Justification::centred, false);

        if (auto* icon = owner_.glyph(glyphFor(kindOf(plugin)))) {
            const juce::Rectangle<float> chip(art.getX() + 7.0f, art.getY() + 7.0f, 22.0f, 22.0f);
            g.setColour(ActiveTheme::getPanelBackgroundColour().withAlpha(0.82f));
            ruin::fillRoundedRectangle(g, chip, 5.0f);
            icon->drawWithin(g, chip.reduced(4.0f), juce::RectanglePlacement::centred, 1.0f);
        }

        if (!item.inProject() && (plugin.isFavorite || hovered)) {
            const auto star = starBounds(index).toFloat().reduced(4.0f);
            g.setColour(juce::Colours::black.withAlpha(0.5f));
            g.fillEllipse(star);
            g.setColour(plugin.isFavorite ? juce::Colours::gold
                                          : juce::Colours::white.withAlpha(0.8f));
            g.setFont(fonts.getUIFont(13.0f));
            ruin::drawText(g, juce::String::charToString(plugin.isFavorite ? 0x2605 : 0x2606), star,
                       juce::Justification::centred, false);
        }
        if (!item.inProject() && hovered) {
            const auto add = addBounds(index).toFloat();
            g.setColour(ActiveTheme::getColour(ActiveTheme::ACCENT_PRIMARY));
            ruin::fillRoundedRectangle(g, add, 12.0f);
            g.setColour(juce::Colours::black);
            g.setFont(fonts.getUIFontBold(11.5f));
            ruin::drawText(g, "+ Add", add, juce::Justification::centred, false);
        }

        auto text = bounds.withTrimmedTop(artHeight()).reduced(9, 5);
        const auto maker = item.inProject() ? item.trackName : makerOf(plugin);
        const auto ink = item.inProject() ? item.trackColour.brighter(0.4f)
                                          : ActiveTheme::getSecondaryTextColour();
        if (!ruin::pair(g, text, plugin.name, maker, ink)) {
            g.setColour(ActiveTheme::getTextColour());
            g.setFont(fonts.getUIFontBold(13.0f));
            ruin::drawFittedText(g, plugin.name, text.removeFromTop(19), juce::Justification::centredLeft,
                             1, 0.8f);
            g.setColour(ink);
            g.setFont(fonts.getUIFont(11.5f));
            ruin::drawText(g, maker, text.removeFromTop(16), juce::Justification::centredLeft, true);
        }

        if (selected || hovered) {
            g.setColour(ActiveTheme::getColour(ActiveTheme::ACCENT_PRIMARY)
                            .withAlpha(selected ? 1.0f : 0.45f));
            g.drawRoundedRectangle(card.reduced(0.75f), 8.0f, selected ? 2.0f : 1.2f);
        }
    }

    PluginGalleryView& owner_;
    int cardWidth_ = 176;
    int hover_ = -1;
};

//==============================================================================
PluginGalleryView::PluginGalleryView(Host host) : host_(std::move(host)) {
    canvas_ = std::make_unique<Canvas>(*this);
    viewport_.setViewedComponent(canvas_.get(), false);
    viewport_.setScrollBarsShown(true, false);
    viewport_.setScrollBarThickness(11);
    addAndMakeVisible(viewport_);

    search_.setTooltip("Search by name, maker or type. Arrows select, Enter adds, "
                       "Shift+Enter creates a track.");
    search_.onTextChange = [this] {
        search_.refreshClearButton();
        refilter();
    };
    search_.onResultKey = [this](const juce::KeyPress& key) {
        const auto code = key.getKeyCode();
        return (code == juce::KeyPress::upKey || code == juce::KeyPress::downKey ||
                code == juce::KeyPress::returnKey) &&
               keyPressed(key);
    };
    addAndMakeVisible(search_);

    capture_.setTooltip("Open every plugin once and photograph its interface for its card. "
                        "Takes a few minutes; click again to stop.");
    capture_.onClick = [this] {
        if (host_.captureScreenshots)
            host_.captureScreenshots();
    };
    addAndMakeVisible(capture_);
    large_.setTooltip("Open the plugin gallery in its own large window");
    large_.onClick = [this] {
        if (host_.openLarge)
            host_.openLarge();
    };
    addChildComponent(large_);
    sections_.setLookAndFeel(&SmallComboBoxLookAndFeel::getInstance());
    sections_.onChange = [this] { railList_.selectRow(sections_.getSelectedId() - 1, true, true); };
    addChildComponent(sections_);
    refreshCaptureButton();

    sort_.addItem("Sort by name", 1);
    sort_.addItem("Sort by maker", 2);
    sort_.addItem("Favorites first", 3);
    sort_.setSelectedId(1, juce::dontSendNotification);
    sort_.setLookAndFeel(&SmallComboBoxLookAndFeel::getInstance());
    sort_.onChange = [this] { refilter(); };
    addAndMakeVisible(sort_);

    size_.setSliderStyle(juce::Slider::LinearHorizontal);
    size_.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
    size_.setRange(132.0, 300.0, 1.0);
    size_.setValue(176.0, juce::dontSendNotification);
    size_.setTooltip("Card size");
    size_.setWantsKeyboardFocus(false);
    size_.onValueChange = [this] { resized(); };
    addAndMakeVisible(size_);

    railList_.setModel(this);
    railList_.setRowHeight(kRailRowHeight);
    railList_.setWantsKeyboardFocus(false);
    addAndMakeVisible(railList_);

    for (auto* button : {&add_, &addNew_, &favorite_}) {
        button->setWantsKeyboardFocus(false);
        button->setMouseCursor(juce::MouseCursor::PointingHandCursor);
        addAndMakeVisible(button);
    }
    add_.onClick = [this] {
        if (auto* item = selectedItem())
            activate(PluginGalleryItem(*item), false);
    };
    addNew_.setTooltip("Create a track and load the plugin on it   Shift+Enter");
    addNew_.onClick = [this] {
        if (auto* item = selectedItem())
            activate(PluginGalleryItem(*item), true);
    };
    favorite_.setTooltip("Keep this plugin under Favorites");
    favorite_.onClick = [this] {
        if (auto* item = selectedItem(); item && host_.toggleFavorite)
            host_.toggleFavorite(PluginBrowserInfo(item->plugin));
    };

    setWantsKeyboardFocus(true);
    plugin_thumbs::changes().addChangeListener(this);
    lookAndFeelChanged();
    rebuildRail();
    refilter();
    startTimerHz(1);  // follows the project's devices and the selected track
}

PluginGalleryView::~PluginGalleryView() {
    plugin_thumbs::changes().removeChangeListener(this);
    sort_.setLookAndFeel(nullptr);
    sections_.setLookAndFeel(nullptr);
    railList_.setModel(nullptr);
}

void PluginGalleryView::lookAndFeelChanged() {
    glyphs_.clear();
    const auto surface = ActiveTheme::getColour(ActiveTheme::SURFACE);
    sort_.setColour(juce::ComboBox::backgroundColourId, surface);
    sort_.setColour(juce::ComboBox::textColourId, ActiveTheme::getTextColour());
    sort_.setColour(juce::ComboBox::outlineColourId, ActiveTheme::getBorderColour());
    railList_.setColour(juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    size_.setColour(juce::Slider::trackColourId,
                    ActiveTheme::getColour(ActiveTheme::ACCENT_PRIMARY));
    size_.setColour(juce::Slider::backgroundColourId, surface);
    size_.setColour(juce::Slider::thumbColourId, ActiveTheme::getTextColour());
    for (auto* button : {&addNew_, &favorite_}) {
        button->setColour(juce::TextButton::buttonColourId, surface);
        button->setColour(juce::TextButton::textColourOffId, ActiveTheme::getTextColour());
    }
    add_.setColour(juce::TextButton::buttonColourId,
                   ActiveTheme::getColour(ActiveTheme::ACCENT_PRIMARY));
    add_.setColour(juce::TextButton::textColourOffId, juce::Colours::black);
    repaint();
}

juce::Drawable* PluginGalleryView::glyph(G which) {
    auto& slot = glyphs_[which];
    if (slot == nullptr) {
        slot = studio_icons::icon(which);
    }
    return slot.get();
}

void PluginGalleryView::setPlugins(std::vector<PluginBrowserInfo> plugins,
                                   juce::StringArray recentKeys) {
    plugins_ = std::move(plugins);
    recentKeys_ = std::move(recentKeys);
    refreshProjectItems();
    rebuildRail();
    refilter();
}

void PluginGalleryView::focusSearch() {
    search_.grabKeyboardFocus();
    search_.selectAll();
}

void PluginGalleryView::selectSection(Section section, const juce::String& maker) {
    const auto row = std::ranges::find_if(rail_, [&](const RailRow& entry) {
        return entry.section == section && section != Section::Header &&
               (section != Section::Maker || entry.label == maker);
    });
    if (row == rail_.end())
        return;
    section_ = section;
    maker_ = section == Section::Maker ? maker : juce::String();
    railList_.selectRow(static_cast<int>(row - rail_.begin()), true, true);
    viewport_.setViewPosition(0, 0);
    refilter();
}

void PluginGalleryView::timerCallback() {
    if (!isShowing())
        return;
    const auto before = projectFingerprint_;
    refreshProjectItems();
    if (before != projectFingerprint_) {
        rebuildRail();
        if (section_ == Section::InProject)
            refilter();
    }
    refreshDetail();
}

void PluginGalleryView::changeListenerCallback(juce::ChangeBroadcaster*) {
    canvas_->repaint();
    refreshCaptureButton();
}

void PluginGalleryView::refreshCaptureButton() {
    const auto& run = plugin_thumbs::progress();
    capture_.setButtonText(run.running ? "Stop  " + juce::String(run.done) + " / " +
                                             juce::String(run.total)
                                       : juce::String("Take screenshots"));
}

void PluginGalleryView::refreshProjectItems() {
    projectItems_.clear();
    juce::String fingerprint;
    TrackManager::getInstance().forEachTrackIncludingMaster([&](const TrackInfo& track) {
        chain_walk::forEachDevice(
            track.chain.fxChainElements, ChainNodePath::trackLevel(track.id),
            chain_walk::Pads::Enter, [&](const DeviceInfo& device, const ChainNodePath&) {
                PluginGalleryItem item;
                item.plugin.name = device.name;
                item.plugin.manufacturer = device.manufacturer;
                item.plugin.isExternal = device.hasEditorWindow();
                item.plugin.format = item.plugin.isExternal ? juce::String("Plugin") : "Internal";
                item.plugin.category = device.isInstrument ? "Instrument" : "Effect";
                item.plugin.subcategory = device.deviceType == DeviceType::MIDI       ? "MIDI"
                                          : device.deviceType == DeviceType::Analysis ? "Analysis"
                                                                                      : "";
                item.plugin.uniqueId = device.uniqueId.isNotEmpty() ? device.uniqueId
                                                                    : device.pluginId;
                item.trackId = track.id;
                item.deviceId = device.id;
                item.trackName = track.name;
                item.trackColour = track.colour;
                fingerprint << device.id << ':' << device.name << '@' << track.name << ';';
                projectItems_.push_back(std::move(item));
                return true;
            });
    });
    projectFingerprint_ = fingerprint;
}

void PluginGalleryView::rebuildRail() {
    std::map<Section, int> counts;
    std::map<juce::String, int, std::function<bool(const juce::String&, const juce::String&)>>
        makers([](const auto& a, const auto& b) { return compareBrowserNames(a, b) < 0; });
    for (const auto& plugin : plugins_) {
        ++counts[kindOf(plugin)];
        if (plugin.isFavorite)
            ++counts[Section::Favorites];
        if (recentKeys_.contains(keyOf(plugin)))
            ++counts[Section::Recent];
        if (plugin.isExternal)
            ++makers[makerOf(plugin)];
    }

    rail_.clear();
    rail_.push_back({Section::Header, "LIBRARY", 0});
    rail_.push_back({Section::All, "Everything", static_cast<int>(plugins_.size())});
    rail_.push_back({Section::Favorites, "Favorites", counts[Section::Favorites]});
    rail_.push_back({Section::Recent, "Recently used", counts[Section::Recent]});
    rail_.push_back({Section::InProject, "In this project",
                     static_cast<int>(projectItems_.size())});
    rail_.push_back({Section::Header, "TYPE", 0});
    rail_.push_back({Section::Instruments, "Instruments", counts[Section::Instruments]});
    rail_.push_back({Section::AudioFx, "Audio effects", counts[Section::AudioFx]});
    rail_.push_back({Section::MidiFx, "MIDI effects", counts[Section::MidiFx]});
    rail_.push_back({Section::Analyzers, "Analyzers", counts[Section::Analyzers]});
    rail_.push_back({Section::Tools, "Racks and presets", counts[Section::Tools]});
    if (!makers.empty())
        rail_.push_back({Section::Header, "MAKERS", 0});
    for (const auto& [maker, count] : makers)
        rail_.push_back({Section::Maker, maker, count});

    railList_.updateContent();
    int current = 1;
    for (int row = 0; row < static_cast<int>(rail_.size()); ++row) {
        const auto& entry = rail_[static_cast<size_t>(row)];
        if (entry.section == section_ && (section_ != Section::Maker || entry.label == maker_))
            current = row;
    }
    if (rail_[static_cast<size_t>(current)].section != section_) {
        section_ = Section::All;
        maker_.clear();
    }
    railList_.selectRow(current, true, true);
    railList_.repaint();

    sections_.clear(juce::dontSendNotification);
    for (int row = 0; row < static_cast<int>(rail_.size()); ++row) {
        const auto& entry = rail_[static_cast<size_t>(row)];
        if (entry.section == Section::Header)
            sections_.addSectionHeading(entry.label);
        else
            sections_.addItem(entry.label + "  (" + juce::String(entry.count) + ")", row + 1);
    }
    sections_.setSelectedId(current + 1, juce::dontSendNotification);
}

bool PluginGalleryView::matchesSection(const PluginBrowserInfo& plugin) const {
    switch (section_) {
        case Section::All:
            return true;
        case Section::Favorites:
            return plugin.isFavorite;
        case Section::Recent:
            return recentKeys_.contains(keyOf(plugin));
        case Section::Maker:
            return plugin.isExternal && makerOf(plugin) == maker_;
        case Section::Header:
        case Section::InProject:
            return false;
        default:
            return kindOf(plugin) == section_;
    }
}

void PluginGalleryView::refilter() {
    const auto keep = juce::isPositiveAndBelow(selected_, static_cast<int>(shown_.size()))
                          ? identityOf(shown_[static_cast<size_t>(selected_)])
                          : juce::String();
    const auto term = search_.getText().trim();
    const SoundSearch query(term);
    const auto wanted = [&](const PluginGalleryItem& item) {
        if (term.isEmpty())
            return true;
        const auto& plugin = item.plugin;
        return query.matches(juce::StringArray{plugin.name, plugin.manufacturer, plugin.format,
                                               plugin.category, plugin.subcategory, plugin.alias,
                                               plugin.searchKeywords, item.trackName,
                                               effectiveCategoryForPlugin(plugin),
                                               effectiveSubcategoryForPlugin(plugin)}
                                 .joinIntoString(" "));
    };

    shown_.clear();
    if (section_ == Section::InProject) {
        std::ranges::copy_if(projectItems_, std::back_inserter(shown_), wanted);
    } else {
        for (const auto& plugin : plugins_) {
            PluginGalleryItem item{plugin, INVALID_TRACK_ID, INVALID_DEVICE_ID, {}, {}};
            if (matchesSection(plugin) && wanted(item))
                shown_.push_back(std::move(item));
        }
        if (section_ == Section::Recent) {
            std::ranges::stable_sort(shown_, {}, [this](const PluginGalleryItem& item) {
                return recentKeys_.indexOf(keyOf(item.plugin));
            });
        } else if (sort_.getSelectedId() == 2) {
            std::ranges::stable_sort(shown_, [](const auto& a, const auto& b) {
                return compareBrowserNames(makerOf(a.plugin), makerOf(b.plugin)) < 0;
            });
        } else if (sort_.getSelectedId() == 3) {
            std::ranges::stable_sort(shown_, [](const auto& a, const auto& b) {
                return a.plugin.isFavorite && !b.plugin.isFavorite;
            });
        }
    }

    selected_ = -1;
    for (int i = 0; keep.isNotEmpty() && i < static_cast<int>(shown_.size()); ++i)
        if (identityOf(shown_[static_cast<size_t>(i)]) == keep)
            selected_ = i;
    if (selected_ < 0 && term.isNotEmpty() && !shown_.empty())
        selected_ = 0;
    resized();
    refreshDetail();
}

juce::String PluginGalleryView::emptyMessage() const {
    if (search_.getText().trim().isNotEmpty())
        return "Nothing here matches \"" + search_.getText().trim() +
               "\".\nTry Everything in the list on the left.";
    switch (section_) {
        case Section::Favorites:
            return "No favorites yet.\nClick the star on a card to keep it here.";
        case Section::Recent:
            return "Plugins you load show up here.";
        case Section::InProject:
            return "This project has no devices yet.\nAdd an instrument to a track to see it here.";
        default:
            return "No plugins found.\nScan for plugins in Settings > Plugins.";
    }
}

const PluginGalleryItem* PluginGalleryView::selectedItem() const {
    return juce::isPositiveAndBelow(selected_, static_cast<int>(shown_.size()))
               ? &shown_[static_cast<size_t>(selected_)]
               : nullptr;
}

void PluginGalleryView::select(int index) {
    if (index == selected_)
        return;
    selected_ = index;
    canvas_->repaint();
    if (index >= 0) {
        const auto card = canvas_->cardBounds(index);
        const auto view = viewport_.getViewArea();
        if (card.getY() < view.getY())
            viewport_.setViewPosition(0, card.getY() - kGap);
        else if (card.getBottom() > view.getBottom())
            viewport_.setViewPosition(0, card.getBottom() + kGap - view.getHeight());
    }
    refreshDetail();
}

void PluginGalleryView::activate(const PluginGalleryItem& item, bool newTrack) {
    if (item.inProject()) {
        if (host_.openDevice)
            host_.openDevice(item);
    } else if (host_.load) {
        host_.load(item.plugin, newTrack);
    }
}

void PluginGalleryView::refreshDetail() {
    const auto* item = selectedItem();
    const bool loadable = item != nullptr && !item->inProject();
    juce::String title, meta, action = "Add to track";
    if (item == nullptr) {
        title = juce::String(static_cast<int>(shown_.size())) +
                (shown_.size() == 1 ? " plugin" : " plugins");
        meta = "Double-click a card to add it to the selected track, or drag it onto any track.";
    } else if (item->inProject()) {
        title = item->plugin.name;
        meta = "On " + item->trackName + "   " + makerOf(item->plugin);
        action = item->plugin.isExternal ? "Open plugin" : "Show on track";
    } else {
        const auto& plugin = item->plugin;
        title = plugin.name;
        meta = makerOf(plugin) + "   " + kindLabel(plugin) + "   " + badgeOf(plugin);
        if (plugin.alias.isNotEmpty())
            meta << "   @" << plugin.alias;
        auto& tracks = TrackManager::getInstance();
        const auto* track = tracks.getTrack(tracks.getSelectedTrack());
        action = track != nullptr ? "Add to " + track->name : juce::String("Add to new track");
    }
    add_.setButtonText(action);
    add_.setEnabled(item != nullptr);
    addNew_.setVisible(loadable);
    favorite_.setVisible(loadable);
    if (loadable)
        favorite_.setButtonText(juce::String::charToString(item->plugin.isFavorite ? 0x2605
                                                                                  : 0x2606));
    if (title != detailTitle_ || meta != detailMeta_) {
        detailTitle_ = title;
        detailMeta_ = meta;
        repaint(detail_);
    }
}

bool PluginGalleryView::keyPressed(const juce::KeyPress& key) {
    if (search_.handleFocusShortcut(key))
        return true;
    const int count = static_cast<int>(shown_.size());
    const int code = key.getKeyCode();
    if (code == juce::KeyPress::returnKey) {
        if (auto* item = selectedItem())
            activate(PluginGalleryItem(*item), key.getModifiers().isShiftDown());
        return true;
    }
    int step = 0;
    if (code == juce::KeyPress::leftKey)
        step = -1;
    else if (code == juce::KeyPress::rightKey)
        step = 1;
    else if (code == juce::KeyPress::upKey)
        step = -canvas_->columns();
    else if (code == juce::KeyPress::downKey)
        step = canvas_->columns();
    if (step == 0 || count == 0)
        return false;
    select(selected_ < 0 ? 0 : juce::jlimit(0, count - 1, selected_ + step));
    return true;
}

int PluginGalleryView::getNumRows() {
    return static_cast<int>(rail_.size());
}

void PluginGalleryView::paintListBoxItem(int row, juce::Graphics& g, int width, int height,
                                         bool selected) {
    if (!juce::isPositiveAndBelow(row, static_cast<int>(rail_.size())))
        return;
    const auto& entry = rail_[static_cast<size_t>(row)];
    auto area = juce::Rectangle<int>(0, 0, width, height).reduced(6, 1);
    auto& fonts = FontManager::getInstance();
    if (entry.section == Section::Header) {
        g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_DIM));
        g.setFont(fonts.getUIFontBold(10.5f));
        ruin::drawText(g, entry.label, area.reduced(6, 0), juce::Justification::bottomLeft, false);
        return;
    }
    if (selected) {
        g.setColour(ActiveTheme::getColour(ActiveTheme::ACCENT_PRIMARY).withAlpha(0.24f));
        ruin::fillRoundedRectangle(g, area.toFloat(), 6.0f);
    }
    area = area.reduced(6, 0);
    const auto iconArea = area.removeFromLeft(18).toFloat().withSizeKeepingCentre(14.0f, 14.0f);
    if (entry.section == Section::Favorites) {
        g.setColour(juce::Colours::gold);
        g.setFont(fonts.getUIFont(13.0f));
        ruin::drawText(g, juce::String::charToString(0x2605), iconArea.expanded(2.0f),
                   juce::Justification::centred, false);
    } else if (auto* icon = glyph(glyphFor(entry.section))) {
        icon->drawWithin(g, iconArea, juce::RectanglePlacement::centred,
                         entry.section == Section::Maker ? 0.4f : 0.85f);
    }
    area.removeFromLeft(6);
    if (ruin::row(g, area, entry.label, juce::String(entry.count), selected))
        return;
    g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_DIM));
    g.setFont(fonts.getUIFont(11.0f));
    ruin::drawText(g, juce::String(entry.count), area.removeFromRight(34),
               juce::Justification::centredRight, false);
    g.setColour(selected ? ActiveTheme::getTextColour() : ActiveTheme::getSecondaryTextColour());
    g.setFont(selected ? fonts.getUIFontBold(12.5f) : fonts.getUIFont(12.5f));
    ruin::drawText(g, entry.label, area, juce::Justification::centredLeft, true);
}

void PluginGalleryView::selectedRowsChanged(int lastRowSelected) {
    if (!juce::isPositiveAndBelow(lastRowSelected, static_cast<int>(rail_.size())))
        return;
    const auto& entry = rail_[static_cast<size_t>(lastRowSelected)];
    if (entry.section == Section::Header) {
        rebuildRail();
        return;
    }
    if (entry.section == section_ && entry.label == (section_ == Section::Maker ? maker_
                                                                               : entry.label))
        return;
    section_ = entry.section;
    maker_ = section_ == Section::Maker ? entry.label : juce::String();
    viewport_.setViewPosition(0, 0);
    refilter();
}

void PluginGalleryView::paint(juce::Graphics& g) {
    ruin::fillAll(g, ActiveTheme::getColour(ActiveTheme::BACKGROUND));
    const auto panel = ActiveTheme::getPanelBackgroundColour();
    g.setColour(panel);
    g.fillRect(header_);
    g.fillRect(detail_);
    g.fillRect(railList_.getBounds().expanded(0, 4));
    g.setColour(ActiveTheme::getBorderColour());
    g.fillRect(header_.withTop(header_.getBottom() - 1));
    g.fillRect(detail_.withHeight(1));
    g.fillRect(railList_.getRight(), header_.getBottom(), 1, detail_.getY() - header_.getBottom());

    auto text = detailText_;
    if (ruin::pair(g, text, detailTitle_, detailMeta_, ActiveTheme::getSecondaryTextColour()))
        return;
    g.setColour(ActiveTheme::getTextColour());
    g.setFont(FontManager::getInstance().getUIFontBold(15.0f));
    ruin::drawText(g, detailTitle_, text.removeFromTop(text.getHeight() / 2 + 2),
               juce::Justification::bottomLeft, true);
    g.setColour(ActiveTheme::getSecondaryTextColour());
    g.setFont(FontManager::getInstance().getUIFont(12.0f));
    ruin::drawText(g, detailMeta_, text, juce::Justification::topLeft, true);
}

void PluginGalleryView::resized() {
    auto area = getLocalBounds();
    header_ = area.removeFromTop(kHeaderHeight);
    const bool stacked = getWidth() < 460;
    detail_ = area.removeFromBottom(stacked ? 96 : kDetailHeight);

    auto top = header_.reduced(12, 9);
    const bool roomy = top.getWidth() >= 560;
    size_.setVisible(roomy);
    if (roomy)
        size_.setBounds(top.removeFromRight(110).reduced(4, 6));
    const bool rail = area.getWidth() >= 520;
    large_.setVisible(host_.openLarge != nullptr);
    if (large_.isVisible())
        large_.setBounds(top.removeFromRight(76).reduced(4, 3));
    sort_.setVisible(rail);
    sections_.setVisible(!rail);
    (rail ? sort_ : sections_)
        .setBounds(top.removeFromRight(juce::jmin(150, top.getWidth() / 3)).reduced(4, 1));
    capture_.setVisible(roomy && host_.captureScreenshots != nullptr);
    if (capture_.isVisible())
        capture_.setBounds(top.removeFromRight(140).reduced(4, 3));
    search_.setBounds(top.withSizeKeepingCentre(top.getWidth(), SearchTextEditor::kHeight));

    auto bottom = detail_.reduced(12, stacked ? 8 : 13);
    if (stacked)
        detailText_ = bottom.removeFromTop(44);
    const int actionWidth = stacked ? juce::jmax(0, bottom.getWidth() - 136)
                                    : juce::jlimit(120, 230, bottom.getWidth() / 3);
    add_.setBounds(bottom.removeFromRight(actionWidth));
    bottom.removeFromRight(8);
    addNew_.setBounds(bottom.removeFromRight(stacked ? 84 : 96));
    bottom.removeFromRight(8);
    favorite_.setBounds(bottom.removeFromRight(36));
    bottom.removeFromRight(10);
    if (!stacked)
        detailText_ = detail_.reduced(14, 8).withRight(bottom.getRight());

    railList_.setVisible(rail);
    if (rail) {
        railList_.setBounds(area.removeFromLeft(kRailWidth).reduced(0, 4));
        area.removeFromLeft(1);
    }
    viewport_.setBounds(area);
    canvas_->layout(juce::jmax(40, area.getWidth() - viewport_.getScrollBarThickness()),
                    juce::roundToInt(size_.getValue()));
}

}  // namespace magda::daw::ui

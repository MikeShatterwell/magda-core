// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <map>
#include <memory>
#include <vector>

#include "PluginBrowserContent.hpp"
#include "SearchTextEditor.hpp"
#include "core/TypeIds.hpp"
#include "ui/themes/StudioIcons.hpp"

namespace magda::daw::ui {

/// One card: a plugin that can be loaded, or a device already on a track.
struct PluginGalleryItem {
    PluginBrowserInfo plugin;
    magda::TrackId trackId = magda::INVALID_TRACK_ID;
    magda::DeviceId deviceId = magda::INVALID_DEVICE_ID;
    juce::String trackName;
    juce::Colour trackColour;

    bool inProject() const {
        return deviceId != magda::INVALID_DEVICE_ID;
    }
};

/**
 * @brief The plugin browser as a wall of cards, with a category rail and a detail bar.
 *
 * A card shows the plugin's own editor once it has been opened (see plugin_thumbs), and
 * generated artwork until then. The view filters and draws; loading, favourites and the
 * context menu stay with whoever owns the plugin list.
 */
class PluginGalleryView : public juce::Component,
                          private juce::ListBoxModel,
                          private juce::ChangeListener,
                          private juce::Timer {
  public:
    /// The name a plugin's picture is stored under; built-in devices are kept apart from plugins.
    static juce::String pictureName(const PluginBrowserInfo& plugin) {
        return plugin.isExternal ? plugin.name : "magda " + plugin.name;
    }

    struct Host {
        std::function<void(const PluginBrowserInfo&, bool newTrack)> load;
        std::function<void(const PluginBrowserInfo&)> toggleFavorite;
        std::function<void(const PluginBrowserInfo&, juce::Point<int> screenPosition)> contextMenu;
        std::function<juce::var(const PluginBrowserInfo&)> dragDescription;
        std::function<void(const PluginGalleryItem&)> openDevice;
        std::function<void()> openLarge;  ///< set where the view sits in a panel, not a window
        std::function<void()> captureScreenshots;  ///< starts or stops photographing every plugin
    };

    enum class Section {
        Header,
        All,
        Favorites,
        Recent,
        InProject,
        Instruments,
        AudioFx,
        MidiFx,
        Analyzers,
        Tools,
        Maker
    };

    explicit PluginGalleryView(Host host);
    ~PluginGalleryView() override;

    /// @p recentKeys holds the keys of recently loaded plugins, newest first.
    void setPlugins(std::vector<PluginBrowserInfo> plugins, juce::StringArray recentKeys);
    void focusSearch();

    /// The cards the current section and search leave, in display order.
    const std::vector<PluginGalleryItem>& visibleItems() const {
        return shown_;
    }
    void selectSection(Section section, const juce::String& maker = {});

    void paint(juce::Graphics& g) override;
    void resized() override;
    void lookAndFeelChanged() override;
    bool keyPressed(const juce::KeyPress& key) override;

  private:
    class Canvas;
    struct RailRow {
        Section section = Section::Header;
        juce::String label;
        int count = 0;
    };

    int getNumRows() override;
    void paintListBoxItem(int row, juce::Graphics& g, int width, int height,
                          bool selected) override;
    void selectedRowsChanged(int lastRowSelected) override;
    void changeListenerCallback(juce::ChangeBroadcaster* source) override;
    void timerCallback() override;

    void rebuildRail();
    void refilter();
    void refreshDetail();
    void refreshCaptureButton();
    void refreshProjectItems();
    bool matchesSection(const PluginBrowserInfo& plugin) const;
    const PluginGalleryItem* selectedItem() const;
    void activate(const PluginGalleryItem& item, bool newTrack);
    void select(int index);
    juce::String emptyMessage() const;
    juce::Drawable* glyph(studio_icons::Glyph glyph);

    Host host_;
    std::vector<PluginBrowserInfo> plugins_;
    juce::StringArray recentKeys_;
    std::vector<PluginGalleryItem> projectItems_;
    juce::String projectFingerprint_;
    std::vector<PluginGalleryItem> shown_;
    int selected_ = -1;

    std::vector<RailRow> rail_;
    Section section_ = Section::All;
    juce::String maker_;

    SearchTextEditor search_{"Search instruments and effects"};
    juce::ComboBox sort_;
    juce::Slider size_;
    juce::ListBox railList_;
    juce::Viewport viewport_;
    std::unique_ptr<Canvas> canvas_;
    juce::TextButton add_{"Add to track"}, addNew_{"New track"}, favorite_, capture_, large_{"Expand"};
    juce::ComboBox sections_;  ///< stands in for the rail where there is no room for it
    juce::Rectangle<int> header_, detail_, detailText_;
    juce::String detailTitle_, detailMeta_;
    std::map<studio_icons::Glyph, std::unique_ptr<juce::Drawable>> glyphs_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginGalleryView)
};

}  // namespace magda::daw::ui

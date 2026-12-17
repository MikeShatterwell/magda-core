// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include <juce_gui_basics/juce_gui_basics.h>

#include "panels/content/PluginGalleryView.hpp"

class PluginGalleryTest final : public juce::UnitTest {
  public:
    PluginGalleryTest() : juce::UnitTest("Plugin Gallery Tests", "magda") {}

    void runTest() override {
        using namespace magda::daw::ui;
        using Section = PluginGalleryView::Section;

        const auto external = [](const char* name, const char* maker, bool instrument) {
            PluginBrowserInfo info;
            info.name = name;
            info.manufacturer = maker;
            info.category = instrument ? "Instrument" : "Effect";
            info.subcategory = instrument ? "Synth" : "Dynamics";
            info.format = "VST3";
            info.isExternal = true;
            info.uniqueId = juce::String("VST3-") + name;
            return info;
        };
        std::vector<PluginBrowserInfo> plugins{
            external("Alpha Keys", "Acme", true), external("Beta Comp", "Acme", false),
            external("Gamma Verb", "Zenith", false), external("Delta Synth", "MAGDA", true)};
        plugins[2].isFavorite = true;
        plugins[3].isExternal = false;
        plugins[3].format = "Internal";

        juce::StringArray loaded, starred;
        PluginGalleryView view({[&](const PluginBrowserInfo& plugin, bool newTrack) {
                                    loaded.add(plugin.name + (newTrack ? "+" : ""));
                                },
                                [&](const PluginBrowserInfo& plugin) { starred.add(plugin.name); },
                                {},
                                {},
                                {}});
        view.setSize(900, 600);
        view.setPlugins(plugins, {"VST3-Beta Comp", "VST3-Alpha Keys"});
        const auto names = [&view] {
            juce::StringArray out;
            for (const auto& item : view.visibleItems())
                out.add(item.plugin.name);
            return out.joinIntoString(",");
        };

        beginTest("Each section of the rail lists its own plugins");
        expectEquals(names(), juce::String("Alpha Keys,Beta Comp,Gamma Verb,Delta Synth"));
        view.selectSection(Section::Instruments);
        expectEquals(names(), juce::String("Alpha Keys,Delta Synth"));
        view.selectSection(Section::AudioFx);
        expectEquals(names(), juce::String("Beta Comp,Gamma Verb"));
        view.selectSection(Section::Favorites);
        expectEquals(names(), juce::String("Gamma Verb"));
        view.selectSection(Section::Maker, "Acme");
        expectEquals(names(), juce::String("Alpha Keys,Beta Comp"));
        view.selectSection(Section::Maker, "MAGDA");  // built-in devices are not a maker
        expectEquals(names(), juce::String("Alpha Keys,Beta Comp"));

        beginTest("Recently used keeps the order the plugins were loaded in");
        view.selectSection(Section::Recent);
        expectEquals(names(), juce::String("Beta Comp,Alpha Keys"));

        beginTest("Arrows select a card and Enter loads it");
        view.selectSection(Section::All);
        expect(view.keyPressed(juce::KeyPress(juce::KeyPress::rightKey)));
        expect(view.keyPressed(juce::KeyPress(juce::KeyPress::rightKey)));
        expect(view.keyPressed(juce::KeyPress(juce::KeyPress::returnKey)));
        expect(view.keyPressed(
            juce::KeyPress(juce::KeyPress::returnKey, juce::ModifierKeys::shiftModifier, 0)));
        expectEquals(loaded.joinIntoString(","), juce::String("Beta Comp,Beta Comp+"));

        beginTest("Cards paint at any size, with and without the rail");
        for (int width : {1100, 620, 300}) {
            view.setSize(width, 520);
            juce::Image image(juce::Image::ARGB, width, 520, true, juce::SoftwareImageType{});
            juce::Graphics g(image);
            view.paintEntireComponent(g, false);
            expect(image.getPixelAt(width / 2, 260).getAlpha() > 0);
        }
    }
};

static PluginGalleryTest pluginGalleryTest;

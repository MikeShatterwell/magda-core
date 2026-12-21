// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include <juce_gui_basics/juce_gui_basics.h>

#include "panels/content/PluginGalleryView.hpp"
#include "themes/Ruin.hpp"

class PluginGalleryTest final : public juce::UnitTest {
  public:
    PluginGalleryTest() : juce::UnitTest("Plugin Gallery Tests", "magda") {}

    void runTest() override {
        using namespace magda::daw::ui;
        using Section = PluginGalleryView::Section;
        namespace r = magda::ruin;
        beginTest("Ruin runtime, text safety and alpha conversion");
        expectEquals(r::escape("A <B> & C"), juce::String("A &lt;B&gt; &amp; C"));
        expectEquals(r::colour(juce::Colour(0x80402010)), juce::String("#40201080"));
        const auto mode = juce::SystemStats::getEnvironmentVariable("MAGDA_RUIN", {});
        if (mode == "1" || mode == "0")
            expect(r::available() == (mode == "1"), "Unexpected Ruin runtime state");
        if (r::available()) {
            for (int width : {156, 253, 400, 640}) {
                std::array<juce::Rectangle<int>, 4> filters{};
                expect(r::browserFilters({8, 8, width, 26}, filters));
                expect(filters[1].getWidth() >= 2 * filters[0].getWidth());
                expectEquals(filters[3].getRight(), width + 7);
            }
            juce::Image img(juce::Image::ARGB, 320, 96, true, juce::SoftwareImageType{});
            juce::Graphics graphics(img);
            expect(r::face(graphics, {0, 0, 320, 24}, juce::Colour(0x80e06020),
                           juce::Colours::transparentBlack, 4));
            const auto pixel = img.getPixelAt(100, 12);
            expect(std::abs(int(pixel.getAlpha()) - 128) <= 1);
            expect(std::abs(int(pixel.getRed()) - 224) <= 2);
            expect(std::abs(int(pixel.getBlue()) - 32) <= 2);
            expect(r::row(graphics, {0, 24, 320, 24}, "A <B> & C", "VST3", true, "Lead"));
            expect(r::command(graphics, {0, 48, 320, 24}, "View", "Mixer", "Ctrl+M"));
            expect(r::label(graphics, {0, 72, 320, 24}, "Mixer", juce::Colours::white, 13, true));
            expect(!r::label(graphics, {0, 72, 320, 24}, juce::String::charToString(0x65e5),
                             juce::Colours::white, 13));
            for (int top : {24, 48, 72}) {
                int ink = 0;
                for (int y = top; y < top + 24; ++y)
                    for (int x = 0; x < 160; ++x)
                        ink += img.getPixelAt(x, y).getAlpha() > 25 ? 1 : 0;
                expect(ink > 20, "Expected visible Ruin text");
            }
        }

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
            const auto output = juce::SystemStats::getEnvironmentVariable("MAGDA_STUDIO_SNAPSHOTS", {});
            if (output.isNotEmpty()) {
                juce::FileOutputStream stream(juce::File(output).getChildFile(
                    "gallery-" + juce::String(width) + ".png"));
                expect(stream.setPosition(0) && stream.truncate().wasOk());
                expect(juce::PNGImageFormat().writeImageToStream(image, stream));
            }
        }
    }
};

static PluginGalleryTest pluginGalleryTest;

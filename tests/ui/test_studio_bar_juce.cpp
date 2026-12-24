// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "components/mixer/SpectrogramHistory.hpp"
#include "core/TrackPropertyCommands.hpp"
#include "components/pianoroll/PianoRollGridComponent.hpp"
#include "components/pianoroll/NoteComponent.hpp"
#include "interaction/ArrangementPan.hpp"
#include "interaction/TouchErase.hpp"
#include "core/ClipManager.hpp"
#include "panels/content/ProjectEditPreview.hpp"
#if JUCE_WINDOWS
    #include <juce_audio_processors/juce_audio_processors.h>

    #include "engine/IsolatedProxy.hpp"
#endif
#include "panels/content/ChannelRackContent.hpp"
#include "panels/content/PerformanceTools.hpp"
#include "panels/content/SamplePackImport.hpp"
#include "panels/content/SoundSearch.hpp"
#include "windows/RoutingGraph.hpp"
#include "windows/StudioBar.hpp"

class StudioBarTest final : public juce::UnitTest {
  public:
    StudioBarTest() : juce::UnitTest("Studio Bar Tests", "magda") {}

    void runTest() override {
        beginTest("Middle drag owns the full arrangement gesture across moving clips");
        {
            magda::interaction::ArrangementPan pan;
            expect(!pan.begin(juce::ModifierKeys::leftButtonModifier, {}, {}));
            expect(pan.begin(juce::ModifierKeys::middleButtonModifier | juce::ModifierKeys::altModifier,
                             {300, 150}, {450, 200}));
            expect(pan.active());
            expect(pan.position({220, 125}) == juce::Point<int>(530, 225));
            expect(pan.position({310, 180}) == juce::Point<int>(440, 170));
            expect(pan.finish());
            expect(!pan.active());
            expect(!pan.finish());
            expect(!pan.begin(juce::ModifierKeys::rightButtonModifier, {}, {}));
        }
        beginTest("Routing graph changes outputs, rejects feedback and undoes sends");
        {
            using namespace magda;
            auto& tm = TrackManager::getInstance();
            auto& undo = UndoManager::getInstance();
            auto a = tm.createTrack("Route A", TrackType::Group);
            auto b = tm.createTrack("Route B", TrackType::Group);
            auto aux = tm.createTrack("Route FX", TrackType::Aux);
            auto output = tm.getTrack(a)->audioOutputDevice;
            RoutingGraph graph;
            expect(graph.route(a, b, false));
            expect(tm.getTrack(a)->audioOutputDevice == "track:" + juce::String(b));
            expect(!graph.route(b, a, false));
            expect(graph.route(a, aux, true));
            expectEquals((int)tm.getTrack(a)->sends.size(), 1);
            expect(undo.undo() && tm.getTrack(a)->sends.empty());
            expect(undo.undo() && tm.getTrack(a)->audioOutputDevice == output);
            undo.clearHistory();
            tm.deleteTrack(a);
            tm.deleteTrack(b);
            tm.deleteTrack(aux);
        }
        beginTest("Moving a lane between stems reroutes it and undoes cleanly");
        {
            using namespace magda;
            auto& tm = TrackManager::getInstance();
            auto& undo = UndoManager::getInstance();
            const auto a = tm.createTrack("Drums", TrackType::Group);
            const auto b = tm.createTrack("Band", TrackType::Group);
            const auto lane = tm.createTrack("Kick", TrackType::Media);
            const auto target = tm.createTrack("Guitar", TrackType::Media);
            tm.addTrackToGroup(lane, a);
            tm.addTrackToGroup(target, b);
            {
                undo.executeCommand(std::make_unique<AddTrackToGroupCommand>(
                    lane, tm.getTrack(target)->parentId));
                expect(tm.getTrack(a)->childIds.empty());
                expectEquals(int(tm.getTrack(b)->childIds.size()), 2);
                expect(tm.getTrack(lane)->parentId == b);
                expect(tm.getTrack(lane)->audioOutputDevice == "track:" + juce::String(b));
                expect(undo.undo() && tm.getTrack(lane)->parentId == a);
                expect(tm.getTrack(lane)->audioOutputDevice == "track:" + juce::String(a));
            }
            undo.clearHistory();
            for (auto id : {lane, target, a, b})
                tm.deleteTrack(id);
        }
        beginTest("Batch review describes edits without applying them");
        {
            auto args = juce::JSON::parse(
                R"({"steps":[{"method":"project.setTempo","params":{"tempo":93}},{"method":"tracks.delete","params":{"trackId":345}}]})");
            auto text = magda::daw::ui::describeProjectEdits("batch.apply", args);
            expect(text.contains("2 proposed actions") && text.contains("->   93") &&
                   text.contains("REMOVE / REPLACE"));
        }
#if JUCE_WINDOWS && JUCE_PLUGINHOST_VST3
        auto effectPath =
            juce::SystemStats::getEnvironmentVariable("MAGDA_ISOLATION_TEST_EFFECT", {});
        if (effectPath.isNotEmpty()) {
            beginTest("Isolated effect preserves state and passes input after failure");
            juce::VST3PluginFormat format;
            juce::OwnedArray<juce::PluginDescription> types;
            format.findAllTypesForFile(types, effectPath);
            expect(!types.isEmpty());
            if (!types.isEmpty()) {
                auto worker = std::make_unique<magda::isolation::Session>();
                juce::String error;
                bool ready = worker->start(*types[0], 48000., 256, error);
                expect(ready, error);
                if (ready) {
                    auto* process = &worker->process;
                    using Proxy = magda::isolation::Proxy;
                    Proxy plugin(*types[0], std::move(worker));
                    // Offline waits for the block; a cold worker can miss a realtime one.
                    plugin.setNonRealtime(true);
                    plugin.prepareToPlay(48000., 256);
                    juce::AudioBuffer<float> audio(2, 256);
                    audio.clear();
                    juce::MidiBuffer midi;
                    audio.setSample(0, 0, .25f);
                    plugin.processBlock(audio, midi);
                    expect(plugin.health() == Proxy::Health::running);
                    juce::MemoryBlock state;
                    plugin.getStateInformation(state);
                    expect(state.getSize() > 0);
                    expect(plugin.getParameters().size() > 0);
                    if (!plugin.getParameters().isEmpty()) {
                        auto* control = plugin.getParameters()[0];
                        float value = control->getValue();
                        control->setValue(value > .5f ? .1f : .9f);
                        plugin.setStateInformation(state.getData(), (int)state.getSize());
                        expectWithinAbsoluteError(control->getValue(), value, .001f);
                    }
                    process->kill();
                    process->waitForProcessToFinish(1000);
                    audio.clear();
                    audio.setSample(0, 0, .32f);
                    plugin.processBlock(audio, midi);
                    expect(audio.getSample(0, 0) == .32f);
                    expect(plugin.health() == Proxy::Health::stopped);
                    juce::MemoryBlock fallback;
                    plugin.getStateInformation(fallback);
                    expect(fallback == state);
                }
            }
        }
        auto testPath = juce::SystemStats::getEnvironmentVariable("MAGDA_ISOLATION_TEST_VST3", {});
        if (testPath.isNotEmpty()) {
            beginTest("Isolated VST3 forwards MIDI, produces audio and survives worker loss");
            juce::VST3PluginFormat format;
            juce::OwnedArray<juce::PluginDescription> types;
            format.findAllTypesForFile(types, testPath);
            expect(!types.isEmpty());
            if (!types.isEmpty()) {
                auto worker = std::make_unique<magda::isolation::Session>();
                juce::String error;
                bool ready = worker->start(*types[0], 48000., 256, error);
                expect(ready, error);
                if (ready) {
                    auto* process = &worker->process;
                    using Proxy = magda::isolation::Proxy;
                    Proxy plugin(*types[0], std::move(worker));
                    plugin.setNonRealtime(true);
                    plugin.prepareToPlay(48000., 256);
                    juce::AudioBuffer<float> audio(2, 256);
                    audio.clear();
                    juce::MidiBuffer midi;
                    midi.addEvent(juce::MidiMessage::noteOn(1, 69, 0.8f), 0);
                    plugin.processBlock(audio, midi);
                    expect(audio.getMagnitude(0, 256) > 0.001f);
                    expect(plugin.health() == Proxy::Health::running);
                    juce::MemoryBlock state;
                    plugin.getStateInformation(state);
                    plugin.setStateInformation(state.getData(), (int)state.getSize());
                    process->kill();
                    process->waitForProcessToFinish(1000);
                    plugin.processBlock(audio, midi);
                    expect(audio.getMagnitude(0, 256) == 0.f);
                    expect(plugin.health() == Proxy::Health::stopped);
                    plugin.releaseResources();
                }
            }
        }
#endif
        beginTest("Studio menus preserve SVGs, shortcuts and switch state through popup copies");
        {
            namespace icons = magda::studio_icons;
            using G = icons::Glyph;
            for (int n = 0; n < static_cast<int>(G::count); ++n) {
                auto image = icons::icon(static_cast<G>(n));
                expect(image && !image->getDrawableBounds().isEmpty(), juce::String(n));
            }
            juce::PopupMenu menu, nested;
            menu.addItem(1, "Playback\tSpace");
            menu.addItem(2, "Loop", true, true);
            menu.addItem(3, "Snap", true, false);
            menu.addItem(4, "One bar", true, true);
            nested.addItem(5, "Capture", false);
            menu.addSubMenu("Recording", nested);
            icons::style(menu,
                         [](int id) -> icons::Mark {
                             if (id == 2)
                                 return {G::loop, true};
                             if (id == 3)
                                 return {G::snap, true};
                             if (id == 4)
                                 return G::beat;
                             return id == 1 ? G::play : G::record;
                         },
                         {G::record});
            auto copy = menu;
            juce::PopupMenu::MenuItemIterator it(copy);
            auto& style = icons::MenuStyle::get();
            juce::Image popup(juce::Image::ARGB, 292, 160, true);
            {
                juce::Graphics g(popup);
                style.drawPopupMenuBackground(g, 292, 160);
                int y = 0;
                while (it.next()) {
                    auto& item = it.getItem();
                    expect(item.image != nullptr);
                    if (item.itemID == 1)
                        expect(item.text == "Playback" && item.shortcutKeyDescription == "Space");
                    if (item.itemID == 2 || item.itemID == 3) {
                        expect(item.image && item.image->getName() == "studio-switch");
                        expect(item.isTicked == (item.itemID == 2));
                    }
                    if (item.subMenu) {
                        juce::PopupMenu::MenuItemIterator child(*item.subMenu);
                        expect(child.next() && child.getItem().image && !child.getItem().isEnabled);
                    }
                    style.drawPopupMenuItem(g, {0, y, 292, 32}, false, item.isEnabled, y == 32,
                                            item.isTicked, item.subMenu != nullptr, item.text,
                                            item.shortcutKeyDescription, item.image.get(), nullptr);
                    y += 32;
                }
                expectEquals(y, 160);
            }
            auto output = juce::SystemStats::getEnvironmentVariable("MAGDA_STUDIO_SNAPSHOTS", {});
            if (output.isNotEmpty()) {
                juce::FileOutputStream stream(juce::File(output).getChildFile("studio-menu.png"));
                expect(stream.setPosition(0) && stream.truncate().wasOk());
                expect(juce::PNGImageFormat().writeImageToStream(popup, stream));
            }
        }
        beginTest("Performance edits preserve boundaries, expression and keyswitches");
        {
            using namespace magda;
            juce::Random random(123);
            MidiNote n;
            n.lengthBeats = 0.25;
            auto chord = n;
            chord.noteNumber = 67;
            auto hits = performance::transform({n}, performance::Quad, 0, 1, random);
            expectEquals((int)hits.size(), 4);
            expectWithinAbsoluteError(hits.back().startBeat + hits.back().lengthBeats, 0.25, 1e-8);
            auto up = performance::transform({chord, n}, performance::Strum, 0, 1, random);
            expect(up[0].noteNumber == 60 && up[1].startBeat > up[0].startBeat);
            auto down = performance::transform({n, chord}, performance::Reverse, 0, 1, random);
            expect(down[0].noteNumber == 67);
            auto arp = performance::transform({n, chord}, performance::Arp, 0, 1, random);
            expect(arp[1].startBeat == arp[0].lengthBeats);
            n.startBeat = .25;
            auto swung = performance::transform({n}, performance::Swing, 0, 1, random);
            expectWithinAbsoluteError(swung.front().startBeat, .30, 1e-8);
            expect(performance::transform(swung, performance::Swing, 0, 1, random) == swung);
            n.keyswitch = true;
            chord.pitchExpression.emplace_back();
            auto protectedNotes =
                performance::transform({chord, n}, performance::Flam, 0, 1, random);
            expect(protectedNotes == std::vector<MidiNote>{chord, n});
        }
        beginTest("History navigation preserves named states and rejects obsolete branches");
        {
            struct Step final : magda::UndoableCommand {
                int& count;
                explicit Step(int& c) : count(c) {}
                void execute() override {
                    ++count;
                }
                void undo() override {
                    --count;
                }
                juce::String getDescription() const override {
                    return "Increment";
                }
            };
            int count = 0;
            auto& undo = magda::UndoManager::getInstance();
            undo.clearHistory();
            auto start = undo.currentState();
            undo.executeCommand(std::make_unique<Step>(count));
            undo.nameCheckpoint("Verse");
            auto verse = undo.currentState();
            undo.executeCommand(std::make_unique<Step>(count));
            auto end = undo.currentState();
            expect(undo.goToState(start) && count == 0);
            expect(undo.history().at(1).checkpoint == "Verse");
            expect(undo.goToState(end) && count == 2);
            expect(undo.goToState(verse) && count == 1);
            undo.executeCommand(std::make_unique<Step>(count));
            expect(!undo.goToState(end) && count == 2);
            undo.goToState(start);
            undo.clearHistory();
        }
        beginTest("Piano roll explains the lock and follows MIDI availability");
        {
            using namespace magda;
            juce::ApplicationCommandManager commands;
            StudioBar toolbar(commands);
            auto& tracks = TrackManager::getInstance();
            auto& clips = ClipManager::getInstance();
            auto& selection = SelectionManager::getInstance();
            auto empty = tracks.createTrack("Empty", TrackType::Media);
            auto synth = tracks.createTrack("Synth", TrackType::Media);
            selection.selectTrack(synth);
            tracks.setSelectedTrack(synth);
            juce::Button* button = nullptr;
            for (auto* child : toolbar.getChildren())
                if (auto* b = dynamic_cast<juce::Button*>(child); b && b->getButtonText() == "Piano roll")
                    button = b;
            expect(button != nullptr);
            if (button) {
                expect(button->getTooltip().contains("locked") &&
                       button->getTooltip().contains("Select a MIDI clip"));
                button->onClick();
                expect(!button->getToggleState());
                auto midi = clips.createMidiClipBeats(synth, 8, 4);
                expect(button->getTooltip().startsWith("Show Piano roll"));
                expectEquals(pattern_ops::pianoRollTarget(), midi);
                selection.selectTrack(empty);
                tracks.setSelectedTrack(empty);
                expect(button->getTooltip().contains("locked"));
                selection.selectClip(midi);
                expect(button->getTooltip().startsWith("Show Piano roll"));
                clips.deleteClip(midi);
                expect(button->getTooltip().contains("locked"));
                toolbar.setPanels(false, false, true, false, false, false);
                bool hidden = false;
                toolbar.onHidePanel = [&](int) { hidden = true; };
                button->onClick();
                expect(hidden && button->getTooltip().startsWith("Hide Piano roll"));
            }
            tracks.deleteTrack(empty);
            tracks.deleteTrack(synth);
        }
        beginTest("Core commands stay visible without overlapping at each breakpoint");
        juce::ApplicationCommandManager manager;
        magda::StudioBar bar(manager);
        bar.setPanels(true, false, true, false, false, true);
        bar.setAIVisible(false);
        for (auto* child : bar.getChildren()) {
            if (auto* button = dynamic_cast<juce::Button*>(child)) {
                auto label = button->getButtonText();
                if (label == "Plugins" || label == "Piano roll" || label == "Analyzers")
                    expect(button->isToggleable() && button->getToggleState() &&
                           button->getTooltip().startsWith("Hide " + label));
                if (label == "Samples" || label == "AI Studio" || label == "Automation")
                    expect(button->isToggleable() && !button->getToggleState() &&
                           button->getTooltip().startsWith("Show " + label));
                if (label == "Commands" || label == "Layout" || label == "Export")
                    expect(!button->isToggleable());
                if (label == "Live" || label == "Arrange" || label == "Mix" || label == "Master")
                    expect(button->getRadioGroupId() != 0);
            }
        }
        beginTest("OST section focus moves selection and zoom without looping");
        {
            magda::TimelineController timeline;
            timeline.dispatch(magda::SetTempoEvent{90.0});
            timeline.dispatch(magda::SetTimelineLengthBeatsEvent{256.0});
            timeline.dispatch(magda::ViewportResizedEvent{1280, 720});
            expect(magda::StudioBar::focusSection(timeline, 64., 96.));
            const auto& state = timeline.getState();
            expect(state.selection.startBeats == 64. && state.selection.endBeats == 96.);
            expect(state.playhead.editPositionBeats == 64. && !state.loop.enabled);
            expect(state.zoom.scrollX > 0);
            expect(!magda::StudioBar::focusSection(timeline, 40., 2.));
            expect(magda::StudioBar::focusSection(timeline, 700., 732.));
            expect(state.selection.endBeats == 732. && !state.loop.enabled);
        }
        beginTest("Scoped OST edits reserve a dedicated row without shrinking the commands");
        bar.setEditScope("SHARED SOUND", "Apply across all sections");
        expect(bar.barHeight(1280) > magda::StudioBar::preferredHeight(1280));
        bar.setSize(1280, bar.barHeight(1280));
        for (auto* child : bar.getChildren())
            expect(child->getBottom() <= magda::StudioBar::preferredHeight(1280));
        bar.setEditScope({}, {});
        expectEquals(bar.barHeight(1280), magda::StudioBar::preferredHeight(1280));
        for (int width : {420, 550, 610, 720, 830, 920, 1000, 1100, 1150, 1180, 1203, 1220, 1280,
                          1440, 1520, 1799, 1800, 1920, 2560}) {
            bar.setSize(width, magda::StudioBar::preferredHeight(width));
            int core = 0;
            for (auto* child : bar.getChildren()) {
                auto bounds = child->getBounds();
                if (bounds.isEmpty())
                    continue;
                expect(bar.getLocalBounds().contains(bounds));
                for (auto* other : bar.getChildren())
                    if (child != other && !other->getBounds().isEmpty())
                        expect(!bounds.intersects(other->getBounds()));
                if (auto* button = dynamic_cast<juce::Button*>(child)) {
                    auto name = button->getButtonText();
                    if (name == "Samples" && width >= 1150)
                        expect(bounds.getWidth() >= 80);
                    if (name == "Automation" && width >= 1100)
                        expect(bounds.getWidth() >= 100);
                    if (name == "Commands" || name == "AI Studio" || name == "Master" ||
                        name == "Arrange" || name == "Mix")
                        ++core;
                }
            }
            expectEquals(core, 5);
            const auto snapshot = bar.createComponentSnapshot(bar.getLocalBounds());
            expect(snapshot.isValid());
            const auto output =
                juce::SystemStats::getEnvironmentVariable("MAGDA_STUDIO_SNAPSHOTS", {});
            if (output.isNotEmpty()) {
                auto file =
                    juce::File(output).getChildFile("studio-" + juce::String(width) + ".png");
                juce::FileOutputStream stream(file);
                expect(stream.setPosition(0) && stream.truncate().wasOk());
                expect(juce::PNGImageFormat().writeImageToStream(snapshot, stream));
            }
        }

        beginTest("Sample packs link folders, extract media and leave originals intact");
        {
            namespace packs = magda::daw::ui::samplepacks;
            const auto tmp = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                 .getChildFile("magda-pack-test-" + juce::Uuid().toString());
            const auto source = tmp.getChildFile("Original");
            const auto dest = tmp.getChildFile("Imported");
            expect(source.createDirectory().wasOk());
            std::atomic<bool> cancel{false};
            expect(packs::importPack(source, dest, cancel).error.isNotEmpty());
            auto sample = source.getChildFile("Drums/Kick 03.wav");
            expect(sample.getParentDirectory().createDirectory().wasOk());
            expect(sample.replaceWithText("sample data"));
            expect(packs::importPack(source, dest, cancel).folder == source);
            expect(!dest.exists());
            std::vector<std::string> pins;
            expect(packs::pin(pins, source));
            expect(!packs::pin(pins, source));
            const auto makeZip = [&](juce::String name, juce::String path) {
                auto zip = tmp.getChildFile(name);
                juce::ZipFile::Builder builder;
                builder.addFile(sample, 5, path);
                builder.addFile(sample, 0, "Patterns/Fill.mid");
                builder.addFile(sample, 0, "setup.exe");
                juce::FileOutputStream out(zip);
                expect(builder.writeToStream(out, nullptr));
                return zip;
            };
            const auto archive = makeZip("Beats.zip", "Drums/Kick 03.wav");
            auto pack = packs::importPack(archive, dest, cancel);
            expect(pack.error.isEmpty(), pack.error);
            expect(pack.folder == dest.getChildFile("Beats"));
            expect(pack.audio && pack.midi);
            expect(dest.getChildFile("Beats/Drums/Kick 03.wav").hasIdenticalContentTo(sample));
            expect(dest.getChildFile("Beats/Patterns/Fill.mid").existsAsFile());
            expect(!dest.getChildFile("Beats/setup.exe").exists());
            expect(packs::importPack(archive, dest, cancel).error.isNotEmpty());
            expect(sample.existsAsFile() && archive.existsAsFile());
            expect(!packs::validPath("C:/outside.wav"));
            expect(!packs::validPath("folder/../escape.wav"));
            auto bad = makeZip("Unsafe.zip", "../escape.wav");
            expect(packs::importPack(bad, dest, cancel).error.isNotEmpty());
            expect(!dest.getChildFile("escape.wav").exists());
            auto interrupted = makeZip("Cancelled.zip", "Test.wav");
            auto stopped =
                packs::importPack(interrupted, dest, cancel, [&](int) { cancel = true; });
            expect(stopped.folder == juce::File{});
            expectEquals(dest.getNumberOfChildFiles(juce::File::findDirectories), 1);
            expect(tmp.deleteRecursively(false));
        }

        beginTest("Sound search matches folder plus filename and plugin plus maker");
        using magda::daw::ui::SoundSearch;
        expect(SoundSearch("  kick  Oneshots ").matches("01. ONESHOTS/Drums/Kick 01.wav"));
        expect(!SoundSearch("kick loops").matches("Oneshots/Kick.wav"));
        expect(SoundSearch("2 xfer").matches("Serum 2 Xfer Records VST3"));
        expect(SoundSearch("").matches("Bass"));

        beginTest("Spectrogram preserves anti-phase tones, timing and silence");
        using History = magda::SpectrogramHistory;
        auto history = std::make_unique<History>();
        std::vector<float> signal(2 * History::frames);
        constexpr float rate = 48000.f;
        constexpr float hz = 1500.f;
        for (int i = 0; i < History::frames; ++i) {
            signal[2 * i] = .5f * std::sin(juce::MathConstants<float>::twoPi * hz * i / rate);
            signal[2 * i + 1] = -signal[2 * i];
        }
        expect(history->update(signal.data(), 16000, rate));
        const auto row = static_cast<int>(history->yFor(hz) * History::rows);
        expectWithinAbsoluteError(history->level(239, row), -6.02f, 0.1f);
        expect(history->level(239, row + 30) < -70.f);
        expect(!history->update(signal.data(), 16100, rate));
        std::fill(signal.begin(), signal.end(), 0.f);
        expect(history->update(signal.data(), 19200, rate));
        expectWithinAbsoluteError(history->level(237, row), -6.02f, 0.1f);
        expectEquals(history->level(239, row), History::floorDb);
        expect(history->image.getPixelAt(237, row) != History::colour(History::floorDb));
        expect(history->image.getPixelAt(239, row) == History::colour(History::floorDb));
        history->setSeconds(4);
        expectEquals(history->seconds(), 4);
        expectEquals(history->level(237, row), History::floorDb);
        expect(history->update(signal.data(), 20000, rate));
        expect(!history->update(signal.data(), 20799, rate));
        expect(history->update(signal.data(), 20800, rate));
        history->setSeconds(16);
        expect(history->update(signal.data(), 21000, rate));
        expect(!history->update(signal.data(), 24199, rate));
        expect(history->update(signal.data(), 24200, rate));
        history->clear();
        expectEquals(history->level(237, row), History::floorDb);
        expect(history->update(signal.data(), 100, 32000.0));
        expectWithinAbsoluteError(history->frequency(0.f), 16000.f, 0.1f);

        beginTest("Search matches multiple words across category and command name");
        juce::ApplicationCommandInfo info(1);
        info.setInfo("Render Selection", "Consolidate audio", "Edit", 0);
        manager.registerCommand(info);
        magda::StudioFinder finder(manager, [](int) {});
        auto* query = dynamic_cast<juce::TextEditor*>(finder.getChildComponent(0));
        auto* list = dynamic_cast<juce::ListBox*>(finder.getChildComponent(1));
        expect(query && list);
        if (query && list) {
            query->setText("edit RENDER", false);
            query->onTextChange();
            expectEquals(list->getSelectedRow(), 0);
            query->setText("no match", false);
            query->onTextChange();
            expectEquals(list->getSelectedRow(), -1);
        }

        beginTest("A velocity stroke affects only existing steps and undoes together");
        using namespace magda;
        auto& tracks = TrackManager::getInstance();
        ClipId first = INVALID_CLIP_ID;
        for (const char* name : {"Kick", "Snare", "Hats"}) {
            const auto track = tracks.createTrack(name, TrackType::Media);
            DeviceInfo drum;
            drum.name = "Drum Grid";
            drum.pluginId = "drumgrid";
            drum.format = PluginFormat::Internal;
            drum.isInstrument = true;
            tracks.addDeviceToTrack(track, drum);
            const int channel = juce::String(name) == "Kick"    ? 0
                                : juce::String(name) == "Snare" ? 1
                                                                : 2;
            for (int step = channel == 1 ? 4 : 0; step < 16; step += channel == 1   ? 8
                                                                     : channel == 2 ? 2
                                                                                    : 4) {
                const auto clip =
                    pattern_ops::toggleStep(track, 0, step, 36 + channel, 100 - step * 3);
                if (first == INVALID_CLIP_ID)
                    first = clip;
            }
        }
        {
            // No existing note selection and a viewport far smaller than the pattern.
            PianoRollGridComponent grid;
            grid.setSize(90, 40);
            grid.setClip(first);
            std::vector<size_t> indices;
            grid.onNoteSelectionChanged = [&](ClipId id, std::vector<size_t> selected) {
                expect(id == first);
                indices = std::move(selected);
            };
            expect(grid.perform(
                juce::ApplicationCommandTarget::InvocationInfo(CommandIDs::selectAll)));
            expect(indices == std::vector<size_t>{0, 1, 2, 3},
                   "Select all notes in the open pattern");
            expect(interaction::isTouchErase(juce::ModifierKeys::rightButtonModifier));
            expect(!interaction::isTouchErase(juce::ModifierKeys::rightButtonModifier |
                                              juce::ModifierKeys::ctrlModifier));
            grid.setSize(1200, 2200);
            grid.setPixelsPerBeat(120);
            NoteComponent* start = nullptr;
            NoteComponent* end = nullptr;
            for (auto* child : grid.getChildren()) {
                if (auto* note = dynamic_cast<NoteComponent*>(child)) {
                    if (note->getNoteIndex() == 0)
                        start = note;
                    if (note->getNoteIndex() == 3)
                        end = note;
                }
            }
            expect(start && end);
            if (start && end) {
                std::vector<size_t> removed;
                grid.onDeleteNotes = [&](ClipId id, std::vector<size_t> notes) {
                    expect(id == first);
                    removed = std::move(notes);
                };
                const auto down = start->getLocalBounds().getCentre().toFloat();
                const auto up = (end->getBounds().getCentre() - start->getPosition()).toFloat();
                auto press = [&](juce::Point<float> p) {
                    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), p,
                                            juce::ModifierKeys::rightButtonModifier, 0, 0, 0, 0, 0,
                                            start, start, juce::Time::getCurrentTime(), down,
                                            juce::Time::getCurrentTime(), 1, p != down);
                };
                start->mouseDown(press(down));
                start->mouseDrag(press(up));
                start->mouseUp(press(up));
                expectEquals(static_cast<int>(removed.size()), 4);
            }
        }
        finder.addTracks([](TrackId) {});
        if (query && list) {
            query->setText("track snare", false);
            query->onTextChange();
            expectEquals(list->getModel()->getNumRows(), 1);
        }
        struct EditorProbe final : daw::ui::PanelContent {
            explicit EditorProbe(bool drum) : drum_(drum) {}
            daw::ui::PanelContentType getContentType() const override {
                return drum_ ? daw::ui::PanelContentType::DrumGridClipView
                             : daw::ui::PanelContentType::PianoRoll;
            }
            daw::ui::PanelContentInfo getContentInfo() const override {
                return {getContentType(), "Test", {}, {}};
            }
            bool drum_;
        };
        int opens = 0;
        daw::ui::ChannelRackContent rack([&](ClipId, bool drums) {
            ++opens;
            return std::make_unique<EditorProbe>(drums);
        });
        rack.setSize(960, 300);
        juce::Component* body = nullptr;
        for (auto* child : rack.getChildren()) {
            if (auto* button = dynamic_cast<juce::Button*>(child);
                button && button->getButtonText() == "Velocity") {
                button->setToggleState(true, juce::dontSendNotification);
                button->onClick();
            }
            if (auto* vp = dynamic_cast<juce::Viewport*>(child); vp && vp->getWidth() > 400)
                body = vp->getViewedComponent();
        }
        expect(body && first != INVALID_CLIP_ID);
        if (!body || first == INVALID_CLIP_ID)
            return;
        auto event = [&](float x, float y) {
            return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), {x, y},
                                    juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, body,
                                    body, juce::Time::getCurrentTime(), {202.f, 31.f},
                                    juce::Time::getCurrentTime(), 1, false);
        };
        body->mouseDown(event(202, 31));
        body->mouseDrag(event(390, 70));
        body->mouseUp(event(390, 70));
        auto read = [&] {
            return pattern_ops::stepVelocities(*ClipManager::getInstance().getClip(first), 16, 36);
        };
        const auto values = read();
        expect(values[0] > values[4] && values[4] > values[8] && values[8] < 20);
        expectEquals(values[2], -1);
        expectEquals(values[12], 64);
        expect(UndoManager::getInstance().undo());
        const auto original = read();
        const auto trackId = ClipManager::getInstance().getClip(first)->trackId;
        pattern_ops::fillSteps(trackId, 0, 36, 2);
        const auto filled = read();
        expect(filled[2] == 100 && filled[1] == -1 && filled[4] == 88 && filled[8] == 76);
        expect(UndoManager::getInstance().undo());
        expect(read() == original);
        expect(original[0] == 100 && original[4] == 88 && original[8] == 76);
        const auto output = juce::SystemStats::getEnvironmentVariable("MAGDA_STUDIO_SNAPSHOTS", {});
        if (output.isNotEmpty()) {
            juce::FileOutputStream stream(juce::File(output).getChildFile("rack.png"));
            expect(stream.setPosition(0) && stream.truncate().wasOk());
            expect(juce::PNGImageFormat().writeImageToStream(
                rack.createComponentSnapshot(rack.getLocalBounds()), stream));
        }

        beginTest("Opening and switching pattern editors never stamps or duplicates the source");
        auto& clips = ClipManager::getInstance();
        const auto count = clips.getArrangementClips().size();
        juce::Component* patterns = nullptr;
        auto clickMode = [&](const juce::String& name) {
            for (auto* child : rack.getChildren())
                if (auto* b = dynamic_cast<juce::TextButton*>(child);
                    b && b->getButtonText() == name && b->isEnabled()) {
                    b->onClick();
                    return true;
                }
            return false;
        };
        for (auto* child : rack.getChildren())
            if (auto* vp = dynamic_cast<juce::Viewport*>(child); vp && vp->getWidth() < 300)
                patterns = vp->getViewedComponent();
        expect(patterns != nullptr);
        if (!patterns) return;
        auto down = juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), {30, 12},
            juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, patterns, patterns,
            juce::Time::getCurrentTime(), {30,12}, juce::Time::getCurrentTime(), 2, false);
        patterns->mouseDown(down);
        patterns->mouseDoubleClick(down);
        expectEquals(opens, 1);
        auto source = rack.editingPattern();
        expect(source != INVALID_CLIP_ID && rack.patternEditor() &&
               rack.patternEditor()->getContentType() == daw::ui::PanelContentType::DrumGridClipView);
        expect(clickMode("Piano roll"));
        expect(rack.editingPattern() == source && rack.patternEditor() &&
               rack.patternEditor()->getContentType() == daw::ui::PanelContentType::PianoRoll);
        expect(clickMode("Drum grid"));
        expect(rack.editingPattern() == source);
        expect(clickMode("All channels"));
        expect(!rack.patternEditor());
        expect(clips.getArrangementClips().size() == count && read() == original);
    }
};

static StudioBarTest studioBarTest;

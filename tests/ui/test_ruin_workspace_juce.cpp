// SPDX-License-Identifier: GPL-3.0-or-later
#include "magda/daw/ui/components/timeline/TimelineComponent.hpp"
#include "magda/daw/ui/interaction/ArrangementHitTester.hpp"
#include "magda/daw/ui/layout/LayoutConfig.hpp"
#include "magda/daw/ui/state/TimelineController.hpp"
#include "magda/daw/ui/themes/RuinInput.hpp"
#include "magda/daw/ui/themes/RuinPaint.hpp"
#include "magda/daw/project/AutosaveActivity.hpp"
#include "magda/daw/ui/windows/RuinAccessibility.hpp"
#include "magda/daw/ui/windows/RuinClips.hpp"
#include "magda/daw/ui/windows/RuinGain.hpp"
#include "magda/daw/audio/io/AudioIOService.hpp"
#include "magda/daw/ui/windows/RuinMedia.hpp"
#include "magda/daw/ui/windows/RuinParameters.hpp"
#include "magda/daw/ui/windows/RuinPads.hpp"
#include "magda/daw/ui/windows/RuinPattern.hpp"
#include "magda/daw/ui/windows/RuinProjection.hpp"
#include "magda/daw/ui/windows/RuinExplore.hpp"
#include "magda/daw/ui/windows/RuinFlow.hpp"
#include "magda/daw/audio/plugins/DeviceCatalogParameters.hpp"
#include "magda/daw/ui/windows/RuinSampler.hpp"
#include "magda/daw/ui/windows/RuinStones.hpp"
#include "magda/daw/ui/windows/RuinScan.hpp"
#include "magda/daw/ui/windows/RuinSlip.hpp"
#include "magda/daw/ui/windows/RuinSong.hpp"
#include "magda/daw/ui/windows/RuinSurface.hpp"

namespace {
namespace r = magda::ruin;

class RuinWorkspaceTest final : public juce::UnitTest {
  public:
    RuinWorkspaceTest() : UnitTest("Ruin workspace", "magda") {}

    void runTest() override {
        beginTest(
            "Signal flow captures paired windows, isolates device addresses and measures stereo");
        {
            using Tap = magda::engine::SignalTap;
            auto tap = std::make_unique<Tap>();
            auto window = std::make_unique<Tap::Window>();
            juce::AudioBuffer<float> buffer(2, Tap::frames / 2);
            juce::dsp::AudioBlock<float> block(buffer);
            juce::MidiBuffer midi;
            midi.addEvent(juce::MidiMessage::noteOn(1, 29, (juce::uint8)113), 0);
            const auto key = Tap::address(5, 3, false);
            expectEquals(tap->begin(key, 48000, block, 2, midi), 0);
            tap->select(key);
            expectEquals(tap->begin(Tap::address(5, 3, true), 48000, block, 2, midi), 0);
            for (int b = 0; b < 2; ++b) {
                for (int i = 0; i < buffer.getNumSamples(); ++i)
                    for (int c = 0; c < 2; ++c)
                        buffer.setSample(
                            c, i, .5f * std::sin(juce::MathConstants<float>::twoPi * i / 512.f));
                const int count = tap->begin(key, 48000, block, 2, midi);
                expectEquals(count, Tap::frames / 2);
                buffer.applyGain(0, 0, count, .5f);
                buffer.applyGain(1, 0, count, -.5f);
                tap->finish(block, 2, count);
                midi.clear();
            }
            expect(tap->take(*window));
            expect(!tap->take(*window));
            auto analysis = std::make_unique<magda::ruin_flow::Analysis>();
            const auto result = analysis->read(*window);
            expectEquals(int(result["note"]), 29);
            expectEquals(int(result["velocity"]), 113);
            expectWithinAbsoluteError(
                double(result["after"]["rms"]) - double(result["before"]["rms"]), -6.02, .02);
            expect(double(result["before"]["side"]) < .001 &&
                   double(result["after"]["side"]) > .99);
            expect(double(result["before"]["mid"][27]) > -8. &&
                   double(result["after"]["sides"][27]) > -14.);
            expect(double(result["after"]["mid"][27]) < -100.);
            tap->select(Tap::off);
            expectEquals(tap->begin(key, 48000, block, 2, midi), 0);
        }
        beginTest(
            "Signal flow worker publishes only the watched live device and releases it on close");
        {
            using namespace magda;
            using Tap = engine::SignalTap;
            auto reader = std::make_unique<ruin_flow::Reader>();
            auto watch = juce::JSON::parse(R"({"track":2,"id":17,"post":false,"project":"test"})");
            reader->watch(watch);
            juce::AudioBuffer<float> buffer(2, Tap::frames);
            buffer.clear();
            buffer.setSample(0, 0, 1.f);
            juce::dsp::AudioBlock<float> block(buffer);
            juce::MidiBuffer midi;
            for (int i = 0; i < 100; ++i) {
                if (auto n = engine::signalTap.begin(Tap::address(2, 17, false), 44100, block, 2,
                                                     midi)) {
                    engine::signalTap.finish(block, 2, n);
                    break;
                }
                juce::Thread::sleep(1);
            }
            juce::var packet;
            for (int i = 0; i < 100 && !packet.isObject(); ++i) {
                juce::Thread::sleep(5);
                packet = reader->poll();
            }
            expect(packet.isObject());
            expectEquals(int(packet["source"]["id"]), 17);
            expectEquals(int(packet["rate"]), 44100);
            expect(double(packet["after"]["rms"]) < -30.);
            reader->watch({});
            expect(engine::signalTap.target.load() == Tap::off);
        }
        beginTest("Track spectra separate watched tracks and mono safety finds cancelled bands");
        {
            using Tap = magda::engine::TrackTaps;
            auto tap = std::make_unique<Tap>();
            const int ids[] = {3, 9};
            tap->watch(ids);
            constexpr double rate = 48000;
            juce::AudioBuffer<float> low(2, 512), high(2, 512);
            juce::dsp::AudioBlock<float> lows(low), highs(high);
            auto sine = [](double hz, int i) {
                return float(std::sin(juce::MathConstants<double>::twoPi * hz * i / rate));
            };
            auto window = std::make_unique<std::array<float, 2 * Tap::frames>>();
            int id = 0;
            expectEquals(int(tap->read(0, id, *window)), 0);
            // 100 Hz in phase and 5 kHz inverted, so only the top cancels in mono.
            for (int b = 0; b < 20; ++b) {
                for (int i = 0; i < 512; ++i)
                    for (int c = 0; c < 2; ++c) {
                        low.setSample(c, i, sine(100, b * 512 + i));
                        high.setSample(c, i, .1f * sine(5000, b * 512 + i) * (c ? -1.f : 1.f));
                    }
                tap->write(3, rate, lows);
                tap->write(9, rate, highs);
                tap->write(4, rate, highs);
            }
            auto analysis = std::make_unique<magda::ruin_explore::Analysis>();
            auto loudest = [](const juce::var& bands) {
                int best = 0;
                for (int i = 0; i < bands.size(); ++i)
                    if (int(bands[i]) > int(bands[best]))
                        best = i;
                return best;
            };
            auto band = [](double hz) { return int(std::log(hz / 20) / std::log(1000.) * 64); };
            expectEquals(int(tap->read(0, id, *window)), 20 * 512);
            auto one = analysis->track(id, *window, rate);
            expectEquals(int(one["id"]), 3);
            expect(std::abs(loudest(one["bands"]) - band(100)) <= 1);
            expect(std::abs(int(one["bands"][loudest(one["bands"])])) <= 2);
            const auto mono = analysis->stereo(*window, rate);
            expect(double(mono[band(100) * 20 / 64]) > .99);
            expect(tap->read(1, id, *window) > 0);
            auto two = analysis->track(id, *window, rate);
            expectEquals(int(two["id"]), 9);
            expect(std::abs(loudest(two["bands"]) - band(5000)) <= 1);
            expect(std::abs(int(two["bands"][loudest(two["bands"])]) + 20) <= 2);
            const auto wide = analysis->stereo(*window, rate);
            expect(double(wide[band(5000) * 20 / 64]) < -.99);
            // A track that leaves the list keeps nothing for its replacement.
            const int next[] = {3, 4};
            tap->watch(next);
            expect(tap->read(0, id, *window) > 0);
            expectEquals(int(tap->read(1, id, *window)), 0);
        }
        beginTest("Chain summaries prioritize pinned slots without querying live plug-ins");
        {
            magda::DeviceInfo device;
            device.format = magda::PluginFormat::Internal;
            device.pluginId = "magda_compressor";
            for (auto name : {"Engine", "Threshold", "Ratio", "Attack", "Mix", "Release"}) {
                magda::ParameterInfo p;
                p.paramIndex = 10 + static_cast<int>(device.parameters.size());
                p.name = name;
                p.currentValue = 0.25f;
                device.parameters.push_back(p);
            }
            device.miniMixerParameters = {15, 11};
            device.parameters[4].hidden = true;
            auto row = magda::ruin_settings::object();
            magda::ruin_chain::summarize(row, device);
            const auto values = row["summary"];
            expectEquals(values.size(), 4);
            expectEquals(static_cast<int>(values[0]["index"]), 15);
            expectEquals(values[1]["name"].toString(), juce::String("Threshold"));
            expectEquals(values[2]["name"].toString(), juce::String("Ratio"));
            expectEquals(values[3]["name"].toString(), juce::String("Attack"));
            expectWithinAbsoluteError(static_cast<double>(values[0]["normalizedValue"]), 0.25, 0.001);
        }
        beginTest("Agent preview streams a finished stereo render and stops at EOF");
        {
            juce::TemporaryFile tmp(".wav");
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatWriter> writer(
                wav.createWriterFor(new juce::FileOutputStream(tmp.getFile()), 48000.0, 2, 16, {}, 0));
            expect(writer != nullptr);
            if (writer) {
                juce::AudioBuffer<float> mix(2, 4800);
                juce::FloatVectorOperations::fill(mix.getWritePointer(0), 0.25f, 4800);
                juce::FloatVectorOperations::fill(mix.getWritePointer(1), -0.5f, 4800);
                expect(writer->writeFromAudioSampleBuffer(mix, 0, mix.getNumSamples()));
                writer.reset();

                // Drive the preview transport directly without opening an audio device.
                magda::AudioIOService io({}, {});
                magda::ruin_media::Preview preview(io);
                preview.transport.prepareToPlay(256, 48000);
                auto reader = std::unique_ptr<juce::AudioFormatReader>(
                    preview.formats.createReaderFor(tmp.getFile()));
                expectWithinAbsoluteError(preview.play(std::move(reader), 0.8f), 0.1, 0.001);
                expect(preview.transport.isPlaying());
                juce::AudioBuffer<float> block(2, 256);
                const juce::AudioSourceChannelInfo info(&block, 0, 256);
                preview.transport.getNextAudioBlock(info);
                preview.transport.getNextAudioBlock(info);
                expectWithinAbsoluteError(block.getSample(0, 150), 0.2f, 0.001f);
                expectWithinAbsoluteError(block.getSample(1, 150), -0.4f, 0.001f);
                for (int i = 0; i < 20; ++i)
                    preview.transport.getNextAudioBlock(info);
                expect(!preview.transport.isPlaying());
                expectEquals(block.getMagnitude(0, 256), 0.0f);
                preview.transport.releaseResources();
            }
        }
        beginTest("Timeline gestures yield to recovery within the existing autosave deadline");
        {
            magda::AutosaveActivity activity;
            activity.beginCapture(1000, 60000);
            expectEquals(activity.waitMs(1000), 0);
            activity.noteInput(1050);
            expectEquals(activity.waitMs(1100), 200);
            expectEquals(activity.waitMs(3540), 10);
            expectEquals(activity.waitMs(3550), 0);
            activity.noteInput(6980);
            expectEquals(activity.waitMs(7000), 200);
            activity.noteInput(60980);
            expectEquals(activity.waitMs(61000), 0);
            expectEquals(activity.gapMs(61000), 500);
            expectEquals(activity.gapMs(63480), 32);
            activity.beginCapture(7000, 45);
            expectEquals(activity.waitMs(7000), 45);
            activity.beginCapture(7010, -10);
            expectEquals(activity.waitMs(7010), 0);
        }
        beginTest("Slip clamps audio reads, wraps loops and leaves MIDI placement alone");
        {
            magda::ClipInfo clip;
            clip.view = magda::ClipView::Arrangement;
            clip.setPlacementBeats(3.0, 4.0);
            clip.midiTrimOffset = 0.25;
            expect(magda::ruin_slip::offset(clip, 1.0, 120.0) == 1.25);
            expect(magda::ruin_slip::offset(clip, -2.0, 120.0) == 0.0);
            clip.loopEnabled = true;
            clip.loopLengthBeats = 2.0;
            expect(magda::ruin_slip::offset(clip, -0.25, 120.0) == 1.75);
            expect(!magda::ruin_slip::offset(clip, 2.0, 120.0));
            expect(clip.placement.startBeat == 3.0 && clip.placement.lengthBeats == 4.0);
            magda::AudioEvent event;
            event.autoTempo = false;
            event.speedRatio = 1.0;
            expect(magda::ruin_slip::audioOffset(event, 6, false, 4, 1, 120) == 0.5);
            expect(magda::ruin_slip::audioOffset(event, 6, false, 4, 12, 120) == 4.0);
            expect(!magda::ruin_slip::audioOffset(event, 2, false, 4, 1, 120));
            event.autoTempo = true;
            event.interpBpm = 60.0;
            expect(magda::ruin_slip::audioOffset(event, 6, false, 4, 1, 120) == 1.0);
        }
        beginTest("Only unchanged MIDI arrays are reused between desktop frames");
        {
            magda::RuinClips cache;
            magda::RuinClips::View view;
            magda::ClipInfo clip;
            clip.id = 4;
            clip.midiNotes.emplace_back().noteNumber = 63;
            auto whole = [&](magda::ClipId) { return magda::RuinClips::whole(clip, nullptr); };
            auto project = [&] {
                cache.begin();
                cache.append(clip, nullptr);
                cache.finish();
                return view.choose(cache, whole)[0];
            };
            expectEquals(project()["notes"].size(), 1);
            clip.name = "Edited";
            const auto renamed = project();
            expect(static_cast<bool>(renamed["retainMidi"]));
            expectEquals(renamed["name"].toString(), juce::String("Edited"));
            clip.midiNotes.front().noteNumber = 64;
            expectEquals(static_cast<int>(project()["notes"][0]["note"]), 64);
            clip.midiCCData.emplace_back().value = 70;
            expectEquals(project()["midiEvents"].size(), 2);
            cache.finish();
            expectEquals(project()["midiEvents"].size(), 2);
        }
        beginTest("Views share one clip projection and each still starts from a full copy");
        {
            magda::RuinClips cache;
            magda::RuinClips::View main, panel, late;
            magda::ClipInfo clip;
            clip.id = 9;
            clip.midiNotes.emplace_back().noteNumber = 60;
            int built = 0;
            bool present = true;
            auto whole = [&](magda::ClipId) {
                ++built;
                return present ? magda::RuinClips::whole(clip, nullptr) : juce::var();
            };
            auto build = [&] {
                cache.begin();
                cache.append(clip, nullptr);
                cache.finish();
            };
            build();
            const auto first = main.choose(cache, whole)[0];
            const auto second = panel.choose(cache, whole)[0];
            expectEquals(built, 1);
            expect(first.getDynamicObject() == second.getDynamicObject());
            expectEquals(first["notes"].size(), 1);
            build();
            expect(static_cast<bool>(main.choose(cache, whole)[0]["retainMidi"]));
            expect(static_cast<bool>(panel.choose(cache, whole)[0]["retainMidi"]));
            expectEquals(built, 1);
            // Shown again on the same build, a view still holds what it was sent.
            expect(static_cast<bool>(main.choose(cache, whole)[0]["retainMidi"]));
            // A view that opens later has nothing retained, so it needs the events.
            expectEquals(late.choose(cache, whole)[0]["notes"].size(), 1);
            expectEquals(built, 2);
            // The panel misses the build with the edit and still gets the new events.
            clip.midiNotes.front().noteNumber = 61;
            build();
            expectEquals(static_cast<int>(main.choose(cache, whole)[0]["notes"][0]["note"]), 61);
            build();
            expect(static_cast<bool>(main.choose(cache, whole)[0]["retainMidi"]));
            expectEquals(static_cast<int>(panel.choose(cache, whole)[0]["notes"][0]["note"]), 61);
            // Removed and restored with equal events is a new clip to every view.
            cache.begin();
            cache.finish();
            expectEquals(main.choose(cache, whole).size(), 0);
            build();
            expectEquals(main.choose(cache, whole)[0]["notes"].size(), 1);
            // A clip that vanished before a view could copy it is left out, then sent whole.
            clip.midiNotes.front().noteNumber = 62;
            build();
            present = false;
            expectEquals(main.choose(cache, whole).size(), 0);
            present = true;
            build();
            expectEquals(static_cast<int>(main.choose(cache, whole)[0]["notes"][0]["note"]), 62);
            // Without a loaded thumbnail every view takes the full audio row.
            magda::ClipInfo audio;
            audio.id = 10;
            audio.content = magda::AudioClipModel{};
            cache.begin();
            auto& row = cache.append(audio, nullptr);
            cache.finish();
            expect(row.version == 0 && row.full.isObject());
            expect(main.choose(cache, whole)[0].getDynamicObject() == row.full.getDynamicObject());
            expect(panel.choose(cache, whole)[0].getDynamicObject() == row.full.getDynamicObject());
            auto peaks = juce::var(juce::Array<juce::var>{12, 99});
            row.full.getDynamicObject()->setProperty("peaks", peaks);
            expectEquals(main.choose(cache, whole)[0]["peaks"].size(), 2);
            cache.begin();
            auto& moved = cache.append(audio, nullptr);
            moved.full.getDynamicObject()->setProperty("peaks", peaks);
            moved.full.getDynamicObject()->setProperty("name", "Moved");
            cache.finish();
            const auto compact = main.choose(cache, whole)[0];
            expect(static_cast<bool>(compact["retainPeaks"]));
            expect(!compact.hasProperty("peaks"));
            expectEquals(compact["name"].toString(), juce::String("Moved"));
            expectEquals(panel.choose(cache, whole)[0]["peaks"].size(), 2);
            expectEquals(moved.full["peaks"].size(), 2);
            // Built again with nothing changed, a view that has it gets only its name.
            cache.begin();
            auto& still = cache.append(audio, nullptr);
            still.full.getDynamicObject()->setProperty("peaks", peaks);
            still.full.getDynamicObject()->setProperty("name", "Moved");
            cache.finish();
            const auto stub = main.choose(cache, whole)[0];
            expect(static_cast<bool>(stub["retain"]));
            expectEquals(static_cast<int>(stub["id"]), 10);
            expect(!stub.hasProperty("name"));
            magda::RuinClips::View fresh;
            expectEquals(fresh.choose(cache, whole)[0]["name"].toString(), juce::String("Moved"));
            cache.begin();
            auto& changed = cache.append(audio, nullptr);
            changed.full.getDynamicObject()->setProperty("peaks", juce::Array<juce::var>{41});
            cache.finish();
            expectEquals(static_cast<int>(main.choose(cache, whole)[0]["peaks"][0]), 41);
            cache.begin();
            cache.finish();
            expectEquals(main.choose(cache, whole).size(), 0);
            cache.begin();
            cache.append(audio, nullptr).full.getDynamicObject()->setProperty("peaks", peaks);
            cache.finish();
            expectEquals(main.choose(cache, whole)[0]["peaks"].size(), 2);
        }
        beginTest("Late disk observations cannot attach to a different open project");
        {
            magda::ruin_song::DiskWatch watch;
            const auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory);
            watch.reset(dir.getChildFile("A.mgd"));
            const auto ticket = watch.generation;
            watch.reset(dir.getChildFile("B.mgd"));
            watch.observe(ticket, {juce::Time(100), 10});
            expect(!watch.changed());
            watch.observe(watch.generation, {juce::Time(200), 50});
            expect(watch.changed());
            watch.observe(watch.generation, watch.baseline);
            expect(!watch.changed());
        }
        beginTest("OST focus cannot leak into another song or accept a reversed range");
        {
            magda::ruin_song::Scope scope;
            auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory);
            auto project = dir.getChildFile("Test.mgd"), other = dir.getChildFile("Other.mgd");
            scope.set(project, "Song", "Global");
            const int initial = scope.focus;
            scope.select(other, 4., 8., "Wrong", true);
            scope.select(project, 8., 4., "Invalid", true);
            expectEquals(scope.focus, initial);
            scope.select(project, 4., 8., "Bridge", true);
            expectEquals(scope.snapshot(project)["title"].toString(),
                         juce::String("SONG  /  Bridge"));
            expect(scope.snapshot(other).isVoid());
        }
        beginTest(
            "Mono and poly sequencer edits preserve unrelated steps and refuse duplicate pitches");
        {
            magda::step_pattern::MonoPattern mono;
            magda::step_pattern::PolyPattern poly;
            using magda::ruin_pattern::edit;
            auto args = juce::JSON::parse(R"({"index":1,"note":0,"field":"add","value":60})");
            expect(edit(poly, args));
            expect(!edit(poly, args));
            expectEquals(poly.steps[1].noteCount, 1);
            expectEquals(poly.steps[0].noteCount, 0);
            args.getDynamicObject()->setProperty("field", "level");
            expect(edit(poly, args));
            expectEquals(poly.steps[1].notes[0].velocity, 60);
            args.getDynamicObject()->setProperty("field", "accent");
            expect(edit(mono, args));
            expect(mono.steps[1].accent && !mono.steps[0].accent);
            args.getDynamicObject()->setProperty("index", 32);
            expect(!edit(mono, args));
            expectEquals(magda::ruin_pattern::encode(poly)["steps"].size(), 32);
        }
        beginTest("Zone edits validate ranges and preserve the underlying file and sample markers");
        {
            magda::ruin_sampler::Zone z;
            z.source = "C:/Samples/Drums/Kick.wav";
            z.region.start = 0.25;
            z.region.end = 1.5;
            z.zones.keyFadeLow = 3;
            auto value = magda::ruin_sampler::encode(z);
            expectEquals(value["file"].toString(), juce::String("Kick.wav"));
            auto* v = value.getDynamicObject();
            v->setProperty("low", 24);
            v->setProperty("file", "replacement.wav");
            auto changed = magda::ruin_sampler::edited(z, value);
            expect(changed && changed->source == z.source && changed->region == z.region &&
                   changed->zones.keyLow == 24 && changed->zones.keyFadeLow == 3);
            v->setProperty("high", 23);
            expect(!magda::ruin_sampler::edited(z, value));
            v->setProperty("high", 40);
            v->setProperty("soft", 0);
            expect(!magda::ruin_sampler::edited(z, value));
        }
        beginTest("A sampler is a monolith when every zone plays one recording with listed slices");
        {
            using namespace magda;
            using namespace magda::ruin_sampler;
            juce::TemporaryFile temp(".wav");
            const auto wav = temp.getFile();
            const auto list = wav.withFileExtension("json");
            wav.replaceWithText("RIFF");
            Zone z;
            z.source = wav.getFullPathName();
            z.rootNote = 41;
            expect(!monolith({z}, 1).isObject());
            list.replaceWithText(R"({"slices":[{"name":"001_growl A","start":0.0,"end":1.5},
                {"name":"002_growl B","start":1.5,"end":4.0}]})");
            const auto face = monolith({z}, 1);
            expectEquals(face["slices"].size(), 2);
            expectEquals(face["slices"][1][0].toString(), juce::String("002_growl B"));
            // A zone without an end plays to the end of the recording.
            expectEquals(double(face["zones"][0][5]), 4.0);
            expectEquals(int(face["zones"][0][1]), 41);
            auto other = z;
            other.source = "C:/Samples/Kick.wav";
            expect(!monolith({z, other}, 1).isObject());
            expect(!monolith({}, 1).isObject());
            // The same through a sampler on a track, as the device rows report it.
            auto& tm = TrackManager::getInstance();
            const auto track = tm.createTrack("Monolith", TrackType::Media);
            auto sampler = padSamplerDevice(wav.getFullPathName(), 41);
            daw::audio::applyDeviceDeclaration(sampler);
            if (auto* p = sampler.findParameterByIndex(daw::audio::MagdaSamplerPlugin::kVelStart))
                p->currentValue = 1.0f;
            const auto path =
                ChainNodePath::topLevelDevice(track, tm.addDeviceToTrack(track, sampler));
            auto row = ruin_settings::object();
            ruin_settings::put(row, "devicePath", remote::toJson(remote::makeDevicePathDto(path)));
            Map::flag(juce::Array<juce::var>{row});
            expectEquals(double(row["monolith"]["scan"]), 1.0);
            expectEquals(int(row["monolith"]["zones"][0][1]), 41);
            expectEquals(int(row["monolith"]["zones"][0][3]), 127);
            expectEquals(row["monolith"]["slices"].size(), 2);
            // Nothing renders it here, so it is silent.
            expectEquals(double(position(row["devicePath"])), -1.0);
            tm.deleteTrack(track);
            list.deleteFile();
            expect(!monolith({z}, 1).isObject());
        }
        beginTest("Arranging a monolith keeps every note on its sound and undoes in one step");
        {
            using namespace magda;
            using S = daw::audio::MagdaSamplerPlugin;
            juce::TemporaryFile first(".wav"), second(".wav");
            const auto one = first.getFile(), two = second.getFile();
            one.replaceWithText("RIFF");
            two.replaceWithText("RIFF");
            one.withFileExtension("json").replaceWithText(R"({"name":"One","rootNote":41,"slices":[
                {"name":"001_growl A","start":0.0,"end":1.0},{"name":"002_growl B","start":1.0,"end":2.0}]})");
            two.withFileExtension("json").replaceWithText(R"({"name":"Two","rootNote":38,"seconds":9,
                "slices":[{"name":"slice_0001","start":3.0,"end":4.5}]})");
            auto& tm = TrackManager::getInstance();
            auto& clips = ClipManager::getInstance();
            auto& undo = UndoManager::getInstance();
            const auto track = tm.createTrack("Arrange", TrackType::Media);
            auto sampler = padSamplerDevice(one.getFullPathName(), 41);
            daw::audio::applyDeviceDeclaration(sampler);
            sampler.findParameterByIndex(S::kSampleEnd)->currentValue = 2.0f;
            sampler.findParameterByIndex(S::kVelStart)->currentValue = 1.0f;
            const auto path =
                ChainNodePath::topLevelDevice(track, tm.addDeviceToTrack(track, sampler));
            const auto clip = clips.createMidiClip(track, 0, 4, ClipView::Arrangement);
            for (int velocity : {1, 64, 100}) {
                MidiNote note;
                note.velocity = velocity;
                clips.addMidiNote(clip, note);
            }
            const auto velocities = [&] {
                juce::String text;
                for (const auto& note : clips.getClip(clip)->midiNotes)
                    text << note.velocity << " ";
                return text;
            };
            const auto before = sampler_edits::zones(path);
            // The second sound goes first and one from another recording goes last.
            juce::Array<juce::var> moved;
            for (int v = 0; v < 128; ++v)
                moved.add(v >= 64 ? 1 : v > 0 ? 43 : 0);
            juce::Array<juce::var> sounds{
                juce::Array<juce::var>{0, one.getFullPathName(), 1.0, 2.0, 1, 42},
                juce::Array<juce::var>{0, one.getFullPathName(), 0.0, 1.0, 43, 84},
                juce::Array<juce::var>{-1, two.getFullPathName(), 3.0, 4.5, 85, 127}};
            auto args = ruin_settings::object();
            ruin_settings::put(args, "devicePath", remote::toJson(remote::makeDevicePathDto(path)));
            ruin_settings::put(args, "sounds", sounds);
            ruin_settings::put(args, "velocities", moved);
            expectEquals(ruin_stones::arrange(args), juce::String());
            const auto after = sampler_edits::zones(path);
            expectEquals(int(after.size()), 3);
            expectEquals(after[2].rootNote, 38);
            expectEquals(after[2].region.start, 3.0);
            expectEquals(after[1].zones.velocityLow, 43);
            expectEquals(velocities(), juce::String("43 1 1 "));
            // Each zone is a sound now, whichever recording it plays.
            const auto face = ruin_sampler::monolith(after, 1);
            expectEquals(face["slices"].size(), 3);
            expectEquals(face["slices"][0][0].toString(), juce::String("002_growl B"));
            expectEquals(face["slices"][2][0].toString(), juce::String("slice_0001"));
            expectEquals(face["wavs"][int(face["slices"][2][3])][2].toString(),
                         juce::String("Two"));
            expect(undo.undo());
            expect(sampler_edits::zones(path) == before);
            expectEquals(velocities(), juce::String("1 64 100 "));
            expect(undo.redo());
            expect(sampler_edits::zones(path) == after);
            expectEquals(velocities(), juce::String("43 1 1 "));
            // Nothing changes when a recording is gone or a sound is not in the instrument.
            sounds.getReference(2).getArray()->set(1, "C:/Missing.wav");
            ruin_settings::put(args, "sounds", sounds);
            expect(ruin_stones::arrange(args).isNotEmpty());
            sounds.getReference(0).getArray()->set(0, 9);
            ruin_settings::put(args, "sounds", sounds);
            expect(ruin_stones::arrange(args).isNotEmpty());
            expect(sampler_edits::zones(path) == after);

            // An empty sampler is set up to play like a monolith.
            const auto blank = padSamplerDevice({}, 60);
            auto fresh = blank;
            daw::audio::applyDeviceDeclaration(fresh);
            const auto own = ChainNodePath::topLevelDevice(track, tm.addDeviceToTrack(track, fresh));
            auto row = ruin_settings::object();
            ruin_settings::put(row, "devicePath", remote::toJson(remote::makeDevicePathDto(own)));
            ruin_sampler::Map::flag(juce::Array<juce::var>{row});
            expect(bool(row["empty"]) && !row["monolith"].isObject());
            ruin_settings::put(args, "devicePath", row["devicePath"]);
            sounds.clear();
            sounds.add(juce::Array<juce::var>{-1, two.getFullPathName(), 3.0, 4.5, 1, 127});
            ruin_settings::put(args, "sounds", sounds);
            expectEquals(ruin_stones::arrange(args), juce::String());
            const auto* device = tm.getDeviceInChainByPath(own);
            expectEquals(device->findParameterByIndex(S::kVelAmount)->currentValue, 0.0f);
            expectEquals(sampler_edits::zones(own).front().region.end, 4.5);
            expect(undo.undo());
            device = tm.getDeviceInChainByPath(own);
            expect(device->findParameterByIndex(S::kVelAmount)->currentValue > 0);

            // Names and hiding live beside the recording, and its other details stay.
            auto name = ruin_settings::object();
            ruin_settings::put(name, "wav", one.getFullPathName());
            ruin_settings::put(name, "name", " metal Gate ");
            ruin_settings::put(name, "start", 1.0);
            expectEquals(ruin_stones::label(name), juce::String());
            expectEquals(ruin_sampler::recording(one).sounds[1][0].toString(),
                         juce::String("metal Gate"));
            expectEquals(ruin_sampler::recording(one).root, 41);
            ruin_settings::put(name, "start", 1.5);
            expect(ruin_stones::label(name).isNotEmpty());
            ruin_settings::put(name, "start", 1.0);
            ruin_settings::put(name, "star", true);
            expectEquals(ruin_stones::label(name), juce::String());
            expect(bool(ruin_sampler::recording(one).sounds[1][3]));
            expect(!bool(ruin_sampler::recording(one).sounds[0][3]));
            expectEquals(ruin_sampler::recording(one).sounds[1][0].toString(),
                         juce::String("metal Gate"));

            const auto riff = ruin_sampler::riff(
                juce::JSON::parse(R"({"beats":4,"notes":[[0,0.5,41,7],[2.5,1,44,90]]})"));
            expect(riff && riff->notes.size() == 2 && riff->notes[1].velocity == 90);
            for (const auto* bad : {R"({"beats":4,"notes":[]})", R"({"beats":4,"notes":[[4,1,41,7]]})",
                                    R"({"beats":4,"notes":[[0,1,41,0]]})", R"({"beats":0,"notes":[[0,1,41,7]]})"})
                expect(!ruin_sampler::riff(juce::JSON::parse(bad)));
            auto hide = ruin_settings::object();
            ruin_settings::put(hide, "wav", one.getFullPathName());
            ruin_settings::put(hide, "hidden", true);
            expectEquals(ruin_stones::label(hide), juce::String());
            expect(ruin_sampler::recording(one).hidden);
            expect(one.existsAsFile());
            tm.deleteTrack(track);
            one.withFileExtension("json").deleteFile();
            two.withFileExtension("json").deleteFile();
        }
        beginTest("Screen reader actions preserve the document revision and ignore mouse input");
        {
            juce::Component parent;
            parent.setBounds(0, 0, 320, 160);
            parent.setFocusContainerType(juce::Component::FocusContainerType::focusContainer);
            parent.addToDesktop(juce::ComponentPeer::windowIsTemporary |
                                juce::ComponentPeer::windowIgnoresKeyPresses);
            magda::ruin_access::Tree tree;
            juce::var result;
            const auto receive = [&](juce::var packet) { result = packet; };
            const auto item = juce::JSON::parse(
                R"([{"id":"tempo","title":"Edit tempo","revision":23,"x":25,"y":4,"w":48,"h":20}])");
            tree.update(parent, item, receive);
            expectEquals(parent.getNumChildComponents(), 1);
            if (auto* child = parent.getChildComponent(0)) {
                expect(child->getBounds() == juce::Rectangle<int>(25, 4, 48, 20));
                expect(!child->hitTest(4, 4));
                auto* handler = child->getAccessibilityHandler();
                expect(handler != nullptr);
                if (handler) {
                    expectEquals(handler->getTitle(), juce::String("Edit tempo"));
                    expect(handler->getActions().invoke(juce::AccessibilityActionType::focus));
                    expectEquals(result["kind"].toString(), juce::String("accessFocus"));
                    expect(handler->getActions().invoke(juce::AccessibilityActionType::press));
                    expectEquals(result["kind"].toString(), juce::String("accessPress"));
                    expectEquals(int(result["control"]["revision"]), 23);
                }
                tree.update(parent, item, receive);
                expect(parent.getChildComponent(0) == child);
            }
            tree.update(parent, {}, receive);
            expectEquals(parent.getNumChildComponents(), 0);
        }
        beginTest("Workspace, hidden rows and hit regions agree across resizes");
        const auto mode = juce::SystemStats::getEnvironmentVariable("MAGDA_RUIN", {});
        if (mode == "0" || mode == "1")
            expect(r::available() == (mode == "1"));
        std::array<r::Rect, 6> boxes{};
        const std::array<int, 6> sizes{48, 84, 0, 4, -1, 31};
        for (int width : {640, 1203, 1920, 3840, 640}) {
            const r::Rect area(9, 11, width, 800);
            bool laidOut = r::flow(area, r::Axis::column, sizes, boxes);
            expect(laidOut == r::available());
            if (!laidOut)
                continue;
            expect(boxes[2].isEmpty());
            expect(boxes[4] == r::Rect(9, 147, width, 633));
            expectEquals(boxes[5].getBottom(), area.getBottom());
            for (int i : {0, 1, 3, 4, 5}) {
                const auto& item = boxes[static_cast<size_t>(i)];
                expectEquals(r::hit(area, r::Axis::column, sizes, item.getPosition()), i);
                expectEquals(r::hit(area, r::Axis::column, sizes,
                                    {item.getRight() - 1, item.getBottom() - 1}),
                             i);
            }
            expectEquals(r::hit(area, r::Axis::column, sizes, {9, 811}), -1);
        }
        auto before = boxes;
        expect(!r::flow({0, 0, 8, 12}, r::Axis::column, sizes, boxes));
        expect(before == boxes);
        if (r::available()) {
            std::array<r::Rect, 3> slots{};
            const std::array<int, 3> row{-1, 24, 30};
            expect(r::flow({7, 8, 132, 26}, r::Axis::row, row, slots, 3));
            expect(slots[0] == r::Rect(7, 8, 72, 26));
            expectEquals(r::hit({7, 8, 132, 26}, r::Axis::row, row, {79, 14}, 3), -1);
            expectEquals(r::hit({7, 8, 132, 26}, r::Axis::row, row, {82, 14}, 3), 1);
        }

        beginTest("Notes and clips keep a move target between disjoint trim handles");
        for (int width : {1, 2, 3, 4, 8, 12, 15, 18, 120, 2000000}) {
            auto grips = r::grips(width, 6);
            expect(grips.at(width / 2) == r::Part::move);
            if (width >= 3) {
                expect(grips.at(0) == r::Part::start);
                expect(grips.at(width - 1) == r::Part::end);
            }
            expect(grips.at(grips.left) == r::Part::move);
            expect(grips.at(width - grips.right - 1) == r::Part::move);
            magda::interaction::ClipSnapshot snapshot{};
            snapshot.width = width;
            snapshot.height = 44;
            for (int x : {0, width / 2, width - 1}) {
                auto result = magda::interaction::clipHit(x, 3, snapshot);
                expect(result.onLeftEdge == (grips.at(x) == r::Part::start));
                expect(result.onRightEdge == (grips.at(x) == r::Part::end));
            }
        }

        beginTest("Folded and scrolled keyboard hit testing");
        for (int rows : {1, 7, 12, 34, 128}) {
            for (int y : {-1, 0, 7, 8, 95, 96, 143, 999, 1024})
                expectEquals(r::pitchRow(y, 8, rows), juce::jlimit(0, rows - 1, y / 8));
        }
        beginTest("Large editor tiles, live paint colours and alpha masks");
        juce::Image image(juce::Image::ARGB, 840, 280, true, juce::SoftwareImageType{});
        juce::Graphics g(image);
        r::surface(g, {0, 0, 840, 50}, r::Surface::panel, juce::Colour(0xff17283a),
                   juce::Colour(0xff85adca), 5);
        for (int x : {8, 72, 410, 832}) {
            expect(image.getPixelAt(x, 20) == juce::Colour(0xff17283a));
            expect(image.getPixelAt(x, 0).getBlue() > 120);
        }
        g.setFont(juce::FontOptions(17.f));
        for (int i = 0; i < 2; ++i) {
            const int y = 54 + i * 30;
            g.setColour(i == 0 ? juce::Colours::red : juce::Colours::lime);
            r::drawText(g, "Bells & Keys <Loop>", 12, y, 250, 28, juce::Justification::centredLeft);
            r::fillRoundedRectangle(g, {275.f, static_cast<float>(y), 120.f, 22.f}, 6.f);
            int count = 0;
            for (int py = y; py < y + 28; py++)
                for (int x = 12; x < 260; x++) {
                    auto c = image.getPixelAt(x, py);
                    if (c.getAlpha() > 80 && (i == 0 ? c.getRed() : c.getGreen()) > 180)
                        ++count;
                }
            expect(count > 60);
            expect(image.getPixelAt(300, y + 10) ==
                   (i == 0 ? juce::Colours::red : juce::Colours::lime));
            expect(image.getPixelAt(275, y).getAlpha() < 20);
        }
        beginTest("A reused Ruin canvas clears old content and survives recycling");
        if (r::available()) {
            juce::Image sample(juce::Image::ARGB, 24, 14, true, juce::SoftwareImageType{});
            juce::Graphics graphics(sample);
            for (int i = 0; i < 1050; ++i) {
                const auto expected = juce::Colour(0xff100000u + static_cast<juce::uint32>(i));
                if (!r::face(graphics, {0, 0, 24, 14}, expected, juce::Colours::transparentBlack,
                             2) ||
                    sample.getPixelAt(12, 7) != expected) {
                    expect(false, "Stale or missing frame at " + juce::String(i));
                    break;
                }
            }
            sample.clear(sample.getBounds());
            expect(r::face(graphics, {0, 0, 24, 14}, juce::Colours::transparentBlack,
                           juce::Colours::transparentBlack, 2));
            expectEquals(static_cast<int>(sample.getPixelAt(12, 7).getAlpha()), 0);
        }
        r::Controls controls;
        juce::ToggleButton toggle("Monitor");
        toggle.setSize(140, 30);
        toggle.setToggleState(true, juce::dontSendNotification);
        {
            juce::Graphics::ScopedSaveState state(g);
            g.setOrigin(460, 12);
            controls.drawToggleButton(g, toggle, true, false);
        }
        magda::TimelineComponent timeline;
        timeline.setSize(840, magda::LayoutConfig::getInstance().timeRulerHeight);
        timeline.setTimelineLength(120.0);
        timeline.setZoom(32.0);
        timeline.setLoopRegionBeats(4., 12.);
        timeline.setLoopEnabled(true);
        timeline.setTimeSelectionBeats(6., 16.);
        {
            juce::Graphics::ScopedSaveState state(g);
            g.setOrigin(0, 128);
            timeline.paintEntireComponent(g, false);
        }
        expect(image.getPixelAt(20, 136).getAlpha() > 200);
        if (mode == "1")
            expect(r::available());
        auto output = juce::SystemStats::getEnvironmentVariable("MAGDA_STUDIO_SNAPSHOTS", {});
        if (output.isNotEmpty()) {
            juce::FileOutputStream out(juce::File(output).getChildFile("ruin-workspace.png"));
            expect(out.setPosition(0) && out.truncate().wasOk());
            expect(juce::PNGImageFormat().writeImageToStream(image, out));
        }
    }
};
static RuinWorkspaceTest ruinWorkspaceTest;
}  // namespace

#if JUCE_WINDOWS && JUCE_64BIT
    #include "magda/daw/api/magda_api_live.hpp"
    #include "magda/daw/api/remote_model_bridge.hpp"
    #include "magda/daw/api/remote_service.hpp"
    #include "magda/daw/core/ClipManager.hpp"
    #include "magda/daw/core/TrackManager.hpp"
    #include "magda/daw/core/UndoManager.hpp"
    #include "magda/daw/engine/IsolatedProxy.hpp"
    #include "magda/daw/ui/windows/MonolithRecorder.hpp"
    #include "magda/daw/ui/windows/RuinAutomation.hpp"
    #include "magda/daw/ui/windows/RuinChild.hpp"
    #include "magda/daw/ui/windows/RuinCurve.hpp"
    #include "magda/daw/ui/windows/RuinGesture.hpp"
    #include "magda/daw/ui/windows/RuinIsolation.hpp"
    #include "magda/daw/ui/windows/RuinMaster.hpp"
    #include "magda/daw/ui/windows/RuinMedia.hpp"
    #include "magda/daw/ui/windows/RuinProject.hpp"
    #include "magda/daw/ui/windows/RuinPrompts.hpp"
    #include "magda/daw/ui/windows/RuinSettings.hpp"
    #include "magda/daw/ui/windows/RuinEq.hpp"
    #include "magda/daw/ui/windows/RuinSteps.hpp"
    #include "magda/daw/ui/windows/RuinWave.hpp"

namespace {
class RustDesktopTest final : public juce::UnitTest {
  public:
    RustDesktopTest() : UnitTest("Rust desktop", "magda") {}
    void runTest() override {
        beginTest("Agent preview streams a finished stereo render and stops at EOF");
        {
            juce::TemporaryFile tmp(".wav");
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatWriter> writer(
                wav.createWriterFor(new juce::FileOutputStream(tmp.getFile()), 48000.0, 2, 16, {}, 0));
            expect(writer != nullptr);
            if (writer) {
                juce::AudioBuffer<float> mix(2, 4800);
                juce::FloatVectorOperations::fill(mix.getWritePointer(0), 0.25f, 4800);
                juce::FloatVectorOperations::fill(mix.getWritePointer(1), -0.5f, 4800);
                expect(writer->writeFromAudioSampleBuffer(mix, 0, mix.getNumSamples()));
                writer.reset();

                // Drive the preview transport directly without opening an audio device.
                magda::AudioIOService io({}, {});
                magda::ruin_media::Preview preview(io);
                preview.transport.prepareToPlay(256, 48000);
                auto reader = std::unique_ptr<juce::AudioFormatReader>(
                    preview.formats.createReaderFor(tmp.getFile()));
                expectWithinAbsoluteError(preview.play(std::move(reader), 0.8f), 0.1, 0.001);
                expect(preview.transport.isPlaying());
                juce::AudioBuffer<float> block(2, 256);
                const juce::AudioSourceChannelInfo info(&block, 0, 256);
                preview.transport.getNextAudioBlock(info);
                preview.transport.getNextAudioBlock(info);
                expectWithinAbsoluteError(block.getSample(0, 150), 0.2f, 0.001f);
                expectWithinAbsoluteError(block.getSample(1, 150), -0.4f, 0.001f);
                for (int i = 0; i < 20; ++i)
                    preview.transport.getNextAudioBlock(info);
                expect(!preview.transport.isPlaying());
                expectEquals(block.getMagnitude(0, 256), 0.0f);
                preview.transport.releaseResources();
            }
        }
        using namespace magda;
        using namespace magda::remote;
        beginTest("The release DLL edits a disposable live model through the desktop command path");
        auto file = juce::File::getSpecialLocation(juce::File::currentExecutableFile)
                        .getSiblingFile("magda_frontend.dll");
        if (!file.existsAsFile() &&
            juce::SystemStats::getEnvironmentVariable("MAGDA_RUIN", {}) != "1")
            return;
        juce::DynamicLibrary dll(file.getFullPathName());
        auto create = reinterpret_cast<void* (*)(int)>(dll.getFunction("magda_ui_create"));
        auto destroy = reinterpret_cast<void (*)(void*)>(dll.getFunction("magda_ui_destroy"));
        auto send = reinterpret_cast<const char* (*)(void*, const char*)>(
            dll.getFunction("magda_ui_event"));
        auto pixels = reinterpret_cast<const uint8_t* (*)(void*, int, int)>(
            dll.getFunction("magda_ui_pixels"));
        if (!create || !destroy || !send || !pixels) {
            expect(false, "Missing Rust desktop ABI");
            return;
        }
        expect(create(0) == nullptr);
        std::unique_ptr<void, decltype(destroy)> ui(create(2), destroy);
        expect(create(1) == nullptr);
        if (!ui) {
            expect(false);
            return;
        }
        {
            std::unique_ptr<void, decltype(destroy)> startup(create(2), destroy);
            if (!startup) {
                expect(false);
                return;
            }
            const auto* reply =
                send(startup.get(), R"({"kind":"startup","name":"MAGDA","status":"Starting"})");
            expect(reply && bool(juce::JSON::parse(juce::String::fromUTF8(reply))["startup"]));
            expect(pixels(startup.get(), 450, 446) != nullptr);
        }
        beginTest(
            "Background Ruin layout publishes ordered frames and actions on the message thread");
        {
            auto* loop = juce::MessageManager::getInstance();
            int frames = 0, callbacks = 0;
            std::vector<size_t> tiles;
            RuinCanvas canvas;
            juce::Component view;
            juce::String lastOperation;
            {
                RuinSurface surface(create, destroy, send, pixels,
                                    [&](juce::var reply, RuinFrame image, bool success) {
                                        expect(loop->isThisTheMessageThread());
                                        expect(success);
                                        ++callbacks;
                                        if (image.width > 0) {
                                            expectEquals(image.width, 1280);
                                            expectEquals(image.height, 760);
                                            tiles.push_back(image.tiles.size());
                                            canvas.apply(image, view);
                                            ++frames;
                                        }
                                        if (reply.hasProperty("op"))
                                            lastOperation = reply["op"].toString();
                                    });
                surface.post(juce::JSON::parse(
                    R"({"kind":"snapshot","revision":1,"project":{"open":true,"path":"demo","name":"Test","tempo":100},"tracks":[],"clips":[]})"));
                surface.post(juce::JSON::parse(R"({"kind":"size","width":1280,"height":760})"));
                expect(!surface.canSample());
                surface.post(juce::JSON::parse(R"({"kind":"down","x":359,"y":26,"count":1})"));
                surface.post(juce::JSON::parse(R"({"kind":"up","x":359,"y":26,"count":1})"));
                expectEquals(callbacks, 0);
                for (int i = 0; i < 200 && callbacks < 4; ++i)
                    loop->runDispatchLoopUntil(10);
                expectEquals(callbacks, 4);
                expect(frames > 0);
                // The first frame is whole. Later ones carry what changed.
                expectEquals(static_cast<int>(tiles.front()), 5 * 6);
                expect(tiles.size() < 2 || tiles.back() < tiles.front());
                expect(canvas.bounds() == juce::Rectangle<int>(1280, 760));
                expectEquals(lastOperation, juce::String("transport.play"));
                expect(surface.canSample());
                for (int i = 0; i < 100; ++i)
                    surface.post(juce::JSON::parse(R"({"kind":"move","x":100,"y":22})"));
            }
            loop->runDispatchLoopUntil(10);
            expectEquals(callbacks, 4);
        }
        beginTest("Desktop operations preserve engine selection and undo");
        MagdaApiLive api;
        RemoteApiService service(api);
        ModelChangeBridge bridge(service);
        RequestContext ctx;
        ctx.clientId = "local-workspace";
        ctx.transport = "desktop";
        ctx.scopes = allScopes();
        auto run = [&](const juce::String& op, const juce::var& args) {
            auto response = service.dispatchSync(op, args, ctx);
            expect(response.ok, op + " " + response.error.message);
            return response.result;
        };
        auto event = [&](const juce::String& input) {
            auto reply = send(ui.get(), input.toRawUTF8());
            expect(reply != nullptr);
            return reply ? juce::JSON::parse(juce::String::fromUTF8(reply)) : juce::var();
        };
        auto empty = juce::JSON::parse("{}");
        auto snapshot = [&] {
            juce::var frame(new juce::DynamicObject());
            auto& body = *frame.getDynamicObject();
            ctx.expectedRevision.reset();
            body.setProperty("kind", "snapshot");
            body.setProperty("revision", static_cast<juce::int64>(service.currentRevision()));
            body.setProperty("project", run("project.get", empty));
            body.setProperty("tracks", run("tracks.list", empty));
            body.setProperty("clips", run("clips.list", empty));
            body.setProperty("selection", run("selection.get", empty));
            body.setProperty("devices", run("devices.list", empty)["devices"]);
            body.setProperty("lanes", run("automation.listLanes", empty));
            body.setProperty("session", run("session.get", empty));
            event(juce::JSON::toString(frame, true));
        };
        auto gesture = [&](int x, int y, int offset, int clicks, const juce::String& op) {
            auto pointer = [&](juce::String type, int px) {
                return event("{\"kind\":\"" + type + "\",\"x\":" + juce::String(px) + ",\"y\":" +
                             juce::String(y) + ",\"count\":" + juce::String(clicks) + "}");
            };
            pointer("down", x);
            auto action = pointer("up", x + offset);
            expectEquals(action["op"].toString(), op);
            if (action["op"].toString() != op)
                return;
            ctx.expectedRevision =
                static_cast<Revision>(static_cast<juce::int64>(action["revision"]));
            run(op, action["args"]);
            snapshot();
        };
        TrackManager::getInstance().clearAllTracks();
        run("tracks.create", juce::JSON::parse(R"({"name":"Desktop","type":"audio"})"));
        // Arrange fills the frame, with the piano roll stacked behind it.
        event(R"({"kind":"dock","layout":{"browser":true,"tabs":[0,3]}})");
        snapshot();
        event(R"({"kind":"size","width":1280,"height":760})");
        expect(pixels(ui.get(), 1280, 760) != nullptr);
        // A frame of the wrong size is answered with a blank one that is safe to copy.
        expect(pixels(ui.get(), 1279, 760) != nullptr);
        gesture(30, 157, 0, 1, "tracks.update");
        gesture(264, 137, 0, 2, "clips.createMidi");
        gesture(292, 138, 24, 1, "clips.move");
        gesture(310, 138, 0, 2, "selection.set");
        gesture(132, 185, 0, 2, "clips.addMidiNote");
        auto clips = run("clips.list", empty);
        expectEquals(clips.size(), 1);
        if (clips.size() == 1) {
            expectEquals(static_cast<double>(clips[0]["startBeat"]), 3.);
            expectEquals(clips[0]["notes"].size(), 1);
        }
        expect(UndoManager::getInstance().canUndo());
        beginTest("Master strip edits clamp, leave tracks alone and undo");
        {
            auto& tracks = TrackManager::getInstance();
            const auto before = tracks.getMasterChannel();
            const auto track = tracks.getTracks().front().volume;
            ruin_master::change(juce::JSON::parse(R"({"volume":0.5})"));
            ruin_master::change(juce::JSON::parse(R"({"pan":-3})"));
            ruin_master::change(juce::JSON::parse(R"({"muted":true})"));
            expectWithinAbsoluteError(tracks.getMasterChannel().volume, 0.5f, 0.001f);
            expectWithinAbsoluteError(tracks.getMasterChannel().pan, -1.f, 0.001f);
            expect(tracks.getMasterChannel().muted);
            expectEquals(tracks.getTracks().front().volume, track);
            for (int i = 0; i < 3; ++i)
                UndoManager::getInstance().undo();
            expectWithinAbsoluteError(tracks.getMasterChannel().volume, before.volume, 0.001f);
            expectWithinAbsoluteError(tracks.getMasterChannel().pan, before.pan, 0.001f);
            expect(tracks.getMasterChannel().muted == before.muted);
        }
        beginTest("Only hosted devices whose process is not keeping up are reported");
        {
            const auto devices = juce::JSON::parse(
                R"([{"format":"vst3","devicePath":{"trackId":1,"section":"fx","topLevelDeviceId":2}},
                    {"format":"vst3","devicePath":{"trackId":1,"section":"fx","topLevelDeviceId":3}},
                    {"format":"internal","devicePath":{"trackId":1,"section":"fx","topLevelDeviceId":4}}])");
            ruin_isolation::read = {};
            expectEquals(ruin_isolation::rows(devices).size(), 0);
            ruin_isolation::read = [](const ChainNodePath& path) {
                return ruin_isolation::Report{path.topLevelDeviceId == 2
                                                  ? ruin_isolation::State::running
                                                  : ruin_isolation::State::behind,
                                              7};
            };
            const auto late = ruin_isolation::rows(devices);
            expectEquals(late.size(), 1);
            expectEquals(late[0]["label"].toString(), juce::String("7 blocks late"));
            expectEquals(static_cast<int>(late[0]["devicePath"]["topLevelDeviceId"]), 3);
            ruin_isolation::read = {};
        }
        beginTest("A device whose worker stopped says so until a new worker takes over");
        {
            // A link with no process behind it stands in for a worker that has gone.
            const auto link = [] {
                auto session = std::make_unique<isolation::Session>();
                if (!session->link.connect(juce::Uuid().toString(), true))
                    session.reset();
                return session;
            };
            const auto devices = juce::JSON::parse(
                R"([{"format":"vst3","devicePath":{"trackId":1,"section":"fx","topLevelDeviceId":2}}])");
            juce::PluginDescription hosted;
            hosted.name = "Hosted";
            auto first = link();
            auto second = link();
            expect(first && second);
            if (first && second) {
                auto* worker = first.get();
                auto plugin = std::make_unique<isolation::Proxy>(hosted, std::move(first));
                ruin_isolation::read = [&](const ChainNodePath&) {
                    return isolation::report(*plugin);
                };
                expectEquals(ruin_isolation::rows(devices).size(), 0);
                worker->failed = true;
                const auto stopped = ruin_isolation::rows(devices);
                expectEquals(stopped.size(), 1);
                expectEquals(stopped[0]["label"].toString(), juce::String("Process stopped"));
                // Reloading the device builds a new instance on a new worker.
                plugin = std::make_unique<isolation::Proxy>(hosted, std::move(second));
                expectEquals(ruin_isolation::rows(devices).size(), 0);
                ruin_isolation::read = {};
            }
        }
        beginTest("A helper that will not leave is ended without holding its owner");
        {
            auto process = std::make_shared<juce::ChildProcess>();
            if (process->start("ping -n 30 127.0.0.1", 0)) {
                const auto began = juce::Time::getMillisecondCounterHiRes();
                ruin_child::leave(process, 50, 1500);
                expect(juce::Time::getMillisecondCounterHiRes() - began < 1000);
                expect(process->isRunning());
                expect(process->waitForProcessToFinish(10000));
            }
            // One that never started, or already left, costs nothing.
            ruin_child::leave(std::make_shared<juce::ChildProcess>(), 5000, 5000);
        }
        beginTest("Frames follow the scale the interface answers and an older one is one to one");
        {
            expectEquals(RuinFrame::scaleIn(juce::JSON::parse(R"({"paint":true})")), 1.0);
            expectEquals(RuinFrame::scaleIn(juce::JSON::parse(R"({"scale":1.5})")), 1.5);
            expectEquals(RuinFrame::scaleIn(juce::JSON::parse(R"({"scale":0})")), 1.0);
            expectEquals(RuinFrame::scaleIn(juce::JSON::parse(R"({"scale":"wide"})")), 1.0);
            juce::Component owner;
            owner.setSize(100, 50);
            RuinCanvas canvas;
            RuinFrame frame;
            frame.width = 150;
            frame.height = 75;
            frame.scale = 1.5;
            frame.tiles.emplace_back(
                juce::Point<int>(0, 0),
                juce::Image(juce::Image::ARGB, 150, 75, true, juce::SoftwareImageType{}));
            frame.tiles.front().second.clear({0, 0, 150, 75}, juce::Colours::white);
            canvas.apply(frame, owner);
            expect(canvas.bounds() == owner.getLocalBounds());
            juce::Image shown(juce::Image::ARGB, 100, 50, true, juce::SoftwareImageType{});
            {
                juce::Graphics g(shown);
                canvas.draw(g);
            }
            expect(shown.getPixelAt(98, 48).getBrightness() > 0.9f);
            expect(shown.getPixelAt(98, 48).getFloatAlpha() > 0.9f);
        }
        beginTest("An interface fault is reported once for each distinct text");
        {
            ruin_prompts::faults.clear();
            ruin_prompts::toastText.clear();
            const auto reply = juce::JSON::parse(R"({"paint":true,"fault":"index out of bounds"})");
            expect(!ruin_prompts::fault(juce::JSON::parse(R"({"paint":true})")));
            expect(!ruin_prompts::fault(juce::JSON::parse(R"({"fault":""})")));
            expect(ruin_prompts::toastText.isEmpty());
            expect(ruin_prompts::fault(reply));
            expect(ruin_prompts::toastText.isNotEmpty());
            ruin_prompts::toastText.clear();
            expect(!ruin_prompts::fault(reply));
            expect(ruin_prompts::toastText.isEmpty());
            expect(ruin_prompts::fault(juce::JSON::parse(R"({"fault":"another"})")));
            ruin_prompts::faults.clear();
            ruin_prompts::toastText.clear();
        }
        beginTest("A selection change leaves the content revision alone");
        {
            const auto content = service.contentChangedAt();
            const auto before = service.currentRevision();
            // What the model bridge reports for a click on a track or a clip.
            service.noteModelChanged(Topic::Selection);
            expect(service.currentRevision() > before);
            expect(service.contentChangedAt() == content);
            service.noteModelChanged(Topic::Tracks);
            expect(service.contentChangedAt() == service.currentRevision());
        }
        beginTest("A held level drag is heard without history and commits or cancels as one step");
        {
            auto& tracks = TrackManager::getInstance();
            auto& history = UndoManager::getInstance();
            const auto id = tracks.getTracks().front().id;
            auto level = [&] { return tracks.getTrack(id)->volume; };
            auto args = [&](double volume) {
                auto value = ruin_settings::object();
                ruin_settings::put(value, "trackId", id);
                ruin_settings::put(value, "volume", volume);
                return value;
            };
            const auto before = level();
            const auto revision = service.currentRevision();
            const auto content = service.contentChangedAt();
            const auto state = history.currentState();
            ruin_gesture::Held drag;
            for (auto volume : {0.2, 0.3, 0.4})
                drag.move(service, args(volume));
            expectWithinAbsoluteError(level(), 0.4f, 0.001f);
            expect(service.currentRevision() == revision);
            expect(service.contentChangedAt() == content);
            expect(history.currentState() == state);
            expect(!drag.commits("tracks.update", args(0.5)["trackId"]));
            expect(!drag.commits("workspace.mix", args(0.5)));
            expect(drag.commit(service, "tracks.update", args(0.5)));
            expectWithinAbsoluteError(level(), 0.5f, 0.001f);
            expect(service.currentRevision() > revision);
            expect(history.currentState() != state);
            history.undo();
            expect(history.currentState() == state);
            expectWithinAbsoluteError(level(), before, 0.001f);

            const auto settled = service.currentRevision();
            drag.move(service, args(1.5));
            drag.move(service, juce::JSON::parse(R"({"cancel":true})"));
            expectWithinAbsoluteError(level(), before, 0.001f);
            expect(service.currentRevision() == settled);
            // A value somebody else wrote during the drag is theirs to keep.
            drag.move(service, args(1.5));
            tracks.setTrackVolume(id, 0.25f);
            drag.cancel(service);
            expectWithinAbsoluteError(level(), 0.25f, 0.001f);
            tracks.setTrackVolume(id, before);

            const auto master = tracks.getMasterChannel().pan;
            drag.move(service, juce::JSON::parse(R"({"pan":-0.5})"));
            expectWithinAbsoluteError(tracks.getMasterChannel().pan, -0.5f, 0.001f);
            expect(!drag.commits("tracks.update", args(0.5)));
            expect(drag.commit(service, "workspace.mix", juce::JSON::parse(R"({"pan":0.5})")));
            expectWithinAbsoluteError(tracks.getMasterChannel().pan, 0.5f, 0.001f);
            history.undo();
            expectWithinAbsoluteError(tracks.getMasterChannel().pan, master, 0.001f);
        }
        beginTest("A held parameter drag is heard without history and commits or cancels as one step");
        {
            auto& tracks = TrackManager::getInstance();
            auto& history = UndoManager::getInstance();
            const auto track = tracks.getTracks().front().id;
            DeviceInfo filter;
            filter.name = "Filter";
            filter.pluginId = "test-filter";
            filter.format = PluginFormat::Internal;
            ParameterInfo cutoff;
            cutoff.paramIndex = 0;
            cutoff.name = "Cutoff";
            cutoff.minValue = 0.f;
            cutoff.maxValue = 10.f;
            cutoff.currentValue = 2.f;
            filter.parameters.push_back(cutoff);
            const auto id = tracks.addDeviceToTrack(track, filter);
            const auto path = ChainNodePath::topLevelDevice(track, id);
            auto value = [&] {
                return tracks.getDeviceInChainByPath(path)->findParameterByIndex(0)->currentValue;
            };
            auto args = [&](double to, const juce::String& name = "Cutoff") {
                auto out = ruin_settings::object();
                ruin_settings::put(out, "devicePath",
                                   remote::toJson(remote::makeDevicePathDto(path)));
                ruin_settings::put(out, "parameterIndex", 0);
                ruin_settings::put(out, "expectedName", name);
                ruin_settings::put(out, "value", to);
                return out;
            };
            auto& devices = api.devices();
            const auto revision = service.currentRevision();
            const auto content = service.contentChangedAt();
            const auto state = history.currentState();
            ruin_gesture::Drag drag;
            // A slot whose name changed is not the control that was pressed.
            drag.move(service, devices, args(5.0, "Resonance"));
            expectWithinAbsoluteError(value(), 2.f, 0.001f);
            for (auto to : {3.0, 4.0, 5.0})
                drag.move(service, devices, args(to));
            expectWithinAbsoluteError(value(), 5.f, 0.001f);
            expect(service.currentRevision() == revision);
            expect(service.contentChangedAt() == content);
            expect(history.currentState() == state);
            expect(!drag.commits("tracks.update", args(6.0)));
            // Out of range goes to the ordinary path, which refuses it.
            expect(!drag.commit(service, "devices.setParameter", args(11.0)));
            expect(drag.commit(service, "devices.setParameter", args(6.0)));
            expectWithinAbsoluteError(value(), 6.f, 0.001f);
            expect(service.currentRevision() > revision);
            expect(history.currentState() != state);

            // The release is answered as devices.setParameter answers, without naming the device.
            const auto named = [&](const juce::var& device) {
                return juce::JSON::toString(device, true) ==
                       juce::JSON::toString(args(6.0)["devicePath"], true);
            };
            auto written = ruin_gesture::Knob::written(args(6.0), path);
            expect(named(ruin_gesture::answer(devices, written)["devicePath"]));
            written.devicePath = juce::var();
            const auto answered = ruin_gesture::answer(devices, written);
            expect(answered["kind"] == "reply" && answered["op"] == "devices.setParameter");
            expect(!answered.hasProperty("devicePath"));
            expectEquals(static_cast<int>(answered["value"]["index"]), 0);
            expectWithinAbsoluteError(static_cast<double>(answered["value"]["currentValue"]), 6.0,
                                      0.001);

            int told = 0;
            float shown = 0;
            auto follow = [&] {
                drag.knob.follow([&](const auto& moved) {
                    ++told;
                    shown = moved.value;
                    expect(named(moved.devicePath) && moved.index == 0);
                });
            };
            follow();
            expectEquals(told, 0);
            history.undo();
            expect(history.currentState() == state);
            expectWithinAbsoluteError(value(), 2.f, 0.001f);
            follow();
            follow();
            expectEquals(told, 1);
            expectWithinAbsoluteError(shown, 2.f, 0.001f);
            history.redo();
            expectWithinAbsoluteError(value(), 6.f, 0.001f);
            follow();
            expectEquals(told, 2);
            history.undo();

            const auto settled = service.currentRevision();
            drag.move(service, devices, args(9.0));
            drag.move(service, devices, juce::JSON::parse(R"({"cancel":true})"));
            expectWithinAbsoluteError(value(), 2.f, 0.001f);
            expect(service.currentRevision() == settled);
            expect(history.currentState() == state);
            // A value somebody else wrote during the drag is theirs to keep.
            drag.move(service, devices, args(9.0));
            tracks.setDeviceParameterValue(path, 0, 7.f);
            drag.cancel(service);
            expectWithinAbsoluteError(value(), 7.f, 0.001f);
            tracks.setDeviceParameterValue(path, 0, 2.f);
            // Only one control is held: a level drag puts the parameter back first.
            const auto master = tracks.getMasterChannel().volume;
            drag.move(service, devices, args(9.0));
            drag.move(service, devices, juce::JSON::parse(R"({"volume":0.5})"));
            expectWithinAbsoluteError(value(), 2.f, 0.001f);
            drag.cancel(service);
            expectWithinAbsoluteError(tracks.getMasterChannel().volume, master, 0.001f);
            tracks.removeDeviceFromTrack(track, id);
        }
        beginTest("Right-click automation covers the clip, holds the value and undoes in one step");
        {
            auto& tracks = TrackManager::getInstance();
            auto& clips = ClipManager::getInstance();
            auto& lanes = AutomationManager::getInstance();
            auto& history = UndoManager::getInstance();
            TimelineController timeline;
            const auto track = tracks.createTrack("Automated", TrackType::Media);
            DeviceInfo filter;
            filter.name = "Filter";
            filter.pluginId = "test-filter";
            filter.format = PluginFormat::Internal;
            ParameterInfo cutoff;
            cutoff.paramIndex = 0;
            cutoff.name = "Cutoff";
            cutoff.minValue = 0.f;
            cutoff.maxValue = 10.f;
            cutoff.currentValue = 2.f;
            filter.parameters.push_back(cutoff);
            const auto path =
                ChainNodePath::topLevelDevice(track, tracks.addDeviceToTrack(track, filter));
            const auto target = ControlTarget::pluginParam(path, 0);
            clips.createMidiClipBeats(track, 8.0, 12.0);
            clips.clearClipSelection();
            history.clearHistory();
            auto args = ruin_settings::object();
            ruin_settings::put(args, "kind", "plugin_param");
            ruin_settings::put(args, "devicePath",
                               remote::toJson(remote::makeDevicePathDto(path)));
            ruin_settings::put(args, "parameterIndex", 0);
            const auto seen = automationReveal().count;
            expect(ruin_automation::automate(args, 9.0, 4.0).isEmpty());
            const auto* lane = lanes.getLane(lanes.getLaneForTarget(target));
            expect(lane && lane->clipIds.size() == 1);
            const auto first = lane ? lane->clipIds.front() : INVALID_AUTOMATION_CLIP_ID;
            if (const auto* clip = lanes.getClip(first)) {
                expectEquals(clip->startBeats, 8.0);
                expectEquals(clip->lengthBeats, 12.0);
                expectEquals(static_cast<int>(clip->points.size()), 2);
                for (const auto& point : clip->points)
                    expectWithinAbsoluteError(point.value, 0.2, 0.001);
            }
            expectEquals(automationReveal().count, seen + 1);
            // Asking again shows the same clip instead of stacking a second one.
            expect(ruin_automation::automate(args, 9.0, 4.0).isEmpty());
            lane = lanes.getLane(lanes.getLaneForTarget(target));
            expect(lane && lane->clipIds.size() == 1);
            expectEquals(automationReveal().count, seen + 2);
            // Past the clip there is nothing to follow, so it takes four bars from this one.
            expect(ruin_automation::automate(args, 25.0, 4.0).isEmpty());
            lane = lanes.getLane(lanes.getLaneForTarget(target));
            expect(lane && lane->clipIds.size() == 2);
            if (const auto* clip = lane ? lanes.getClip(lane->clipIds.back()) : nullptr) {
                expectEquals(clip->startBeats, 24.0);
                expectEquals(clip->lengthBeats, 16.0);
            }
            expect(history.undo());
            expect(history.undo());
            expect(lanes.getLaneForTarget(target) == INVALID_AUTOMATION_LANE_ID);
            ruin_settings::put(args, "lane", true);
            expect(ruin_automation::automate(args, 0.0, 4.0).isEmpty());
            lane = lanes.getLane(lanes.getLaneForTarget(target));
            expect(lane && lane->isAbsolute());
            expect(history.undo());
            auto volume = ruin_settings::object();
            ruin_settings::put(volume, "kind", "track_volume");
            ruin_settings::put(volume, "trackId", track);
            expect(ruin_automation::automate(volume, 9.0, 4.0).isEmpty());
            expect(lanes.getLaneForTarget(ControlTarget::trackVolume(track)) !=
                   INVALID_AUTOMATION_LANE_ID);
            ruin_settings::put(volume, "trackId", 99999);
            expect(ruin_automation::automate(volume, 9.0, 4.0).isNotEmpty());
            history.clearHistory();
            tracks.deleteTrack(track);
        }
        beginTest("Desktop curve edits keep bends and handles and undo in one step");
        {
            auto& automation = AutomationManager::getInstance();
            const auto lane = automation.createLane(
                AutomationTarget::trackPan(TrackManager::getInstance().getTracks().front().id),
                AutomationLaneType::Absolute);
            automation.addPoint(lane, 1.0, 0.35);
            const auto before = automation.getLane(lane)->absolutePoints;
            const auto edit = [&](const juce::String& points) {
                return ruin_automation::write(juce::JSON::parse(
                    "{\"laneId\":" + juce::String(lane) + ",\"points\":" + points + "}"));
            };
            expect(edit(R"([{"beatPosition":4,"value":0.9,"curve":"bezier","shape":[-1,-0.2,0,0]},
                            {"beatPosition":2,"value":0.2,"curve":"linear","tension":1.2}])"));
            const auto& points = automation.getLane(lane)->absolutePoints;
            expectEquals(static_cast<int>(points.size()), 2);
            if (points.size() == 2) {
                expectWithinAbsoluteError(points[0].tension, 1.2, 1.0e-9);
                expect(points[1].curveType == AutomationCurveType::Bezier);
                expectWithinAbsoluteError(points[1].inHandle.beatOffset, -1.0, 1.0e-9);
            }
            // What the desktop reads back is what it sent.
            auto row = juce::JSON::parse(R"({"points":[{},{}]})");
            row.getDynamicObject()->setProperty("id", lane);
            ruin_automation::annotate(juce::Array<juce::var>{row}, {});
            expectWithinAbsoluteError(static_cast<double>(row["points"][0]["tension"]), 1.2,
                                      1.0e-9);
            expectWithinAbsoluteError(static_cast<double>(row["points"][1]["shape"][1]), -0.2,
                                      1.0e-9);
            expect(!edit(R"([{"beatPosition":-1,"value":0.5}])"));
            expect(!edit(R"([{"beatPosition":1,"value":1.5}])"));
            expect(!edit("7"));
            UndoManager::getInstance().undo();
            const auto& restored = automation.getLane(lane)->absolutePoints;
            expectEquals(restored.size(), before.size());
            expect(std::ranges::equal(restored, before, [](const auto& a, const auto& b) {
                return a.id == b.id && a.beatPosition == b.beatPosition && a.value == b.value &&
                       a.tension == b.tension;
            }));
            automation.deleteLane(lane);
        }
        beginTest("Piano roll duplicates and transposes only the pasted selection");
        event(R"({"kind":"key","key":"a","ctrl":true})");
        auto duplicate = event(R"({"kind":"key","key":"d","ctrl":true})");
        expectEquals(duplicate["op"].toString(), juce::String("clips.addMidiEvents"));
        if (duplicate["op"].toString() == "clips.addMidiEvents") {
            auto updated = run("clips.addMidiEvents", duplicate["args"]);
            expectEquals(updated["midiEvents"].size(), 2);
            auto reply = juce::JSON::parse(R"({"kind":"reply","op":"clips.addMidiEvents"})");
            reply.getDynamicObject()->setProperty("value", updated);
            event(juce::JSON::toString(reply, true));
            snapshot();
            auto transpose = event(R"({"kind":"key","key":"up"})");
            expectEquals(transpose["op"].toString(), juce::String("clips.updateMidiEvents"));
            expectEquals(transpose["args"]["events"].size(), 1);
            if (transpose["op"].toString() == "clips.updateMidiEvents") {
                auto result = run("clips.updateMidiEvents", transpose["args"]);
                expectEquals(static_cast<int>(result["midiEvents"][1]["note"]),
                             static_cast<int>(result["midiEvents"][0]["note"]) + 1);
                snapshot();
            }
        }
        beginTest("Deleting and splitting notes each undo in one step");
        {
            auto count = [&] { return run("clips.list", empty)[0]["notes"].size(); };
            const int before = count();
            for (auto [key, after] :
                 {std::pair{R"({"kind":"key","key":"delete"})", before - 1},
                  std::pair{R"({"kind":"key","key":"e","ctrl":true})", before + 1}}) {
                auto edit = event(key);
                expect(edit["op"].toString().isNotEmpty(), key);
                if (edit["op"].toString().isEmpty())
                    continue;
                run(edit["op"].toString(), edit["args"]);
                snapshot();
                expectEquals(count(), after);
                expect(UndoManager::getInstance().undo());
                snapshot();
                expectEquals(count(), before);
            }
        }
        beginTest("A dropped sound makes a track and a clip that undo together");
        {
            juce::TemporaryFile tone(".wav");
            {
                juce::WavAudioFormat wav;
                std::unique_ptr<juce::AudioFormatWriter> writer(wav.createWriterFor(
                    new juce::FileOutputStream(tone.getFile()), 48000.0, 1, 16, {}, 0));
                juce::AudioBuffer<float> sound(1, 48000 * 4);
                sound.clear();
                sound.setSample(0, 10, 0.5f);
                expect(writer && writer->writeFromAudioSampleBuffer(sound, 0, 48000 * 4));
            }
            struct Steady final : TempoMap {
                double beatToTime(double beat) const override {
                    return beat * 0.6;
                }
                double timeToBeat(double seconds) const override {
                    return seconds / 0.6;
                }
                double bpmAt(double) const override {
                    return 100;
                }
            };
            static Steady tempo;
            api.setProjectTempoMap([] { return &tempo; });
            auto& tracks = TrackManager::getInstance();
            auto& history = UndoManager::getInstance();
            const auto path = tone.getFile().getFullPathName();
            const auto count = tracks.getTracks().size();
            const auto steps = [&](const juce::String& list) {
                auto args = juce::JSON::parse(R"({"name":"Add Sample","steps":[)" + list + "]}");
                for (auto& step : *args["steps"].getArray())
                    if (step["params"].hasProperty("samplePath"))
                        step["params"].getDynamicObject()->setProperty("samplePath", path);
                ctx.expectedRevision = service.currentRevision();
                juce::Array<juce::var> results;
                return std::pair(ruin_steps::run(service, args, ctx, results), results);
            };
            const juce::String made =
                R"({"method":"tracks.create","params":{"type":"audio","name":"Drop"}})";
            const juce::String clip =
                R"(,{"method":"clips.loadSample","params":{"samplePath":"","placement":
                   {"view":"arrangement","trackId":{"$ref":"0.id"},"startBeat":4}}})";
            // A loop of eight beats at 120 stays eight beats long, whatever the song's tempo is.
            const juce::String fit =
                R"(,{"method":"clips.updateAudio","params":{"clipId":{"$ref":"1.id"},"playback":"beat","sourceBpm":120}}
                   ,{"method":"clips.resize","params":{"clipId":{"$ref":"1.id"},"edge":"end","lengthBeats":8}}
                   ,{"method":"selection.set","params":{"trackId":null,"clipId":{"$ref":"1.id"},"clipIds":[{"$ref":"1.id"}],
                     "automationLaneId":null,"automationClipId":null,"noteClipId":null,"noteIndices":[]}})";
            auto [error, results] = steps(made + clip + fit);
            expectEquals(error, juce::String());
            expectEquals(tracks.getTracks().size(), count + 1);
            if (error.isEmpty()) {
                const auto* added = ClipManager::getInstance().getClip(int(results[1]["id"]));
                expect(added != nullptr);
                const auto shown = run("clips.list", empty);
                for (const auto& row : *shown.getArray())
                    if (row["id"] == results[1]["id"]) {
                        expectWithinAbsoluteError(double(row["startBeat"]), 4.0, 1e-6);
                        expectWithinAbsoluteError(double(row["lengthBeats"]), 8.0, 1e-3);
                    }
            }
            history.undo();
            expectEquals(tracks.getTracks().size(), count);
            expectEquals(run("clips.list", empty).size(), 1);
            history.redo();
            expectEquals(run("clips.list", empty).size(), 2);
            history.undo();
            // A later step that fails takes the track back too.
            const auto failed =
                steps(made + R"(,{"method":"clips.resize","params":{"clipId":{"$ref":"0.none"}}})");
            expect(failed.first.isNotEmpty());
            expectEquals(tracks.getTracks().size(), count);

            // A kit: the grid, its sounds and a clip, as one step back.
            const auto kit = steps(
                made +
                R"(,{"method":"devices.add","params":{"trackId":{"$ref":"0.id"},"catalogId":"drumgrid"}}
                   ,{"method":"pads.setSample","params":{"gridPath":{"$ref":"1.devicePath"},"padIndex":0,"samplePath":""}}
                   ,{"method":"clips.createMidi","params":{"lengthBeats":4,"placement":
                     {"view":"arrangement","trackId":{"$ref":"0.id"},"startBeat":0}}})");
            expectEquals(kit.first, juce::String());
            history.undo();
            expectEquals(tracks.getTracks().size(), count);
            expectEquals(run("clips.list", empty).size(), 1);
            // An equalizer dot moves two settings. The release is one step.
            const auto eq = steps(
                made +
                R"(,{"method":"devices.add","params":{"trackId":{"$ref":"0.id"},"catalogId":"magda_eq"}})");
            expectEquals(eq.first, juce::String());
            if (eq.first.isEmpty()) {
                const auto device = eq.second[1]["devicePath"];
                auto where = ruin_settings::object();
                ruin_settings::put(where, "devicePath", device);
                ruin_settings::put(where, "assignedOnly", true);
                const auto value = [&](const char* name) {
                    ctx.expectedRevision.reset();
                    const auto list = run("devices.listParameters", where);
                    for (const auto& p : *list.getArray())
                        if (p["name"] == name)
                            return double(p["currentValue"]);
                    return -1000.;
                };
                const auto dot = [&](double hz, double db) {
                    juce::Array<juce::var> list;
                    const auto put = [&](int index, const char* name, double to) {
                        auto knob = ruin_settings::object();
                        ruin_settings::put(knob, "devicePath", device);
                        ruin_settings::put(knob, "parameterIndex", index);
                        ruin_settings::put(knob, "expectedName", name);
                        ruin_settings::put(knob, "value", to);
                        list.add(knob);
                    };
                    put(7, "Band 2 Freq", hz);
                    put(8, "Band 2 Gain", db);
                    put(5, "Band 2 Enabled", 1);
                    auto args = ruin_settings::object();
                    ruin_settings::put(args, "knobs", list);
                    return args;
                };
                ruin_gesture::Drag drag;
                auto& devices = api.devices();
                const double rest = value("Band 2 Freq");
                drag.move(service, devices, dot(400, 3));
                drag.move(service, devices, dot(900, -6));
                expectWithinAbsoluteError(value("Band 2 Freq"), 900., 1.);
                drag.cancel(service);
                expectWithinAbsoluteError(value("Band 2 Freq"), rest, 0.1);
                expectWithinAbsoluteError(value("Band 2 Enabled"), 0., 1e-6);
                drag.move(service, devices, dot(400, 3));
                expect(drag.commits("workspace.knobs", {}));
                expectEquals(int(drag.knobs.commit(service, devices, dot(500, 4)).size()), 3);
                expect(!drag.commits("workspace.knobs", {}));
                expectWithinAbsoluteError(value("Band 2 Freq"), 500., 1.);
                expectWithinAbsoluteError(value("Band 2 Gain"), 4., 1e-3);
                expectWithinAbsoluteError(value("Band 2 Enabled"), 1., 1e-6);
                history.undo();
                expectWithinAbsoluteError(value("Band 2 Freq"), rest, 0.1);
                expectWithinAbsoluteError(value("Band 2 Gain"), 0., 1e-3);
                expectWithinAbsoluteError(value("Band 2 Enabled"), 0., 1e-6);
                history.undo();
                expectEquals(tracks.getTracks().size(), count);
            }
            api.setProjectTempoMap([]() -> const TempoMap* { return nullptr; });
            ctx.expectedRevision.reset();
            snapshot();
        }
        beginTest("An equalizer's spectrum finds a tone and falls when the sound stops");
        {
            struct Tone {
                engine::SampleRing before{8192}, after{8192};
                double getSampleRate() const {
                    return 48000;
                }
                const engine::SampleRing& getPreSpectrumTapBuffer() const {
                    return before;
                }
                const engine::SampleRing& getPostSpectrumTapBuffer() const {
                    return after;
                }
            } tone;
            ruin_eq::Reader reader;
            expect(!reader.measure(tone).isObject());
            std::vector<float> wave(8192);
            for (size_t i = 0; i < wave.size(); ++i)
                wave[i] = 0.5f * std::sin(float(i) * juce::MathConstants<float>::twoPi / 48.f);
            juce::var heard;
            for (int i = 0; i < 12; ++i) {
                tone.before.write(wave.data(), int(wave.size()));
                if (auto now = reader.measure(tone); now.isObject())
                    heard = now;
            }
            const auto& line = *heard["before"].getArray();
            expectEquals(line.size(), 128);
            int loudest = 0;
            for (int i = 1; i < line.size(); ++i)
                if (double(line[i]) > double(line[loudest]))
                    loudest = i;
            // 1 kHz lies at log10(50) / 3 of the way from 20 Hz to 20 kHz.
            expectWithinAbsoluteError(loudest / 127., std::log10(50.) / 3., 0.01);
            expectWithinAbsoluteError(double(line[loudest]), -6., 1.);
            expectWithinAbsoluteError(double(heard["after"][loudest]), -100., 0.1);
            for (int i = 0; i < 80; ++i)
                if (auto now = reader.measure(tone); now.isObject())
                    heard = now;
            expect(double(heard["before"][loudest]) < -95.);
        }
        beginTest("Tracks send to one new effect bus in a single undo step");
        {
            auto tracks = [&] { return run("tracks.list", empty); };
            const int before = tracks().size();
            const auto source = tracks()[0]["id"].toString();
            run("batch.apply",
                juce::JSON::parse(
                    R"({"steps":[{"method":"tracks.create","params":{"type":"aux","name":"Effect bus 1"}},)"
                    R"({"method":"sends.create","params":{"trackId":)" +
                    source +
                    R"(,"destinationEndpointId":{"$ref":"track:0.id"},"level":0.5}}]})"));
            const auto made = tracks();
            expectEquals(made.size(), before + 1);
            const auto* sender = TrackManager::getInstance().getTrack(source.getIntValue());
            expect(sender != nullptr && sender->sends.size() == 1);
            if (sender != nullptr && sender->sends.size() == 1) {
                bool found = false;
                for (int i = 0; i < made.size(); ++i)
                    found |= static_cast<int>(made[i]["id"]) == sender->sends[0].destTrackId &&
                             made[i]["name"].toString() == "Effect bus 1";
                expect(found);
            }
            expect(UndoManager::getInstance().undo());
            expectEquals(tracks().size(), before);
            snapshot();
        }
        beginTest("An arrangement group duplicates in one undo step");
        event(R"({"kind":"key","key":"F2"})");
        auto copyArgs =
            juce::JSON::parse(R"({"destination":{"view":"arrangement","startBeat":7}})");
        copyArgs.getDynamicObject()->setProperty("clipId", clips[0]["id"]);
        copyArgs["destination"].getDynamicObject()->setProperty("trackId", clips[0]["trackId"]);
        run("clips.duplicate", copyArgs);
        snapshot();
        auto all = event(R"({"kind":"key","key":"a","ctrl":true})");
        expectEquals(all["op"].toString(), juce::String("selection.set"));
        if (all["op"].toString() == "selection.set") {
            auto selected = run("selection.set", all["args"]);
            expectEquals(selected["clipIds"].size(), 2);
            snapshot();
            auto group = event(R"({"kind":"key","key":"d","ctrl":true})");
            expectEquals(group["op"].toString(), juce::String("batch.apply"));
            if (group["op"].toString() == "batch.apply") {
                run("batch.apply", group["args"]);
                snapshot();
                expectEquals(run("clips.list", empty).size(), 4);
                expect(UndoManager::getInstance().undo());
                snapshot();
                expectEquals(run("clips.list", empty).size(), 2);
            }
        }
        beginTest("Chain positions count racks, and a move index names a gap");
        {
            auto& tm = TrackManager::getInstance();
            const auto track = tm.createTrack("Chain");
            auto device = [&](const char* name) {
                DeviceInfo info;
                info.name = name;
                info.pluginId = "utility";
                info.format = PluginFormat::Internal;
                return tm.addDeviceToTrack(track, info);
            };
            const auto first = device("A");
            tm.addRackToTrack(track, "Rack");
            device("B");
            const auto last = device("C");
            magda::ruin_pattern::Editor patterns;
            auto order = [&] {
                auto list = run("devices.list", empty)["devices"];
                patterns.annotate(list);
                juce::StringArray out;
                for (const auto& d : *list.getArray())
                    if (int(d["devicePath"]["trackId"]) == track)
                        out.add(d["name"].toString() + d["chainIndex"].toString());
                return out.joinIntoString(" ");
            };
            auto move = [&](DeviceId id, int gap) {
                auto args = juce::JSON::parse("{}");
                const auto path = ChainNodePath::topLevelDevice(track, id);
                args.getDynamicObject()->setProperty(
                    "devicePath", remote::toJson(remote::makeDevicePathDto(path)));
                args.getDynamicObject()->setProperty("toIndex", gap);
                ctx.expectedRevision.reset();
                run("devices.move", args);
            };
            expectEquals(order(), juce::String("A0 B2 C3"));
            move(first, 3);
            expectEquals(order(), juce::String("B1 A2 C3"));
            move(last, 1);
            expectEquals(order(), juce::String("C1 B2 A3"));
            expect(UndoManager::getInstance().undo());
            expectEquals(order(), juce::String("B1 A2 C3"));
            tm.deleteTrack(track);
            snapshot();
        }
        beginTest("Recorder session exposes only idle controls before a capture");
        {
            MonolithRecorder recorder;
            auto req = juce::JSON::parse("{}");
            auto act = [&](const char* mode) {
                req.getDynamicObject()->setProperty("mode", mode);
                return recorder.workspace(req);
            };
            auto idle = act("poll");
            expect(!recorder.isShowing() && !recorder.capturing());
            expect(!bool(idle["insert"]) && !bool(idle["rebuild"]));
            expectEquals(idle["gate"].toString(), juce::String("-48 dB"));
            expectEquals(act("gap")["gap"].toString(), juce::String("350 ms"));
            expectEquals(act("pitch")["pitch"].toString(), juce::String("C#"));
            expect(!bool(act("insert")["inserted"]));
            expect(!bool(act("stop")["recording"]));
            expect(!recorder.needsPoll());
            // The instrument's library lists every take and opens one by its file.
            const auto takes = act("library")["library"];
            expect(takes.isArray());
            if (takes.size() > 1) {
                req.getDynamicObject()->setProperty("wav", takes[1][0]);
                const auto picked = act("library");
                expectEquals(picked["wav"].toString(), takes[1][0].toString());
                expectEquals(picked["sounds"].size(), int(takes[1][2]));
                // Hearing a sound of another take leaves this one in view.
                auto& span = *req.getDynamicObject();
                span.setProperty("wav", takes[0][0]);
                span.setProperty("start", 0.0);
                span.setProperty("end", 0.05);
                const auto heard = act("hear");
                expectEquals(heard["wav"].toString(), takes[1][0].toString());
                if (bool(heard["playing"]))
                    expectEquals(heard["heard"][0].toString(), takes[0][0].toString());
                act("hide");
                span.setProperty("wav", "C:/not-in-the-library.wav");
                expect(!bool(act("hear")["playing"]));
            }
        }
        beginTest("Modulation curves preserve handles and sample the engine evaluator");
        {
            namespace curve = magda::ruin_curve;
            const std::vector<magda::CurvePointData> points{
                {0, 0, 0, 0, 0, 0, 0.1f, 0.2f}, {0.5f, 1, 0, 2}, {1, 0}};
            auto data = curve::encode(points);
            expect(curve::decode(data) == points);
            const auto preview = curve::preview(points);
            expectEquals(preview.size(), 257);
            expectWithinAbsoluteError(double(preview[192]), 1., 0.001);
            data[1][0] = 0;
            expect(!curve::decode(data));
            data[1][0] = 0.5;
            data[1][3] = 5;
            expect(!curve::decode(data));
            expect(!curve::decode(juce::JSON::parse("[[0,1],[1,0]]")));
        }
        beginTest("Notice IDs isolate callbacks and worker cancellation is cooperative");
        {
            namespace bus = magda::ruin_prompts;
            int answer = -1;
            int reviewAnswer = -1;
            auto review =
                bus::reviewEdit("Batch", "Details", [&](int result) { reviewAnswer = result; });
            expect(bool(bus::snapshot()["review"]));
            bus::declineReviews();
            bus::respond(review->id, 2);
            expectEquals(reviewAnswer, 0);
            expect(bus::pending.empty());
            auto ticket = bus::post("Recover", "Test", "Recover", "Discard", "Cancel",
                                    [&](int choice) { answer = choice; });
            bus::respond(ticket->id + 1, 2);
            expectEquals(answer, -1);
            expectEquals(static_cast<int>(bus::snapshot()["id"]), ticket->id);
            bus::respond(ticket->id, 0);
            expectEquals(answer, 0);
            bus::respond(ticket->id, 2);
            expectEquals(answer, 0);
            int checks = 0;
            auto option = bus::post("Convert", "Test", "Save copy", {}, "Not now");
            option->option = "Do not ask again";
            option->onChecked = [&] { ++checks; };
            expectEquals(bus::snapshot()["option"].toString(), option->option);
            bus::respond(option->id + 1, 0, true);
            bus::respond(option->id, 2, true);
            expectEquals(checks, 0);
            bus::respond(option->id, 0, true);
            bus::respond(option->id, 1, true);
            expectEquals(checks, 1);
            auto work = bus::post("Export", "Test", {}, {}, "Cancel", [&](int) { ++answer; }, true);
            bus::respond(work->id, 1);
            expectEquals(answer, 0);
            bus::respond(work->id, 0);
            bus::respond(work->id, 0);
            expectEquals(answer, 1);
            expect(work->cancelling);
            bus::finish(work);
            expect(bus::pending.empty());
            juce::ScopedValueSetter<bool> enable(bus::enabled, true);
            auto oldWait = std::move(bus::waitForChoice);
            const auto ask = []() {
                return bus::question("Changes", "Project", "Save", "Discard", "Cancel");
            };
            auto oldReveal = std::move(bus::reveal);
            int revealed = 0;
            bus::reveal = [&] { ++revealed; };
            bus::waitForChoice = {};
            expectEquals(ask(), 0);
            // Nobody was asked: the caller must not take this 0 for a Cancel.
            expect(!bus::asked);
            expectEquals(revealed, 1);
            for (int choice : {0, 1, 2}) {
                bus::waitForChoice = [&](const auto& n) {
                    expectEquals(ask(), 0);
                    expect(!bus::asked);
                    bus::respond(n->id, choice);
                };
                revealed = 0;
                expectEquals(ask(), choice);
                // A Cancel the person chose counts as asked, unlike the nested refusal.
                expect(bus::asked);
                expectEquals(revealed, 1);
                expect(bus::pending.empty());
            }
            bus::waitForChoice = [](const auto&) {};
            revealed = 0;
            expectEquals(ask(), 0);
            expect(!bus::asked);
            expectEquals(revealed, 0);
            expect(bus::pending.empty());
            bus::waitForChoice = std::move(oldWait);
            bus::reveal = std::move(oldReveal);
        }
        beginTest("A lost surface answers every decision and keeps progress notices");
        {
            namespace bus = magda::ruin_prompts;
            int permission = -1, removal = -1, cancelled = 0;
            juce::StringArray shown;
            bus::post("Remote access", "Allow?", "Allow", {}, "Deny",
                      [&](int choice) { permission = choice; });
            auto work = bus::post("Export", "Working", {}, {}, "Cancel", [&](int) { ++cancelled; },
                                  true);
            bus::post("Plug-in missing", "Details", "OK");
            bus::post("Delete tracks", "Sure?", "Delete", {}, "Cancel",
                      [&](int choice) { removal = choice; });
            bus::abandon([&](const bus::Notice& notice) { shown.add(notice.title); });
            expectEquals(permission, 0);
            expectEquals(removal, 0);
            expect(shown == juce::StringArray{"Plug-in missing"});
            expectEquals(cancelled, 0);
            expectEquals(static_cast<int>(bus::pending.size()), 1);
            expect(bus::pending.front() == work);
            bus::finish(work);
            expect(bus::pending.empty());

            magda::RuinRestarts restarts;
            expect(restarts.allow(0.0));
            expect(restarts.allow(1000.0));
            expect(!restarts.allow(2000.0));
            expect(restarts.allow(2000.0 + magda::RuinRestarts::windowMs + 1.0));
        }
        beginTest("A section of the shared projection is rebuilt only when its topics moved");
        {
            namespace p = magda::ruin_projection;
            using Topic = magda::remote::Topic;
            using Changes = std::vector<magda::remote::ChangeSource::Change>;
            p::Topics topics;
            expect(topics.moved({Topic::Clips}, {}));
            auto at = topics.stamp(5);
            expect(!topics.moved({Topic::Clips, Topic::Devices, Topic::Automation}, at));
            expect(!topics.settled(6));
            // A selection click bumps the revision and leaves every heavy section alone.
            topics.note(Changes{{Topic::Selection, 6, false}}, 6);
            expect(topics.settled(6));
            expect(!topics.moved({Topic::Clips, Topic::Devices, Topic::Automation}, at));
            topics.note(Changes{{Topic::Clips, 7, false}}, 7);
            expect(topics.moved({Topic::Project, Topic::Clips}, at));
            expect(!topics.moved({Topic::Project, Topic::Devices}, at));
            // A handler marks one revision ahead. A build that lands between the mark
            // and the commit must still see the change afterwards.
            topics.note(Changes{{Topic::Devices, 8, false}}, 7);
            const auto between = topics.stamp(7);
            expect(topics.moved({Topic::Devices}, between));
            expect(!topics.moved({Topic::Devices}, topics.stamp(8)));
            // A parameter move marks its topic with no bump at all.
            const auto idle = topics.stamp(8);
            topics.note(Changes{{Topic::Devices, 8, false}}, 8);
            expect(topics.moved({Topic::Devices}, idle));
            // A project boundary moves everything, whatever it lists.
            const auto before = topics.stamp(8);
            topics.note(Changes{{Topic::Project, 9, true}}, 9);
            expect(topics.moved({Topic::Automation}, before));
            expect(!topics.moved({Topic::Automation}, topics.stamp(9)));

            magda::remote::ChangeSource source;
            magda::remote::Revision rev = 3;
            auto shared = p::Shared::watch(source, [&] { return rev; });
            expect(shared->needsAll(3, 0, -1) && !shared->current(3, 0, -1));
            shared->commit(3, 0, -1);
            expect(shared->current(3, 0, -1) && shared->build == 1);
            expect(!shared->current(3, 1, -1) && shared->needsAll(3, 1, -1));
            expect(!shared->current(3, 0, 2) && shared->needsAll(3, 0, 2));
            // Until the change source reports a bump, nothing is known about it.
            rev = 4;
            source.markChanged(Topic::Selection, 4);
            expect(!shared->current(4, 0, -1) && shared->needsAll(4, 0, -1));
            source.flush();
            expect(!shared->needsAll(4, 0, -1));
            shared->commit(4, 0, -1);
            shared->stale = true;
            expect(!shared->current(4, 0, -1) && shared->needsAll(4, 0, -1));
            shared->commit(4, 0, -1);
            // A waveform still loading asks for the clips again, once a second.
            shared->pendingPeaks = true;
            shared->peaksAt = 1000.0;
            expect(!shared->retryPeaks(1500.0) && shared->current(4, 0, -1));
            expect(shared->retryPeaks(2100.0));
            expect(!shared->current(4, 0, -1) && !shared->needsAll(4, 0, -1));
            expect(!shared->retryPeaks(4000.0));
            shared.reset();
            source.markChanged(Topic::Clips, 5);
            source.flush();
        }
        beginTest("Waveform peaks are read once for each source range and thumbnail");
        {
            struct Thumb {
                mutable int queries = 0;
                juce::int64 hash = 1;
                double total = 2.0;
                int getNumChannels() const {
                    return 2;
                }
                juce::int64 getHashCode() const {
                    return hash;
                }
                double getTotalLength() const {
                    return total;
                }
                void getApproximateMinMax(double, double, int, float& low, float& high) const {
                    ++queries;
                    low = -1.0f;
                    high = 0.25f;
                }
            } thumb;
            magda::ruin_projection::Peaks peaks;
            const auto first = peaks.read("a.wav", 0.0, 1.0, thumb);
            expectEquals(first.size(), 256);
            expectEquals(static_cast<int>(first[0]), 255);
            expectEquals(thumb.queries, 512);
            peaks.read("a.wav", 0.0, 1.0, thumb);
            expectEquals(thumb.queries, 512);
            peaks.read("a.wav", 0.5, 1.0, thumb);
            expectEquals(thumb.queries, 1024);
            expectEquals(peaks.size(), 2);
            // The file was decoded again: same address, new content.
            thumb.hash = 2;
            peaks.read("a.wav", 0.0, 1.0, thumb);
            expectEquals(thumb.queries, 1536);
            thumb.total = 3.0;
            peaks.read("a.wav", 0.0, 1.0, thumb);
            expectEquals(thumb.queries, 2048);
            peaks.sweep();
            expectEquals(peaks.size(), 2);
            peaks.read("a.wav", 0.5, 1.0, thumb);
            peaks.sweep();
            expectEquals(peaks.size(), 1);
            peaks.forget("a.wav", 0.5, 1.0);
            expectEquals(peaks.size(), 0);
        }
        beginTest("Ruin indexes a disposable sound folder with explicit confirmation");
        {
            juce::TemporaryFile scratch;
            const auto dir = scratch.getFile();
            expect(dir.createDirectory().wasOk());
            const auto folder = dir.getChildFile("Sounds");
            expect(folder.createDirectory().wasOk());
            auto file = folder.getChildFile("Tone.wav");
            auto stream = file.createOutputStream();
            juce::WavAudioFormat format;
            auto writer = std::unique_ptr<juce::AudioFormatWriter>(
                format.createWriterFor(stream.get(), 44100, 1, 16, {}, 0));
            if (writer) {
                stream.release();
                juce::AudioBuffer<float> buffer(1, 4410);
                buffer.clear();
                expect(writer->writeFromAudioSampleBuffer(buffer, 0, buffer.getNumSamples()));
                writer.reset();
            } else
                expect(false);
            auto args = juce::JSON::parse(R"({"policy":0,"tags":"Test,Kit","folders":true})");
            magda::ruin_media::IndexRun job;
            job.folder = folder.getFullPathName();
            args.getDynamicObject()->setProperty("folder", job.folder);
            expect(!job.valid(args));
            args.getDynamicObject()->setProperty("confirm", true);
            expect(job.valid(args));
            const std::filesystem::path path(
                dir.getChildFile("media.db").getFullPathName().toWideCharPointer());
            job.run(args, path);
            expect(!job.running);
            expect(job.result.contains("1 new"), job.result);
            auto bad = args.clone();
            bad.getDynamicObject()->setProperty("policy", 3);
            expect(!job.valid(bad));
            magda::ruin_media::IndexRun repeat;
            repeat.folder = job.folder;
            repeat.run(args, path);
            expect(repeat.result.contains("1 unchanged"), repeat.result);
        }
        beginTest(
            "Ruin preserves parameter identities, unrelated values and internal restrictions");
        {
            magda::ruin_params::Draft draft;
            draft.config.entries.resize(2);
            draft.config.entries[0].id = "cutoff";
            draft.config.entries[1].id = "drive";
            auto saved = draft.config;
            std::swap(saved.entries[0], saved.entries[1]);
            saved.entries[0].miniMixer = true;
            saved.entries[0].valueTable = std::vector<juce::String>{"a", "b"};
            draft.merge(saved);
            expect(bool(draft.describe()["entries"][1]["mini"]));
            magda::PluginParameterConfig next;
            auto args = juce::JSON::parse(
                R"({"confirm":true,"token":0,"changes":[{"index":0,"agent":true,"mini":true,"min":0,"max":100,"center":25}]})");
            expect(draft.edit(args, next));
            expect(next.entries[0].aiAgent && next.entries[0].rangeCenter == 25.f);
            expect(next.entries[1].valueTable == saved.entries[0].valueTable);
            draft.internal = true;
            expect(draft.edit(args, next));
            expect(!next.entries[0].aiAgent && next.entries[0].miniMixer);
            draft.internal = false;
            args["changes"][0].getDynamicObject()->setProperty("center", 110);
            expect(!draft.edit(args, next));
            args.getDynamicObject()->setProperty("token", 1);
            expect(!draft.edit(args, next));
        }
        beginTest("Gain staging rejects stale actions and drops unrelated agent replies");
        {
            magda::ruin_gain::Pass pass;
            auto args = juce::JSON::parse(R"({"mode":"start","track":0,"version":0,"target":-12})");
            pass.request(args, 1, false);
            expect(!pass.active);
            pass.request(juce::JSON::parse(R"({"mode":"start","track":0,"version":0,"target":42})"),
                         1, true);
            expect(!pass.active);
            pass.pending = std::make_shared<magda::ruin_gain::Proposal>();
            auto stale = pass.pending;
            pass.clear("Cancelled");
            stale->ready = true;
            pass.poll(1);
            expect(!pass.active && !pass.pending && pass.moves.empty());
            expect(pass.status(0)["note"].toString() == "Cancelled");
        }
        beginTest("Sample browsing skips unsupported files and drops stale folder requests");
        {
            juce::TemporaryFile scratch;
            auto dir = scratch.getFile();
            expect(dir.createDirectory().wasOk());
            expect(dir.getChildFile("kit").createDirectory().wasOk());
            expect(dir.getChildFile("bell.wav").create().wasOk());
            expect(dir.getChildFile("readme.txt").create().wasOk());
            std::atomic<int> generation{4};
            auto page = magda::ruin_media::list(dir, generation, 4);
            expect(page["entries"].isArray());
            expectEquals(page["entries"].size(), 2);
            expect(magda::ruin_media::list(dir, generation, 3).isVoid());
            const std::filesystem::path dbPath(
                dir.getChildFile("check.db").getFullPathName().toWideCharPointer());
            auto args = juce::JSON::parse(R"({"offset":0,"seed":-1})");
            expect(magda::ruin_media::database(args, generation, 4, dbPath)["error"].isString());
            expect(!std::filesystem::exists(dbPath));
            {
                magda::media::MediaDatabase db(dbPath);
                db.execute(
                    "INSERT INTO media_file(path,kind,format,size_bytes,mtime_ns,indexed_at) "
                    "VALUES ('C:/Samples/TestBell.wav','audio','wav',0,0,1)");
            }
            expect(magda::ruin_media::database(args, generation, 3, dbPath).isVoid());
            const auto indexed = magda::ruin_media::database(args, generation, 4, dbPath);
            if (indexed["entries"].size() == 1) {
                auto entry = indexed["entries"][0];
                auto edit = entry.clone();
                auto updated = entry["metadata"].clone();
                updated.getDynamicObject()->setProperty("tags", "bright, bell");
                updated.getDynamicObject()->setProperty("bpm", "126.5");
                edit.getDynamicObject()->setProperty("before", entry["metadata"]);
                edit.getDynamicObject()->setProperty("after", updated);
                magda::media::MediaDatabase db(dbPath);
                auto stale =
                    magda::media::getEditableMediaRow(db, static_cast<juce::int64>(entry["id"]));
                expect(magda::ruin_media::editMetadata(db, edit));
                expect(!magda::ruin_media::editMetadata(db, edit));
                if (stale) {
                    magda::media::BulkEditableMediaUpdate patch;
                    patch.bpm = 130;
                    expectEquals(
                        magda::media::updateEditableMediaRows(db, {stale->fileId}, patch, &*stale),
                        0);
                    auto current = magda::media::getEditableMediaRow(db, stale->fileId);
                    expect(current && current->bpm == 126.5 && current->tags.size() == 2);
                }
            }
            expectEquals(indexed["entries"].size(), 1);
            if (indexed["entries"].size() == 1)
                expectEquals(indexed["entries"][0]["name"].toString(),
                             juce::String("TestBell.wav"));
            expect(dir.deleteRecursively());
        }

        beginTest("Provider lists publish presence only and reject non-key input");
        {
            namespace settings = magda::ruin_settings;
            auto list = settings::keyList([](const std::string& id) { return id == "anthropic"; });
            expectEquals(list.size(), 5);
            expect(bool(list[1]["configured"]));
            expect(!bool(list[0]["configured"]));
            for (const auto& row : *list.getArray())
                expectEquals(row.getDynamicObject()->getProperties().size(), 3);
            expect(settings::validKey("dummy-test_1234"));
            expect(!settings::validKey("two tokens"));
            expect(!settings::validKey("several\nlines"));
            expect(!settings::validKey(""));
        }
        beginTest("Preferences use a private draft and reject stale or malformed edits");
        auto draft = Config::getInstance().clone();
        const auto baseline = ruin_settings::preferences(*draft);
        auto appearanceDraft = Config::getInstance().clone();
        expect(ruin_settings::update(
            *appearanceDraft, baseline,
            juce::JSON::parse(
                R"({"Theme":"light","FontPercent":110,"FullTrackColour":true,"DensityPercent":120})")));
        expect(appearanceDraft->getTheme() == "light" &&
               appearanceDraft->getTrackColourStyle() == "full");
        expectWithinAbsoluteError(appearanceDraft->getUIFontScale(), 1.1, 0.0001);
        expect(
            !ruin_settings::update(*appearanceDraft, ruin_settings::preferences(*appearanceDraft),
                                   juce::JSON::parse(R"({"Theme":"../bad","FontPercent":200})")));
        const auto swatches =
            juce::JSON::parse(R"({"TrackPalette":[["45Ab97","Jade"],["ffeedd",""]]})");
        expect(ruin_settings::update(*appearanceDraft, baseline, swatches));
        const auto entries = appearanceDraft->getTrackColourPalette();
        expect(entries.size() == 2 && entries[0].colour == 0xff45ab97u &&
               entries[0].name == "Jade" && !entries[1].name.empty());
        auto currentAppearance = ruin_settings::preferences(*appearanceDraft);
        expect(!ruin_settings::update(*appearanceDraft, currentAppearance,
                                      juce::JSON::parse(R"({"TrackPalette":[["123xyz","Bad"]]})")));
        expect(ruin_settings::update(*appearanceDraft, currentAppearance,
                                     juce::JSON::parse(R"({"TrackPalette":[]})")));
        expect(!ruin_settings::update(*appearanceDraft, currentAppearance, swatches));
        const auto initial = draft->getAutoSaveEnabled();
        auto prefs = juce::JSON::parse(R"({"kind":"preferences","mode":"general"})");
        prefs.getDynamicObject()->setProperty("values", baseline);
        event(juce::JSON::toString(prefs, true));
        event(R"({"kind":"down","x":1000,"y":184})");
        event(R"({"kind":"up","x":1000,"y":184})");
        auto save = event(R"({"kind":"key","key":"return"})");
        expectEquals(save["op"].toString(), juce::String("workspace.preferences"));
        expect(draft->getAutoSaveEnabled() == initial);
        auto patch = save["args"]["patch"];
        expect(patch.hasProperty("AutoSaveEnabled"));
        expect(ruin_settings::update(*draft, baseline, patch));
        expect(draft->getAutoSaveEnabled() != initial);
        expect(!ruin_settings::update(*draft, baseline, patch));
        auto edited = ruin_settings::preferences(*draft);
        expect(!ruin_settings::update(
            *draft, edited, juce::JSON::parse(R"({"CaptureBars":80,"RenderBitDepth":16})")));
        expectEquals(draft->getRenderBitDepth(), static_cast<int>(edited["RenderBitDepth"]));
        expect(
            !ruin_settings::update(*draft, edited, juce::JSON::parse(R"({"UnknownField":true})")));
        expect(ruin_settings::update(
            *draft, edited,
            juce::JSON::parse(
                R"({"artist":"New artist","RenderSampleRate":96000,"RenderBitDepth":24})")));
        auto advanced = ruin_settings::preferences(*draft);
        expect(!advanced.hasProperty("LocalServerApiKey"));
        expect(!advanced.hasProperty("LocalServerUrl"));
        expect(!ruin_settings::update(*draft, advanced,
                                      juce::JSON::parse(R"({"LocalLlamaPort":65536})")));
        expect(!ruin_settings::update(*draft, advanced,
                                      juce::JSON::parse(R"({"PreviewOutputChannel":3})")));
        expect(!ruin_settings::update(
            *draft, advanced, juce::JSON::parse(R"({"CustomPluginPaths":"relative/path"})")));
        expect(!ruin_settings::update(
            *draft, advanced,
            juce::JSON::parse(R"({"AbletonLinkEnabled":true,"MidiClockInput":"Clock A"})")));
        expect(!ruin_settings::update(
            *draft, advanced,
            juce::JSON::parse(
                R"({"RemoteApiWebSocketEnabled":true,"RemoteApiMcpEnabled":true,"RemoteApiPort":4500,"RemoteApiMcpPort":4500})")));
        expect(ruin_settings::update(
            *draft, advanced,
            juce::JSON::parse(
                R"({"AbletonLinkEnabled":false,"MidiClockInput":"Clock A","MidiClockOutputs":"A | B | A","PreviewOutputChannel":2})")));
        expectEquals(int(draft->getMidiClockOutputs().size()), 2);
        expectEquals(draft->getPreviewOutputChannel(), 2);
        expectEquals(draft->getRenderSampleRate(), 96000.);
        expectEquals(ruin_settings::preferences(*draft)["artist"].toString(),
                     juce::String("New artist"));
        event(R"({"kind":"preferences","mode":"general","saved":true})");
        beginTest("Project settings survive a release DLL round trip and reject partial edits");
        ProjectInfo info;
        info.timelineLengthBars = 160;
        info.metadata.artist = "Strings & Keys";
        info.metadata.comment = "First line\nSecond line";
        auto form = juce::JSON::parse(R"({"kind":"form","form":"settings"})");
        form.getDynamicObject()->setProperty("values", ruin_project::settings(info));
        event(juce::JSON::toString(form, true));
        expect(pixels(ui.get(), 1280, 760) != nullptr);
        auto answer = event(R"({"kind":"key","key":"return"})");
        expectEquals(answer["op"].toString(), juce::String("workspace.submit"));
        auto data = answer["args"];
        ProjectInfo copy;
        expect(ruin_project::applySettings(data, copy));
        expectEquals(copy.timelineLengthBars, 160);
        expectEquals(copy.metadata.artist, info.metadata.artist);
        expectEquals(copy.metadata.comment, info.metadata.comment);
        if (data.isObject() && data["fields"].size() == 13) {
            data.getDynamicObject()->setProperty("bars", 256);
            data["fields"][12].getDynamicObject()->setProperty("key", "wrong");
            expect(!ruin_project::applySettings(data, copy));
            expectEquals(copy.timelineLengthBars, 160);
        }

        beginTest("Audio export captures the selection and validates the encoder options");
        event(
            R"({"kind":"form","form":"audio","rate":96000,"format":"MP3","mp3":1000,"tracks":[2,4],"start":1.25,"end":3.75})");
        auto output = event(R"({"kind":"key","key":"return"})")["args"];
        const BeatRange selection{{1.25}, {3.75}};
        auto audio = ruin_project::audio(output, selection, false, {2, 4});
        expect(audio.has_value());
        if (audio) {
            expectEquals(audio->sampleRate, 48000.);
            expect(audio->vbrQuality && *audio->vbrQuality == 0);
            expect(audio->dither == OfflineRenderDither::None);
            expect(audio->stemTrackIds.empty());
            auto& fields = *output.getDynamicObject();
            fields.setProperty("range", "selection");
            fields.setProperty("stems", true);
            audio = ruin_project::audio(output, selection, false, {2, 4});
            expect(audio && audio->stemTrackIds == std::vector<TrackId>{2, 4});
            expect(!ruin_project::audio(output, selection, false, {2}));
            expect(!ruin_project::audio(output, {}, false, {2, 4}));
            fields.setProperty("mp3", 1001);
            expect(!ruin_project::audio(output, selection, false, {2, 4}));
            fields.setProperty("format", "FLAC");
            fields.setProperty("depth", 32);
            expect(!ruin_project::audio(output, selection, false, {2, 4}));
            fields.setProperty("depth", 24);
            fields.setProperty("range", "loop");
            expect(!ruin_project::audio(output, selection, false, {2, 4}));
            expect(ruin_project::audio(output, selection, true, {2, 4}).has_value());
        }
        event(R"({"kind":"form","form":"midi","loop":true})");
        auto midi = event(R"({"kind":"key","key":"return"})")["args"];
        expect(static_cast<bool>(midi["multi"]));
        expect(ruin_project::range<ExportMidiDialog::ExportRange>(midi, {}, true) ==
               ExportMidiDialog::ExportRange::EntireSong);
        beginTest("Gain and warp gestures edit source seconds with native undo");
        juce::TemporaryFile source(".wav");
        {
            auto stream =
                std::unique_ptr<juce::OutputStream>(source.getFile().createOutputStream());
            juce::WavAudioFormat wav;
            auto options = juce::AudioFormatWriterOptions{}
                               .withSampleRate(44100)
                               .withNumChannels(1)
                               .withBitsPerSample(16);
            auto writer = wav.createWriterFor(stream, options);
            juce::AudioBuffer<float> silence(1, 44100);
            silence.clear();
            expect(writer && writer->writeFromAudioSampleBuffer(silence, 0, 44100));
        }
        const auto track = static_cast<int>(clips[0]["trackId"]);
        auto audioId = ClipManager::getInstance().createAudioClipBeats(
            track, 64., 2., source.getFile().getFullPathName());
        auto edit = [audioId](const juce::String& json) {
            auto v = juce::JSON::parse(json);
            v.getDynamicObject()->setProperty("clipId", audioId);
            return ruin_wave::edit(v);
        };
        auto inspect = [audioId] {
            auto v = juce::JSON::parse(R"({"audio":{}})");
            v.getDynamicObject()->setProperty("id", audioId);
            ruin_wave::append(v);
            return v["audio"];
        };
        expectEquals(inspect()["markers"].size(), 2);
        expect(edit(R"({"mode":"toggle"})"));
        expect(static_cast<bool>(inspect()["warped"]));
        expect(edit(R"({"mode":"add","warp":true,"source":0.25,"target":0.25})"));
        expectEquals(inspect()["markers"].size(), 3);
        expect(!edit(
            R"({"mode":"move","warp":true,"index":1,"source":0.25,"before":0.5,"target":0.4})"));
        expect(edit(
            R"({"mode":"move","warp":true,"index":1,"source":0.25,"before":0.25,"target":0.4})"));
        expectWithinAbsoluteError(static_cast<double>(inspect()["markers"][1]["warp"]), 0.4, 1.e-6);
        expect(UndoManager::getInstance().undo());
        expectWithinAbsoluteError(static_cast<double>(inspect()["markers"][1]["warp"]), 0.25,
                                  1.e-6);
        expect(edit(R"({"mode":"add","source":0.55,"gain":-3.0})"));
        expect(edit(R"({"mode":"move","index":0,"before":0.55,"source":0.7,"gain":-4.0})"));
        expect(!edit(R"({"mode":"remove","index":0,"before":0.55,"source":0.7})"));
        expect(edit(R"({"mode":"remove","index":0,"before":0.7,"source":0.7})"));
        beginTest("Sample details name the note a file holds, and none for noise");
        {
            const auto make = [](juce::Random* noise, double hz) {
                std::vector<float> x(48000);
                for (size_t i = 0; i < x.size(); ++i) {
                    const double t = i / 48000.0;
                    x[i] = static_cast<float>(
                        std::exp(-t * 6) *
                        (noise ? noise->nextFloat() * 2 - 1
                               : std::sin(2 * juce::MathConstants<double>::pi * hz * t)));
                }
                return x;
            };
            for (const double note : {28.0, 41.3, 60.0, 83.0}) {
                const auto found = fundamental::detect(
                    make(nullptr, 440 * std::pow(2, (note - 69) / 12)), 48000);
                expect(found.has_value());
                if (found)
                    expectWithinAbsoluteError(found->note, note, .08);
            }
            juce::Random random(5);
            expect(!fundamental::detect(make(&random, 0), 48000));
            // A drum: one ringing tone under overtones that share no period with it.
            auto drum = make(nullptr, 82.4);
            const auto ring = make(nullptr, 191.3), upper = make(nullptr, 287.9);
            const auto hiss = make(&random, 0);
            for (size_t i = 0; i < drum.size(); ++i)
                drum[i] += ring[i] * .35f + upper[i] * .3f + hiss[i] * .3f;
            const auto found = fundamental::detect(drum, 48000);
            expect(found && std::abs(found->note - 40) < .3);
        }
        beginTest("A pad's sample changes in one undo step and keeps the rest of the pad");
        {
            auto& tm = TrackManager::getInstance();
            UndoManager::getInstance().clearHistory();
            juce::TemporaryFile first(".wav"), second(".wav"), text(".wav");
            const auto write = [](const juce::File& file, int frames, float level) {
                juce::WavAudioFormat wav;
                std::unique_ptr<juce::AudioFormatWriter> out(
                    wav.createWriterFor(new juce::FileOutputStream(file), 48000.0, 1, 16, {}, 0));
                juce::AudioBuffer<float> audio(1, frames);
                for (int i = 0; i < frames; ++i)
                    audio.setSample(0, i, level);
                out->writeFromAudioSampleBuffer(audio, 0, frames);
            };
            write(first.getFile(), 24000, .5f);
            write(second.getFile(), 48000, 1.f);
            text.getFile().replaceWithText("not audio");

            const auto track = tm.createTrack("Drums", TrackType::Media);
            DeviceInfo device;
            device.name = "Drum Grid";
            device.pluginId = "drumgrid";
            device.format = PluginFormat::Internal;
            device.isInstrument = true;
            device.deviceType = DeviceType::Instrument;
            const auto grid =
                ChainNodePath::topLevelDevice(track, tm.addDeviceToTrack(track, device));
            const auto ask = [&](int pad, const juce::File& file) {
                auto args = ruin_settings::object();
                ruin_settings::put(args, "gridPath",
                                   remote::toJson(remote::makeDevicePathDto(grid)));
                ruin_settings::put(args, "padIndex", pad);
                ruin_settings::put(args, "path", file.getFullPathName());
                return ruin_pads::setSample(args);
            };
            const auto voice = [&]() -> ChainNodePath {
                const auto* pad = tm.getPad(grid, 3);
                return TrackManager::padChainPath(grid, pad->id)
                    .withDevice(getDevice(pad->elements.front()).id);
            };
            const auto source = [&] { return sampler_edits::zones(voice()).front().source; };

            expect(ask(3, first.getFile()).isEmpty());
            const auto kept = voice();
            expectEquals(juce::String(source()), first.getFile().getFullPathName());
            tm.setDeviceParameterValue(kept, daw::audio::MagdaSamplerPlugin::kRelease, .25f);
            const auto release = [&] {
                return tm.getDeviceInChainByPath(kept)
                    ->findParameterByIndex(daw::audio::MagdaSamplerPlugin::kRelease)
                    ->currentValue;
            };
            const auto before = release();

            expect(ask(3, second.getFile()).isEmpty());
            expect(voice() == kept);
            expectEquals(juce::String(source()), second.getFile().getFullPathName());
            expectEquals(release(), before);
            expectEquals(tm.getDeviceInChainByPath(kept)->name,
                         second.getFile().getFileNameWithoutExtension());

            // What the interface is told about the pad.
            juce::SharedResourcePointer<ruin_samples::Cache> samples;
            samples->read(second.getFile());
            auto pad = ruin_settings::object();
            ruin_settings::put(
                pad, "devicePaths",
                juce::Array<juce::var>{remote::toJson(remote::makeDevicePathDto(kept))});
            ruin_pads::annotate(*samples, {}, juce::Array<juce::var>{pad});
            expectEquals(pad["sample"]["file"].toString(), second.getFile().getFileName());
            expectWithinAbsoluteError(double(pad["sample"]["seconds"]), 1., .001);
            expectEquals(pad["sample"]["peaks"].size(), 240);
            expect(int(pad["sample"]["peaks"][100]) > 250);

            expect(UndoManager::getInstance().undo());
            expectEquals(juce::String(source()), first.getFile().getFullPathName());
            expectEquals(release(), before);
            expect(UndoManager::getInstance().redo());
            expectEquals(juce::String(source()), second.getFile().getFullPathName());

            // Tuning is one step too, and undo puts both knobs back.
            auto args = ruin_settings::object();
            ruin_settings::put(args, "gridPath", remote::toJson(remote::makeDevicePathDto(grid)));
            ruin_settings::put(args, "padIndex", 3);
            ruin_settings::put(args, "pitch", -2);
            ruin_settings::put(args, "fine", 35);
            const auto knob = [&](int index) {
                return tm.getDeviceInChainByPath(kept)->findParameterByIndex(index)->currentValue;
            };
            using Sampler = daw::audio::MagdaSamplerPlugin;
            expect(ruin_pads::tune(args).isEmpty());
            expectEquals(knob(Sampler::kPitch), -2.f);
            expectEquals(knob(Sampler::kFine), 35.f);
            expect(UndoManager::getInstance().undo());
            expectEquals(knob(Sampler::kPitch), 0.f);
            expectEquals(knob(Sampler::kFine), 0.f);

            // A file that cannot be read leaves the pad and the history alone.
            expect(ask(3, text.getFile()).isNotEmpty());
            expect(ask(3, juce::File("C:/nowhere/none.wav")).isNotEmpty());
            expect(ask(400, first.getFile()).isNotEmpty());
            expectEquals(juce::String(source()), second.getFile().getFullPathName());
            expect(UndoManager::getInstance().undo());
            expectEquals(juce::String(source()), first.getFile().getFullPathName());
            tm.deleteTrack(track);
        }
        beginTest("A reviewed Ruin gain proposal applies once and undo restores both devices");
        {
            auto& tm = TrackManager::getInstance();
            auto& manager = GainStagingManager::getInstance();
            DeviceInfo device;
            device.pluginId = "test-gain";
            device.name = "Dry";
            device.gainDb = -1.f;
            tm.addDeviceToTrack(track, device);
            device.name = "Wet";
            tm.addDeviceToTrack(track, device);
            ruin_gain::Pass pass;
            auto args = juce::JSON::parse(R"({"mode":"start","target":-12,"version":0})");
            args.getDynamicObject()->setProperty("track", track);
            pass.request(args, 2, true);
            expect(pass.owns() && manager.isCollecting());
            expectEquals(pass.status(track)["entries"].size(), 2);
            // Simulate a completed proposal with known trims. No provider or audio device.
            pass.capture = manager.finishCaptureForAi();
            pass.reasons.resize(pass.capture.size());
            for (const auto& d : pass.capture)
                pass.moves.emplace_back(d.path, -6.f);
            args.getDynamicObject()->setProperty("mode", "apply");
            pass.request(args, 2, true);
            expect(pass.active);
            args.getDynamicObject()->setProperty("version", pass.version);
            auto get = [&](const auto& path) { return tm.getDeviceInChainByPath(path)->gainDb; };
            const auto frozen = pass.capture;
            pass.request(args, 2, true);
            expect(!pass.active);
            for (const auto& d : frozen)
                expectWithinAbsoluteError(get(d.path), -6.f, 0.001f);
            expect(UndoManager::getInstance().undo());
            for (const auto& d : frozen)
                expectWithinAbsoluteError(get(d.path), -1.f, 0.001f);
            args.getDynamicObject()->setProperty("mode", "start");
            args.getDynamicObject()->setProperty("version", pass.version);
            pass.request(args, 3, true);
            expect(manager.isCollecting());
            pass.poll(4);
            expect(!manager.isCollecting() && !pass.active);
        }
        ClipManager::getInstance().clearAllClips();
        TrackManager::getInstance().clearAllTracks();
        UndoManager::getInstance().clearHistory();
    }
};
static RustDesktopTest rustDesktopTest;
}  // namespace
#endif

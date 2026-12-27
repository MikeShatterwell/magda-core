// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

#include "../components/common/PreviewOutputCallback.hpp"
#include "../themes/RuinPaint.hpp"
#include "audio/io/AudioIOControl.hpp"
#include "audio/plugins/DeviceCatalogParameters.hpp"
#include "audio/plugins/MagdaSamplerPlugin.hpp"
#include "core/DeviceState.hpp"
#include "core/DrumGridPads.hpp"
#include "core/SelectionManager.hpp"
#include "core/TrackManager.hpp"
#include "core/UndoManager.hpp"
#include "engine/AudioEngine.hpp"
#include "RuinSampler.hpp"

namespace magda {

class MonolithRecorder final : public juce::Component, private juce::Timer {
    // Redo must insert the sampler on the newly allocated track ID.
    struct Insert final : UndoableCommand {
        DeviceInfo sampler;
        TrackId track = INVALID_TRACK_ID;
        DeviceId device = INVALID_DEVICE_ID;
        explicit Insert(DeviceInfo info) : sampler(std::move(info)) {}
        void execute() override {
            auto& tracks = TrackManager::getInstance();
            track = tracks.createTrack(sampler.name);
            if (track == INVALID_TRACK_ID)
                return;
            device = tracks.addDeviceToTrack(track, sampler, 0);
            if (device == INVALID_DEVICE_ID) {
                tracks.deleteTrack(track);
                track = INVALID_TRACK_ID;
            }
        }
        bool didMutate() const override {
            return track != INVALID_TRACK_ID;
        }
        void undo() override {
            TrackManager::getInstance().deleteTrack(track);
        }
        juce::String getDescription() const override {
            return "Add monolith sampler";
        }
    };

    struct Slice {
        double start, end;
    };
    std::vector<Slice> slices;
    juce::Array<juce::File> files;
    juce::ComboBox history, mode, selection, base, rootKey;
    juce::TextButton insert{"Add sampler track"}, preview{"Play slice"}, previous{"<"}, next{">"};
    juce::AudioFormatManager formats;
    juce::AudioThumbnailCache cache{3};
    juce::AudioThumbnail thumbnail{256, formats, cache};
    juce::TimeSliceThread readerThread{"Monolith preview"};
    std::unique_ptr<juce::AudioFormatReaderSource> source;
    juce::AudioTransportSource transport;
    juce::AudioSourcePlayer player;
    PreviewOutputCallback callback;
    bool attached = false;
    juce::File heard;
    double heardFrom = 0;
    int rootNote = 60;
    double duration = 0;
    std::function<void()> openChain;
    const juce::Rectangle<int> wave{20, 158, 560, 96};

    static juce::String note(int n) {
        return juce::MidiMessage::getMidiNoteName(n, true, true, 3);
    }
    int index() const {
        return juce::jmax(0, selection.getSelectedItemIndex());
    }
    int firstKey() const {
        return base.getSelectedId() - 1;
    }
    /// The key that plays the monolith unshifted when velocity scans it.
    int playedRoot() const {
        return rootKey.getSelectedId() - 1;
    }
    bool mapped() const {
        return mode.getSelectedId() == 3;
    }
    /// Velocity scans the monolith with every slice on its own run of velocities.
    bool banded() const {
        return mode.getSelectedId() == 1 && slices.size() <= 127;
    }
    /// The velocities below slice @p i's: one per slice before it, the rest shared by length.
    int velocitiesBelow(int i) const {
        const double from = slices.front().start, span = slices.back().end - from;
        const double at = i < int(slices.size()) ? slices[i].start : slices.back().end;
        return i + juce::roundToInt((127 - int(slices.size())) * (at - from) / span);
    }
    bool ready() const {
        return !processing && !recording && !slices.empty();
    }

    void stopPreview() {
        if (!attached)
            return;
        transport.stop();
        if (auto* engine = TrackManager::getInstance().getAudioEngine())
            if (auto* io = engine->getAudioIO())
                io->removeCallback(&callback);
        attached = false;
        transport.setSource(nullptr);
        source.reset();
        preview.setButtonText("Play slice");
        repaint();
    }

    void listen() {
        if (ready())
            hear(output, slices[index()]);
        else
            stopPreview();
    }

    /// Play one span of a recording, which need not be the one in view.
    void hear(const juce::File& wav, Slice slice) {
        stopPreview();
        auto* engine = TrackManager::getInstance().getAudioEngine();
        auto* io = engine ? engine->getAudioIO() : nullptr;
        std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(wav));
        if (!reader || !io)
            return update("Check the audio device and WAV file.");
        const auto rate = reader->sampleRate;
        const auto a = std::llround(slice.start * rate), b = std::llround(slice.end * rate);
        heard = wav;
        heardFrom = slice.start;
        source = std::make_unique<juce::AudioFormatReaderSource>(
            new juce::AudioSubsectionReader(reader.release(), a, b - a, true), true);
        if (!readerThread.isThreadRunning())
            readerThread.startThread();
        transport.setSource(source.get(), 32768, &readerThread, rate);
        transport.setGain(0.65f);
        io->addCallback(&callback);
        attached = true;
        transport.start();
        preview.setButtonText("Stop");
    }

    void refreshSampleControls() {
        auto ok = ready();
        for (auto* c : {&selection, &mode, &base, &rootKey})
            c->setEnabled(ok);
        base.setVisible(mapped());
        rootKey.setVisible(!mapped());
        previous.setEnabled(ok && index() > 0);
        next.setEnabled(ok && index() + 1 < int(slices.size()));
        preview.setEnabled(ok);
        insert.setEnabled(ok && (!mapped() || int(slices.size()) + firstKey() <= 128));
        repaint();
    }

    void choose(int n, bool play) {
        if (!ready() || n < 0 || n >= int(slices.size()))
            return;
        stopPreview();
        selection.setSelectedItemIndex(n, juce::dontSendNotification);
        refreshSampleControls();
        if (play)
            listen();
    }

    void clearMap() {
        stopPreview();
        slices.clear();
        selection.clear(juce::dontSendNotification);
        thumbnail.clear();
        duration = 0;
    }

    void loadMap(const juce::File& wav) {
        clearMap();
        output = wav;
        const auto meta = juce::JSON::parse(wav.withFileExtension("json"));
        auto* list = meta["slices"].getArray();
        std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(wav));
        if (!reader || !list || list->isEmpty() || reader->sampleRate <= 0)
            return update("Cannot read the WAV or its slice map.");
        duration = double(reader->lengthInSamples) / reader->sampleRate;
        rootNote = juce::jlimit(0, 127, int(meta.getProperty("rootNote", 60)));
        int tuned = 0;
        for (const auto& item : *list) {
            double a = item["start"], b = item["end"];
            tuned += bool(item["tuned"]);
            if (!(a >= 0 && b > a && b <= duration + 0.0001) ||
                (!slices.empty() && a < slices.back().end - 0.0001)) {
                clearMap();
                return update("Invalid slice boundaries. Check the JSON map.");
            }
            slices.push_back({a, b});
        }
        for (int i = 0; i < int(slices.size()); ++i)
            selection.addItem("Slice " + juce::String(i + 1) + "   /   " +
                                  juce::String(slices[i].end - slices[i].start, 2) + " s",
                              i + 1);
        selection.setSelectedId(1, juce::dontSendNotification);
        thumbnail.setSource(new juce::FileInputSource(wav));
        take = {};
        auto path = list->getReference(0)["source"].toString();
        if (juce::File::isAbsolutePath(path) &&
            juce::File(path).getParentDirectory() == library.getChildFile("Captures"))
            take = juce::File(path);
        base.setSelectedId(slices.size() <= 68   ? 61
                           : slices.size() <= 92 ? 37
                                                 : 1,
                           juce::dontSendNotification);
        rootKey.clear(juce::dontSendNotification);
        for (int key = rootNote % 12; key <= 127; key += 12)
            rootKey.addItem(note(key), key + 1);
        rootKey.setSelectedId(rootNote + 1, juce::dontSendNotification);
        const auto count = juce::String(int(slices.size())), key = meta["key"].toString();
        juce::String tuning = "Not tuned";
        if (tuned == int(slices.size()))
            tuning = "Tuned to " + key;
        else if (tuned > 0)
            tuning = juce::String(tuned) + " of " + count + " tuned to " + key;
        update(count + (slices.size() == 1 ? " slice" : " slices") + "    /    " +
               juce::String(duration, 2) + " s    /    Root " + note(rootNote) + "    /    " +
               tuning);
    }

    void scan(const juce::File& preferred) {
        files = library.findChildFiles(juce::File::findFiles, false, "*.wav");
        std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) {
            return a.getLastModificationTime() > b.getLastModificationTime();
        });
        history.clear(juce::dontSendNotification);
        int first = 0;
        for (int i = 0; i < files.size(); ++i) {
            if (!files[i].withFileExtension("json").existsAsFile())
                continue;
            history.addItem(files[i].getFileNameWithoutExtension(), i + 1);
            if (!first || files[i] == preferred)
                first = i + 1;
        }
        if (first) {
            history.setSelectedId(first, juce::dontSendNotification);
            loadMap(files[first - 1]);
        }
    }

    void addTrack() {
        if (!ready() || !insert.isEnabled())
            return;
        stopPreview();
        if (!output.existsAsFile())
            return update("WAV missing. Choose another take.");
        using S = daw::audio::MagdaSamplerPlugin;
        auto sampler = padSamplerDevice(output.getFullPathName(), playedRoot());
        daw::audio::applyDeviceDeclaration(sampler);
        auto set = [&](int id, float value) {
            if (auto* p = sampler.findParameterByIndex(id))
                p->currentValue = value;
        };
        set(S::kVoiceMode, 1);
        set(S::kRelease, 0.03f);
        if (!mapped()) {
            // Velocity picks the place, so it no longer sets the level.
            set(S::kVelStart, 1);
            set(S::kVelAmount, 0);
        }
        const bool each = mapped() || (banded() && slices.size() > 1);
        const auto span = mode.getSelectedId() == 2
                              ? slices[index()]
                              : Slice{slices.front().start, slices.back().end};
        // One span stays the root zone while the 300 s markers reach it: those can be automated.
        if (each || span.end > 300) {
            device_state::Doc doc;
            doc.deviceType = sampler.pluginId;
            for (int i = 0; i < (each ? int(slices.size()) : 1); ++i) {
                const auto part = each ? slices[i] : span;
                device_state::Node zone;
                zone.type = "zone";
                zone.props.set("source", output.getFullPathName());
                if (mapped()) {
                    for (auto key : {"rootNote", "keyLow", "keyHigh"})
                        zone.props.set(key, firstKey() + i);
                } else {
                    zone.props.set("rootNote", playedRoot());
                    if (each) {
                        zone.props.set("velocityLow", velocitiesBelow(i) + 1);
                        zone.props.set("velocityHigh", velocitiesBelow(i + 1));
                    }
                }
                zone.props.set("start", part.start);
                zone.props.set("end", part.end);
                doc.root.children.push_back(std::move(zone));
            }
            sampler.pluginState = device_state::encode(doc);
        } else {
            set(S::kSampleStart, float(span.start));
            set(S::kSampleEnd, float(span.end));
        }
        if (mode.getSelectedId() != 1)
            sampler.name += mapped() ? " - Slices" : " - Slice " + juce::String(index() + 1);
        auto command = std::make_unique<Insert>(std::move(sampler));
        auto* result = command.get();
        auto& undo = UndoManager::getInstance();
        if (!undo.executeCommand(std::move(command)))
            return update("Could not create sampler track.");
        auto& sel = SelectionManager::getInstance();
        sel.selectTrack(result->track);
        // Return keyboard focus to the DAW so the typing keyboard plays the sampler.
        getTopLevelComponent()->setVisible(false);
        if (openChain)
            openChain();
        sel.selectDevice(result->track, result->device);
        update("Sampler added. " + hint());
    }

    juce::String hint() const {
        if (!ready())
            return "Pause between sounds to create slices.";
        if (mapped()) {
            if (firstKey() + int(slices.size()) > 128)
                return "Choose a lower first key or scan by velocity.";
            return "Play " + note(firstKey()) + " to " + note(firstKey() + int(slices.size()) - 1) +
                   "   /   Selected slice on " + note(firstKey() + index());
        }
        const auto slice = juce::String(index() + 1);
        juce::String reach = "Velocity 1 to 127 runs start to end";
        if (banded())
            reach = "Slice " + slice + " is velocity " +
                    juce::String(velocitiesBelow(index()) + 1) + " to " +
                    juce::String(velocitiesBelow(index() + 1));
        else if (mode.getSelectedId() == 2)
            reach = "Velocity 1 to 127 runs through slice " + slice;
        return reach + "   /   " + note(playedRoot()) + " plays it unshifted";
    }

    const juce::File root{
        juce::SystemStats::getEnvironmentVariable("SAMURAI_OST", "P:/MCPMusic/ost")};
    const juce::File library = root.getParentDirectory().getChildFile("monoliths");
    const juce::File script =
        root.getParentDirectory().getChildFile("Samurai-OST-Maker/monolith/monolith.py");
    juce::TextButton record{"Record master"}, rebuild{"Rebuild"}, reveal{"Show WAV"},
        raw{"Raw take"};
    juce::ComboBox gap, gate, pitch;
    juce::Label status;
    juce::File take, output;
    juce::ChildProcess worker;
    bool recording = false, processing = false;
    double started = 0, building = 0;
    // A take is at most five minutes. A build still running after ten is stuck.
    static constexpr double kBuildLimitMs = 600000.0;

    void update(const juce::String& message) {
        status.setText(message, juce::dontSendNotification);
        record.setButtonText(processing ? "Cancel build"
                                        : recording ? "Stop & build" : "Record master");
        record.setColour(juce::TextButton::buttonColourId,
                         juce::Colour(recording || processing ? 0xffbd4047 : 0xff24695e));
        history.setEnabled(!processing && !recording && history.getNumItems() > 0);
        refreshSampleControls();
        rebuild.setEnabled(!processing && !recording && take.existsAsFile());
        reveal.setEnabled(!processing && output.existsAsFile());
        raw.setEnabled(!recording && take.existsAsFile());
        for (auto* box : {&gap, &gate, &pitch})
            box->setEnabled(!processing);
    }

    void build() {
        clearMap();
        history.setSelectedId(0, juce::dontSendNotification);
        output = library.getChildFile(take.getFileName()).getNonexistentSibling();
        juce::StringArray args{
            "python",   script.getFullPathName(),
            "capture",  take.getFullPathName(),
            "--out",    library.getFullPathName(),
            "--name",   output.getFileNameWithoutExtension(),
            "--gap-ms", juce::String(gap.getSelectedId()),
            "--gap-db", juce::String(-gate.getSelectedId()),
            "--key",    pitch.getSelectedId() == 1 ? juce::String("keep") : pitch.getText()};
        processing = worker.start(args, 0);
        building = juce::Time::getMillisecondCounterHiRes();
        update(processing ? "Removing silence and levelling slices..."
                          : "Cannot start Python. Raw take saved.");
    }
    // The raw take is already on disk, so stopping the build loses nothing.
    void stopBuild(const juce::String& message) {
        worker.kill();
        processing = false;
        output = {};
        update(message);
    }

    void toggle() {
        if (processing)
            return stopBuild("Build cancelled. Raw take saved.");
        auto* engine = TrackManager::getInstance().getAudioEngine();
        if (recording) {
            recording = false;
            if (!engine || !engine->masterCaptureState().active ||
                !engine->stopMasterCapture().success)
                return update("Capture interrupted. Check the raw take before rebuilding.");
            return build();
        }
        if (!engine || !engine->masterCaptureState().supported)
            return update("Master capture unavailable. Check the audio device.");
        if (!script.existsAsFile())
            return update("Cannot find " + script.getFullPathName());
        const auto folder = library.getChildFile("Captures");
        if (folder.createDirectory().failed())
            return update("Cannot create " + folder.getFullPathName());
        auto file =
            folder.getChildFile(juce::Time::getCurrentTime().formatted("Jam-%Y%m%d-%H%M%S.wav"))
                .getNonexistentSibling();
        MasterCaptureRequest request;
        request.destination = file;
        const auto result = engine->startMasterCapture(request);
        if (result != MasterCaptureStartStatus::Started)
            return update(result == MasterCaptureStartStatus::Busy
                              ? "Master capture already in use."
                              : "Check audio device and folder access.");
        clearMap();
        history.setSelectedId(0, juce::dontSendNotification);
        take = file;
        output = {};
        recording = true;
        started = juce::Time::getMillisecondCounterHiRes();
        update("Recording stereo master...");
    }

    void timerCallback() override {
        if (attached && !transport.isPlaying())
            stopPreview();
        if (attached || recording || (ready() && !thumbnail.isFullyLoaded()))
            repaint(wave);
        if (recording) {
            auto* engine = TrackManager::getInstance().getAudioEngine();
            const int seconds = int((juce::Time::getMillisecondCounterHiRes() - started) / 1000);
            if (!engine || engine->masterCaptureState().failed || seconds >= 300)
                return toggle();
            status.setText(
                juce::String::formatted("Recording   %d:%02d  /  5:00", seconds / 60, seconds % 60),
                juce::dontSendNotification);
        } else if (processing && !worker.isRunning()) {
            processing = false;
            auto meta = juce::JSON::parse(output.withFileExtension("json"));
            if (worker.getExitCode() != 0 || !output.existsAsFile() || !meta.isObject()) {
                auto error = output.withFileExtension("error.txt").loadFileAsString();
                output = {};
                return update(error.isEmpty()
                                  ? "Build failed. Check Python dependencies. Raw take saved."
                                  : error);
            }
            scan(output);
        } else if (processing &&
                   juce::Time::getMillisecondCounterHiRes() - building > kBuildLimitMs) {
            stopBuild("Build timed out. Raw take saved.");
        }
    }

  public:
    MonolithRecorder() {
        formats.registerBasicFormats();
        player.setSource(&transport);
        callback.setSource(&player);
        for (auto* btn : {&record, &rebuild, &reveal, &raw, &previous, &next, &preview, &insert}) {
            addAndMakeVisible(btn);
            btn->setWantsKeyboardFocus(false);
            btn->setColour(juce::TextButton::buttonColourId, juce::Colour(0xff303949));
        }
        insert.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff78e4c2));
        insert.setColour(juce::TextButton::textColourOffId, juce::Colour(0xff102a26));
        for (auto* box : {&gap, &gate, &pitch, &history, &mode, &selection, &base, &rootKey}) {
            addAndMakeVisible(box);
            box->setColour(juce::ComboBox::backgroundColourId, juce::Colour(0xff202938));
        }
        history.setTextWhenNothingSelected("Record a new take");
        selection.setTextWhenNothingSelected("No slices");
        mode.addItemList({"Velocity scans monolith", "Velocity scans slice", "One slice per key"},
                         1);
        mode.setSelectedId(1, juce::dontSendNotification);
        for (int i = 0; i <= 108; i += 12)
            base.addItem(note(i), i + 1);
        base.setSelectedId(61, juce::dontSendNotification);
        history.onChange = [this] {
            if (history.getSelectedId() > 0)
                loadMap(files[history.getSelectedId() - 1]);
        };
        selection.onChange = [this] { choose(index(), true); };
        mode.onChange = base.onChange = rootKey.onChange = [this] { refreshSampleControls(); };
        preview.onClick = [this] {
            if (attached)
                stopPreview();
            else
                listen();
        };
        previous.onClick = [this] { choose(index() - 1, true); };
        next.onClick = [this] { choose(index() + 1, true); };
        insert.onClick = [this] { addTrack(); };
        for (int ms : {60, 120, 200, 350, 500, 1000})
            gap.addItem(juce::String(ms) + " ms", ms);
        for (int db : {24, 36, 42, 48, 54, 60})
            gate.addItem("-" + juce::String(db) + " dB", db);
        pitch.addItemList(
            {"Keep pitch", "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"}, 1);
        gap.setSelectedId(200);
        gate.setSelectedId(48);
        pitch.setSelectedId(2);
        addAndMakeVisible(status);
        record.onClick = [this] { toggle(); };
        rebuild.onClick = [this] { build(); };
        reveal.onClick = [this] { output.revealToUser(); };
        raw.onClick = [this] { take.revealToUser(); };
        status.setColour(juce::Label::textColourId, juce::Colour(0xffd5dfec));
        update("Ready to record   /   5 min per take");
        setSize(600, 456);
        startTimerHz(24);
    }

    ~MonolithRecorder() override {
        stopPreview();
        player.setSource(nullptr);
        readerThread.stopThread(2000);
    }

    void mouseDown(const juce::MouseEvent& e) override {
        if (!ready() || !wave.contains(e.getPosition()))
            return;
        const auto time = duration * (e.x - wave.getX()) / wave.getWidth();
        for (int i = 0; i < int(slices.size()); ++i)
            if (time < slices[i].end)
                return choose(i, true);
    }

    void paint(juce::Graphics& g) override {
        const juce::Colour mint(0xff78e4c2), muted(0xffa4b3c8);
        ruin::fillAll(g, juce::Colour(0xff131923));
        auto label = [&](juce::String text, int x, int y, int w) {
            g.setColour(muted);
            g.setFont(15.f);
            ruin::drawText(g, text, x, y, w, 20, juce::Justification::centredLeft);
        };
        label("STEREO MASTER", 20, 12, 160);
        label("Split after", 204, 12, 110);
        label("Below peak", 336, 12, 114);
        label("Tune to", 468, 12, 100);
        g.setColour(juce::Colour(0xff293344));
        g.fillRect(20, 84, 560, 1);
        g.fillRect(20, 314, 560, 1);
        g.setColour(juce::Colour(0xff0c111a));
        ruin::fillRoundedRectangle(g, wave.toFloat(), 6);
        if (ready()) {
            juce::Graphics::ScopedSaveState clip(g);
            g.reduceClipRegion(wave);
            auto x = [&](double t) { return wave.getX() + float(wave.getWidth() * t / duration); };
            auto slice = slices[index()];
            g.setColour(mint.withAlpha(.17f));
            g.fillRect(x(slice.start), float(wave.getY()), x(slice.end) - x(slice.start),
                       float(wave.getHeight()));
            g.setColour(mint);
            thumbnail.drawChannel(g, wave.reduced(0, 6), 0, duration, 0, 1.f);
            for (int i = 0; i < int(slices.size()); ++i) {
                const auto a = x(slices[i].start);
                g.setColour(i == index() ? mint : muted.withAlpha(.6f));
                g.drawVerticalLine(int(a), float(wave.getY()), float(wave.getBottom()));
                if (x(slices[i].end) - a <= 42)
                    continue;
                ruin::drawText(g, juce::String(i + 1), int(a) + 5, wave.getY() + 3, 35, 16,
                               juce::Justification::centredLeft);
                if (banded())
                    ruin::drawText(g, "v" + juce::String(velocitiesBelow(i) + 1), int(a) + 5,
                                   wave.getBottom() - 19, 35, 16, juce::Justification::centredLeft);
            }
            if (attached) {
                g.setColour(juce::Colours::white);
                g.drawVerticalLine(int(x(slice.start + transport.getCurrentPosition())), 158, 254);
            }
        } else {
            g.setColour(muted);
            ruin::drawText(g,
                           recording ? "Recording the master. Pause between sounds."
                           : processing
                               ? "Building slices..."
                               : "Solo a sound, record the master and pause between variations.",
                           wave, juce::Justification::centred);
            if (recording) {
                g.setColour(juce::Colour(0xffff746f));
                g.fillRect(
                    20, 250,
                    int(560 * juce::jlimit(0., 1.,
                                           (juce::Time::getMillisecondCounterHiRes() - started) /
                                               300000.)),
                    4);
            }
        }
        label("Sampler mapping", 20, 328, 200);
        label(mapped() ? "First key" : "Root key", 245, 328, 112);
        label(hint(), 20, 396, 560);
        const char* tip = "Click the waveform to audition a slice.";
        if (ready() && !mapped())
            tip = "Other notes repitch it. Click the waveform to audition a slice.";
        else if (ready() && firstKey() == 60)
            tip = "Click to audition. With Keys enabled, play Z, S, X, D... after adding.";
        label(tip, 20, 422, 560);
    }

    void resized() override {
        record.setBounds(20, 38, 168, 34);
        gap.setBounds(204, 38, 120, 34);
        gate.setBounds(336, 38, 120, 34);
        pitch.setBounds(468, 38, 112, 34);
        history.setBounds(20, 98, 260, 30);
        rebuild.setBounds(290, 98, 86, 30);
        raw.setBounds(386, 98, 88, 30);
        reveal.setBounds(484, 98, 96, 30);
        status.setBounds(16, 128, 568, 30);
        previous.setBounds(20, 266, 38, 34);
        selection.setBounds(66, 266, 236, 34);
        next.setBounds(310, 266, 38, 34);
        preview.setBounds(362, 266, 218, 34);
        mode.setBounds(20, 352, 212, 36);
        base.setBounds(245, 352, 100, 36);
        rootKey.setBounds(base.getBounds());
        insert.setBounds(362, 352, 218, 36);
    }

    // Headless adapter to this recorder's existing capture, processing and sampler
    // session. The desktop chooses only among values already offered by the session.
    bool capturing() const {
        return recording;
    }
    bool needsPoll() const {
        return attached || recording || processing || (ready() && !thumbnail.isFullyLoaded());
    }
    void detachDesktop() {
        stopPreview();
        if (recording)
            toggle();
    }
    juce::var workspace(const juce::var& args) {
        const auto action = args["mode"].toString();
        juce::var data(new juce::DynamicObject());
        auto& o = *data.getDynamicObject();
        o.setProperty("kind", "monolith");
        auto cycle = [&](juce::ComboBox& choices) {
            const int count = choices.getNumItems();
            if (!count || !choices.isEnabled())
                return;
            const auto current = choices.getSelectedItemIndex();
            int item = current < 0 ? 0 : (current + (bool(args["back"]) ? count - 1 : 1)) % count;
            choices.setSelectedItemIndex(item, juce::dontSendNotification);
        };
        if (action == "open" && !processing && !recording && !take.existsAsFile())
            scan(output);
        // The Monolith instrument shows every take at once and picks one by its file.
        if (action == "library" && !processing && !recording)
            scan(args["wav"].toString().isEmpty() ? output : juce::File(args["wav"].toString()));
        if (action == "hide")
            stopPreview();
        // The library picks sounds from every recording without opening each.
        if (action == "hear" && !recording) {
            const juce::File wav(args["wav"].toString());
            const Slice part{double(args["start"]), double(args["end"])};
            if (files.contains(wav) && part.start >= 0 && part.end > part.start)
                hear(wav, part);
        }
        if (action == "record" && !recording && !processing)
            toggle();
        else if (action == "stop" && (recording || processing))
            toggle();
        else if (action == "rebuild" && rebuild.isEnabled())
            build();
        else if (action == "reveal" && reveal.isEnabled())
            output.revealToUser();
        else if (action == "raw" && raw.isEnabled())
            take.revealToUser();
        else if (action == "gap")
            cycle(gap);
        else if (action == "gate")
            cycle(gate);
        else if (action == "pitch")
            cycle(pitch);
        else if (action == "take" && history.isEnabled()) {
            cycle(history);
            if (history.getSelectedId() > 0)
                loadMap(files[history.getSelectedId() - 1]);
        } else if (ready()) {
            if (action == "mapping" || action == "root") {
                cycle(action == "mapping" ? mode : (mapped() ? base : rootKey));
                refreshSampleControls();
            } else if (action == "preview") {
                if (attached)
                    stopPreview();
                else
                    listen();
            } else if (action == "slice" && args["index"].isInt())
                choose(int(args["index"]), true);
            else if (action == "insert" && insert.isEnabled()) {
                openChain = [&] { o.setProperty("inserted", true); };
                addTrack();
                openChain = {};
            }
        }
        juce::Array<juce::var> takes;
        for (const auto& file : files) {
            const auto& about = ruin_sampler::recording(file);
            if (about.sounds.isArray())
                takes.add(juce::Array<juce::var>{file.getFullPathName(), about.name,
                                                 about.sounds.size(), about.seconds, about.hidden,
                                                 file.getLastModificationTime().toMilliseconds()});
        }
        o.setProperty("library", takes);
        if (ready()) {
            o.setProperty("wav", output.getFullPathName());
            o.setProperty("sounds", ruin_sampler::recording(output).sounds);
        }
        o.setProperty("recording", recording);
        o.setProperty("processing", processing);
        o.setProperty("playing", attached);
        if (attached)
            o.setProperty("heard",
                          juce::Array<juce::var>{heard.getFullPathName(), heardFrom,
                                                 transport.getCurrentPosition()});
        o.setProperty("status", status.getText());
        o.setProperty("history", history.getText());
        o.setProperty("takes", history.getNumItems());
        o.setProperty("hint", hint());
        o.setProperty("gap", gap.getText());
        o.setProperty("gate", gate.getText());
        o.setProperty("pitch", pitch.getText());
        o.setProperty("mapping", mode.getText());
        o.setProperty("root", mapped() ? base.getText() : rootKey.getText());
        o.setProperty("keyMode", mapped());
        o.setProperty("insert", insert.isEnabled());
        o.setProperty("rebuild", rebuild.isEnabled());
        o.setProperty("raw", raw.isEnabled());
        o.setProperty("reveal", reveal.isEnabled());
        if (ready() && duration > 0) {
            juce::Array<juce::var> regions, peaks;
            for (const auto& part : slices)
                regions.add(juce::Array<juce::var>{part.start / duration, part.end / duration});
            if (thumbnail.getNumChannels() > 0) {
                for (int i = 0; i < 256; ++i) {
                    float lo = 0, hi = 0;
                    thumbnail.getApproximateMinMax(duration * i / 256., duration * (i + 1) / 256.,
                                                   0, lo, hi);
                    peaks.add(juce::jlimit(0.f, 1.f, std::max(std::abs(lo), std::abs(hi))));
                }
            }
            o.setProperty("peaks", peaks);
            o.setProperty("slices", regions);
            o.setProperty("selected", index());
            o.setProperty("duration", duration);
            if (attached && heard == output)
                o.setProperty("playhead",
                              (heardFrom + transport.getCurrentPosition()) / duration);
        }
        return data;
    }

    static void show(std::function<void()> open) {
        struct Window final : juce::DocumentWindow, juce::DeletedAtShutdown {
            MonolithRecorder panel;
            Window() : DocumentWindow("Monolith Recorder", juce::Colour(0xff191c23), closeButton) {
                setUsingNativeTitleBar(true);
                setContentNonOwned(&panel, true);
                centreWithSize(getWidth(), getHeight());
            }
            void closeButtonPressed() override {
                panel.stopPreview();
                if (panel.recording)
                    panel.toggle();
                setVisible(false);
            }
        };
        static juce::Component::SafePointer<Window> window;
        if (!window)
            window = new Window();
        auto& panel = window->panel;
        panel.openChain = std::move(open);
        if (!panel.recording && !panel.processing && !panel.take.existsAsFile())
            panel.scan(panel.output);
        window->setVisible(true);
        window->toFront(true);
    }
};
}  // namespace magda

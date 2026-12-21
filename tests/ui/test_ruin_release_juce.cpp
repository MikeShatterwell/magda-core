// SPDX-License-Identifier: GPL-3.0-or-later
// Opt-in machine checks. No profile, default-project or plug-in database writes.
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <future>
#include <optional>

#include "magda/agents/ascend_code_bridge.hpp"
#include "magda/daw/engine/ScanWorker.hpp"
#include "magda/daw/ui/windows/RuinAccessibility.hpp"
#include "magda/daw/ui/windows/RuinSurface.hpp"

#if JUCE_WINDOWS && JUCE_64BIT
namespace {
using namespace magda;

void pump(int ms) {
    juce::MessageManager::getInstance()->runDispatchLoopUntil(ms);
}
struct SilentOutput final : juce::AudioIODeviceCallback {
    std::atomic<int> blocks{0};
    void audioDeviceAboutToStart(juce::AudioIODevice*) override {}
    void audioDeviceStopped() override {}
    void audioDeviceIOCallbackWithContext(const float* const*, int, float* const* out, int count,
                                          int frames,
                                          const juce::AudioIODeviceCallbackContext&) override {
        for (int ch = 0; ch < count; ++ch)
            if (out[ch])
                juce::FloatVectorOperations::clear(out[ch], frames);
        ++blocks;
    }
};

struct ReviewWindow final : juce::DocumentWindow {
    explicit ReviewWindow(const juce::String& title)
        : DocumentWindow(title, juce::Colours::black, closeButton) {
        setUsingNativeTitleBar(true);
    }
    void closeButtonPressed() override {
        setVisible(false);
    }
};

class RuinReleaseTest final : public juce::UnitTest {
  public:
    RuinReleaseTest() : UnitTest("Ruin release devices", "magda") {}
    void runTest() override {
        if (juce::SystemStats::getEnvironmentVariable("MAGDA_VERIFY_AUDIO", {}) == "1")
            audio();
        auto plugin = juce::SystemStats::getEnvironmentVariable("MAGDA_VERIFY_VST3", {});
        if (plugin.isNotEmpty())
            scan(plugin);
    }

  private:
    void audio() {
        beginTest("Shared WASAPI output opens, delivers silent callbacks, closes and reopens");
        const bool lowLatency =
            juce::SystemStats::getEnvironmentVariable("MAGDA_VERIFY_LOW_LATENCY", {}) == "1";
        for (int pass = 0; pass < (lowLatency ? 3 : 2); ++pass) {
            const auto mode = lowLatency && pass == 1 ? juce::WASAPIDeviceMode::sharedLowLatency
                                                      : juce::WASAPIDeviceMode::shared;
            std::unique_ptr<juce::AudioIODeviceType> type(
                juce::AudioIODeviceType::createAudioIODeviceType_WASAPI(mode));
            expect(type != nullptr);
            if (!type)
                return;
            type->scanForDevices();
            const auto outputs = type->getDeviceNames(false);
            const int selected = type->getDefaultDeviceIndex(false);
            if (selected < 0 || selected >= outputs.size()) {
                expect(false, "No default shared output");
                return;
            }
            const auto name = outputs[selected];
            logMessage(type->getTypeName());
            SilentOutput callback;
            std::unique_ptr<juce::AudioIODevice> device(type->createDevice(name, {}));
            expect(device != nullptr);
            if (!device)
                return;
            juce::BigInteger channels;
            channels.setRange(0, 2, true);
            const auto err = device->open({}, channels, 0.0, 0);
            expect(err.isEmpty(), err);
            if (err.isNotEmpty())
                return;
            expect(device->getActiveInputChannels().isZero());
            expect(device->getActiveOutputChannels().countNumberOfSetBits() == 2);
            device->start(&callback);
            for (int i = 0; i < 100 && callback.blocks < 16; ++i)
                pump(20);
            expect(callback.blocks >= 16);
            logMessage(name + " / " + juce::String(device->getCurrentSampleRate()) + " Hz / " +
                       juce::String(device->getCurrentBufferSizeSamples()) + " samples / " +
                       juce::String(callback.blocks.load()) + " blocks");
            device->stop();
            device->close();
            expect(!device->isOpen());
        }
    }
    void scan(const juce::String& plugin) {
        beginTest(
            "Installed MAGDA scanner discovers a VST3 and its vendor editor reopens with state");
        auto scanner = juce::File::getSpecialLocation(juce::File::globalApplicationsDirectory)
                           .getChildFile("MAGDA/magda_plugin_scanner.exe");
        expect(scanner.existsAsFile(), scanner.getFullPathName());
        if (!scanner.existsAsFile())
            return;
        auto result = std::make_shared<std::optional<ScanWorker::Result>>();
        {
            ScanWorker worker(0, scanner,
                              [result](int, const ScanWorker::Result& r) { *result = r; });
            worker.scanPlugin("VST3", plugin);
            for (int i = 0; i < 1500 && !*result; ++i)
                pump(10);
            expect(result->has_value(), "Scanner timed out");
            if (!*result)
                return;
        }
        const auto& found = **result;
        expect(found.success && !found.foundPlugins.isEmpty(), found.errorMessage);
        if (!found.success || found.foundPlugins.isEmpty())
            return;
        const auto desc = found.foundPlugins.getFirst();
        logMessage("Scanned " + desc.name + " " + desc.version);
        juce::AudioPluginFormatManager formats;
        formats.addFormat(std::make_unique<juce::VST3PluginFormat>());
        juce::String error;
        auto instance = formats.createPluginInstance(desc, 48000, 512, error);
        expect(instance != nullptr, error);
        if (!instance)
            return;
        instance->prepareToPlay(48000, 512);
        juce::MemoryBlock state;
        instance->getStateInformation(state);
        expect(state.getSize() > 0);
        const auto params = instance->getParameters();
        expect(!params.isEmpty());
        if (!params.isEmpty() && state.getSize() > 0) {
            const float saved = params.getFirst()->getValue();
            params.getFirst()->setValueNotifyingHost(saved > .5f ? .25f : .75f);
            instance->setStateInformation(state.getData(), int(state.getSize()));
            expectWithinAbsoluteError(params.getFirst()->getValue(), saved, .001f);
        }
        for (int pass = 0; pass < 2; ++pass) {
            std::unique_ptr<juce::AudioProcessorEditor> editor(instance->createEditorIfNeeded());
            expect(editor != nullptr);
            if (!editor)
                break;
            ReviewWindow host("MAGDA verification - " + desc.name);
            host.setContentNonOwned(editor.get(), true);
            host.centreWithSize(host.getWidth(), host.getHeight());
            host.setVisible(true);
            pump(350);
            expect(editor->isShowing() && editor->getWidth() > 0 && editor->getHeight() > 0);
            host.clearContentComponent();
            editor.reset();
            expect(instance->getActiveEditor() == nullptr);
        }
        instance->releaseResources();
    }
};
static RuinReleaseTest checkDevices;

// Uses the shipped renderer and UI Automation bridge on a disposable arrangement.
// Native actions intentionally have no connection to the installed project's engine.
struct ReviewSurface final : juce::Component {
    juce::Image image;
    ruin_access::Tree tree;
    int frames = 0;
    int menus = 0;
    bool failed = false;
    std::unique_ptr<RuinSurface> surface;
    void receive(juce::var action, juce::Image pixels, bool success) {
        if (!success) {
            failed = true;
            return;
        }
        if (action.hasProperty("focus")) {
            setTitle(action["focus"].toString());
            if (auto* handler = getAccessibilityHandler())
                handler->notifyAccessibilityEvent(juce::AccessibilityEvent::titleChanged);
        }
        if (action["op"].toString() == "workspace.menu") {
            ++menus;
            surface->post(juce::JSON::parse(
                R"({"kind":"menu","entries":[{"id":334,"title":"Mixer","group":"View"}]})"));
        }
        if (action.hasProperty("controls")) {
            tree.update(*this, action["controls"],
                        [this](juce::var event) { surface->post(event); });
        }
        if (pixels.isValid()) {
            image = pixels;
            ++frames;
            repaint();
            surface->post(juce::JSON::parse(R"({"kind":"accessibility"})"));
        }
    }
    void resized() override {
        if (surface)
            surface->post(
                juce::JSON::parse("{\"kind\":\"size\",\"width\":" + juce::String(getWidth()) +
                                  ",\"height\":" + juce::String(getHeight()) + "}"));
    }
    void paint(juce::Graphics& g) override {
        g.fillAll(juce::Colours::black);
        if (image.isValid())
            g.drawImageAt(image, 0, 0);
    }
    void pointer(const juce::MouseEvent& e, const char* kind) {
        auto data = juce::var(new juce::DynamicObject());
        auto& body = *data.getDynamicObject();
        body.setProperty("kind", kind);
        body.setProperty("x", e.x);
        body.setProperty("y", e.y);
        body.setProperty("count", e.getNumberOfClicks());
        surface->post(data);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        grabKeyboardFocus();
        pointer(e, "down");
    }
    void mouseUp(const juce::MouseEvent& e) override {
        pointer(e, "up");
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        pointer(e, "drag");
    }
    bool keyPressed(const juce::KeyPress& key) override {
        auto data = juce::var(new juce::DynamicObject());
        auto& body = *data.getDynamicObject();
        body.setProperty("kind", "key");
        body.setProperty("key", juce::KeyPress(key.getKeyCode()).getTextDescription());
        body.setProperty("ctrl", key.getModifiers().isCtrlDown());
        body.setProperty("shift", key.getModifiers().isShiftDown());
        surface->post(data);
        return true;
    }
};
class RuinWindowTest final : public juce::UnitTest {
  public:
    RuinWindowTest() : UnitTest("Ruin release window", "magda") {}
    void runTest() override {
        const int seconds =
            juce::SystemStats::getEnvironmentVariable("MAGDA_VERIFY_WINDOW", {}).getIntValue();
        if (seconds <= 0)
            return;
        beginTest("Windows accessibility and interactive navigation with a disposable arrangement");
        auto file = juce::File::getSpecialLocation(juce::File::currentExecutableFile)
                        .getSiblingFile("magda_frontend.dll");
        juce::DynamicLibrary dll(file.getFullPathName());
        auto create = reinterpret_cast<RuinSurface::Create>(dll.getFunction("magda_ui_create"));
        auto destroy = reinterpret_cast<RuinSurface::Destroy>(dll.getFunction("magda_ui_destroy"));
        auto send = reinterpret_cast<RuinSurface::Send>(dll.getFunction("magda_ui_event"));
        auto pixels = reinterpret_cast<RuinSurface::Pixels>(dll.getFunction("magda_ui_pixels"));
        expect(create && destroy && send && pixels);
        if (!create || !destroy || !send || !pixels)
            return;
        ReviewSurface ui;
        ui.setTitle("MAGDA");
        ui.setWantsKeyboardFocus(true);
        ui.setFocusContainerType(juce::Component::FocusContainerType::focusContainer);
        ui.surface = std::make_unique<RuinSurface>(
            create, destroy, send, pixels,
            [&](juce::var a, juce::Image image, bool ok) { ui.receive(a, image, ok); });
        ui.surface->post(juce::JSON::parse(R"({
            "kind":"snapshot","revision":7,
            "project":{"open":true,"name":"Release check","path":"demo","sampleRate":48000,"tempo":110,"timeSignatureNumerator":4,"timeSignatureDenominator":4},
            "transport":{"positionBeats":3.5,"playing":false},
            "tracks":[{"id":0,"name":"Piano","volume":0.85,"pan":0},{"id":1,"name":"Cello","volume":0.75,"pan":0.12}],
            "clips":[{"id":12,"name":"Piano","trackId":0,"type":"midi","view":"arrangement","startBeat":0,"lengthBeats":8},
                     {"id":13,"name":"Cello","trackId":1,"type":"midi","view":"arrangement","startBeat":4,"lengthBeats":8}],
            "selection":{"clipId":12},"live":{"mode":0,"track":1,"clips":[13],"operation":"Writing MIDI","client":"Composer"}
        })"));
        ui.setSize(1080, 650);
        ReviewWindow host("MAGDA - Ruin release check");
        host.setContentNonOwned(&ui, true);
        host.setResizable(true, false);
        host.centreWithSize(host.getWidth(), host.getHeight());
        host.setVisible(true);
        ui.grabKeyboardFocus();
        auto until = [&](auto ready) {
            for (int i = 0; i < 250 && !ready() && !ui.failed; ++i)
                pump(10);
            expect(ready());
        };
        until([&] { return ui.getNumChildComponents() > 10; });
        // Check the same key descriptions JUCE forwards to the Rust document.
        ui.keyPressed(juce::KeyPress(juce::KeyPress::tabKey, juce::ModifierKeys::ctrlModifier, 0));
        until([&] { return ui.getTitle().contains("Search commands"); });
        ui.keyPressed(juce::KeyPress(juce::KeyPress::returnKey));
        until([&] { return ui.menus == 1 && ui.getNumChildComponents() == 2; });
        expectEquals(ui.getTitle(), juce::String("MAGDA"));
        ui.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey));
        until([&] { return ui.getNumChildComponents() > 10; });
        auto deadline = juce::Time::getMillisecondCounterHiRes() + 1000. * juce::jmin(seconds, 180);
        while (host.isVisible() && !ui.failed &&
               juce::Time::getMillisecondCounterHiRes() < deadline)
            pump(25);
        logMessage("Native controls " + juce::String(ui.getNumChildComponents()) + ", frames " +
                   juce::String(ui.frames));
        expect(ui.frames > 0 && !ui.failed);
        expect(ui.getNumChildComponents() >= 10);
        host.clearContentComponent();
    }
};
static RuinWindowTest checkWindow;

// A child process exercises the console's production transport without sending
// the user's context to a model or creating an Ascend conversation.
class RuinAgentTest final : public juce::UnitTest {
  public:
    RuinAgentTest() : UnitTest("Ruin release agent", "magda") {}
    void runTest() override {
        if (juce::SystemStats::getEnvironmentVariable("MAGDA_VERIFY_BRIDGE", {}) != "1")
            return;
        beginTest("The console can exchange a request with a separate process while the message "
                  "loop runs");
        juce::TemporaryFile fixture(".cmd");
        const auto file = fixture.getFile();
        auto written = file.replaceWithText(
            "@echo off\r\n"
            "set /p message=\r\n"
            "if not \"%message%\"==\"MAGDA release check\" exit /b 3\r\n"
            "if not \"%~3\"==\"fixture\" exit /b 4\r\n"
            "echo {\"threadId\":\"fixture\",\"status\":\"completed\",\"reply\":\"pong\"}\r\n",
            false, false, "\r\n");
        expect(written);
        if (!written)
            return;
        const magda::ascend::Settings settings{file.getFullPathName(), {}, {}, {}, "fixture"};
        auto reply = std::async(std::launch::async, [settings] {
            return magda::ascend::send(settings, "MAGDA release check\n", nullptr);
        });
        int ticks = 0;
        do {
            pump(5);
            ++ticks;
        } while (reply.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready);
        auto result = reply.get();
        expect(result.ok, result.text);
        expectEquals(result.text, juce::String("pong"));
        expectEquals(result.threadId, juce::String("fixture"));
        logMessage("Message loop ticks during exchange: " + juce::String(ticks));
    }
};
static RuinAgentTest checkAgent;
}  // namespace
#endif

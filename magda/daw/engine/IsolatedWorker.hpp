// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "IsolatedProtocol.hpp"
#if JUCE_WINDOWS && JUCE_PLUGINHOST_VST3
namespace magda::isolation {
class Worker final : private juce::Thread,
                     private juce::AudioPlayHead,
                     private juce::AudioProcessorListener {
    Link link;
    HANDLE parent = nullptr;
    juce::AudioPluginFormatManager formats;
    std::unique_ptr<juce::AudioPluginInstance> plugin;
    juce::MidiBuffer midi;
    bool prepared = false;
    class Window final : public juce::DocumentWindow {
        Shared& s;

      public:
        Window(Shared& data, juce::AudioProcessorEditor* editor, const juce::String& name)
            : DocumentWindow(name, juce::Colours::black, closeButton), s(data) {
            setUsingNativeTitleBar(true);
            setContentOwned(editor, true);
            setResizable(editor->isResizable(), false);
            centreWithSize(getWidth(), getHeight());
        }
        void closeButtonPressed() override {
            setVisible(false);
            s.editorOpen = false;
        }
    };
    std::unique_ptr<Window> editor;
    juce::Optional<PositionInfo> getPosition() const override {
        auto& s = *link.data;
        PositionInfo pos;
        pos.setBpm(s.bpm);
        pos.setPpqPosition(s.beat);
        pos.setTimeInSeconds(s.seconds);
        pos.setTimeInSamples(std::llround(s.seconds * s.rate));
        pos.setIsPlaying(s.playing);
        pos.setIsRecording(s.recording);
        pos.setTimeSignature(TimeSignature{s.numerator, s.denominator});
        return pos;
    }
    void audioProcessorChanged(juce::AudioProcessor*, const ChangeDetails&) override {}
    void audioProcessorParameterChanged(juce::AudioProcessor*, int i, float v) override {
        if (i < 0 || i >= link.data->params)
            return;
        auto& p = link.data->param[i];
        p.value = v;
        p.edited = true;
    }
    void pending() {
        auto& s = *link.data;
        for (int i = 0; i < s.params; ++i) {
            auto& p = s.param[i];
            if (p.requested.load() < 0)
                continue;
            auto value = p.requested.exchange(-1.f);
            if (value >= 0)
                plugin->getParameters()[i]->setValue(value);
        }
    }
    void snapshot() {
        auto& s = *link.data;
        for (int i = 0; i < s.params; ++i)
            s.param[i].value = plugin->getParameters()[i]->getValue();
        s.latency = plugin->getLatencySamples();
        s.tail = plugin->getTailLengthSeconds();
    }
    void render() {
        auto& s = *link.data;
        juce::ScopedNoDenormals noDenormals;
        const juce::ScopedLock lock(plugin->getCallbackLock());
        pending();
        const int channels = std::max(s.inputs, s.outputs);
        if (!prepared || s.frames < 1 || s.frames > maxFrames || channels > maxChannels ||
            channels < 1 || plugin->getTotalNumInputChannels() != s.inputs ||
            plugin->getTotalNumOutputChannels() != s.outputs) {
            fail("Unsupported audio configuration");
            return;
        }
        float* pointers[maxChannels];
        for (int c = 0; c < channels; ++c)
            pointers[c] = s.audio[c];
        juce::AudioBuffer<float> audio(pointers, channels, s.frames);
        unpackMidi(s, midi);
        plugin->processBlock(audio, midi);
        if (!packMidi(s, midi))
            fail("MIDI return buffer full");
    }
    void fail(const juce::String& message) {
        message.copyToUTF8(link.data->error, sizeof(link.data->error));
    }
    void control() {
        auto& s = *link.data;
        if (plugin)
            pending();
        switch (s.command) {
            case Command::start: {
                auto xml = juce::parseXML(juce::String::fromUTF8(s.xml));
                juce::PluginDescription d;
                if (!xml || !d.loadFromXml(*xml)) {
                    fail("Invalid description");
                    break;
                }
                formats.addFormat(std::make_unique<juce::VST3PluginFormat>());
                juce::String error;
                plugin = formats.createPluginInstance(d, s.rate, s.block, error);
                if (!plugin) {
                    fail(error.isEmpty() ? "Failed to load plugin" : error);
                    break;
                }
                plugin->enableAllBuses();
                s.inputs = plugin->getTotalNumInputChannels();
                s.outputs = plugin->getTotalNumOutputChannels();
                s.accepts = plugin->acceptsMidi();
                s.produces = plugin->producesMidi();
                s.params = plugin->getParameters().size();
                if (s.inputs > maxChannels || s.outputs > maxChannels || s.outputs < 1 ||
                    s.params > maxParams) {
                    fail("Unsupported channel or parameter count");
                    break;
                }
                for (int i = 0; i < s.params; ++i) {
                    auto* param = plugin->getHostedParameter(i);
                    auto& p = s.param[i];
                    param->getName(95).copyToUTF8(p.name, sizeof(p.name));
                    param->getLabel().copyToUTF8(p.label, sizeof(p.label));
                    param->getParameterID().copyToUTF8(p.id, sizeof(p.id));
                    p.steps = param->getNumSteps();
                    p.initial = param->getDefaultValue();
                    p.requested = -1.f;
                    p.edited = false;
                }
                plugin->setPlayHead(this);
                plugin->addListener(this);
                snapshot();
                midi.ensureSize(maxMidi);
                break;
            }
            case Command::prepare:
                plugin->setNonRealtime(s.offline);
                plugin->setRateAndBufferSizeDetails(s.rate, s.block);
                plugin->prepareToPlay(s.rate, s.block);
                prepared = true;
                snapshot();
                break;
            case Command::release:
                if (prepared)
                    plugin->releaseResources();
                prepared = false;
                break;
            case Command::reset:
                plugin->reset();
                break;
            case Command::save: {
                juce::MemoryBlock state;
                plugin->getStateInformation(state);
                if (state.getSize() > maxState) {
                    fail("Plugin state exceeds 32 MiB");
                    break;
                }
                s.stateSize = (int)state.getSize();
                if (s.stateSize)
                    memcpy(s.state, state.getData(), state.getSize());
                break;
            }
            case Command::restore:
                if (s.stateSize > 0 && s.stateSize <= maxState)
                    plugin->setStateInformation(s.state, s.stateSize);
                snapshot();
                break;
            case Command::open:
                if (!editor)
                    if (auto* ui = plugin->createEditorIfNeeded())
                        editor = std::make_unique<Window>(s, ui, plugin->getName());
                if (editor) {
                    editor->setVisible(true);
                    editor->toFront(true);
                    s.editorOpen = true;
                }
                break;
            case Command::close:
                editor.reset();
                s.editorOpen = false;
                break;
            default:
                break;
        }
    }
    void run() override {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
        HANDLE handles[] = {link.request, parent};
        while (!threadShouldExit()) {
            auto result = WaitForMultipleObjects(2, handles, FALSE, 250);
            if (result == WAIT_TIMEOUT)
                continue;
            if (result != WAIT_OBJECT_0 || threadShouldExit() ||
                link.data->command == Command::quit)
                break;
            if (link.data->command == Command::process) {
                render();
                SetEvent(link.done);
            } else {
                juce::MessageManager::callAsync([this] {
                    control();
                    SetEvent(link.done);
                });
            }
        }
        juce::JUCEApplicationBase::quit();
    }

  public:
    Worker() : Thread("Isolated VST3 audio") {}
    bool start(juce::String token) {
        if (!link.connect(token, false))
            return false;
        parent = OpenProcess(SYNCHRONIZE, FALSE, link.data->parent);
        return parent && startThread();
    }
    ~Worker() override {
        signalThreadShouldExit();
        if (link.request)
            SetEvent(link.request);
        waitForThreadToExit(1000);
        editor.reset();
        if (plugin) {
            plugin->removeListener(this);
            plugin->setPlayHead(nullptr);
            if (prepared)
                plugin->releaseResources();
        }
        if (parent)
            CloseHandle(parent);
    }
};
}  // namespace magda::isolation
#endif

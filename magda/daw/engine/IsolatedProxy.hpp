// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "IsolatedProtocol.hpp"
#include "PluginIsolation.hpp"
#if JUCE_WINDOWS
namespace magda::isolation {
struct Session {
    Link link;
    juce::ChildProcess process;
    std::atomic<bool> failed{false};
    bool send(Command command, int timeout = 5000) {
        if (failed.load())
            return false;
        auto& s = *link.data;
        s.error[0] = 0;
        s.command = command;
        SetEvent(link.request);
        DWORD elapsed = 0;
        while (true) {
            DWORD interval = (DWORD)std::min(timeout - (int)elapsed, 50);
            auto result = WaitForSingleObject(link.done, interval);
            if (result == WAIT_OBJECT_0 && s.error[0] == 0)
                return true;
            elapsed += interval;
            if (result != WAIT_TIMEOUT || elapsed >= (DWORD)timeout || !process.isRunning())
                break;
        }
        failed = true;
        return false;
    }
    bool start(const juce::PluginDescription& d, double rate, int block, juce::String& error) {
        auto token = juce::Uuid().toString();
        auto helper = juce::File::getSpecialLocation(juce::File::currentExecutableFile)
                          .getSiblingFile("magda_plugin_scanner.exe");
        if (!helper.existsAsFile() || !link.connect(token, true)) {
            error = "Isolated VST3 helper or shared audio memory unavailable";
            return false;
        }
        auto& s = *link.data;
        s.rate = rate;
        s.block = block;
        auto xml = d.createXml()->toString();
        if (xml.getNumBytesAsUTF8() >= sizeof(s.xml)) {
            error = "Plugin description too large";
            return false;
        }
        xml.copyToUTF8(s.xml, sizeof(s.xml));
        if (!process.start(juce::StringArray{helper.getFullPathName(), "--isolated-vst3=" + token},
                           0) ||
            !send(Command::start, 60000)) {
            error = s.error[0] ? juce::String::fromUTF8(s.error)
                               : juce::String("Isolated VST3 worker exited or timed out");
            return false;
        }
        return true;
    }
    ~Session() {
        if (!process.isRunning())
            return;
        if (!failed && link.data) {
            link.data->command = Command::quit;
            SetEvent(link.request);
        }
        if (!process.waitForProcessToFinish(500))
            process.kill();
    }
};

class Proxy final : public juce::AudioPluginInstance, private juce::Timer {
    struct Control final : public juce::AudioPluginInstance::HostedParameter {
        magda::isolation::Parameter& p;
        explicit Control(magda::isolation::Parameter& param) : p(param) {}
        float getValue() const override {
            return p.value.load();
        }
        void setValue(float v) override {
            p.value = v;
            p.requested = v;
        }
        float getDefaultValue() const override {
            return p.initial;
        }
        int getNumSteps() const override {
            return p.steps;
        }
        juce::String getName(int length) const override {
            return juce::String::fromUTF8(p.name).substring(0, length);
        }
        juce::String getLabel() const override {
            return juce::String::fromUTF8(p.label);
        }
        juce::String getParameterID() const override {
            return juce::String::fromUTF8(p.id);
        }
        float getValueForText(const juce::String& v) const override {
            return juce::jlimit(0.f, 1.f, v.getFloatValue());
        }
    };
    juce::PluginDescription desc;
    std::unique_ptr<Session> session;
    Shared& s;
    juce::MemoryBlock saved;
    static BusesProperties buses(const Shared& data) {
        BusesProperties result;
        if (data.inputs)
            result.addBus(true, "Input", juce::AudioChannelSet::canonicalChannelSet(data.inputs),
                          true);
        result.addBus(false, "Output", juce::AudioChannelSet::canonicalChannelSet(data.outputs),
                      true);
        return result;
    }
    void timerCallback() override {
        if (!session->process.isRunning())
            session->failed = true;
        if (session->failed) {
            stopTimer();
            return;
        }
        for (int i = 0; i < s.params; ++i) {
            auto& p = s.param[i];
            if (p.edited.exchange(false))
                getParameters()[i]->sendValueChangedMessageToListeners(p.value.load());
        }
    }
    struct Editor final : juce::AudioProcessorEditor, private juce::Timer {
        Proxy& proxy;
        juce::TextButton open{"Show isolated editor"};
        juce::Label status;
        explicit Editor(Proxy& owner) : AudioProcessorEditor(owner), proxy(owner) {
            addAndMakeVisible(open);
            addAndMakeVisible(status);
            setSize(390, 105);
            status.setBounds(12, 4, 366, 48);
            open.setBounds(12, 58, 366, 32);
            open.onClick = [this] { proxy.editorCommand(Command::open); };
            open.onClick();
            timerCallback();
            startTimer(350);
        }
        ~Editor() override {
            proxy.editorCommand(Command::close);
        }
        void timerCallback() override {
            bool failed = proxy.session->failed.load();
            status.setText(failed               ? "Worker stopped. Reload the plugin to restart it."
                           : proxy.s.editorOpen ? "Editor running in a separate process"
                                                : "Isolated VST3 active",
                           juce::dontSendNotification);
            open.setEnabled(!failed);
        }
    };
    void editorCommand(Command cmd) {
        const juce::ScopedLock lock(getCallbackLock());
        session->send(cmd);
    }

  public:
    Proxy(const juce::PluginDescription& d, std::unique_ptr<Session> worker)
        : AudioPluginInstance(buses(*worker->link.data)),
          desc(d),
          session(std::move(worker)),
          s(*session->link.data) {
        for (int i = 0; i < s.params; ++i)
            addHostedParameter(std::make_unique<Control>(s.param[i]));
        setLatencySamples(s.latency);
        startTimerHz(25);
    }
    ~Proxy() override {
        stopTimer();
    }
    const juce::String getName() const override {
        return desc.name;
    }
    void fillInPluginDescription(juce::PluginDescription& d) const override {
        d = desc;
    }
    bool acceptsMidi() const override {
        return s.accepts;
    }
    bool producesMidi() const override {
        return s.produces;
    }
    bool hasEditor() const override {
        return true;
    }
    juce::AudioProcessorEditor* createEditor() override {
        return new Editor(*this);
    }
    double getTailLengthSeconds() const override {
        return s.tail;
    }
    int getNumPrograms() override {
        return 1;
    }
    int getCurrentProgram() override {
        return 0;
    }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override {
        return {};
    }
    void changeProgramName(int, const juce::String&) override {}
    void prepareToPlay(double rate, int block) override {
        s.rate = rate;
        s.block = block;
        s.offline = isNonRealtime();
        if (session->send(Command::prepare, 30000))
            setLatencySamples(s.latency);
    }
    void releaseResources() override {
        session->send(Command::release);
    }
    void reset() override {
        session->send(Command::reset, 500);
    }
    void getStateInformation(juce::MemoryBlock& dest) override {
        const juce::ScopedLock lock(getCallbackLock());
        if (session->send(Command::save, 15000) && s.stateSize >= 0 && s.stateSize <= maxState)
            saved = juce::MemoryBlock(s.state, (size_t)s.stateSize);
        dest = saved;
    }
    void setStateInformation(const void* data, int size) override {
        const juce::ScopedLock lock(getCallbackLock());
        if (size <= 0)
            return;
        saved = juce::MemoryBlock(data, (size_t)size);
        if (size > maxState) {
            session->failed = true;
            return;
        }
        memcpy(s.state, data, (size_t)size);
        s.stateSize = size;
        session->send(Command::restore, 60000);
    }
    void processBlock(juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi) override {
        const auto bypass = [&] {
            for (int i = s.inputs; i < audio.getNumChannels(); ++i)
                audio.clear(i, 0, audio.getNumSamples());
        };
        if (session->failed || audio.getNumSamples() > maxFrames || audio.getNumSamples() <= 0 ||
            audio.getNumChannels() < std::max(s.inputs, s.outputs) || !packMidi(s, midi)) {
            bypass();
            return;
        }
        if (auto* head = getPlayHead())
            if (auto pos = head->getPosition()) {
                s.playing = pos->getIsPlaying();
                s.recording = pos->getIsRecording();
                s.bpm = pos->getBpm().orFallback(120.);
                s.beat = pos->getPpqPosition().orFallback(0.);
                s.seconds = pos->getTimeInSeconds().orFallback(0.);
                if (auto sig = pos->getTimeSignature()) {
                    s.numerator = sig->numerator;
                    s.denominator = sig->denominator;
                }
            }
        s.frames = audio.getNumSamples();
        for (int c = 0; c < std::max(s.inputs, s.outputs); ++c) {
            if (c < s.inputs)
                memcpy(s.audio[c], audio.getReadPointer(c), (size_t)s.frames * sizeof(float));
            else
                juce::FloatVectorOperations::clear(s.audio[c], s.frames);
        }
        if (!session->send(Command::process, s.offline ? 30000 : 80)) {
            bypass();
            return;
        }
        for (int c = 0; c < s.outputs; ++c)
            audio.copyFrom(c, 0, s.audio[c], s.frames);
        unpackMidi(s, midi);
    }
};
inline std::unique_ptr<juce::AudioPluginInstance> make(const juce::PluginDescription& d,
                                                       double rate, int block,
                                                       juce::String& error) {
    auto session = std::make_unique<Session>();
    if (!session->start(d, rate, block, error))
        return {};
    return std::make_unique<Proxy>(d, std::move(session));
}
}  // namespace magda::isolation
#endif

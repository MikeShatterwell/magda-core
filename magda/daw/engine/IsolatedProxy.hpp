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
    // A block still with the worker owns the shared audio and MIDI until its reply is taken.
    std::atomic<bool> outstanding{false};
    std::atomic<unsigned> late{0};
    juce::uint32 sentAt = 0;
    juce::CriticalSection control;
    static constexpr juce::uint32 stuckMs = 5000;
    bool send(Command command, int timeout = 5000) {
        const juce::ScopedLock one(control);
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
            // An error it answered with is that command's alone: the worker is alive.
            if (result == WAIT_OBJECT_0)
                return s.error[0] == 0;
            elapsed += interval;
            if (result != WAIT_TIMEOUT || elapsed >= (DWORD)timeout || !process.isRunning())
                break;
        }
        failed = true;
        return false;
    }
    void miss() {
        ++late;
        // Late is not dead: only a gone process or a block held for seconds ends the session.
        if (!process.isRunning() || juce::Time::getMillisecondCounter() - sentAt > stuckMs)
            failed = true;
    }
    bool await(int timeout) {
        for (int waited = 0;; waited += 50) {
            if (WaitForSingleObject(link.audioDone, (DWORD)juce::jlimit(0, 50, timeout - waited)) ==
                WAIT_OBJECT_0) {
                outstanding = false;
                return true;
            }
            if (waited + 50 >= timeout || !process.isRunning())
                return false;
        }
    }
    bool ready(int timeout) {
        if (!outstanding.load() || await(timeout))
            return true;
        miss();
        return false;
    }
    bool exchange(int timeout) {
        sentAt = juce::Time::getMillisecondCounter();
        outstanding = true;
        SetEvent(link.audio);
        if (await(timeout))
            return true;
        miss();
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
        // In process the slot order skips these, so reporting them would renumber every later slot.
        bool isAutomatable() const override {
            return p.automatable;
        }
    };
    juce::PluginDescription desc;
    std::unique_ptr<Session> session;
    Shared& s;
    juce::MemoryBlock saved;
    // Releases from blocks the worker was too late to take, for the next one it does.
    juce::MidiBuffer held;
    int heldBytes = 0;
    bool panic = false;
    unsigned lateSeen = 0;
    juce::uint32 lateAt = 0;
    static constexpr int heldLimit = 16384, heldEvent = 16;
    // The plugin's own buses: folded into one, a sidechain input reads as part of the main bus.
    static BusesProperties buses(const Shared& data) {
        BusesProperties result;
        const auto add = [&](bool input, const BusInfo* bus, int count, int total,
                             const char* name) {
            int sum = 0;
            for (int b = 0; b < count && b < maxBuses; ++b)
                sum += bus[b].channels;
            if (count < 1 || count > maxBuses || sum != total) {
                if (total > 0)
                    result.addBus(input, name, juce::AudioChannelSet::canonicalChannelSet(total),
                                  true);
                return;
            }
            for (int b = 0; b < count; ++b)
                result.addBus(input, juce::String::fromUTF8(bus[b].name),
                              juce::AudioChannelSet::canonicalChannelSet(bus[b].channels), true);
        };
        add(true, data.inputBus, data.inputBuses, data.inputs, "Input");
        add(false, data.outputBus, data.outputBuses, data.outputs, "Output");
        return result;
    }
    void say(const char* what) const {
        juce::Logger::writeToLog("[engine] isolated plugin \"" + desc.name + "\" " + what);
    }
    void hold(const juce::MidiBuffer& midi) {
        for (const auto event : midi) {
            // Only what ends sound: a note-on played late is a wrong note.
            const int status = event.data[0] & 0xF0;
            const int second = event.numBytes == 3 ? event.data[1] : -1;
            const bool ends =
                event.numBytes == 3 &&
                (status == 0x80 || (status == 0x90 && event.data[2] == 0) ||
                 (status == 0xB0 && (second == 64 || second == 120 || second == 123)));
            if (!ends || panic)
                continue;
            if (heldBytes + heldEvent > heldLimit) {
                held.clear();
                heldBytes = 0;
                panic = true;
                continue;
            }
            held.addEvent(event.data, event.numBytes, 0);
            heldBytes += heldEvent;
        }
    }
    bool packHeld(const juce::MidiBuffer& midi) {
        s.midiSize = 0;
        bool packed = true;
        for (int channel = 0; panic && channel < 16; ++channel) {
            const unsigned char off[] = {(unsigned char)(0xB0 | channel), 123, 0};
            packed = appendMidi(s, off, 3, 0) && packed;
        }
        packed = appendMidi(s, held) && appendMidi(s, midi) && packed;
        held.clear();
        heldBytes = 0;
        panic = !packed;
        return packed;
    }
    void timerCallback() override {
        if (!session->process.isRunning())
            session->failed = true;
        if (session->failed) {
            say("lost its worker; it passes audio unprocessed until reloaded");
            stopTimer();
            return;
        }
        // The plugin can move its latency at any time; JUCE tells the host's listener from here.
        if (const int latency = s.latency.load(); latency != getLatencySamples())
            setLatencySamples(latency);
        if (const auto late = session->late.load(); late != lateSeen) {
            const auto now = juce::Time::getMillisecondCounter();
            if (lateSeen == 0 || now - lateAt > 2000)
                say("answered late; its blocks pass unprocessed until it catches up");
            lateSeen = late;
            lateAt = now;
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
            open.onClick = [this] { proxy.showEditor(true); };
            open.onClick();
            timerCallback();
            startTimer(350);
        }
        ~Editor() override {
            proxy.showEditor(false);
        }
        void timerCallback() override {
            const auto health = proxy.health();
            bool failed = health == Health::stopped;
            juce::String text = proxy.s.editorOpen ? "Editor running in a separate process"
                                                   : "Isolated VST3 active";
            if (failed)
                text = "Worker stopped. Reload the plugin to restart it.";
            else if (health == Health::refused)
                text = "Worker cannot run this channel layout. Audio passes unprocessed.";
            else if (health == Health::behind)
                text = "Worker is answering late: " + juce::String(proxy.lateBlocks()) +
                       " blocks passed unprocessed";
            status.setText(text, juce::dontSendNotification);
            open.setEnabled(!failed);
        }
    };
    // Asked, not waited for: the worker opens it on its own message thread while audio runs.
    void showEditor(bool wanted) {
        s.editorWanted = wanted;
        SetEvent(session->link.editor);
    }

  public:
    enum class Health { running, behind, refused, stopped };
    Health health() const {
        if (session->failed)
            return Health::stopped;
        if (s.fault.load() == Fault::configuration)
            return Health::refused;
        if (lateSeen != 0 && juce::Time::getMillisecondCounter() - lateAt < 2000)
            return Health::behind;
        return Health::running;
    }
    unsigned lateBlocks() const {
        return session->late.load();
    }
    Proxy(const juce::PluginDescription& d, std::unique_ptr<Session> worker)
        : AudioPluginInstance(buses(*worker->link.data)),
          desc(d),
          session(std::move(worker)),
          s(*session->link.data) {
        for (int i = 0; i < s.params; ++i)
            addHostedParameter(std::make_unique<Control>(s.param[i]));
        setLatencySamples(s.latency);
        held.ensureSize(heldLimit);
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
    // A bounce can borrow this instance without preparing it again, so the mode cannot wait.
    void setNonRealtime(bool offline) noexcept override {
        AudioPluginInstance::setNonRealtime(offline);
        s.offline = offline;
    }
    void prepareToPlay(double rate, int block) override {
        bool prepared = false;
        {
            const juce::ScopedLock lock(getCallbackLock());
            s.rate = rate;
            s.block = block;
            s.offline = isNonRealtime();
            prepared = session->send(Command::prepare, 30000);
        }
        if (prepared)
            setLatencySamples(s.latency);
    }
    void releaseResources() override {
        const juce::ScopedLock lock(getCallbackLock());
        session->send(Command::release);
    }
    // Taken up by the worker's next block: a call that waited could time out behind its editor.
    void reset() override {
        s.resetWanted = true;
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
            audio.getNumChannels() < std::max(s.inputs, s.outputs)) {
            bypass();
            return;
        }
        if (!session->ready(s.offline ? 30000 : 0)) {
            hold(midi);
            bypass();
            return;
        }
        if (!packHeld(midi)) {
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
        // Realtime waits one block's length at most: past that the device would have missed
        // its deadline in process too, and the other tracks should not miss theirs with it.
        const int budget =
            juce::jlimit(2, 30, (int)std::ceil(1000. * s.frames / std::max(1., s.rate)));
        if (!session->exchange(s.offline ? 30000 : budget) ||
            s.fault.load() == Fault::configuration) {
            bypass();
            return;
        }
        for (int c = 0; c < s.outputs; ++c)
            audio.copyFrom(c, 0, s.audio[c], s.frames);
        if (s.fault.load() == Fault::none)
            unpackMidi(s, midi);
        else
            midi.clear();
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

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <map>
#include <set>

#include "../../api/clip_api.hpp"
#include "../../api/live_edits.hpp"
#include "../../api/project_api.hpp"
#include "../../api/remote_api_host.hpp"
#include "../../api/remote_clients.hpp"
#include "../../api/remote_diagnostics.hpp"
#include "../../api/remote_handlers.hpp"
#include "../../api/remote_jobs.hpp"
#include "../../api/remote_service.hpp"
#include "../../api/remote_subscriptions.hpp"
#include "../../api/track_api.hpp"
#include "../../audio/AudioThumbnailManager.hpp"
#include "../../core/AppPaths.hpp"
#include "../../core/TempoMap.hpp"
#include "../../core/UndoManager.hpp"
#include "../../music/ChordEnums.hpp"
#include "../panels/content/AIChatConsoleContent.hpp"
#include "../state/MarkerEditCommand.hpp"
#include "../state/TimelineController.hpp"
#include "../themes/UserTheme.hpp"
#include "AppShortcuts.hpp"
#include "MainWindow.hpp"
#include "MonolithRecorder.hpp"
#include "RuinStones.hpp"
#include "PluginThumbnails.hpp"
#include "../../project/AutosaveActivity.hpp"
#include "RuinAccessibility.hpp"
#include "RuinAnalysis.hpp"
#include "RuinAutomation.hpp"
#include "RuinFlow.hpp"
#include "RuinClips.hpp"
#include "RuinControllers.hpp"
#include "RuinCurve.hpp"
#include "RuinFrameClock.hpp"
#include "../../engine/host/DesktopLoad.hpp"
#include "RuinGain.hpp"
#include "RuinGesture.hpp"
#include "RuinIsolation.hpp"
#include "RuinMaster.hpp"
#include "RuinMedia.hpp"
#include "RuinModels.hpp"
#include "RuinPads.hpp"
#include "RuinParameters.hpp"
#include "RuinPattern.hpp"
#include "RuinPlugins.hpp"
#include "RuinProject.hpp"
#include "RuinProjection.hpp"
#include "RuinPrompts.hpp"
#include "RuinSampler.hpp"
#include "RuinScan.hpp"
#include "RuinSettings.hpp"
#include "RuinSlip.hpp"
#include "RuinSong.hpp"
#include "RuinEq.hpp"
#include "RuinSurface.hpp"
#include "RuinSteps.hpp"
#include "RuinWave.hpp"
#include "SamuraiPanel.hpp"

namespace magda {
// A single native surface. The Rust library owns the document, navigation,
// gesture state, hit testing, command bindings and all pixels of the workspace.
// No network listener or remote credentials are needed.
class RuinHost final : public juce::Component,
                       public juce::FileDragAndDropTarget,
                       public AppCommandLink,
                       private juce::ComponentListener,
                       private juce::ChangeListener,
                       private juce::KeyListener {
    MainWindow& window;
    juce::Component& previous;
    AudioEngine& engine;
    remote::RemoteApiService& service;
    std::unique_ptr<remote::DiagnosticsSource> diagnostics;
    juce::DynamicLibrary library;
    std::unique_ptr<RuinSurface> surface;
    std::optional<remote::Revision> displayed;
    // Detached views take the main window's projection, so it is built once for all.
    std::shared_ptr<ruin_projection::Shared> projection = ruin_projection::Shared::watch(
        service.changes(), [&source = service] { return source.currentRevision(); });
    RuinClips::View clipView;
    std::uint64_t shownBuild = 0, shownDevices = 0;
    // The model changed with no revision or topic to show for it.
    void invalidate() {
        displayed.reset();
        projection->stale = true;
    }
    RuinCanvas canvas;
    std::unique_ptr<ruin_analysis::Reader> analyzer;
    int songFocus = -1;
    int diskTick = 0;
    bool diskPending = false;
    void sampleDisk() {
        const auto& watch = ruin_song::disk;
        if (floating || diskPending || watch.file == juce::File{} || ++diskTick < 24)
            return;
        diskTick = 0;
        diskPending = true;
        if (!mediaWorker)
            mediaWorker = std::make_unique<juce::ThreadPool>(1);
        mediaWorker->addJob(
            [self = SafePointer<RuinHost>(this), ticket = watch.generation, file = watch.file] {
                const auto stamp = ProjectFileStamp::read(file);
                juce::MessageManager::callAsync([self, ticket, stamp] {
                    if (!self)
                        return;
                    self->diskPending = false;
                    ruin_song::disk.observe(ticket, stamp);
                });
            });
    }
    bool exploring = false, loadsVisible = false;
    int spectraTick = 0, loadTick = 0;
    std::unique_ptr<MonolithRecorder> recorder;
    bool recorderVisible = false, recorderPolling = false;
    /// A Monolith instrument is showing its library, which the recorder serves.
    bool libraryOpen = false;
    int recorderTick = 0;
    void monolith(const juce::var& args) {
        const auto mode = args["mode"].toString();
        if (floating) {
            ruin_prompts::toast("Record and open the Monolith library in the main window.", 3000);
            return;
        }
        if (mode == "open" || mode == "library") {
            if (!recorder)
                recorder = std::make_unique<MonolithRecorder>();
            (mode == "open" ? recorderVisible : libraryOpen) = true;
        }
        if (!recorder || (!recorderVisible && !libraryOpen && mode != "poll"))
            return;
        if (mode == "leave")
            libraryOpen = false;
        if (mode == "hide")
            recorderVisible = false;
        juce::var data;
        {
            juce::ScopedValueSetter<bool> guard(busy, true);
            if (mode == "preview" || mode == "record" || mode == "slice" || mode == "hear")
                stopPreview();
            data = recorder->workspace(args);
            if (bool(data["inserted"]))
                recorderVisible = libraryOpen = false;
            recorderPolling = recorder->needsPoll();
            data.getDynamicObject()->setProperty("visible", recorderVisible);
        }
        deliver(data);
    }
    std::shared_ptr<std::shared_ptr<ruin_models::Store>> models =
        std::make_shared<std::shared_ptr<ruin_models::Store>>();
    std::shared_ptr<ruin_media::Scanner> scanner = std::make_shared<ruin_media::Scanner>();
    std::shared_ptr<ruin_gain::Pass> gain = std::make_shared<ruin_gain::Pass>();
    TrackId gainTrack = INVALID_TRACK_ID;
    bool gainVisible = false;
    juce::String gainShown;
    int gainVersion = 0;
    void sendGain() {
        gain->poll(service.signalPathRevision());
        if (gainVersion == gain->version &&
            (!gainVisible || (gain->active && !gainShown.isEmpty() &&
                              !GainStagingManager::getInstance().isCollecting())))
            return;
        gainVersion = gain->version;
        auto data = gain->status(gainTrack);
        ruin_settings::put(data, "visible", gainVisible);
        const auto key = juce::JSON::toString(data, true);
        if (key != gainShown) {
            gainShown = key;
            deliver(data);
        }
    }
    juce::String scanShown;
    int scanPoll = 0;
    void sendScan() {
        if (!scanner->current)
            return;
        auto status = scanner->current->status();
        const auto key = juce::JSON::toString(status, true);
        if (key != scanShown) {
            scanShown = key;
            deliver(status);
        }
    }
    std::shared_ptr<ruin_plugins::Scan> plugins = std::make_shared<ruin_plugins::Scan>();
    bool pluginsVisible = false, pluginsRunning = false;
    juce::String pluginsShown;
    void sendPlugins(bool details = false) {
        auto& service = PluginService::getInstance();
        if (!pluginsVisible || (!details && !pluginsRunning && !service.isScanRunning()))
            return;
        pluginsRunning = service.isScanRunning();
        auto data = plugins->snapshot(details || !pluginsRunning);
        auto key = juce::JSON::toString(data, true);
        if (details || key != pluginsShown) {
            pluginsShown = key;
            deliver(data);
        }
    }
    void pluginAction(const juce::var& args) {
        auto mode = args["mode"].toString();
        if (mode == "close") {
            pluginsVisible = false;
            deliver(message("pluginClosed"));
            return;
        }
        if (mode == "open")
            pluginsVisible = true;
        if (!pluginsVisible)
            return;
        if (mode == "report") {
            auto file = PluginService::getInstance().scanReportFile();
            if (!mediaWorker)
                mediaWorker = std::make_unique<juce::ThreadPool>(1);
            mediaWorker->addJob([self = SafePointer<RuinHost>(this), file] {
                juce::FileInputStream stream(file);
                juce::StringArray lines;
                if (stream.openedOk()) {
                    // Bound both the file read and the reply.
                    juce::MemoryBlock bytes;
                    stream.readIntoMemoryBlock(bytes, 512 * 1024);
                    lines.addLines(juce::String::fromUTF8(static_cast<const char*>(bytes.getData()),
                                                          int(bytes.getSize())));
                    if (!stream.isExhausted())
                        lines.add("Report truncated at 512 KiB");
                }
                if (lines.isEmpty())
                    lines.add("No scan report available.");
                auto reply = message("pluginReport");
                ruin_settings::put(reply, "lines", lines);
                juce::MessageManager::callAsync([self, reply] {
                    if (self && self->pluginsVisible)
                        self->deliver(reply);
                });
            });
            return;
        }
        plugins->request(args);
        sendPlugins(true);
    }
    bool modelsVisible = false;
    int modelTick = 0;
    juce::String modelDisplay;
    void showModels() {
        if (!*models)
            *models = std::make_shared<ruin_models::Store>();
        auto data = (*models)->list();
        const auto display = juce::JSON::toString(data, true);
        if (display != modelDisplay) {
            modelDisplay = display;
            deliver(data);
        }
    }
    std::shared_ptr<ruin_params::Draft> configDraft;
    int configToken = 0;
    std::shared_ptr<std::atomic<bool>> detectCancel;
    void cancelDetection() {
        if (detectCancel)
            *detectCancel = true;
        detectCancel.reset();
    }
    void detectParameters(const juce::var& args) {
        const auto draft = configDraft;
        if (!draft || draft->internal || int(args["token"]) != draft->token || detectCancel)
            return;
        const bool ai = args["ai"].isBool() && bool(args["ai"]) && bool(args["confirm"]);
        if (ai && Config::getInstance().getAgentLLMConfig("command").provider.empty()) {
            auto reply = draft->detected({});
            ruin_settings::put(reply, "error", "Choose a command provider before AI detection.");
            deliver(reply);
            return;
        }
        detectCancel = std::make_shared<std::atomic<bool>>(false);
        mediaWorker->addJob([self = SafePointer<RuinHost>(this), draft, args, ai,
                             flag = detectCancel] {
            std::vector<ParameterScanInput> inputs;
            if (const auto* indices = args["indices"].getArray())
                for (const auto& index : *indices)
                    if (index.isInt() && int(index) >= 0 &&
                        size_t(int(index)) < draft->sources.size())
                        inputs.push_back(draft->sources[size_t(int(index))]);
            auto results = ParameterDetector::detect(inputs);
            if (*flag)
                return;
            auto done = [self, draft, flag](const std::vector<DetectedParameterInfo>& detected) {
                if (*flag)
                    return;
                auto reply = draft->detected(detected);
                juce::MessageManager::callAsync([self, draft, flag, reply] {
                    if (!*flag && self && self->configDraft == draft) {
                        self->detectCancel.reset();
                        self->deliver(reply);
                    }
                });
            };
            if (!ai) {
                done(results);
                return;
            }
            juce::MessageManager::callAsync([self, draft, flag, done, inputs = std::move(inputs),
                                             results = std::move(results)] {
                if (!self || *flag)
                    return;
                ParameterDetector::detectWithAI(
                    draft->name, inputs, results, 0.5f, flag, [](int, int) {}, done);
            });
        });
    }
    void parameters(const juce::var& args, bool fresh) {
        const auto mode = args["mode"].toString();
        if (mode == "detect")
            return detectParameters(args);
        if (mode == "stop")
            return cancelDetection();
        if (mode == "close") {
            cancelDetection();
            ++configToken;
            configDraft.reset();
            return;
        }
        if (!mediaWorker)
            mediaWorker = std::make_unique<juce::ThreadPool>(1);
        if (mode == "open") {
            const auto path =
                remote::toChainNodePath(remote::devicePathFromJson(args["devicePath"]));
            auto* device =
                path && fresh ? engine.getMagdaApi().devices().getDevice(*path) : nullptr;
            if (!device)
                return ruin_prompts::toast("Select the device again.", 2500);
            cancelDetection();
            auto draft = std::make_shared<ruin_params::Draft>();
            draft->token = ++configToken;
            draft->name = device->name;
            draft->internal = device->format == PluginFormat::Internal;
            DeviceInfo described;
            described.uniqueId = device->uniqueId;
            described.pluginId = device->pluginId;
            described.visibleParameters = device->visibleParameters;
            described.miniMixerParameters = device->miniMixerParameters;
            described.aiSoundDesignerParameters = device->aiSoundDesignerParameters;
            described.aiSoundDesignerPrompt = device->aiSoundDesignerPrompt;
            described.controlStyle = device->controlStyle;
            described.parameters = draft->internal
                                       ? device->parameters
                                       : engine.describeDeviceParameters(*path).parameters;
            draft->config = PluginParameterConfigStore::fromDevice(described);
            configDraft.reset();
            mediaWorker->addJob([self = SafePointer<RuinHost>(this), draft] {
                auto data = draft->load() ? draft->describe() : juce::var();
                juce::MessageManager::callAsync([self, draft, data] {
                    if (!self || self->configToken != draft->token)
                        return;
                    if (!data.isObject())
                        return ruin_prompts::toast(
                            "No editable parameters or unreadable configuration.", 3500);
                    self->configDraft = draft;
                    self->deliver(data);
                });
            });
        } else if (mode == "save" && configDraft && int(args["token"]) == configToken) {
            const auto draft = std::move(configDraft);
            mediaWorker->addJob([self = SafePointer<RuinHost>(this), draft, args] {
                PluginParameterConfig next;
                const bool ok = draft->edit(args, next) &&
                                PluginParameterConfigStore::saveIfUnchanged(next.pluginId, next,
                                                                            draft->original);
                juce::MessageManager::callAsync([self, draft, ok] {
                    if (ok)
                        PluginParameterConfigStore::refreshLiveDevices(draft->config.pluginId);
                    if (!self || self->configToken != draft->token)
                        return;
                    auto reply = message("parameterSaved");
                    ruin_settings::put(reply, "ok", ok);
                    ruin_settings::put(reply, "token", draft->token);
                    if (!ok)
                        self->configDraft = draft;
                    else
                        self->invalidate();
                    self->deliver(reply);
                });
            });
        }
    }
    ruin_controllers::Session controllers;
    ruin_sampler::Map samplerMap;
    /// The monolith in view, whose playing position goes out with every frame.
    juce::var stoneWatch;
    ruin_sampler::Riffs riffs;
    ruin_eq::Reader eqReader;
    // Guards pattern edits against the device rows of the shared projection.
    std::shared_ptr<ruin_pattern::Editor> patterns = std::make_shared<ruin_pattern::Editor>();
    ruin_access::Tree accessibility;
    bool accessibilityDirty = true;
    int accessibilityTick = 0;
    bool consoleVisible = false;
    int consoleTick = 0;
    juce::String lastConsole;
    void console(const juce::var& args) {
        using Chat = daw::ui::AIChatConsoleContent;
        auto reply = Chat::workspaceConsole(args);
        if (args["mode"].toString() == "open" && !static_cast<bool>(reply["ready"])) {
            window.getCommandManager().invokeDirectly(0x4016, false);
            reply = Chat::workspaceConsole(args);
        }
        const auto content = juce::JSON::toString(reply, true);
        if (args.isObject() || content != lastConsole) {
            lastConsole = content;
            deliver(reply);
        }
    }
    bool sessionVisible = false;
    std::unique_ptr<ruin_flow::Reader> flow;
    int flowTick = 0;
    int sessionTick = 0;
    bool busy = false;
    bool deciding = false;
    juce::String lastToast;
    // A decision is waiting. A minimised window must come back so it can be made.
    void reveal() {
        if (floating)
            return;
        if (window.isMinimised())
            window.setMinimised(false);
        window.toFront(true);
    }
    int raisedNotice = 0;
    void raiseForNotice() {
        if (ruin_prompts::pending.empty())
            return;
        const auto& front = *ruin_prompts::pending.front();
        // Raise once for each notice, and never for progress, so minimising again holds.
        if (front.working || front.id == raisedNotice)
            return;
        raisedNotice = front.id;
        reveal();
    }
    void waitForChoice(const ruin_prompts::Ticket& ticket) {
#if JUCE_MODAL_LOOPS_PERMITTED
        if (failed || deciding)
            return;
        raisedNotice = ticket->id;
        reveal();
        if (!isShowing())
            return;
        juce::ScopedValueSetter<bool> waiting(deciding, true);
        juce::ScopedValueSetter<bool> acceptInput(busy, false);
        showNotice();
        auto* loop = juce::MessageManager::getInstance();
        // Minimising must not answer for the person, so only a hidden workspace ends the wait.
        while (!failed && isVisible() && window.isVisible() && !ruin_prompts::pending.empty() &&
               ruin_prompts::pending.front() == ticket && loop->runDispatchLoopUntil(16)) {
        }
        ruin_prompts::finish(ticket);
        showNotice();
#endif
    }
    bool failed = false;
    juce::String settingsAtOpen;

    std::shared_ptr<int> viewRevision = std::make_shared<int>(0);
    std::unique_ptr<juce::KeyPressMappingSet> defaults;
    std::shared_ptr<std::atomic<int>> mediaRequest = std::make_shared<std::atomic<int>>(0);
    // Its own counter: starting a preview must not drop a folder listing in flight.
    std::shared_ptr<std::atomic<int>> previewRequest = std::make_shared<std::atomic<int>>(0);
    std::unique_ptr<juce::ThreadPool> mediaWorker;
    // Likewise for the details of files the Browser shows.
    std::shared_ptr<std::atomic<int>> describeRequest = std::make_shared<std::atomic<int>>(0);
    std::unique_ptr<juce::FileChooser> folderPicker;
    std::unique_ptr<ruin_media::Preview> preview;
    juce::String agentPreview;
    juce::File previewSession;
    void stopPreview() {
        agentPreview.clear();
        auditioning = false;
        ++*mediaRequest;
        ++*previewRequest;
        preview.reset();
    }
    std::optional<remote::Revision> frozenRevision;
    RecentCaptureMeter frozen;
    int captureSerial = 0;
    bool auditioning = false;
    void recent(const juce::var& action) {
        using namespace ruin_settings;
        const auto& args = action["args"];
        const auto mode = args["mode"].toString();
        stopPreview();
        if (mode == "close") {
            frozenRevision.reset();
            frozen = {};
            return;
        }
        if (mode == "open") {
            frozenRevision = service.currentRevision();
            frozen = engine.recentCaptureMeter(512, Config::getInstance().getCaptureBars(), true);
            auto reply = message("recent");
            put(reply, "serial", ++captureSerial);
            put(reply, "enabled", frozen.enabled);
            put(reply, "available", frozen.available);
            put(reply, "seconds",
                frozen.sampleRate > 0 ? frozen.windowFrames / frozen.sampleRate : 0.);
            put(reply, "from", frozen.passFrom);
            put(reply, "to", frozen.passTo);
            juce::Array<Value> peaks, notes;
            for (auto peak : frozen.peaks)
                peaks.add(peak);
            for (const auto& note : frozen.notes) {
                auto v = object();
                put(v, "from", note.from);
                put(v, "to", note.to);
                put(v, "key", note.note);
                put(v, "velocity", note.velocity);
                notes.add(v);
            }
            put(reply, "peaks", peaks);
            put(reply, "notes", notes);
            deliver(reply);
            return;
        }
        auto result = message("recentStatus");
        juce::String status;
        if (mode != "stop") {
            const double a = args["from"], z = args["to"];
            if (!frozen.enabled || frozen.sampleRate <= 0 || frozen.windowFrames <= 0 ||
                !(a >= 0 && a < z && z <= 1) || captureSerial != static_cast<int>(args["serial"]) ||
                !frozenRevision || frozenRevision != service.currentRevision() ||
                *frozenRevision !=
                    static_cast<remote::Revision>(static_cast<juce::int64>(action["revision"]))) {
                status = "Capture has changed. Refresh and select a range again.";
            } else {
                const auto start = frozen.windowEndFrame - frozen.windowFrames;
                const auto first = start + std::llround(frozen.windowFrames * a);
                const auto end = start + std::llround(frozen.windowFrames * z);
                if (first >= end) {
                    status = "Choose a longer range.";
                } else if (mode == "play") {
                    if (auto* io = engine.getAudioIO()) {
                        preview = std::make_unique<ruin_media::Preview>(*io);
                        if (engine.readRecent(first, end - first, preview->recent)) {
                            preview->memory = std::make_unique<juce::MemoryAudioSource>(
                                preview->recent, false, false);
                            preview->transport.setSource(preview->memory.get(), 0, nullptr,
                                                         frozen.sampleRate);
                            preview->transport.setGain(0.5f);
                            preview->transport.start();
                            auditioning = true;
                        } else {
                            stopPreview();
                            status = "Audio has left the capture buffer. Refresh to try again.";
                        }
                    } else
                        status = "Audio output unavailable.";
                } else if (mode == "audio" || mode == "midi") {
                    juce::ScopedValueSetter<bool> guard(busy, true);
                    const auto imported =
                        engine.importRecent(first, end, mode == "audio", mode == "midi");
                    status =
                        imported.success
                            ? juce::String(mode == "audio" ? "Imported on a new Capture Audio track"
                                                           : "Imported on a new Capture MIDI track")
                            : imported.error;
                    if (imported.success)
                        frozenRevision = service.currentRevision();
                }
            }
        }
        put(result, "status", status);
        put(result, "playing", auditioning);
        deliver(result);
    }
    void clients(const juce::var& args) {
        using namespace ruin_settings;
        auto msg = message("clients");
        const auto name = args["name"].toString();
        put(msg, "name", name);
        auto* host = remote::activeHost();
        if (!host) {
            put(msg, "error", "Remote services unavailable.");
            return deliver(msg);
        }
        auto& registry = host->clients();
        auto permissions = [](const remote::ScopeSet& scopes) {
            auto flags = object();
            for (auto scope : remote::allScopeValues())
                flags.getDynamicObject()->setProperty(juce::Identifier(remote::scopeName(scope)),
                                                      scopes.has(scope));
            return flags;
        };
        const auto mode = args["mode"].toString();
        if (mode.isNotEmpty()) {
            const auto current = registry.peekScopes(name);
            if (!current ||
                juce::JSON::toString(permissions(*current), true) != args["version"].toString()) {
                put(msg, "error", "Client permissions changed. Review before applying again.");
            } else if (mode == "forget")
                registry.forget(name);
            else if (mode == "disconnect")
                registry.disconnectClient(name);
            else if (mode == "apply") {
                auto next = *current;
                bool valid = true;
                for (auto scope : remote::allScopeValues()) {
                    auto key = juce::Identifier(remote::scopeName(scope));
                    const auto& value = args["flags"][key];
                    if (!value.isBool() ||
                        (scope == remote::Scope::Read && !static_cast<bool>(value)))
                        valid = false;
                    else
                        next.set(scope, static_cast<bool>(value));
                }
                if (valid)
                    registry.setScopes(name, next);
                else
                    put(msg, "error", "Invalid permission selection.");
            }
        }
        const auto connections = registry.connections();
        juce::Array<Value> entries;
        for (const auto& grant : registry.grants()) {
            auto item = object();
            put(item, "name", grant.name);
            auto flags = permissions(grant.scopes);
            put(item, "flags", flags);
            put(item, "version", juce::JSON::toString(flags, true));
            juce::StringArray ports;
            for (const auto& connection : connections)
                if (connection.name == grant.name)
                    ports.addIfNotAlreadyThere(connection.transport);
            put(item, "ports", ports.joinIntoString(", "));
            entries.add(item);
        }
        put(msg, "entries", entries);
        deliver(msg);
    }
    void agentError(const juce::String& text) {
        auto result = message("agentError");
        ruin_settings::put(result, "error", text);
        deliver(result);
    }
    void agentProject(const juce::var& action) {
        using File = juce::File;
        const auto& args = action["args"];
        const auto mode = args["mode"].toString();
        if (agentPreview.isNotEmpty())
            stopPreview();
        if (mode == "stop" || floating)
            return;
        const auto path = args["path"].toString();
        if (!File::isAbsolutePath(path))
            return agentError("File unavailable. Check the job folder.");
        const File file(path);
        auto& pm = ProjectManager::getInstance();
        if (engine.isPlaying() || engine.isRecording())
            return agentError("Stop playback or recording first.");
        if (mode == "open") {
            if (displayed != service.currentRevision() ||
                displayed != static_cast<remote::Revision>(static_cast<juce::int64>(action["revision"])))
                return agentError("Session changed. Check your edits and try again.");
            if (file == pm.getCurrentProjectFile())
                return deliver(message("agentLocate"));
            if (pm.isDirty())
                return agentError("Save your changes before opening another project.");
            if (!file.hasFileExtension("mgd") || !file.existsAsFile())
                return agentError("Project unavailable. Check the job folder.");
            stopPreview();
            window.openProjectFile(file);
            return;
        }
        if (mode != "play" || !ruin_media::isAudio(file))
            return agentError("Unsupported render format.");
        stopPreview();
        agentPreview = path;
        previewSession = pm.getCurrentProjectFile();
        auto generation = mediaRequest;
        const auto request = ++*generation;
        if (!mediaWorker)
            mediaWorker = std::make_unique<juce::ThreadPool>(1);
        // File opening and decoder probing can be slow on large or remote jobs.
        mediaWorker->addJob([self = SafePointer<RuinHost>(this), generation, request, file] {
            if (*generation != request)
                return;
            juce::AudioFormatManager formats;
            formats.registerBasicFormats();
            auto reader = std::make_shared<std::unique_ptr<juce::AudioFormatReader>>(
                formats.createReaderFor(file));
            juce::MessageManager::callAsync([self, generation, request, reader] {
                if (!self || *generation != request)
                    return;
                auto* io = self->engine.getAudioIO();
                if (io && *reader && !self->engine.isPlaying() && !self->engine.isRecording() &&
                    self->previewSession == ProjectManager::getInstance().getCurrentProjectFile()) {
                    self->preview = std::make_unique<ruin_media::Preview>(*io);
                    if (self->preview->play(std::move(*reader), 0.8f) > 0)
                        return;
                }
                self->stopPreview();
                self->agentError("Cannot play this render. Check the file and audio output.");
            });
        });
    }
    // Fill in each listed file's length, waveform and note as they are worked out.
    void describe(const juce::var& entries, const std::shared_ptr<std::atomic<int>>& generation,
                  int request) {
        juce::StringArray paths;
        if (const auto* list = entries.getArray())
            for (const auto& entry : *list)
                if (!entry["dir"])
                    paths.add(entry["path"].toString());
        paths.sortNatural();
        samples->list(
            paths, [generation, request] { return *generation == request; },
            [self = SafePointer<RuinHost>(this), generation, request](juce::var items) {
                juce::MessageManager::callAsync([self, generation, request, items] {
                    if (!self || *generation != request)
                        return;
                    auto reply = message("samples");
                    reply.getDynamicObject()->setProperty("items", items);
                    self->deliver(reply);
                });
            });
    }
    void media(const juce::var& args) {
    void sendPlaces() {
        using File = juce::File;
        auto& cfg = Config::getInstance();
        auto places = message("places");
        juce::Array<juce::var> favorites, drives;
        for (const auto& path : cfg.getBrowserFavorites())
            favorites.add(juce::String(path));
        juce::Array<File> roots;
        File::findFileSystemRoots(roots);
        for (const auto& root : roots)
            drives.add(root.getFullPathName());
        ruin_settings::put(places, "favorites", favorites);
        ruin_settings::put(places, "drives", drives);
        ruin_settings::put(places, "folder", juce::String(cfg.getBrowserDefaultDirectory()));
        ruin_settings::put(
            places, "music", File::getSpecialLocation(File::userMusicDirectory).getFullPathName());
        ruin_settings::put(places, "home",
                           File::getSpecialLocation(File::userHomeDirectory).getFullPathName());
        deliver(places);
    }
    void addFolder() {
        if (folderPicker)
            return;
        folderPicker = std::make_unique<juce::FileChooser>("Add folders of sounds");
        using Browser = juce::FileBrowserComponent;
        folderPicker->launchAsync(
            Browser::openMode | Browser::canSelectDirectories,
            [self = SafePointer<RuinHost>(this)](const juce::FileChooser& picker) {
                if (!self)
                    return;
                juce::Array<juce::var> add;
                for (const auto& folder : picker.getResults())
                    if (folder.isDirectory())
                        add.add(folder.getFullPathName());
                juce::MessageManager::callAsync([self, add] {
                    if (!self)
                        return;
                    self->folderPicker.reset();
                    auto places = message("places");
                    ruin_settings::put(places, "add", add);
                    if (!add.isEmpty())
                        self->deliver(places);
                });
            });
    }
        using File = juce::File;
        const auto mode = args["mode"].toString();
        if (mode == "gain") {
        if (mode == "places")
            return sendPlaces();
        if (mode == "addFolder")
            return addFolder();
        if (mode == "show") {
            const auto shown = args["path"].toString();
            if (File::isAbsolutePath(shown) && File(shown).exists())
                File(shown).revealToUser();
            return;
        }
        if (mode == "describe") {
            juce::Array<juce::var> entries;
            if (const auto* paths = args["paths"].getArray())
                for (const auto& path : *paths)
                    if (File::isAbsolutePath(path.toString())) {
                        auto entry = ruin_settings::object();
                        ruin_settings::put(entry, "path", path);
                        entries.add(entry);
                    }
            return describe(entries, describeRequest, ++*describeRequest);
        }
            if (preview)
                preview->transport.setGain(
                    juce::jlimit(0.f, 1.f, static_cast<float>(args["gain"])));
            return;
        }
        if (mode == "stop") {
            stopPreview();
            return;
        }
        auto path = args["path"].toString();
        if (mode == "favorite" && File::isAbsolutePath(path) && File(path).isDirectory()) {
            auto& cfg = Config::getInstance();
            auto favorites = cfg.getBrowserFavorites();
            const auto dir = path.toStdString();
            const bool exists = std::ranges::find(favorites, dir) != favorites.end();
            if (args["enabled"] && !exists)
                favorites.push_back(dir);
            else if (!args["enabled"] && exists)
                std::erase(favorites, dir);
            cfg.setBrowserFavorites(favorites);
            cfg.save();
        }
        if (mode == "browse" || mode == "database" || mode == "favorite") {
            stopPreview();
            if (path.isEmpty())
                path = Config::getInstance().getBrowserDefaultDirectory();
            if (!File::isAbsolutePath(path))
                path = File::getSpecialLocation(File::userMusicDirectory).getFullPathName();
            auto generation = mediaRequest;
            const auto request = ++*generation;
            if (!mediaWorker)
                mediaWorker = std::make_unique<juce::ThreadPool>(1);
            mediaWorker->addJob([self = SafePointer<RuinHost>(this), generation, request,
                                 dir = File(path), args, indexed = mode == "database"] {
                if (*generation != request)
                    return;
                auto result = indexed ? ruin_media::database(args, *generation, request,
                                                             media::MediaDbContext::dbPath())
                                      : ruin_media::list(dir, *generation, request);
                juce::MessageManager::callAsync([self, generation, request, result]() mutable {
                    if (!self || *generation != request || !result.isObject())
                        return;
                    ruin_media::locations(result);
                    self->deliver(result);
                    self->describe(result["entries"], generation, request);
                });
            });
            return;
        }
        if (mode == "play") {
            auto* io = engine.getAudioIO();
            if (!io || !File::isAbsolutePath(path)) {
                auto reply = message("preview");
                reply.getDynamicObject()->setProperty("duration", 0.0);
                return deliver(reply);
            }
            if (!preview)
                preview = std::make_unique<ruin_media::Preview>(*io);
            preview->stop();
            auto generation = previewRequest;
            const auto request = ++*generation;
            if (!mediaWorker)
                mediaWorker = std::make_unique<juce::ThreadPool>(1);
            // Opening a file on a sleeping or network drive can take seconds.
            mediaWorker->addJob([self = SafePointer<RuinHost>(this), generation, request,
                                 file = File(path), gain = static_cast<float>(args["gain"])] {
                if (*generation != request)
                    return;
                auto reader = std::make_shared<std::unique_ptr<juce::AudioFormatReader>>();
                if (file.existsAsFile() && ruin_media::isAudio(file)) {
                    juce::AudioFormatManager formats;
                    formats.registerBasicFormats();
                    reader->reset(formats.createReaderFor(file));
                }
                juce::MessageManager::callAsync([self, generation, request, reader, gain] {
                    if (!self || *generation != request || !self->preview)
                        return;
                    auto reply = message("preview");
                    reply.getDynamicObject()->setProperty(
                        "duration", self->preview->play(std::move(*reader), gain));
                    self->deliver(reply);
                });
            });
        }
    }
    // The workspace names every note to hold. Anything it stops naming is released.
    ruin_gesture::Drag drag;
    juce::String isolationShown;
    std::set<int> heldNotes;
    TrackId heldTrack = INVALID_TRACK_ID;
    void audition(const juce::var& wanted) {
        std::map<int, int> notes;
        if (const auto* list = wanted["notes"].getArray())
            for (const auto& note : *list)
                if (const int pitch = note[0]; pitch >= 0 && pitch < 128)
                    notes[pitch] = juce::jlimit(1, 127, static_cast<int>(note[1]));
        auto& tracks = TrackManager::getInstance();
        const TrackId track =
            wanted["trackId"].isInt() ? static_cast<int>(wanted["trackId"]) : INVALID_TRACK_ID;
        std::erase_if(heldNotes, [&](int pitch) {
            // A pad struck again starts over.
            if (track == heldTrack && notes.contains(pitch) && !wanted["again"])
                return false;
            tracks.previewNote(heldTrack, pitch, 0, false);
            return true;
        });
        if (track == INVALID_TRACK_ID)
            return;
        heldTrack = track;
        for (const auto& [pitch, velocity] : notes)
            if (heldNotes.insert(pitch).second)
                tracks.previewNote(track, pitch, velocity, true);
    }
    void visibilityChanged() override {
        if (!isShowing()) {
            audition({});
            riffs.stop();
            stopPreview();
            if (auto* stream = remote::LiveEdits::active)
                stream->editing.erase(this);
        }
    }
    // Detached views share the engine, undo history and revision guard. Each
    // window owns only its Ruin document and frame, never another audio session.
    struct FloatingPanel final : juce::DocumentWindow {
        explicit FloatingPanel(const juce::String& title)
            : DocumentWindow(title, juce::Colour(0xff0d141f), allButtons) {
            setUsingNativeTitleBar(true);
            setResizable(true, false);
            setResizeLimits(640, 410, 16384, 16384);
        }
        void closeButtonPressed() override {
            setVisible(false);
        }
    };
    FloatingPanel* floating = nullptr;
    std::map<int, std::unique_ptr<FloatingPanel>> panels;
    static juce::File dockFile() {
        return paths::dataDir().getChildFile("Workspaces").getChildFile("Ruin-current.json");
    }
    // File::replaceWithText renames its temp file in even after a short write, so a
    // full disk would truncate the layout. Keep the old file unless all of it landed.
    static bool replaceLayout(const juce::File& file, const juce::String& text) {
        juce::TemporaryFile temp(file, juce::TemporaryFile::useHiddenFile);
        {
            juce::FileOutputStream out(temp.getFile());
            if (!out.openedOk() || !out.writeText(text, false, false, "\r\n"))
                return false;
            out.flush();
            if (out.getStatus().failed())
                return false;
        }
        return temp.overwriteTargetFileWithTemporary();
    }
    void openPanel(const juce::var& args) {
        const int page = args["page"];
        if (floating || page < 0 || page > 14)
            return;
        auto& panel = panels[page];
        // A panel whose surface stopped can only paint its last frame. Build it again.
        if (panel && static_cast<RuinHost*>(panel->getContentComponent())->failed)
            panel.reset();
        if (!panel) {
            panel = std::make_unique<FloatingPanel>("MAGDA / " + args["title"].toString());
            auto view = std::make_unique<RuinHost>(window, engine, service, panel.get());
            if (!view->surface) {
                panel.reset();
                ruin_prompts::toast("This panel could not open. See the log for details.", 4000);
                return;
            }
            view->viewRevision = viewRevision;
            view->projection = projection;
            view->patterns = patterns;
            view->models = models;
            view->scanner = scanner;
            view->plugins = plugins;
            view->gain = gain;
            panel->setContentOwned(view.release(), false);
            panel->centreAroundComponent(&window, juce::jlimit(640, 1240, getWidth() - 50),
                                         juce::jlimit(410, 780, getHeight() - 60));
        }
        panel->setVisible(true);
        panel->toFront(true);
        auto* child = static_cast<RuinHost*>(panel->getContentComponent());
        child->displayed.reset();
        child->refreshWorkspace();
        auto msg = message("detached");
        msg.getDynamicObject()->setProperty("page", page);
        child->deliver(msg);
        child->grabKeyboardFocus();
    }
    using Object = juce::DynamicObject;
    static juce::var message(const juce::String& type) {
        auto* object = new Object();
        object->setProperty("kind", type);
        return juce::var(object);
    }
    juce::var parameterReply(const ruin_gesture::Knob::Shown& moved) {
        return ruin_gesture::answer(engine.getMagdaApi().devices(), moved);
    }
    void fail() {
        failed = true;
        drag.cancel(service);
        if (recorder)
            recorder->detachDesktop();
        if (floating) {
            juce::Logger::writeToLog("[Ruin] A detached panel stopped after an error");
            ruin_prompts::toast("A detached panel stopped after an error. Open it again.", 5000);
            return showWorkspace(false);
        }
        juce::Logger::writeToLog("[Ruin] Workspace unavailable, restoring previous view");
        showWorkspace(false);
        // Nobody can answer in a surface that is gone. Messages move to native boxes.
        ruin_prompts::abandon([](const ruin_prompts::Notice& notice) {
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::InfoIcon, notice.title,
                                                   notice.body);
        });
        // The owner replaces this host, so it must be off the stack first.
        if (onFailure)
            juce::MessageManager::callAsync(onFailure);
    }
    // Translate the host command catalogue on demand. Retain the actual callbacks
    // for submenus (including extension commands) instead of parsing translated titles.
    std::vector<std::function<void()>> commands;
    void appendMenu(juce::var& entries, const juce::PopupMenu& menu, int top,
                    const juce::String& group) {
        for (juce::PopupMenu::MenuItemIterator it(menu); it.next();) {
            auto& item = it.getItem();
            if (item.subMenu) {
                appendMenu(entries, *item.subMenu, top, group + " / " + item.text);
            } else if (item.itemID != 0 && item.isEnabled) {
                auto* value = new Object();
                value->setProperty("group", group);
                value->setProperty("title", item.text.replaceCharacter('\t', ' '));
                value->setProperty("id", item.itemID);
                value->setProperty("command", item.commandManager != nullptr);
                entries.append(juce::var(value));
                commands.emplace_back(
                    [top, id = item.itemID, fn = item.action, manager = item.commandManager] {
                        if (fn)
                            fn();
                        else if (manager)
                            manager->invokeDirectly(id, true);
                        else
                            MenuManager::getInstance().getMenuBarModel()->menuItemSelected(id, top);
                    });
            }
        }
    }
    std::optional<AudioIOSettings> openHardware;
    juce::var openPreferences;
    int themeGeneration = 0;
    juce::var themeChoices;
    std::unique_ptr<juce::FileChooser> themePicker;
    std::uint64_t paletteProject = 0;
    void chooseThemeFile(const juce::var& args) {
        if (themePicker || !mediaWorker || !args["import"].isBool())
            return;
        const bool importing = args["import"];
        const bool light = args["base"].toString() == "light";
        auto dir = paths::themesDir();
        themePicker = std::make_unique<juce::FileChooser>(
            importing ? "Import MAGDA theme" : "Save a new MAGDA theme template",
            importing ? dir : dir.getChildFile(light ? "Light Theme.json" : "Dark Theme.json"),
            "*.json");
        using Browser = juce::FileBrowserComponent;
        themePicker->launchAsync(
            Browser::canSelectFiles | (importing ? Browser::openMode : Browser::saveMode),
            [self = SafePointer<RuinHost>(this), ticket = themeGeneration, importing, light,
             dir](const juce::FileChooser& picker) {
                if (!self)
                    return;
                auto file = picker.getResult();
                self->themePicker.reset();
                if (file == juce::File() || self->themeGeneration != ticket)
                    return;
                self->mediaWorker->addJob([self, ticket, importing, light, dir, file] {
                    juce::String selected, status;
                    if (importing) {
                        auto dest = dir.getChildFile(file.getFileName());
                        const auto theme =
                            file.hasFileExtension("json") ? loadThemeFile(file) : std::nullopt;
                        if (!theme || ThemeManager::isBuiltInTheme(
                                          file.getFileNameWithoutExtension().toStdString()))
                            status = "Invalid theme or reserved name.";
                        else if (theme->applied == 0)
                            status = "No theme colours found in this file.";
                        else if (file != dest && dest.exists())
                            status = "Name in use. Rename the file.";
                        else if (file != dest &&
                                 (dir.createDirectory().failed() || !file.copyFileTo(dest)))
                            status = "Theme import failed.";
                        else
                            selected = dest.getFileNameWithoutExtension();
                    } else {
                        auto dest = file.withFileExtension("json");
                        if (dest.exists())
                            status = "Choose a new file name.";
                        else if (!writeThemeTemplate(
                                     dest, light ? "light" : "dark",
                                     dest.getFileNameWithoutExtension().toStdString()))
                            status = "Template could not be saved.";
                        else
                            status = "Template saved.";
                    }
                    juce::MessageManager::callAsync([self, ticket, selected, status] {
                        if (self && self->themeGeneration == ticket)
                            self->listThemes(selected, status);
                    });
                });
            });
    }
    void listThemes(const juce::String& selected = {}, const juce::String& status = {}) {
        if (!mediaWorker)
            mediaWorker = std::make_unique<juce::ThreadPool>(1);
        mediaWorker->addJob(
            [self = SafePointer<RuinHost>(this), ticket = ++themeGeneration, selected, status] {
                auto options = ruin_settings::object();
                ruin_settings::put(options, "dark", "Studio dark");
                ruin_settings::put(options, "light", "Light");
                ruin_settings::put(options, "high-contrast", "High contrast");
                for (const auto& t : factoryThemes())
                    ruin_settings::put(options, juce::Identifier(juce::String(t.id)),
                                       juce::String(t.name));
                for (const auto& t : scanUserThemes())
                    if (!t.id.empty() && !ThemeManager::isBuiltInTheme(t.id))
                        ruin_settings::put(options, juce::Identifier(juce::String(t.id)),
                                           juce::String(t.name));
                juce::MessageManager::callAsync([self, ticket, options, selected, status] {
                    if (!self || ticket != self->themeGeneration)
                        return;
                    self->themeChoices = options;
                    auto reply = message("themeChoices");
                    ruin_settings::put(reply, "options", options);
                    ruin_settings::put(reply, "selected", selected);
                    ruin_settings::put(reply, "status", status);
                    self->deliver(reply);
                });
            });
    }
    static juce::var appearance() {
        auto v = ruin_settings::object();
        using T = ActiveTheme;
        auto color = [&](const char* key, auto role) {
            ruin_settings::put(v, key, int(T::getColour(role).getARGB() & 0xffffffu));
        };
        color("base", T::BACKGROUND);
        color("panel", T::PANEL_BACKGROUND);
        color("surface", T::SURFACE);
        color("hover", T::SURFACE_HOVER);
        color("button", T::BUTTON_NORMAL);
        color("line", T::BUTTON_STROKE);
        color("text", T::TEXT_PRIMARY);
        color("muted", T::TEXT_SECONDARY);
        color("accent", T::ACCENT_PRIMARY);
        return v;
    }
    void providerList(const juce::String& status = {}) {
        auto data = message("providers");
        ruin_settings::put(data, "entries", ruin_settings::keyList([](const char* id) {
                               return !Config::getInstance().getAICredential(id).empty();
                           }));
        ruin_settings::put(data, "status", status);
        deliver(data);
    }
    void providerAction(const juce::var& args) {
        const auto mode = args["mode"].toString();
        if (mode == "list")
            return providerList();
        if (mode != "paste" && mode != "remove")
            return;
        for (const auto& p : ruin_settings::providers) {
            if (args["provider"].toString() != p.id)
                continue;
            const bool remove = mode == "remove";
            const auto before = Config::getInstance().getAICredential(p.id);
            if (!args["configured"].isBool() || bool(args["configured"]) != !before.empty() ||
                (remove && before.empty()))
                return providerList("Settings changed. Review the provider again.");
            const auto name = juce::String(p.name);
            const auto title = (remove           ? "Remove "
                                : before.empty() ? "Add "
                                                 : "Replace ") +
                               name + " API key?";
            // The renderer receives presence only. Clipboard access is confined to
            // the explicit confirmation, outside the general paste event path.
            ruin_prompts::post(
                title,
                remove ? "This clears the shared provider key in MAGDA settings."
                       : "Paste the current clipboard into MAGDA settings for " + name +
                             ". The clipboard will remain unchanged. No test request will be sent.",
                remove ? "Remove key" : "Paste and save", {}, "Cancel",
                [self = SafePointer<RuinHost>(this), id = std::string(p.id), before,
                 remove](int choice) {
                    if (!self || choice != 1)
                        return;
                    auto& cfg = Config::getInstance();
                    if (cfg.getAICredential(id) != before)
                        return self->providerList("Settings changed. Review the provider again.");
                    const auto key = remove ? juce::String()
                                            : juce::SystemClipboard::getTextFromClipboard().trim();
                    if (!remove && !ruin_settings::validKey(key))
                        return self->providerList("Clipboard must contain a single API key.");
                    cfg.setAICredential(id, key.toStdString());
                    cfg.save();
                    self->providerList(remove ? "Key removed."
                                              : "Key saved. Connection not tested.");
                });
            return;
        }
    }
    juce::var settings(const juce::var& args) {
        using namespace ruin_settings;
        auto reply = message("preferences");
        const auto mode = args["mode"].toString();
        put(reply, "mode", mode);
        auto& cfg = Config::getInstance();
        auto& manager = window.getCommandManager();
        auto& mappings = *manager.getKeyMappings();
        if (mode == "hardware") {
            auto* io = engine.getAudioIO();
            if (!io) {
                put(reply, "error", "Audio devices are unavailable.");
                return reply;
            }
            if (args.hasProperty("field")) {
                if (engine.isRecording() || engine.isPlaying())
                    put(reply, "error", "Stop playback and recording before changing devices.");
                else if (openHardware)
                    put(reply, "error", changeHardware(*io, args, *openHardware));
            }
            openHardware = io->chosen();
            put(reply, "values", hardware(*io));
            return reply;
        }
        if (mode == "keys") {
            if (args.hasProperty("command")) {
                const int code = args["command"];
                auto key = juce::KeyPress::createFromDescription(args["binding"].toString());
                const int other = mappings.findCommandForKeyPress(key);
                const auto assigned = mappings.getKeyPressesAssignedToCommand(code);
                const int index = args["index"];
                if (args["remove"] &&
                    (index < 0 || index >= assigned.size() ||
                     assigned[index].getTextDescription() != args["binding"].toString()))
                    put(reply, "error", "Shortcut changed. Reopen the shortcuts panel.");
                else if (!manager.getCommandForID(code))
                    put(reply, "error", "Command unavailable.");
                else if (!args["remove"] && (!key.isValid() || key == juce::KeyPress::F4Key ||
                                             key == juce::KeyPress::escapeKey))
                    put(reply, "error", "Choose another key. Escape and F4 are reserved.");
                else if (!args["remove"] && other && other != code)
                    put(reply, "error", "Already assigned to " + manager.getNameOfCommand(other));
                else {
                    if (args["remove"])
                        mappings.removeKeyPress(code, static_cast<int>(args["index"]));
                    else if (!other)
                        mappings.addKeyPress(code, key);
                    if (auto xml = mappings.createXml(true))
                        cfg.setKeyboardBindings(xml->toString());
                    else
                        cfg.setKeyboardBindings(juce::var());
                    cfg.save();
                }
            }
            juce::Array<Value> commandsList;
            for (int i = 0; i < manager.getNumCommands(); ++i) {
                auto* info = manager.getCommandForIndex(i);
                if (!info)
                    continue;
                auto item = object();
                put(item, "id", info->commandID);
                put(item, "name", info->shortName);
                put(item, "group", info->categoryName);
                juce::Array<Value> keys;
                for (auto key : mappings.getKeyPressesAssignedToCommand(info->commandID))
                    keys.add(key.getTextDescription());
                put(item, "keys", keys);
                commandsList.add(item);
            }
            put(reply, "values", commandsList);
            return reply;
        }
        if (args.hasProperty("patch")) {
            auto& project = ProjectManager::getInstance();
            const bool applyPalette = args["applyPalette"].isBool() && bool(args["applyPalette"]);
            if (applyPalette &&
                (!project.hasOpenProject() || project.getProjectGeneration() != paletteProject ||
                 !args["patch"].hasProperty("TrackPalette"))) {
                put(reply, "error", "Project changed. Reopen preferences.");
                return reply;
            }
            const auto theme = args["patch"]["Theme"].toString();
            if ((args["patch"].hasProperty("Theme") &&
                 (theme.isEmpty() || !themeChoices.hasProperty(juce::Identifier(theme)))) ||
                !update(cfg, openPreferences, args["patch"])) {
                put(reply, "error",
                    "Invalid or changed preferences. Review your edits or reopen this panel.");
                return reply;
            }
            if (applyPalette)
                project.applyConfigPaletteToCurrentProject();
            if (theme.isNotEmpty())
                applyThemeById(cfg.getTheme());
            cfg.save();
            ProjectManager::getInstance().setAutoSaveEnabled(cfg.getAutoSaveEnabled(),
                                                             cfg.getAutoSaveIntervalSeconds());
            window.applyPanelVisibilityFromConfig();
            window.applyLayoutFromConfig();
            put(reply, "saved", true);
        }
        if (!args.hasProperty("patch")) {
            auto& project = ProjectManager::getInstance();
            paletteProject = project.getProjectGeneration();
            put(reply, "hasProject", project.hasOpenProject());
            listThemes();
        }
        openPreferences = preferences(cfg);
        put(reply, "values", openPreferences);
        return reply;
    }
    static juce::var markers() {
        juce::Array<juce::var> items;
        if (auto* tc = TimelineController::getCurrent()) {
            for (const auto& m : tc->getState().markers) {
                auto v = ruin_settings::object();
                ruin_settings::put(v, "id", m.id);
                ruin_settings::put(v, "name", m.name);
                ruin_settings::put(v, "beat", m.positionBeats);
                ruin_settings::put(v, "colourArgb", static_cast<juce::int64>(m.colour.getARGB()));
                items.add(v);
            }
        }
        return items;
    }
    void marker(const juce::var& action) {
        const auto& args = action["args"];
        auto* tc = TimelineController::getCurrent();
        const auto mode = args["mode"].toString();
        bool ok = false;
        if (tc && shown(action)) {
            const auto beat = static_cast<double>(args["beat"]);
            const auto name = args["name"].toString().trim().substring(0, 128);
            if (mode == "add" && std::isfinite(beat) && beat >= 0) {
                editMarkers(AddMarkerBeatsEvent{beat, name, juce::Colour(0xffff9e64)}, "Add Marker");
                ok = true;
            } else {
                const auto& list = tc->getState().markers;
                auto it =
                    std::ranges::find(list, static_cast<int>(args["id"]), &TimelineMarker::id);
                if (it != list.end() && it->name == args["before"].toString() &&
                    std::abs(it->positionBeats - static_cast<double>(args["oldBeat"])) < 0.000001) {
                    ok = true;
                    if (mode == "go")
                        tc->dispatch(GoToMarkerEvent{it->id});
                    else if (mode == "delete")
                        editMarkers(RemoveMarkerEvent{it->id}, "Delete Marker");
                    else if (mode == "update" && std::isfinite(beat) && beat >= 0)
                        editMarkers(UpdateMarkerEvent{it->id, beat, name, it->colour}, "Edit Marker");
                    else
                        ok = false;
                }
            }
        }
        if (!ok) {
            auto reply = message("reply");
            reply.getDynamicObject()->setProperty("error",
                                                  "Marker changed. Please select it again.");
            deliver(reply);
        }
        ++*viewRevision;
        refreshWorkspace();
    }
    void studio(const juce::var& args) {
        using namespace ruin_settings;
        auto reply = message("studio");
        auto mode = args["mode"].toString();
        put(reply, "mode", mode);
        if (mode == "history") {
            auto& undo = UndoManager::getInstance();
            if (args.hasProperty("current")) {
                const auto current = juce::String(static_cast<juce::int64>(undo.currentState()));
                if (displayed != service.currentRevision() || args["current"].toString() != current)
                    put(reply, "error", "History changed. Review the current step.");
                else if (args.hasProperty("name"))
                    undo.nameCheckpoint(args["name"].toString());
                else if (args.hasProperty("step") &&
                         !undo.goToState(static_cast<std::uint64_t>(
                             args["step"].toString().getLargeIntValue())))
                    put(reply, "error", "This edit is no longer available.");
                ++*viewRevision;
            }
            juce::Array<Value> items;
            for (const auto& step : undo.history()) {
                auto item = object();
                put(item, "id", juce::String(static_cast<juce::int64>(step.id)));
                put(item, "name", step.description);
                put(item, "checkpoint", step.checkpoint);
                put(item, "current", step.current);
                put(item, "saved", step.saved);
                items.add(item);
            }
            put(reply, "entries", items);
        } else if (mode == "layouts") {
            auto base = paths::dataDir().getChildFile("Workspaces");
            juce::Array<Value> items;
            for (int i = 0; i < 3; ++i) {
                auto file = base.getChildFile("Ruin-" + juce::String(i + 1) + ".json");
                if (args.hasProperty("slot") && static_cast<int>(args["slot"]) == i &&
                    args["layout"].isObject()) {
                    if (file.existsAsFile() && !static_cast<bool>(args["replace"]))
                        put(reply, "error", "Layout already exists. Choose Replace to update it.");
                    else if (base.createDirectory().failed() ||
                             !replaceLayout(file, juce::JSON::toString(args["layout"])))
                        put(reply, "error", "Could not save this layout.");
                    else
                        put(reply, "saved", true);
                }
                auto layout = file.existsAsFile() && file.getSize() < 8192 ? juce::JSON::parse(file)
                                                                           : Value();
                items.add(layout.isObject() ? layout : Value());
            }
            put(reply, "entries", items);
        } else if (mode == "help") {
            if (auto* app = juce::JUCEApplication::getInstance())
                put(reply, "version", app->getApplicationVersion());
        }
        deliver(reply);
        refreshWorkspace();
    }
    void deliver(const juce::var& data) {
        if (surface && !failed && !busy)
            surface->post(data);
    }
    // Counts frames of receive() on the stack. Shared, because an action may delete this.
    std::shared_ptr<int> entered = std::make_shared<int>(0);
    struct Entered {
        std::shared_ptr<int> depth;
        explicit Entered(std::shared_ptr<int> count) : depth(std::move(count)) {
            ++*depth;
        }
        ~Entered() {
            --*depth;
        }
    };
    // The view an edit came from still holds when only the selection has changed since.
    bool shown(const juce::var& action) const {
        const auto seen =
            static_cast<remote::Revision>(static_cast<juce::int64>(action["revision"]));
        const auto content = service.contentChangedAt();
        return displayed && *displayed >= content && seen >= content &&
               seen <= service.currentRevision();
    }
    void receive(juce::var action, RuinFrame frame, bool ok) {
        if (failed)
            return;
        const Entered inside(entered);
        if (!ok)
            return fail();
        if (frame.width > 0)
            canvas.apply(frame, *this);
        pace.note(pace.render, frame.milliseconds);
        if (action.isObject())
            ruin_prompts::fault(action);
        if (!isVisible() || (floating && !floating->isVisible()))
            drag.cancel(service);
        if (!action.isObject() || !isVisible() || (floating && !floating->isVisible()))
            return;
        if (auto* stream = remote::LiveEdits::active;
            stream && action.hasProperty("editingTracks")) {
            stream->editing.erase(this);
            if (auto* ids = action["editingTracks"].getArray())
                for (const auto& id : *ids)
                    stream->editing[this].insert(static_cast<int>(id));
        }

        if (action.hasProperty("controls")) {
            accessibility.update(
                *this, action["controls"],
                [weak = juce::Component::SafePointer<RuinHost>(this)](juce::var event) {
                    juce::MessageManager::callAsync([weak, event] {
                        if (weak && weak->isShowing())
                            weak->deliver(event);
                    });
                });
            return;
        }
        if (action.hasProperty("consoleVisible")) {
            accessibilityDirty = true;
            consoleVisible = action["consoleVisible"];
            if (!consoleVisible)
                lastConsole.clear();
        }
        if (action.hasProperty("soundVisible")) {
            exploring = action["soundVisible"];
            loadsVisible = action["loadsVisible"];
            if (!exploring)
                analyzer.reset();
        }
        if (!floating && action.hasProperty("flowWatch")) {
            const auto& watch = action["flowWatch"];
            if (!flow && watch.isObject())
                flow = std::make_unique<ruin_flow::Reader>();
            if (flow)
                flow->watch(watch);
        }
        if (action.hasProperty("stoneWatch"))
            stoneWatch = action["stoneWatch"];
        if (action.hasProperty("riff"))
            riffs.set(action["riff"]);
        if (!floating && action["dock"].isObject()) {
            const auto file = dockFile();
            if (file.getParentDirectory().createDirectory().failed() ||
                !replaceLayout(file, juce::JSON::toString(action["dock"], true)))
                juce::Logger::writeToLog("[Ruin] Could not save the window layout");
        }
        if (action.hasProperty("sessionVisible"))
            sessionVisible = action["sessionVisible"];
        if (action.hasProperty("focus")) {
            setTitle(action["focus"].toString());
            if (auto* handler = getAccessibilityHandler())
                handler->notifyAccessibilityEvent(juce::AccessibilityEvent::titleChanged);
        }
        if (action.hasProperty("audition"))
            audition(action["audition"]);
        if (action.hasProperty("pointer")) {
            using Shape = juce::MouseCursor;
            const auto shape = action["pointer"].toString();
            setMouseCursor(shape == "sides"   ? Shape::LeftRightResizeCursor
        if (action.hasProperty("eqWatch"))
            eqReader.watch(action["eqWatch"]);
                           : shape == "rows"  ? Shape::UpDownResizeCursor
                           : shape == "hand"  ? Shape::PointingHandCursor
                           : shape == "cross" ? Shape::CrosshairCursor
                                              : Shape::NormalCursor);
        }
        const auto op = action["op"].toString();
        if (op.isEmpty())
            return;
        if (op == "workspace.notice") {
            if (!floating) {
                const auto& args = action["args"];
                ruin_prompts::respond(args["id"], args["choice"], args["checked"]);
                refreshWorkspace();
            }
            return;
        }
        if (op == "workspace.gesture" && action["args"]["cancel"]) {
            drag.cancel(service);
            return;
        }
        // A release that is about to be refused puts the dragged value back.
        if ((busy || !ruin_prompts::pending.empty()) && drag.commits(op, action["args"]))
            drag.cancel(service);
        if (!ruin_prompts::pending.empty())
            return;
        // An earlier action is inside a nested message loop. A second one would
        // change the model in the middle of the first.
        if (busy) {
            if (op != "workspace.gesture")
                ruin_prompts::toast("Still working. Try again in a moment.", 2000);
            return;
        }
        if (op == "workspace.gesture") {
            drag.move(service, engine.getMagdaApi().devices(), action["args"]);
            return;
        }
        if (drag.commits(op, action["args"])) {
            const auto seen =
                static_cast<remote::Revision>(static_cast<juce::int64>(action["revision"]));
            if (seen >= service.contentChangedAt() && drag.commit(service, op, action["args"])) {
                if (auto* live = remote::LiveEdits::active;
                    live && live->cooperative && live->visible() && live->localWrite)
                    live->localWrite(action["args"]);
                const auto knob = op == "devices.setParameter"
                                      ? ruin_gesture::Knob::target(action["args"])
                                      : std::nullopt;
                if (knob) {
                    auto answer = ruin_gesture::Knob::written(action["args"], *knob);
                    answer.devicePath = juce::var();
                    deliver(parameterReply(answer));
                }
                refreshWorkspace();
                return;
            }
            drag.cancel(service);
        }
        if (op == "workspace.monolith") {
        if (op == "workspace.knobs") {
            const auto seen =
                static_cast<remote::Revision>(static_cast<juce::int64>(action["revision"]));
            if (seen < service.contentChangedAt())
                drag.cancel(service);
            else
                for (auto& written : drag.knobs.commit(service, engine.getMagdaApi().devices(),
                                                       action["args"])) {
                    written.devicePath = juce::var();
                    deliver(parameterReply(written));
                }
            refreshWorkspace();
            return;
        }
            const auto& args = action["args"];
            const auto mode = args["mode"].toString();
            const bool changes = !args["inline"] || mode == "insert";
            if (changes && mode != "hide" && mode != "stop" &&
                (displayed != service.currentRevision() ||
                 displayed !=
                     static_cast<remote::Revision>(static_cast<juce::int64>(action["revision"])))) {
                ruin_prompts::toast("Project changed. Review the recorder and try again.", 3000);
                return;
            }
            return monolith(args);
        }
        if (op == "workspace.pattern") {
            if (action["args"]["field"] == "ir")
                stopPreview();
            bool ok = false;
            // The pattern guard holds the newest device rows. This view must show them.
            if (shownDevices == projection->devicesBuild && shown(action)) {
                juce::ScopedValueSetter<bool> guard(busy, true);
                ok = patterns->apply(action["args"]);
            }
            if (!ok)
                ruin_prompts::toast(
                    "Device changed or value unavailable. Check the current settings.", 3000);
            ++*viewRevision;
            refreshWorkspace();
            return;
        }
        if (op == "workspace.zones") {
            if (action["args"]["mode"] == "replace")
                stopPreview();
            bool ok = false;
            if (shown(action)) {
                juce::ScopedValueSetter<bool> guard(busy, true);
                ok = samplerMap.apply(action["args"]);
            }
            if (!ok)
                ruin_prompts::toast(
                    "Could not update this sample map. Check the file and current zones.", 3500);
            ++*viewRevision;
            refreshWorkspace();
            return;
        }
        if (op == "workspace.stones") {
            const auto& args = action["args"];
            const bool naming = args["mode"] == "label";
            juce::String error = "Project changed. Try again.";
            if (naming || shown(action)) {
                juce::ScopedValueSetter<bool> guard(busy, true);
                error = naming ? ruin_stones::label(args) : ruin_stones::arrange(args);
            }
            if (error.isNotEmpty())
                ruin_prompts::toast(error, 3500);
            // Names are kept beside the recording, so the project has no change to show for one.
            projection->stale = true;
            if (naming && libraryOpen)
                monolith(ruin_settings::object());
            ++*viewRevision;
            refreshWorkspace();
            return;
        }
        if (op == "workspace.pad") {
            stopPreview();
            juce::String error;
            {
                juce::ScopedValueSetter<bool> guard(busy, true);
                error = action["args"].hasProperty("pitch") ? ruin_pads::tune(action["args"])
                                                            : ruin_pads::setSample(action["args"]);
            }
            if (error.isNotEmpty())
                ruin_prompts::toast(error, 3500);
            ++*viewRevision;
            refreshWorkspace();
            return;
        }
        if (op == "workspace.curve") {
            auto result = message("reply");
            auto& out = *result.getDynamicObject();
            out.setProperty("op", op);
            const auto& args = action["args"];
            const auto path =
                remote::toChainNodePath(remote::devicePathFromJson(args["devicePath"]));
            bool ok = false;
            if (path && args["modId"].isInt() && shown(action)) {
                juce::ScopedValueSetter<bool> guard(busy, true);
                const auto mods = engine.getMagdaApi().devices().getDeviceMods(*path);
                if (auto* m = ruin_curve::source(mods, args["modId"])) {
                    if (args["mode"] == "open") {
                        out.setProperty("before", ruin_curve::encode(m->curvePoints));
                        out.setProperty("preset", static_cast<int>(m->curvePreset));
                        if (!m->curvePoints.empty())
                            out.setProperty("samples", ruin_curve::preview(m->curvePoints));
                        ok = true;
                    } else if (auto points = ruin_curve::decode(args["points"])) {
                        if (args["mode"] == "preview") {
                            out.setProperty("samples", ruin_curve::preview(*points));
                            ok = true;
                        } else if (args["mode"] == "apply") {
                            ok = ruin_curve::apply(*path, *m, args, std::move(*points));
                            if (ok)
                                ++*viewRevision;
                        }
                    }
                }
            }
            out.setProperty("mode", args["mode"]);
            if (!ok)
                out.setProperty("error", "Curve changed or invalid. Reopen the modulator.");
            deliver(result);
            return;
        }
        if (op == "workspace.wave" || op == "workspace.slip") {
            bool ok = false;
            if (shown(action)) {
                juce::ScopedValueSetter<bool> guard(busy, true);
                ok = op == "workspace.slip"
                         ? ruin_slip::apply(action["args"], engine.getMagdaApi().project().tempoMap())
                         : ruin_wave::edit(action["args"]);
            }
            if (!ok) {
                auto result = message("reply");
                result.getDynamicObject()->setProperty(
                    "error", op == "workspace.slip"
                                 ? "Cannot slip here. Check the source bounds and clip selection."
                                 : "This point cannot be edited here. Check the clip and source range.");
                deliver(result);
            }
            ++*viewRevision;
            refreshWorkspace();
            return;
        }
        if (op == "workspace.marker")
            return marker(action);
        if (op == "workspace.studio")
            return studio(action["args"]);
        if (op == "workspace.console")
            return console(action["args"]);
        if (op == "workspace.recent")
            return recent(action);
        if (op == "workspace.models") {
            const auto& args = action["args"];
            modelsVisible = args["mode"] != "close";
            modelDisplay.clear();
            if (modelsVisible) {
                if (*models && args["mode"] == "change")
                    (*models)->apply(args);
                showModels();
            }
            return;
        }
        if (op == "workspace.controllers") {
            juce::var result;
            {
                juce::ScopedValueSetter<bool> guard(busy, true);
                result = controllers.handle(action["args"]);
            }
            return deliver(result);
        }
        if (op == "workspace.providers")
            return providerAction(action["args"]);
        if (op == "workspace.clients")
            return clients(action["args"]);
        if (op == "workspace.plugins")
            return pluginAction(action["args"]);
        if (op == "workspace.parameters") {
            parameters(action["args"], shown(action));
            return;
        }
        if (op == "workspace.gain") {
            const auto& args = action["args"];
            const auto mode = args["mode"].toString();
            if (mode == "open" && args["track"].isInt()) {
                gainTrack = int(args["track"]);
                gainVisible = true;
            } else if (mode == "hide") {
                gainVisible = false;
            } else if (gainVisible) {
                gain->request(args, service.signalPathRevision(), shown(action));
            }
            gainShown.clear();
            sendGain();
            return;
        }
        if (op == "workspace.scan") {
            scanner->request(action["args"]);
            scanShown.clear();
            sendScan();
            return;
        }
        if (op == "workspace.agentProject")
            return agentProject(action);
        if (op == "workspace.media")
            return media(action["args"]);
        if (op == "workspace.live") {
            if (auto* stream = remote::LiveEdits::active)
                stream->control(action["args"]["command"].toString());
            refreshWorkspace();
            return;
        }
        if (op == "workspace.analysis") {
            if (analyzer)
                analyzer->reset();
            return;
        }
        if (op == "workspace.detach") {
            if (floating)
                floating->closeButtonPressed();
            else
                openPanel(action["args"]);
            return;
        }
        if (op == "workspace.layout") {
            auto& cfg = Config::getInstance();
            const auto& args = action["args"];
            if (args.hasProperty("left"))
                cfg.setLeftPanelWidth(juce::jlimit(210, 640, static_cast<int>(args["left"])));
            if (args.hasProperty("right"))
                cfg.setRightPanelWidth(juce::jlimit(238, 640, static_cast<int>(args["right"])));
            if (args.hasProperty("bottom"))
                cfg.setBottomPanelHeight(juce::jlimit(118, 720, static_cast<int>(args["bottom"])));
            if (args.hasProperty("headers"))
                cfg.setShowLeftPanel(args["headers"]);
            if (args.hasProperty("inspector"))
                cfg.setShowRightPanel(args["inspector"]);
            if (args.hasProperty("lower"))
                cfg.setShowBottomPanel(args["lower"]);
            cfg.save();
            ++*viewRevision;
            displayed.reset();
            refreshWorkspace();
            return;
        }
        if (op == "workspace.classic") {
            if (!recorder || !recorder->capturing())
                showWorkspace(false);
            return;
        }
        if (op == "workspace.themeFile") {
            chooseThemeFile(action["args"]);
            return;
        }
        if (op == "workspace.preferences") {
            juce::var reply;
            {
                juce::ScopedValueSetter<bool> guard(busy, true);
                reply = settings(action["args"]);
            }
            deliver(reply);
            if (action["args"].hasProperty("patch"))
                ++*viewRevision;
            refreshWorkspace();
            return;
        }
        if (op == "workspace.mix") {
            ruin_master::change(action["args"]);
            refreshWorkspace();
            return;
        }
        if (op == "workspace.key") {
            const auto args = action["args"];
            const auto scale = args["scale"].toString();
            if (scale.length() <= 32 &&
                scale.containsOnly("abcdefghijklmnopqrstuvwxyz_"))
                ProjectManager::getInstance().setKeyScale(
                    static_cast<int>(args["root"]), static_cast<int>(args["quality"]), scale,
                    static_cast<bool>(args["lock"]));
            invalidate();
            refreshWorkspace();
            return;
        }
        if (op == "workspace.points") {
            if (!shown(action) || !ruin_automation::write(action["args"]))
                ruin_prompts::toast("The automation changed first. Try the edit again.", 3000);
            invalidate();
            refreshWorkspace();
            return;
        }
        if (op == "workspace.automate") {
            const auto* timeline = TimelineController::getCurrent();
            const auto* state = timeline ? &timeline->getState() : nullptr;
            const auto error = ruin_automation::automate(
                action["args"], state ? state->playhead.getCurrentPositionBeats() : 0.0,
                state ? state->tempo.beatsPerBar() : 4.0);
            if (error.isNotEmpty())
                ruin_prompts::toast(error, 3500);
            ++*viewRevision;
            invalidate();
            refreshWorkspace();
            return;
        }
        if (op == "workspace.range") {
            if (shown(action)) {
                ++*viewRevision;
                window.selectWorkspaceRange({{static_cast<double>(action["args"]["start"])},
                                             {static_cast<double>(action["args"]["end"])}});
            }
            invalidate();
            refreshWorkspace();
            return;
        }
        if (op == "workspace.form" || op == "workspace.submit") {
            juce::var response;
            {
                juce::ScopedValueSetter<bool> guard(busy, true);
                const bool settings = action["args"]["form"].toString() == "settings";
                // Classic and imported projects can change metadata outside the edit revision.
                const bool staleSettings =
                    settings && op == "workspace.submit" &&
                    settingsAtOpen !=
                        juce::JSON::toString(
                            ruin_project::settings(
                                ProjectManager::getInstance().getCurrentProjectInfo()),
                            true);
                if (staleSettings || displayed != service.currentRevision() ||
                    displayed != static_cast<remote::Revision>(
                                     static_cast<juce::int64>(action["revision"]))) {
                    response = message("formResult");
                    response.getDynamicObject()->setProperty("error",
                                                             "Project changed. Reopen the panel.");
                } else {
                    response = window.projectForm(action["args"], op == "workspace.submit");
                    if (settings && op == "workspace.form")
                        settingsAtOpen = juce::JSON::toString(response["values"], true);
                }
            }
            deliver(response);
            if (op == "workspace.submit")
                ++*viewRevision;
            refreshWorkspace();
            return;
        }
        if (op == "workspace.routing") {
            namespace h = remote::handlers;
            auto& api = engine.getMagdaApi();
            auto reply = message("routing");
            auto& body = *reply.getDynamicObject();
            body.setProperty("endpoints", h::routingListEndpoints(api, {}, {}).value);
            body.setProperty("current", h::routingGet(api, action["args"], {}).value);
            body.setProperty("sends", h::sendsList(api, action["args"], {}).value);
            deliver(reply);
            return;
        }
        if (op == "workspace.menu") {
            auto* model = MenuManager::getInstance().getMenuBarModel();
            auto names = model->getMenuBarNames();
            auto reply = message("menu");
            commands.clear();
            juce::var entries(juce::Array<juce::var>{});
            for (int i = 0; i < names.size(); ++i)
                appendMenu(entries, model->getMenuForIndex(i, names[i]), i, names[i]);
            reply.getDynamicObject()->setProperty("entries", entries);
            deliver(reply);
            return;
        }
        if (op == "workspace.invoke") {
            const int i = action["args"]["index"];
            if (i >= 0 && i < static_cast<int>(commands.size()) &&
                displayed == service.currentRevision()) {
                auto fn = commands[static_cast<size_t>(i)];
                commands.clear();
                ++*viewRevision;
                fn();
            }
            return;
        }
        if (op == "workspace.reload") {
            auto& pm = ProjectManager::getInstance();
            const auto& watch = ruin_song::disk;
            if (!floating && watch.changed() && watch.seen.bytes >= 0 &&
                watch.generation == static_cast<int>(action["args"]["generation"]) &&
                watch.file == pm.getCurrentProjectFile() && !pm.isDirty() &&
                service.currentRevision() ==
                    static_cast<remote::Revision>(static_cast<juce::int64>(action["revision"])) &&
                ProjectFileStamp::read(watch.file) == watch.seen) {
                const auto file = watch.file;
                window.openProjectFile(file);
            } else {
                ruin_prompts::toast("The song changed again. Check your edits before reloading.",
                                    3500);
            }
            return;
        }
        if (op == "workspace.scope") {
            const auto scope =
                ruin_song::current.snapshot(ProjectManager::getInstance().getCurrentProjectFile());
            if (scope.isObject())
                ruin_prompts::post(scope["title"].toString(), scope["detail"].toString(), "Close");
            return;
        }
        if (op == "workspace.ost")
            return SamuraiPanel::show();
        if (op == "workspace.copy") {
            juce::SystemClipboard::copyTextToClipboard(action["args"]["text"].toString());
            return;
        }
        if (op == "workspace.paste") {
            auto pasted = message("paste");
            pasted.getDynamicObject()->setProperty(
                "text", juce::SystemClipboard::getTextFromClipboard().substring(
                            0, static_cast<bool>(action["args"]["long"]) ? 65536 : 256));
            deliver(pasted);
            return;
        }
        if (op == "workspace.command") {
            window.getCommandManager().invokeDirectly(static_cast<int>(action["args"]["id"]), true);
            return;
        }
        // Do not reenter the model during a nested native dialog or plug-in load.
        auto reply = message("reply");
        {
            juce::ScopedValueSetter<bool> guard(busy, true);
            remote::RequestContext ctx;
            ctx.clientId = "local-workspace";
            ctx.clientName = "MAGDA";
            ctx.transport = "desktop";
            ctx.scopes = remote::allScopes();
            ctx.expectedRevision =
                static_cast<remote::Revision>(static_cast<juce::int64>(action["revision"]));
            if (op == "clips.loadSample" || op == "devices.addSampler")
                stopPreview();
            auto response = service.dispatchSync(op, action["args"], ctx);
            if (response.ok && op == "tracks.create") {
                // Follow the track the person just created, even if a clip was
                // previously selected. Keep selection out of the undo history.
                auto selection = ruin_settings::object();
                for (auto field : {"clipId", "automationLaneId", "automationClipId", "noteClipId"})
                    ruin_settings::put(selection, field, juce::var{});
                for (auto field : {"clipIds", "noteIndices"})
                    ruin_settings::put(selection, field, juce::var(juce::Array<juce::var>{}));
                ruin_settings::put(selection, "trackId", response.result["id"]);
                ctx.expectedRevision = service.currentRevision();
                const auto selected = service.dispatchSync("selection.set", selection, ctx);
                if (selected.ok)
                    ++*viewRevision;
            }
            if (response.ok && op.startsWith("session."))
                ++*viewRevision;
            reply.getDynamicObject()->setProperty("op", op);
            if (!response.ok)
                reply.getDynamicObject()->setProperty("error", response.error.message);
        if (op == "workspace.steps") {
            stopPreview();
            auto reply = message("reply");
            ruin_settings::put(reply, "op", op);
            {
                juce::ScopedValueSetter<bool> guard(busy, true);
                remote::RequestContext ctx;
                ctx.clientId = "local-workspace";
                ctx.clientName = "MAGDA";
                ctx.transport = "desktop";
                ctx.scopes = remote::allScopes();
                ctx.expectedRevision =
                    static_cast<remote::Revision>(static_cast<juce::int64>(action["revision"]));
                juce::Array<juce::var> results;
                const auto error = ruin_steps::run(service, action["args"], ctx, results);
                if (error.isNotEmpty())
                    ruin_settings::put(reply, "error", error);
                else if (action["args"]["steps"][0]["method"] == "tracks.create")
                    ruin_settings::put(reply, "made", results[0]["id"]);
                ++*viewRevision;
            }
            deliver(reply);
            refreshWorkspace();
            return;
        }
            else if (op.startsWith("chordTrack.") || op == "trackPresets.list" ||
                     op == "grooves.list" || op == "tracks.createFromPreset" ||
                     op == "tracks.applyPreset") {
                auto& out = *reply.getDynamicObject();
                out.setProperty("value", response.result);
                if (op == "chordTrack.get") {
                    juce::Array<juce::var> qualities;
                    for (int i = 0; i <= static_cast<int>(music::ChordQuality::MinorAdd4); ++i)
                        qualities.add(music::ChordUtils::qualityToString(
                            static_cast<music::ChordQuality>(i)));
                    out.setProperty("qualities", qualities);
                }
            } else if (op.startsWith("mods.") || op.startsWith("macros.")) {
                const auto list = op.startsWith("mods.") ? "mods.list" : "macros.list";
                auto& out = *reply.getDynamicObject();
                out.setProperty("devicePath", action["args"]["devicePath"]);
                out.setProperty("value", response.result);
                out.setProperty("modelRevision",
                                static_cast<juce::int64>(service.currentRevision()));
                if (op == list) {
                    out.setProperty("sources", response.result);
                } else {
                    auto query = ruin_settings::object();
                    ruin_settings::put(query, "devicePath", action["args"]["devicePath"]);
                    ctx.expectedRevision = service.currentRevision();
                    const auto refreshed = service.dispatchSync(list, query, ctx);
                    if (refreshed.ok)
                        out.setProperty("sources", refreshed.result);
                    else
                        out.setProperty("error", refreshed.error.message);
                }
            } else if (op == "devices.addSampler" || op == "devices.add" ||
                       op == "devicePresets.list" || op == "sidechains.get" ||
                       op == "sidechains.set" || op == "pads.list" || op == "devices.replace" ||
                       op == "devices.applyPreset" || op == "devices.setParameter" ||
                       op == "devices.listParameters" || op == "devices.catalog" ||
                       op == "devices.openEditor" ||
                       op == "clips.loadSample" || op == "clips.createMidi" ||
                       op == "clips.addMidiEvents" || op == "tracks.create" ||
                       op == "clips.duplicate")
                reply.getDynamicObject()->setProperty("value", response.result);
            // Keep local editor pictures out of the public catalogue. Only resolve
            // the paths here. Ruin loads visible cards on its thumbnail worker.
            if (response.ok && op == "devices.catalog") {
                if (const auto* entries = response.result.getArray()) {
                    juce::Array<juce::var> files;
                    files.ensureStorageAllocated(entries->size());
                    for (const auto& entry : *entries)
                        files.add(plugin_thumbs::fileFor(entry["name"].toString()).getFullPathName());
                    reply.getDynamicObject()->setProperty("galleryFiles", juce::var(std::move(files)));
                }
            }
            if (response.ok && (op == "devices.addSampler" || op == "devices.add" ||
                                op == "devices.replace" || op == "devices.applyPreset")) {
                auto query = ruin_settings::object();
                ruin_settings::put(query, "devicePath",
                                   op == "devices.applyPreset" ? action["args"]["devicePath"]
                                                               : response.result["devicePath"]);
                ruin_settings::put(query, "assignedOnly", true);
                ctx.expectedRevision = service.currentRevision();
                const auto parameters = service.dispatchSync("devices.listParameters", query, ctx);
                if (parameters.ok)
                    reply.getDynamicObject()->setProperty("parameters", parameters.result);
            }
        }
        deliver(reply);
        refreshWorkspace();
    }

    // Reuse decoded source peaks. Ruin decides how and where to draw them.
    juce::SharedResourcePointer<ruin_samples::Cache> samples;
    void addPeaks(juce::var& clip) {
        if (clip["audio"].isObject())
            ruin_wave::append(clip);
        const auto audio = clip["audio"];
        const auto path = audio["source"]["path"].toString();
        if (path.isEmpty())
            return;
        auto* thumb = AudioThumbnailManager::getInstance().getThumbnail(path);
        const double start = audio["sourceStartSeconds"];
        const double length = audio["sourceLengthSeconds"];
        if (!thumb || !std::isfinite(start) || !std::isfinite(length) || length <= 0)
            return;
        if (!thumb->isFullyLoaded()) {
            projection->pendingPeaks = true;
            projection->peaks.forget(path, start, length);
            return;
        }
        clip.getDynamicObject()->setProperty("peaks",
                                             projection->peaks.read(path, start, length, *thumb));
    }
    const juce::String& pictureFor(const juce::String& name) {
        auto& known = projection->pictures;
        auto found = known.find(name);
        if (found == known.end()) {
            const auto file = plugin_thumbs::fileFor(name);
            found = known
                        .emplace(name, file.existsAsFile() ? file.getFullPathName() : juce::String())
                        .first;
        }
        return found->second;
    }
    // A picture was taken. Look again for the ones that were missing.
    void changeListenerCallback(juce::ChangeBroadcaster*) override {
        if (std::erase_if(projection->pictures,
                          [](const auto& item) { return item.second.isEmpty(); }) > 0)
            projection->devicesDue = true;
    }
    // Every view shares one projection of a revision. A section is rebuilt only when
    // one of its topics moved, or when something changed that no topic reports.
    void rebuild(remote::Revision rev, const remote::RequestContext& context) {
        using Topic = remote::Topic;
        namespace h = remote::handlers;
        auto& shared = *projection;
        auto& api = engine.getMagdaApi();
        // Topics reach listeners up to 33 ms after a bump. Ask now rather than rebuild all.
        if (rev != shared.revision && !shared.topics.settled(rev))
            service.changes().flush();
        const bool all = shared.needsAll(rev, *viewRevision, songFocus);
        juce::NamedValueSet base;
        base.set("revision", static_cast<juce::int64>(rev));
        auto project = h::projectGet(api, {}, context).value;
        const auto& info = ProjectManager::getInstance().getCurrentProjectInfo();
        ruin_settings::put(project, "keyScale", info.keyScale);
        ruin_settings::put(project, "keyLock", info.keyLock);
        base.set("project", project);
        base.set("ost", ruin_song::current.snapshot(
                            ProjectManager::getInstance().getCurrentProjectFile()));
        const auto selection = window.exportTimeSelection();
        auto& config = Config::getInstance();
        base.set("preferences", ruin_settings::preferences(config));
        base.set("appearance", appearance());
        base.set("leftWidth", config.getLeftPanelWidth());
        base.set("rightWidth", config.getRightPanelWidth());
        base.set("lowerHeight", config.getBottomPanelHeight());
        base.set("rangeStart", selection.start.value);
        base.set("rangeEnd", selection.end.value);
        auto trackRows = h::tracksList(api, {}, context).value;
        if (auto* list = trackRows.getArray())
            for (auto& row : *list)
                if (auto* track = TrackManager::getInstance().getTrack(int(row["id"]))) {
                    ruin_settings::put(row, "flowOutput", track->audioOutputDevice);
                    if (track->multiOutLink)
                        ruin_settings::put(row, "sourceTrack", track->multiOutLink->sourceTrackId);
                    juce::Array<juce::var> sends;
                    for (const auto& send : track->sends)
                        if (send.enabled && send.destTrackId != INVALID_TRACK_ID) {
                            auto item = ruin_settings::object();
                            ruin_settings::put(item, "target", send.destTrackId);
                            ruin_settings::put(item, "gain", send.level);
                            ruin_settings::put(item, "pre", send.preFader);
                            sends.add(item);
                        }
                    ruin_settings::put(row, "flowSends", sends);
                }
        base.set("tracks", trackRows);
        base.set("selection", h::selectionGet(api, {}, context).value);
        base.set("markers", markers());
        shared.base = std::move(base);
        if (all || shared.clipsDue ||
            shared.topics.moved({Topic::Project, Topic::Tracks, Topic::Clips, Topic::Transport,
                                 Topic::Session},
                                shared.clipsAt)) {
            shared.clipsAt = shared.topics.stamp(rev);
            shared.pendingPeaks = false;
            shared.peaksAt = juce::Time::getMillisecondCounterHiRes();
            const auto* tempo = api.project().tempoMap();
            shared.clips.begin();
            for (const auto& track : api.tracks().getTracks())
                for (const auto id : api.clips().getClipsOnTrack(track.id))
                    if (const auto* clip = api.clips().getClip(id)) {
                        auto& row = shared.clips.append(*clip, tempo);
                        if (row.version == 0)
                            addPeaks(row.full);
                    }
            shared.clips.finish();
            shared.peaks.sweep();
        }
        if (all || shared.devicesDue ||
            shared.topics.moved({Topic::Project, Topic::Tracks, Topic::Devices},
                                shared.devicesAt)) {
            shared.devicesAt = shared.topics.stamp(rev);
            const auto graph = h::devicesList(api, {}, context).value;
            ruin_sampler::Map::flag(graph["devices"]);
            patterns->annotate(graph["devices"]);
            shared.samplesAt = samples->version();
            ruin_pads::annotate(*samples, graph["devices"], graph["pads"]);
            if (const auto* devices = graph["devices"].getArray())
                for (auto device : *devices)
                    if (device["format"].toString() != "internal")
                        if (const auto& picture = pictureFor(device["name"].toString());
                            picture.isNotEmpty())
                            ruin_settings::put(device, "picture", picture);
            shared.graph = graph;
            shared.devicesBuild = shared.build + 1;
        }
        if (all || shared.topics.moved({Topic::Project, Topic::Tracks, Topic::Devices,
                                        Topic::Automation, Topic::Transport},
                                       shared.automationAt)) {
            shared.automationAt = shared.topics.stamp(rev);
            const auto lanes = h::automationListLanes(api, {}, context).value;
            const auto clips = h::automationListClips(api, {}, context).value;
            ruin_automation::annotate(lanes, clips);
            shared.lanes = lanes;
            shared.automationClips = clips;
        }
        shared.commit(rev, *viewRevision, songFocus);
    }
    juce::String lastNotice;
    bool showNotice() {
        if (floating)
            return !ruin_prompts::pending.empty();
        if (ruin_prompts::pending.empty() && lastNotice.isEmpty())
            return false;
        const bool active = !ruin_prompts::pending.empty();
        if (active && !isCurrentlyModal(false))
            enterModalState(true);
        if (!active && isCurrentlyModal(false))
            exitModalState(0);
        auto data = ruin_prompts::snapshot();
        auto value = active ? juce::JSON::toString(data, true) : juce::String();
        if (lastNotice != value) {
            lastNotice = value;
            deliver(data);
        }
        return active;
    }
    RuinFrameClock frameClock{*this, [this] { refreshWorkspace(); }};
    // The master channel sits outside the track list and the remote API.
    juce::var masterState() const {
        const auto& master = TrackManager::getInstance().getMasterChannel();
        auto& history = UndoManager::getInstance();
        auto out = ruin_settings::object();
        ruin_settings::put(out, "volume", master.volume);
        ruin_settings::put(out, "pan", master.pan);
        ruin_settings::put(out, "muted", master.muted);
        ruin_settings::put(out, "click", engine.isMetronomeEnabled());
        ruin_settings::put(out, "undo", history.canUndo());
        ruin_settings::put(out, "redo", history.canRedo());
        return out;
    }
    double nextPulse = 0.0;
    daw::engine_host::DesktopLoad loadState;
    juce::String lastLoadDetail;
    int lastLoadDone = -1, lastLoadTotal = -1, lastLoadSeconds = -1;
    void reportLoading(double now) {
        const bool visible = loadState.visible(now);
        const bool opening = visible && loadState.reading;
        const auto detail = opening ? loadState.project : loadState.device;
        const auto done = visible ? (opening ? 0 : loadState.done) : -1;
        const auto total = opening ? 0 : loadState.total;
        const int seconds = static_cast<int>((now - loadState.started) / 1000.);
        if (done == lastLoadDone &&
            (!visible ||
             (total == lastLoadTotal && detail == lastLoadDetail && seconds == lastLoadSeconds)))
            return;
        lastLoadDetail = detail;
        lastLoadDone = done;
        lastLoadTotal = total;
        lastLoadSeconds = seconds;
        auto event = message("loading");
        ruin_settings::put(event, "visible", visible);
        if (visible) {
            ruin_settings::put(event, "detail", detail);
            ruin_settings::put(event, "done", done);
            ruin_settings::put(event, "total", total);
            ruin_settings::put(event, "failed", opening ? 0 : loadState.failed);
            ruin_settings::put(event, "seconds", seconds);
        }
        deliver(event);
    }
    // Frames that took longer than two refreshes, and where the time went.
    struct Pace {
        double host = 0, render = 0, paint = 0, since = 0;
        int slow = 0;
        void note(double& worst, double spent) {
            worst = juce::jmax(worst, spent);
            slow += spent > 33.0;
        }
        void report(double now) {
            if (now - since < 10000.0)
                return;
            if (slow > 0)
                juce::Logger::writeToLog(
                    "[Ruin] " + juce::String(slow) + " slow frames in 10 s. Worst: host " +
                    juce::String(host, 1) + " ms, render " + juce::String(render, 1) +
                    " ms, paint " + juce::String(paint, 1) + " ms");
            *this = {};
            since = now;
        }
    } pace;
    void refreshWorkspace() {
        const auto began = juce::Time::getMillisecondCounterHiRes();
        sendFrame();
        const auto now = juce::Time::getMillisecondCounterHiRes();
        pace.note(pace.host, now - began);
        pace.report(now);
    }
    void sendFrame() {
        // A minimised window is visible but not showing. Nobody sees its frames.
        const bool hidden = floating ? !floating->isShowing() : !isShowing();
        if (busy || failed || hidden) {
            if (floating && !floating->isVisible())
                analyzer.reset();
            if (!floating && !failed && isVisible() && window.isMinimised()) {
                raiseForNotice();
                // Playback can start from a controller or an agent while nobody looks.
                if (agentPreview.isNotEmpty() && (engine.isPlaying() || engine.isRecording()))
                    stopPreview();
            }
            return;
        }
        // Input, playback and visualizers run at display cadence. Keep slow
        // polls, hover timeouts and history on the original 24 Hz clock.
        const auto now = juce::Time::getMillisecondCounterHiRes();
        const bool pulse = now >= nextPulse;
        if (pulse)
            nextPulse = juce::jmax(nextPulse + 1000.0 / 24.0, now + 1.0);
        if (pulse && ++accessibilityTick >= 4) {
            accessibilityTick = 0;
            if (!ruin_access::listening()) {
                accessibility.clear();
                accessibilityDirty = true;
            } else if (accessibilityDirty) {
                accessibilityDirty = false;
                deliver(message("accessibility"));
            }
        }
        if (showNotice() || deciding || !surface || !surface->canSample())
            return;
        if (!floating)
            reportLoading(now);
        const auto text =
            ruin_prompts::toastUntil == 0. ||
                    juce::Time::getMillisecondCounterHiRes() < ruin_prompts::toastUntil
                ? ruin_prompts::toastText
                : juce::String();
        if (lastToast != text) {
            lastToast = text;
            auto msg = message("toast");
            ruin_settings::put(msg, "text", text);
            deliver(msg);
        }
        if (!floating && ruin_prompts::reviewClient.isNotEmpty()) {
            auto args = ruin_settings::object();
            ruin_settings::put(args, "name", std::exchange(ruin_prompts::reviewClient, {}));
            clients(args);
        }
        if (flow && pulse && ++flowTick >= 3) {
            flowTick = 0;
            if (auto data = flow->poll(); data.isObject())
                deliver(data);
        }
        // Undo and redo move a dragged parameter without a revision, so its panel hears it here.
        if (pulse)
            drag.follow([this](const auto& moved) { deliver(parameterReply(moved)); });
        // Carried on the frame below, so the page paints once for both.
        juce::var sound, spectra;
        if (exploring) {
            if (!analyzer)
                analyzer = std::make_unique<ruin_analysis::Reader>();
            const bool loads = loadsVisible && pulse && ++loadTick >= 12;
            sound = analyzer->read(engine, loads);
            if (loads) {
                loadTick = 0;
                ruin_settings::put(sound, "health", diagnostics->health());
            }
            if (pulse && ++spectraTick >= 2) {
                spectraTick = 0;
                spectra = analyzer->tracks();
            }
        }
        if (pulse && ++scanPoll >= 6) {
            scanPoll = 0;
            sendScan();
            sendGain();
            sendPlugins();
        }
        if (pulse && modelsVisible && ++modelTick >= 10) {
            modelTick = 0;
            showModels();
        }
        if (pulse && recorder && recorderPolling && ++recorderTick >= 5) {
            recorderTick = 0;
            auto args = ruin_settings::object();
            ruin_settings::put(args, "mode", "poll");
            monolith(args);
        }
        if (pulse && consoleVisible && ++consoleTick >= 5) {
            consoleTick = 0;
            console({});
        }
        if (agentPreview.isNotEmpty() &&
            (engine.isPlaying() || engine.isRecording() ||
             previewSession != ProjectManager::getInstance().getCurrentProjectFile() ||
             (preview && !preview->transport.isPlaying())))
            stopPreview();
        if (auditioning && preview && !preview->transport.isPlaying()) {
            stopPreview();
            deliver(message("recentStatus"));
        }
        namespace h = remote::handlers;
        auto& api = engine.getMagdaApi();
        auto rev = service.currentRevision();
        songFocus = ruin_song::current.focus;
        if (pulse)
            projection->retryPeaks(now);
        if (pulse && projection->samplesAt != samples->version())
            projection->devicesDue = true;
        // Another view may already have built this revision. Then this one only takes it.
        if (!projection->current(rev, *viewRevision, songFocus) || shownBuild != projection->build)
            displayed.reset();
        const bool snapshot = displayed != rev;
        if (pulse)
            sampleDisk();
        auto frame = message(snapshot ? "snapshot" : "tick");
        ruin_settings::put(frame, "uiPulse", pulse);
        if (ruin_isolation::read && (pulse || snapshot)) {
            const auto isolation = ruin_isolation::rows(projection->graph["devices"]);
            const auto text = juce::JSON::toString(isolation, true);
            if (snapshot || text != isolationShown)
                ruin_settings::put(frame, "isolation", isolation);
            isolationShown = text;
        }
        if (sound.isObject())
            ruin_settings::put(frame, "sound", sound);
        if (spectra.isObject())
            ruin_settings::put(frame, "spectra", spectra);
        if (agentPreview.isNotEmpty()) {
            ruin_settings::put(frame, "agentPreview", agentPreview);
            if (preview) {
                ruin_settings::put(frame, "agentPosition", static_cast<int>(preview->transport.getCurrentPosition()));
                ruin_settings::put(frame, "agentLength", static_cast<int>(preview->transport.getLengthInSeconds()));
            }
        }
        const auto& watch = ruin_song::disk;
        if (watch.changed() &&
            watch.file == ProjectManager::getInstance().getCurrentProjectFile()) {
            auto changed = ruin_settings::object();
            ruin_settings::put(changed, "generation", watch.generation);
            ruin_settings::put(changed, "reload",
                               !floating && watch.seen.bytes >= 0 &&
                                   !ProjectManager::getInstance().isDirty());
            ruin_settings::put(changed, "removed", watch.seen.bytes < 0);
            frame.getDynamicObject()->setProperty("external", changed);
        }
        auto& obj = *frame.getDynamicObject();
        remote::RequestContext context;
        context.diagnostics = diagnostics.get();
        if (auto* stream = remote::LiveEdits::active) {
            obj.setProperty("agentCommits", static_cast<juce::int64>(stream->commits));
            if (stream->visible()) {
                auto live = ruin_settings::object();
                ruin_settings::put(live, "mode", static_cast<int>(stream->mode));
                ruin_settings::put(live, "activity", stream->activity);
                ruin_settings::put(live, "client", stream->client);
                ruin_settings::put(live, "operation", stream->operation);
                ruin_settings::put(live, "refused", stream->refused);
                auto ids = [](const auto& values) {
                    juce::Array<juce::var> items;
                    for (int id : values)
                        items.add(id);
                    return juce::var(items);
        if (const auto heard = eqReader.read(engine); heard.isObject())
            ruin_settings::put(frame, "eq", heard);
                };
                ruin_settings::put(live, "tracks", ids(stream->targetTracks));
                ruin_settings::put(live, "clips", ids(stream->targetClips));
                if (stream->highlight)
                    ruin_settings::put(live, "track", *stream->highlight);
                obj.setProperty("live", live);
            }
        }
        auto transport = h::transportGet(api, {}, context).value;
        if (const auto* tempo = api.project().tempoMap())
            ruin_settings::put(transport, "seconds",
                               tempo->beatToTime(static_cast<double>(transport["positionBeats"])));
        obj.setProperty("transport", transport);
        obj.setProperty("mix", masterState());
        if (stoneWatch.isObject())
            obj.setProperty("stone", ruin_sampler::position(stoneWatch));
        riffs.refresh();
        obj.setProperty("meters", h::metersRead(api, {}, context).value);
        if (snapshot || (pulse && sessionVisible && ++sessionTick >= 5)) {
            sessionTick = 0;
            obj.setProperty("session", h::sessionGet(api, {}, context).value);
            obj.setProperty("capture", h::sessionRecordingCapabilities(api, {}, context).value);
            juce::Array<juce::var> jobs;
            for (const auto& job : service.jobs().list("local-workspace", remote::allScopes())) {
                if (!remote::isTerminal(job.state) && (job.kind == "session.slotRecording" ||
                                                       job.kind == "session.performanceCapture")) {
                    auto v = ruin_settings::object();
                    ruin_settings::put(v, "id", job.id);
                    ruin_settings::put(v, "kind", job.kind);
                    jobs.add(v);
                }
            }
            obj.setProperty("recordings", jobs);
        }
        if (snapshot) {
            if (!projection->current(rev, *viewRevision, songFocus))
                rebuild(rev, context);
            for (const auto& item : projection->base)
                obj.setProperty(item.name, item.value);
            const auto* tempo = api.project().tempoMap();
            obj.setProperty("clips", clipView.choose(projection->clips, [&](ClipId id) {
                const auto* clip = api.clips().getClip(id);
                return clip ? RuinClips::whole(*clip, tempo) : juce::var();
            }));
            const auto& graph = projection->graph;
            obj.setProperty("devices", samplerMap.overlay(graph["devices"]));
            for (auto key : {"racks", "chains", "pads"})
                obj.setProperty(key, graph[key]);
            obj.setProperty("lanes", projection->lanes);
            obj.setProperty("automationClips", projection->automationClips);
            const auto& reveal = automationReveal();
            auto shown = ruin_settings::object();
            ruin_settings::put(shown, "lane", reveal.lane);
            ruin_settings::put(shown, "beat", reveal.beat);
            ruin_settings::put(shown, "count", reveal.count);
            obj.setProperty("automationShown", shown);
            displayed = rev;
            shownBuild = projection->build;
            shownDevices = projection->devicesBuild;
        }
        deliver(frame);
    }
    void componentMovedOrResized(juce::Component&, bool, bool) override {
        setBounds(previous.getBounds());
    }
    void showWorkspace(bool show) {
        if (floating) {
            floating->closeButtonPressed();
            return;
        }
        if (!show && recorder)
            recorder->detachDesktop();
        if (!show)
            for (auto& p : panels)
                if (p.second)
                    p.second->setVisible(false);
        if (show && (!surface || failed))
            return;
        window.setMenuBar(show ? nullptr : MenuManager::getInstance().getMenuBarModel());
        if (!show)
            ruin_prompts::declineReviews();
        if (auto* stream = remote::LiveEdits::active) {
            stream->cooperative = show;
            if (!show)
                stream->editing.clear();
        }
        ruin_prompts::enabled = show;
        previous.setVisible(!show);
        previous.resized();
        setVisible(show);
        if (show) {
            invalidate();
            setBounds(previous.getBounds());
            toFront(true);
            grabKeyboardFocus();
            refreshWorkspace();
            if (!failed)
                frameClock.start();
        } else {
            frameClock.stop();
            if (previous.isShowing())
                previous.grabKeyboardFocus();
        }
    }
    bool keyPressed(const juce::KeyPress& key, juce::Component*) override {
        if (key != juce::KeyPress::F4Key || failed)
            return false;
        if (ruin_prompts::pending.empty() && !(recorder && recorder->capturing()))
            showWorkspace(!isVisible());
        return true;
    }
    bool keyPressed(const juce::KeyPress& key) override {
        using K = juce::KeyPress;
        if (key == K::F4Key)
            return keyPressed(key, this);
        autosaveActivity.noteInput(juce::Time::currentTimeMillis());
        auto msg = message("key");
        auto& obj = *msg.getDynamicObject();
        obj.setProperty("key", K(key.getKeyCode()).getTextDescription());
        obj.setProperty("binding", key.getTextDescription());
        if (!defaults) {
            defaults = std::make_unique<juce::KeyPressMappingSet>(window.getCommandManager());
            defaults->resetToDefaultMappings();
        }
        obj.setProperty("defaultCommand", defaults->findCommandForKeyPress(key));
        obj.setProperty("command",
                        window.getCommandManager().getKeyMappings()->findCommandForKeyPress(key));
        obj.setProperty("ctrl", key.getModifiers().isCommandDown());
        obj.setProperty("shift", key.getModifiers().isShiftDown());
        obj.setProperty("alt", key.getModifiers().isAltDown());
        obj.setProperty("text", juce::String::charToString(key.getTextCharacter()));
        deliver(msg);
        return true;
    }
    void pointer(const char* kind, const juce::MouseEvent& e, float dx = 0, float dy = 0) {
        if (std::string_view(kind) != "move" && std::string_view(kind) != "leave")
            autosaveActivity.noteInput(juce::Time::currentTimeMillis());
        auto msg = message(kind);
        auto& obj = *msg.getDynamicObject();
        obj.setProperty("x", e.x);
        obj.setProperty("y", e.y);
        obj.setProperty("dx", dx);
        obj.setProperty("dy", dy);
        obj.setProperty("shift", e.mods.isShiftDown());
        obj.setProperty("ctrl", e.mods.isCommandDown());
        obj.setProperty("alt", e.mods.isAltDown());
        obj.setProperty("right", e.mods.isRightButtonDown());
        obj.setProperty("count", e.getNumberOfClicks());
        deliver(msg);
    }
    bool isInterestedInFileDrag(const juce::StringArray& files) override {
        return std::ranges::any_of(files, [](const juce::String& path) {
            const juce::File file(path);
            return ruin_media::isAudio(file) || file.isDirectory();
        });
    }
    void outside(const char* kind, const juce::StringArray& files, int x, int y) {
        auto msg = message(kind);
        juce::Array<juce::var> paths;
        for (const auto& path : files)
            paths.add(path);
        ruin_settings::put(msg, "x", x);
        ruin_settings::put(msg, "y", y);
        ruin_settings::put(msg, "paths", paths);
        // A sampler map or an impulse response takes one file.
        for (const auto& path : files)
            if (ruin_media::isAudio(juce::File(path))) {
                ruin_settings::put(msg, "path", path);
                break;
            }
        deliver(msg);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        grabKeyboardFocus();
        pointer("down", e);
    }
    void mouseMove(const juce::MouseEvent& e) override {
        pointer("move", e);
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        pointer("drag", e);
    }
    void mouseUp(const juce::MouseEvent& e) override {
        pointer("up", e);
    }
    void mouseExit(const juce::MouseEvent& e) override {
        pointer("leave", e);
    }
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override {
        pointer("wheel", e, w.deltaX, w.deltaY);
    }
    void focusLost(FocusChangeType) override {
        deliver(message("blur"));
    }
    void resized() override {
        if (busy) {
            juce::MessageManager::callAsync([self = SafePointer<RuinHost>(this)] {
                if (self && !self->busy)
                    self->resized();
            });
            return;
        }
        auto msg = message("size");
        msg.getDynamicObject()->setProperty("width", getWidth());
        msg.getDynamicObject()->setProperty("height", getHeight());
        sentScale = displayScale();
        msg.getDynamicObject()->setProperty("scale", sentScale);
        deliver(msg);
    }
    void fileDragMove(const juce::StringArray& files, int x, int y) override {
        outside("dragover", files, x, y);
    }
    void fileDragExit(const juce::StringArray&) override {
        deliver(message("dragout"));
    }
    void filesDropped(const juce::StringArray& files, int x, int y) override {
        outside("drop", files, x, y);
    }
    // Physical pixels per point where this view is shown.
    double sentScale = 1;
    double displayScale() const {
        const auto* peer = getPeer();
        return (peer ? peer->getPlatformScaleFactor() : 1.0) *
               juce::Component::getApproximateScaleFactorForComponent(this);
    }
    void paint(juce::Graphics& g) override {
        if (getWidth() <= 0 || getHeight() <= 0 || failed)
            return;
        // The window reached a display with another scale. The size message carries it.
        if (std::abs(displayScale() - sentScale) > 0.001)
            juce::MessageManager::callAsync([self = SafePointer<RuinHost>(this)] {
                if (self)
                    self->resized();
            });
        const auto began = juce::Time::getMillisecondCounterHiRes();
        if (canvas.bounds() != getLocalBounds())
            g.fillAll(juce::Colour(0xff0d141f));
        canvas.draw(g);
        pace.note(pace.paint, juce::Time::getMillisecondCounterHiRes() - began);
    }

  public:
    // Called after the main workspace stops on an error, so its owner can replace it.
    std::function<void()> onFailure;
    // False while a call from the surface or a decision is still on the stack.
    bool idle() const {
        return *entered == 0 && !busy && !deciding;
    }
    bool attached() const {
        return surface != nullptr && !failed;
    }
    RuinHost(MainWindow& w, AudioEngine& e, remote::RemoteApiService& s,
             FloatingPanel* panel = nullptr)
        : window(w), previous(*w.getContentComponent()), engine(e), service(s), floating(panel) {
        const auto dir =
            juce::File::getSpecialLocation(juce::File::currentExecutableFile).getParentDirectory();
        if (!library.open(dir.getChildFile("magda_frontend.dll").getFullPathName())) {
            juce::Logger::writeToLog("[Ruin] magda_frontend.dll could not be loaded from " +
                                     dir.getFullPathName());
            return;
        }
        auto create = reinterpret_cast<void* (*)(int)>(library.getFunction("magda_ui_create"));
        auto destroy =
            reinterpret_cast<RuinSurface::Destroy>(library.getFunction("magda_ui_destroy"));
        auto send = reinterpret_cast<RuinSurface::Send>(library.getFunction("magda_ui_event"));
        auto pixels = reinterpret_cast<RuinSurface::Pixels>(library.getFunction("magda_ui_pixels"));
        if (!create || !destroy || !send || !pixels) {
            juce::Logger::writeToLog("[Ruin] magda_frontend.dll lacks a workspace entry point");
            return;
        }
        surface = std::make_unique<RuinSurface>(
            create, destroy, send, pixels, [this](juce::var action, RuinFrame image, bool ok) {
                receive(std::move(action), std::move(image), ok);
            });
        diagnostics = remote::makeLiveDiagnosticsSource(e, remote::makeLiveMeterSource(e));
        setTitle("MAGDA");
        setDescription("Ctrl + Tab focuses controls. Tab moves focus. Enter activates. Escape "
                       "exits navigation.");
        setOpaque(true);
        setFocusContainerType(juce::Component::FocusContainerType::focusContainer);
        setWantsKeyboardFocus(true);
        if (floating) {
            frameClock.start();
            return;
        }
        if (const auto file = dockFile(); file.existsAsFile() && file.getSize() < 8192) {
            auto msg = message("dock");
            msg.getDynamicObject()->setProperty("layout", juce::JSON::parse(file));
            surface->post(msg);
        }
        daw::engine_host::DesktopLoad::current = &loadState;
        plugin_thumbs::changes().addChangeListener(this);
        ruin_prompts::waitForChoice =
            [self = SafePointer<RuinHost>(this)](const ruin_prompts::Ticket& n) {
                if (self)
                    self->waitForChoice(n);
            };
        ruin_prompts::reveal = [self = SafePointer<RuinHost>(this)] {
            if (self)
                self->reveal();
        };
        window.addChildComponent(this);
        previous.addComponentListener(this);
        window.addKeyListener(this);
        showWorkspace(true);
        juce::Logger::writeToLog("[Ruin] Rust workspace attached");
    }
    ~RuinHost() override {
        drag.cancel(service);
        audition({});
        riffs.stop();
        cancelDetection();
        frameClock.stop();
        if (auto* stream = remote::LiveEdits::active) {
            stream->editing.erase(this);
            if (!floating)
                stream->cooperative = false;
        }
        if (recorder)
            recorder->detachDesktop();
        recorder.reset();
        stopPreview();
        panels.clear();
        if (surface) {
            if (!floating) {
                ruin_prompts::enabled = false;
                ruin_prompts::waitForChoice = {};
                ruin_prompts::reveal = {};
                ruin_prompts::toastText.clear();
                ruin_prompts::reviewClient.clear();
                ruin_prompts::declineReviews();
                // Progress notices outlive this host. A replacement shows them again.
                std::erase_if(ruin_prompts::pending,
                              [](const auto& ticket) { return !ticket->working; });
                plugin_thumbs::changes().removeChangeListener(this);
                window.removeKeyListener(this);
                previous.removeComponentListener(this);
                window.removeChildComponent(this);
            }
            surface.reset();
        }
    }
};
}  // namespace magda

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../api/remote_diagnostics.hpp"
#include "../../api/remote_handlers.hpp"
#include "../../api/remote_service.hpp"
#include "../../api/remote_subscriptions.hpp"
#include "../../audio/AudioThumbnailManager.hpp"
#include "MainWindow.hpp"
#include "RuinProject.hpp"
#include "SamuraiPanel.hpp"

namespace magda {
// A single native surface. The Rust library owns the document, navigation,
// gesture state, hit testing, command bindings and all pixels of the workspace.
// No network listener or remote credentials are needed.
class RuinHost final : public juce::Component,
                       public juce::FileDragAndDropTarget,
                       private juce::Timer,
                       private juce::ComponentListener,
                       private juce::KeyListener {
    MainWindow& window;
    juce::Component& previous;
    AudioEngine& engine;
    remote::RemoteApiService& service;
    std::unique_ptr<remote::DiagnosticsSource> diagnostics;
    juce::DynamicLibrary library;
    void* state = nullptr;
    void (*destroy)(void*) = nullptr;
    const char* (*send)(void*, const char*) = nullptr;
    const uint8_t* (*pixels)(void*, int, int) = nullptr;
    std::optional<remote::Revision> displayed;
    juce::Image buffer;
    bool busy = false;
    bool failed = false;
    juce::String settingsAtOpen;

    using Object = juce::DynamicObject;
    static juce::var message(const juce::String& type) {
        auto* object = new Object();
        object->setProperty("kind", type);
        return juce::var(object);
    }
    void fail() {
        failed = true;
        juce::Logger::writeToLog("[Ruin] Workspace unavailable, restoring previous view");
        showWorkspace(false);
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
    void deliver(const juce::var& data) {
        if (!state || failed || busy)
            return;
        auto result = send(state, juce::JSON::toString(data, true, 14).toRawUTF8());
        if (!result)
            return fail();
        if (!*result)
            return;
        auto action = juce::JSON::parse(juce::String::fromUTF8(result));
        if (!action.isObject())
            return fail();
        if (static_cast<bool>(action["paint"]))
            repaint();
        const auto op = action["op"].toString();
        if (op.isEmpty())
            return;
        if (op == "workspace.classic")
            return showWorkspace(false);
        if (op == "workspace.range") {
            if (displayed == service.currentRevision() &&
                displayed ==
                    static_cast<remote::Revision>(static_cast<juce::int64>(action["revision"]))) {
                window.selectWorkspaceRange({{static_cast<double>(action["args"]["start"])},
                                             {static_cast<double>(action["args"]["end"])}});
            }
            displayed.reset();
            timerCallback();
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
                displayed.reset();
            timerCallback();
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
                if (static_cast<bool>(action["args"]["classic"]))
                    showWorkspace(false);
                fn();
            }
            return;
        }
        if (op == "workspace.ost") {
            SamuraiPanel::show();
            return;
        }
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
            auto response = service.dispatchSync(op, action["args"], ctx);
            reply.getDynamicObject()->setProperty("op", op);
            if (!response.ok)
                reply.getDynamicObject()->setProperty("error", response.error.message);
            else if (op == "devices.setParameter" || op == "devices.listParameters" ||
                     op == "devices.catalog" || op == "clips.loadSample" ||
                     op == "clips.createMidi" || op == "clips.addMidiEvents" ||
                     op == "tracks.create" || op == "clips.duplicate")
                reply.getDynamicObject()->setProperty("value", response.result);
        }
        deliver(reply);
        timerCallback();
    }

    // Reuse decoded source peaks. Ruin decides how and where to draw them.
    bool pendingPeaks = false;
    int peakRetry = 0;
    void addPeaks(juce::var& clips) {
        pendingPeaks = false;
        if (auto* list = clips.getArray()) {
            for (auto& clip : *list) {
                const auto audio = clip["audio"];
                const auto path = audio["source"]["path"].toString();
                if (path.isEmpty())
                    continue;
                auto* thumb = AudioThumbnailManager::getInstance().getThumbnail(path);
                if (!thumb)
                    continue;
                if (!thumb->isFullyLoaded()) {
                    pendingPeaks = true;
                    continue;
                }
                const double start = audio["sourceStartSeconds"];
                const double length = audio["sourceLengthSeconds"];
                if (length <= 0)
                    continue;
                juce::Array<juce::var> peaks;
                constexpr int bins = 256;
                for (int i = 0; i < bins; ++i) {
                    float peak = 0;
                    for (int c = 0; c < juce::jmin(2, thumb->getNumChannels()); ++c) {
                        float low = 0, high = 0;
                        thumb->getApproximateMinMax(start + i * length / bins,
                                                    start + (i + 1) * length / bins, c, low, high);
                        peak = juce::jmax(peak, std::abs(low), std::abs(high));
                    }
                    peaks.add(juce::roundToInt(juce::jlimit(0.f, 1.f, peak) * 255));
                }
                clip.getDynamicObject()->setProperty("peaks", peaks);
            }
        }
    }
    void timerCallback() override {
        if (busy || !isVisible() || failed)
            return;
        namespace h = remote::handlers;
        auto& api = engine.getMagdaApi();
        auto rev = service.currentRevision();
        if (pendingPeaks && ++peakRetry >= 24) {
            peakRetry = 0;
            displayed.reset();
        }
        auto frame = message(displayed == rev ? "tick" : "snapshot");
        auto& obj = *frame.getDynamicObject();
        remote::RequestContext context;
        context.diagnostics = diagnostics.get();
        obj.setProperty("transport", h::transportGet(api, {}, context).value);
        obj.setProperty("meters", h::metersRead(api, {}, context).value);
        if (displayed != rev) {
            obj.setProperty("revision", static_cast<juce::int64>(rev));
            obj.setProperty("project", h::projectGet(api, {}, context).value);
            const auto selection = window.exportTimeSelection();
            obj.setProperty("rangeStart", selection.start.value);
            obj.setProperty("rangeEnd", selection.end.value);
            obj.setProperty("tracks", h::tracksList(api, {}, context).value);
            auto clips = h::clipsList(api, {}, context).value;
            addPeaks(clips);
            obj.setProperty("clips", clips);
            obj.setProperty("selection", h::selectionGet(api, {}, context).value);
            obj.setProperty("devices", h::devicesList(api, {}, context).value["devices"]);
            obj.setProperty("session", h::sessionGet(api, {}, context).value);
            obj.setProperty("lanes", h::automationListLanes(api, {}, context).value);
            obj.setProperty("automationClips", h::automationListClips(api, {}, context).value);
            displayed = rev;
        }
        deliver(frame);
    }
    void componentMovedOrResized(juce::Component&, bool, bool) override {
        setBounds(previous.getBounds());
    }
    void showWorkspace(bool show) {
        if (show && (!state || failed))
            return;
        window.setMenuBar(show ? nullptr : MenuManager::getInstance().getMenuBarModel());
        previous.setVisible(!show);
        setVisible(show);
        if (show) {
            displayed.reset();
            setBounds(previous.getBounds());
            toFront(true);
            grabKeyboardFocus();
            timerCallback();
            if (!failed)
                startTimerHz(24);
        } else {
            stopTimer();
            if (previous.isShowing())
                previous.grabKeyboardFocus();
        }
    }
    bool keyPressed(const juce::KeyPress& key, juce::Component*) override {
        if (key != juce::KeyPress::F4Key || failed)
            return false;
        showWorkspace(!isVisible());
        return true;
    }
    bool keyPressed(const juce::KeyPress& key) override {
        using K = juce::KeyPress;
        if (key == K::F4Key)
            return keyPressed(key, this);
        auto msg = message("key");
        auto& obj = *msg.getDynamicObject();
        obj.setProperty("key", K(key.getKeyCode()).getTextDescription());
        obj.setProperty("ctrl", key.getModifiers().isCommandDown());
        obj.setProperty("shift", key.getModifiers().isShiftDown());
        obj.setProperty("text", juce::String::charToString(key.getTextCharacter()));
        deliver(msg);
        return true;
    }
    void pointer(const char* kind, const juce::MouseEvent& e, float dx = 0, float dy = 0) {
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
        return files.size() == 1 &&
               juce::File(files[0]).hasFileExtension("wav;aif;aiff;flac;ogg;mp3");
    }
    void filesDropped(const juce::StringArray& files, int x, int y) override {
        if (!isInterestedInFileDrag(files))
            return;
        auto msg = message("drop");
        msg.getDynamicObject()->setProperty("x", x);
        msg.getDynamicObject()->setProperty("y", y);
        msg.getDynamicObject()->setProperty("path", files[0]);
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
        deliver(msg);
    }
    void paint(juce::Graphics& g) override {
        if (getWidth() <= 0 || getHeight() <= 0 || failed)
            return;
        if (busy && buffer.isValid()) {
            g.drawImageAt(buffer, 0, 0);
            return;
        }
        auto* src = pixels(state, getWidth(), getHeight());
        if (!src) {
            juce::MessageManager::callAsync([self = SafePointer<RuinHost>(this)] {
                if (self)
                    self->fail();
            });
            return;
        }
        if (buffer.getBounds() != getLocalBounds())
            buffer = juce::Image(juce::Image::ARGB, getWidth(), getHeight(), false,
                                 juce::SoftwareImageType{});
        {
            juce::Image::BitmapData data(buffer, juce::Image::BitmapData::writeOnly);
            for (int y = 0; y < data.height; ++y)
                std::memcpy(data.getLinePointer(y), src + size_t(y) * data.width * 4,
                            size_t(data.width) * 4);
        }
        g.drawImageAt(buffer, 0, 0);
    }

  public:
    RuinHost(MainWindow& w, AudioEngine& e, remote::RemoteApiService& s)
        : window(w), previous(*w.getContentComponent()), engine(e), service(s) {
        const auto dir =
            juce::File::getSpecialLocation(juce::File::currentExecutableFile).getParentDirectory();
        if (!library.open(dir.getChildFile("magda_frontend.dll").getFullPathName()))
            return;
        auto create = reinterpret_cast<void* (*)(int)>(library.getFunction("magda_ui_create"));
        destroy = reinterpret_cast<decltype(destroy)>(library.getFunction("magda_ui_destroy"));
        send = reinterpret_cast<decltype(send)>(library.getFunction("magda_ui_event"));
        pixels = reinterpret_cast<decltype(pixels)>(library.getFunction("magda_ui_pixels"));
        if (!create || !destroy || !send || !pixels || !(state = create(1)))
            return;
        diagnostics = remote::makeLiveDiagnosticsSource(e, remote::makeLiveMeterSource(e));
        setOpaque(true);
        setWantsKeyboardFocus(true);
        window.addChildComponent(this);
        previous.addComponentListener(this);
        window.addKeyListener(this);
        showWorkspace(true);
        juce::Logger::writeToLog("[Ruin] Rust workspace attached");
    }
    ~RuinHost() override {
        stopTimer();
        if (state) {
            window.removeKeyListener(this);
            previous.removeComponentListener(this);
            window.removeChildComponent(this);
            destroy(state);
        }
    }
};
}  // namespace magda

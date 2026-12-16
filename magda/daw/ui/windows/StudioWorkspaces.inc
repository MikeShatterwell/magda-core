// SPDX-License-Identifier: GPL-3.0-or-later
// Included by MainWindow.cpp after the nested panel and resize types are defined.
namespace {
class StudioPanelWindow final : public juce::DocumentWindow {
  public:
    StudioPanelWindow(const juce::String& title, std::function<void()> close)
        : DocumentWindow(title, ActiveTheme::getPanelBackgroundColour(), allButtons),
          dock(std::move(close)) {
        setUsingNativeTitleBar(true);
        setResizable(true, true);
        setResizeLimits(240, 180, 12000, 8000);
        floatOverMainWindow(*this);
    }
    void closeButtonPressed() override {
        juce::MessageManager::callAsync(dock);
    }
    std::function<void()> dock;
};
juce::File workspaceFile(int slot) {
    return paths::dataDir()
        .getChildFile("Workspaces")
        .getChildFile("Layout-" + juce::String(slot) + ".json");
}
}  // namespace

void MainWindow::MainComponent::floatPanel(int index, bool detach) {
    const auto i = static_cast<size_t>(index);
    auto& window = detached_[i];
    if ((window != nullptr) == detach)
        return;
    juce::Component* components[] = {leftPanel.get(), rightPanel.get(), bottomPanel.get()};
    auto* panel = components[i];
    if (detach) {
        using namespace daw::ui;
        const PanelLocation locations[] = {PanelLocation::Right, PanelLocation::Left,
                                           PanelLocation::Bottom};
        PanelController::getInstance().setCollapsed(locations[i], false);
        if (index == 0)
            leftPanelVisible = true;
        if (index == 1)
            rightPanelVisible = true;
        if (index == 2) {
            if (editorFullscreen_)
                toggleEditorFullscreen();
            bottomPanelVisible = true;
            setBottomPanelCollapsed(false);
        }
        const char* titles[] = {"MAGDA  /  Inspector and AI Studio", "MAGDA  /  Sound browser",
                                "MAGDA  /  Editor"};
        window = std::make_unique<StudioPanelWindow>(
            titles[i], [safe = juce::Component::SafePointer<MainComponent>(this), index] {
                if (safe)
                    safe->floatPanel(index, false);
            });
        window->setContentNonOwned(panel, false);
        window->addKeyListener(commandManager.getKeyMappings());
        if (detachedBounds_[i].isEmpty() ||
            !window->restoreWindowStateFromString(detachedBounds_[i]))
            window->centreAroundComponent(this, index == 2 ? 950 : 440, 610);
        panel->setVisible(true);
        window->setVisible(true);
        window->toFront(true);
    } else {
        detachedBounds_[i] = window->getWindowStateAsString();
        window->removeKeyListener(commandManager.getKeyMappings());
        window->clearContentComponent();
        window.reset();
        addAndMakeVisible(panel);
    }
    resized();
}

juce::var MainWindow::MainComponent::captureWorkspace() const {
    using namespace daw::ui;
    juce::var data(new juce::DynamicObject());
    auto* out = data.getDynamicObject();
    out->setProperty("version", 1);
    out->setProperty("view", static_cast<int>(currentViewMode));
    out->setProperty("analyzer", mixerView->masterAnalyzer().isVisible());
    out->setProperty("focus", editorFullscreen_);
    out->setProperty("sizes", juce::Array<juce::var>{leftPanelWidth, rightPanelWidth,
                                                     editorFullscreen_ ? prevBottomPanelHeight_
                                                                       : bottomPanelHeight});
    out->setProperty("open", juce::Array<juce::var>{leftPanelVisible && !leftPanelCollapsed,
                                                    rightPanelVisible && !rightPanelCollapsed,
                                                    bottomPanelVisible && !bottomPanelCollapsed});
    juce::Array<juce::var> tabs, windows;
    for (auto loc : {PanelLocation::Right, PanelLocation::Left, PanelLocation::Bottom})
        tabs.add(PanelController::getInstance().getPanelState(loc).activeTabIndex);
    for (auto& w : detached_)
        windows.add(w ? w->getWindowStateAsString() : juce::String{});
    out->setProperty("tabs", tabs);
    out->setProperty("windows", windows);
    return data;
}

void MainWindow::MainComponent::restoreWorkspace(const juce::var& data) {
    using namespace daw::ui;
    if (static_cast<int>(data["version"]) != 1)
        return;
    for (auto field : {"sizes", "tabs", "open", "windows"})
        if (!data[field].isArray() || data[field].size() != 3)
            return;
    if (editorFullscreen_)
        toggleEditorFullscreen();
    for (int i = 0; i < 3; ++i)
        floatPanel(i, false);
    const auto view = static_cast<ViewMode>(static_cast<int>(data["view"]));
    if (view == ViewMode::Arrange || view == ViewMode::Live || view == ViewMode::Mix || view == ViewMode::Master)
        ViewModeController::getInstance().setViewMode(view);
    if (static_cast<bool>(data["analyzer"]) != mixerView->masterAnalyzer().isVisible())
        toggleAnalyzer();
    auto& panels = PanelController::getInstance();
    int index = 0;
    for (auto loc : {PanelLocation::Right, PanelLocation::Left, PanelLocation::Bottom}) {
        auto tab = static_cast<int>(data["tabs"][index]);
        if (juce::isPositiveAndBelow(tab, static_cast<int>(panels.getPanelState(loc).tabs.size())))
            panels.setActiveTab(loc, tab);
        panels.setCollapsed(loc, !static_cast<bool>(data["open"][index]));
        ++index;
    }
    leftPanelVisible = rightPanelVisible = bottomPanelVisible = true;
    leftPanelCollapsed = !static_cast<bool>(data["open"][0]);
    rightPanelCollapsed = !static_cast<bool>(data["open"][1]);
    setBottomPanelCollapsed(!static_cast<bool>(data["open"][2]));
    leftPanelWidth = static_cast<int>(data["sizes"][0]);
    rightPanelWidth = static_cast<int>(data["sizes"][1]);
    bottomPanelHeight = static_cast<int>(data["sizes"][2]);
    for (int i = 0; i < 3; ++i) {
        auto state = data["windows"][i].toString();
        if (state.isNotEmpty()) {
            detachedBounds_[static_cast<size_t>(i)] = state;
            floatPanel(i, true);
        }
    }
    if (static_cast<bool>(data["focus"]) && !detached_[2])
        toggleEditorFullscreen();
    resized();
}

void MainWindow::MainComponent::openProductionView(int id) {
    const int current = currentViewMode == ViewMode::Arrange ? 3 :
                        currentViewMode == ViewMode::Mix ? 4 :
                        currentViewMode == ViewMode::Master ? 5 : 0;
    if (current == id)
        return;
    if (current)
        productionLayouts_[size_t(current - 3)] = captureWorkspace();
    auto layout = productionLayouts_[size_t(id - 3)];
    if (layout.isObject()) {
        previousWorkspace_ = captureWorkspace();
        restoreWorkspace(layout);
    } else {
        switchWorkspace(id);
    }
    if (id == 5)
        SelectionManager::getInstance().selectTrack(MASTER_TRACK_ID);
}

void MainWindow::MainComponent::switchWorkspace(int id) {
    using namespace daw::ui;
    if (id == 0)
        return;
    if (id >= 10 && id <= 12)
        return floatPanel(id - 10, !detached_[static_cast<size_t>(id - 10)]);
    if (id == 13)
        return toggleEditorFullscreen();
    if (id == 17)
        return RoutingGraph::open();
    if (id == 14)
        return showHistory();
    if (id == 15) {
        auto& projects = ProjectManager::getInstance();
        auto currentFile = projects.getCurrentProjectFile();
        if (!currentFile.existsAsFile())
            return;
        auto base =
            currentFile.getFileNameWithoutExtension().upToFirstOccurrenceOf(" - v20", false, false);
        auto folder = currentFile.getParentDirectory().getParentDirectory();
        auto version = folder.getNonexistentChildFile(
            base + " - v" + juce::Time::getCurrentTime().formatted("%Y%m%d-%H%M%S"), "", false);
        auto file = version.getChildFile(version.getFileName() + ".mgd");
        if (!projects.saveProjectAs(file, ProjectManager::MediaTransfer::Copy))
            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                                                   "Could not save version",
                                                   projects.getLastError());
        else
            Toast::showGlobal("Working in " + version.getFileName(), 4000);
        return;
    }
    if (id == 16) {
        ProjectManager::getInstance().getCurrentProjectFile().revealToUser();
        return;
    }
    if (id >= 21 && id <= 23) {
        const auto file = workspaceFile(id - 20);
        file.getParentDirectory().createDirectory();
        const bool saved = file.replaceWithText(juce::JSON::toString(captureWorkspace()));
        Toast::showGlobal(saved ? "Saved layout " + juce::String(id - 20) : "Could not save layout",
                          2200);
        return;
    }
    auto current = captureWorkspace();
    if (id == 6 || id >= 31) {
        auto target = id == 6 ? previousWorkspace_ : juce::JSON::parse(workspaceFile(id - 30));
        previousWorkspace_ = current;
        return restoreWorkspace(target);
    }
    previousWorkspace_ = current;
    if (editorFullscreen_)
        toggleEditorFullscreen();
    for (int i = 0; i < 3; ++i)
        floatPanel(i, false);
    const bool samurai = id == 7;
    if (samurai) {
        auto& config = Config::getInstance();
        config.setTheme("samurai-studio");
        config.setSimpleTrackHeaders(true);
        config.setMixerShowFxChain(true);
        config.setFlStyleNoteEditing(true);
        config.save();
        EditToolState::midiEditor().setTool(EditTool::Pencil);
        productionLayouts_ = {};
    }
    const bool compose = id == 1, sound = id == 2, mix = id == 4, master = id == 5;
    ViewModeController::getInstance().setViewMode(master ? ViewMode::Master : mix ? ViewMode::Mix
                                                                : ViewMode::Arrange);
    if (master != mixerView->masterAnalyzer().isVisible())
        toggleAnalyzer();
    auto& panels = PanelController::getInstance();
    leftPanelVisible = rightPanelVisible = bottomPanelVisible = true;
    panels.setCollapsed(PanelLocation::Right, !compose);
    panels.setCollapsed(PanelLocation::Left, !sound && !samurai);
    if (samurai) {
        panels.setActiveTabByType(PanelLocation::Left, PanelContentType::PluginBrowser);
        mainView->setAllTrackHeights(112);
    }
    if (compose)
        panels.setActiveTabByType(PanelLocation::Right, PanelContentType::AIChatConsole);
    if (sound)
        panels.setActiveTabByType(PanelLocation::Left, PanelContentType::MediaExplorer);
    leftPanelWidth = juce::jlimit(260, 420, getWidth() / 4);
    rightPanelWidth = juce::jlimit(300, 480, getWidth() / 4);
    if (master)
        SelectionManager::getInstance().selectTrack(MASTER_TRACK_ID);
    if (compose || sound || master || samurai || mix) {
        bottomPanelHeight = getHeight() * (compose || samurai ? 42 : 33) / 100;
        showBottomPanelContent(compose || samurai ? PanelContentType::PianoRoll
                               : sound ? PanelContentType::ChannelRack
                                       : PanelContentType::TrackChain);
        if (compose)
            commandManager.invokeDirectly(CommandIDs::showPianoRoll, false);
    } else
        setBottomPanelCollapsed(true);
    resized();
}

void MainWindow::MainComponent::showWorkspaceMenu() {
    juce::PopupMenu menu, save, recall, windows;
    menu.addSectionHeader("Workspace");
    menu.addItem(7, "Samurai OST Maker\tPlaylist + piano roll + instruments");
    menu.addItem(1, "Compose\tPiano roll + AI");
    menu.addItem(2, "Beat making\tSamples + rack");
    menu.addItem(3, "Arrange\tPlaylist");
    menu.addItem(4, "Mix\tConsole");
    menu.addItem(5, "Master\tMeters + devices");
    menu.addItem(6, "Previous layout", previousWorkspace_.isObject());
    for (int i = 1; i <= 3; ++i) {
        auto label = "Layout " + juce::String(i);
        const bool exists = workspaceFile(i).existsAsFile();
        save.addItem(20 + i, exists ? "Replace " + label : label);
        recall.addItem(30 + i, label, exists);
    }
    menu.addSubMenu("Save layout", save);
    menu.addSubMenu("Recall layout", recall);
    menu.addSectionHeader("Panels");
    int i = 0;
    for (const auto* name : {"Inspector and AI Studio", "Sound browser", "Editor"}) {
        menu.addItem(10 + i,
                     juce::String(detached_[static_cast<size_t>(i)] ? "Dock " : "Detach ") + name);
        ++i;
    }
    menu.addItem(13, "Maximize editor", true,
                 editorFullscreen_ || (detached_[2] && detached_[2]->isFullScreen()));
    menu.addSectionHeader("Project");
    menu.addItem(17, "Audio routing graph...");
    menu.addItem(14, "Edit history and checkpoints...");
    const bool saved = ProjectManager::getInstance().getCurrentProjectFile().existsAsFile();
    menu.addItem(15, "Save and switch to new version with media", saved);
    menu.addItem(16, "Show project on disk", saved);
    std::vector<juce::Component::SafePointer<juce::TopLevelWindow>> open;
    for (int n = 0; n < juce::TopLevelWindow::getNumTopLevelWindows(); ++n) {
        auto* window = juce::TopLevelWindow::getTopLevelWindow(n);
        if (window && window->isVisible() && window->getName().isNotEmpty()) {
            open.emplace_back(window);
            windows.addItem(100 + static_cast<int>(open.size()), window->getName());
        }
    }
    menu.addSubMenu("Go to window", windows, !open.empty());
    using G=studio_icons::Glyph;
    studio_icons::style(menu,
                        [](int id) -> studio_icons::Mark {
                            switch (id) {
                                case 1:
                                    return G::piano;
                                case 2:
                                    return G::beat;
                                case 3:
                                    return G::arrange;
                                case 4:
                                    return G::mixer;
                                case 5:
                                    return G::meter;
                                case 6:
                                    return G::back;
                                case 10:
                                case 11:
                                case 12:
                                    return G::detach;
                                case 13:
                                    return {G::expand, true};
                                case 14:
                                    return G::clock;
                                case 15:
                                    return G::save;
                                case 16:
                                    return G::folder;
                                case 17:
                                    return G::route;
                                default:
                                    return id > 100 ? G::window : G::layout;
                            }
                        },
                        {G::save, G::folder, G::window});
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(studioBar_.get()),
                       [safe = juce::Component::SafePointer<MainComponent>(this), open](int id) {
                           if (id > 100) {
                               if (auto window = open.at(static_cast<size_t>(id - 101))) {
                                   if (auto* peer = window->getPeer())
                                       peer->setMinimised(false);
                                   window->toFront(true);
                               }
                           } else if (safe)
                               safe->switchWorkspace(id);
                       });
}

void MainWindow::MainComponent::showHistory() {
    studioBar_->openHistory();
}

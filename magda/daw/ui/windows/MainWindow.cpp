// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "../themes/RuinPaint.hpp"
#include "../themes/RuinControls.hpp"
#include "MainWindow.hpp"
#include "RuinPrompts.hpp"
#include "RuinSong.hpp"

#include "AnalyzerWidgetWindow.hpp"
#include "PluginGalleryWindow.hpp"
#include "PluginThumbnailBatch.hpp"
#include "PluginThumbnails.hpp"

#include <BinaryData.h>

#include <utility>
#include <vector>

#include "../../api/magda_api_live.hpp"
#include "../../api/remote_api_host.hpp"
#include "../../api/remote_clients.hpp"
#include "../../core/ClipCommands.hpp"
#include "../../core/ClipManager.hpp"
#include "../../core/SelectionManager.hpp"
#include "../../engine/AudioEngine.hpp"
#include "../../profiling/PerformanceProfiler.hpp"
#include "../components/common/EditTool.hpp"
#include "../components/common/ResizeSeam.hpp"
#include "../debug/DebugDialog.hpp"
#include "../debug/DebugSettings.hpp"
#include "../dialogs/ExportAudioDialog.hpp"
#include "../dialogs/TrackManagerDialog.hpp"
#include "../dialogs/settings/SettingsWindow.hpp"
#include "../layout/LayoutConfig.hpp"
#include "../panels/BottomPanel.hpp"
#include "../panels/CapturePanel.hpp"
#include "../panels/FooterBar.hpp"
#include "../panels/LeftPanel.hpp"
#include "../panels/PanelFocusTracker.hpp"
#include "../panels/RightPanel.hpp"
#include "../panels/TransportPanel.hpp"
#include "../panels/state/PanelController.hpp"
#include "../state/KeyMappingStore.hpp"
#include "../state/TimelineController.hpp"
#include "../state/TimelineEvents.hpp"
#include "../themes/ActiveTheme.hpp"
#include "../themes/DialogLookAndFeel.hpp"
#include "../themes/FileBrowserLookAndFeel.hpp"
#include "../themes/MixerMetrics.hpp"
#include "../themes/SettingsLookAndFeel.hpp"
#include "../themes/SmallButtonLookAndFeel.hpp"
#include "../themes/SmallComboBoxLookAndFeel.hpp"
#include "../themes/ThemeFileWatcher.hpp"
#include "../themes/UserTheme.hpp"
#include "../views/MainView.hpp"
#include "../views/MixerView.hpp"
#include "../views/SessionView.hpp"
#include "AppShortcuts.hpp"
#include "CpuLoadWindow.hpp"
#include "FloatingWindows.hpp"
#include "RoutingGraph.hpp"
#include "core/AppPaths.hpp"
#include "StudioBar.hpp"
#include "MasterDesk.hpp"
#include "audio/MidiBridge.hpp"
#include "audio/midi/QwertyMidiKeyboard.hpp"
#include "audio/plugins/engine/EngineExternalDevice.hpp"
#include "audio/plugins/engine/EditorAutomation.hpp"
#include "ui/components/automation/AutomationMenu.hpp"
#include "audio/transport/AbletonLinkSession.hpp"
#include "audio/transport/MidiClockFollower.hpp"
#include "core/AutomationManager.hpp"
#include "core/Config.hpp"
#include "core/LinkModeManager.hpp"
#include "core/ModulatorEngine.hpp"
#include "core/StringTable.hpp"
#include "core/TechnicalText.hpp"
#include "core/TrackCommands.hpp"
#include "core/TrackManager.hpp"
#include "core/UndoManager.hpp"
#include "core/UserAlert.hpp"
#include "engine/AudioEngine.hpp"
#include "engine/PlaybackPositionTimer.hpp"
#include "extensions/Extension.hpp"
#include "project/ProjectManager.hpp"
#include "stem_separation/StemSeparationService.hpp"

#if JUCE_WINDOWS
    #include <dwmapi.h>
    #include <windows.h>
    #pragma comment(lib, "dwmapi.lib")
    #ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
        #define DWMWA_USE_IMMERSIVE_DARK_MODE 20
    #endif
#endif

namespace magda {

// Non-blocking notification shown during device initialization
class MainWindow::MainComponent::LoadingOverlay : public juce::Component, private juce::Timer {
  public:
    LoadingOverlay() {
        setInterceptsMouseClicks(false, false);  // Non-blocking - clicks pass through
    }

    ~LoadingOverlay() override {
        stopTimer();
    }

    void setMessage(const juce::String& msg) {
        message_ = msg;
        repaint();
    }

    void showWithFade() {
        alpha_ = 1.0f;
        setVisible(true);
        stopTimer();
    }

    void hideWithFade() {
        // Start fade-out after a brief delay
        startTimer(50);
    }

    void paint(juce::Graphics& g) override {
        auto bounds = getLocalBounds();

        // Position in bottom-right corner with padding
        const int padding = 16;
        const int width = 280;
        const int height = 50;
        auto notificationBounds =
            juce::Rectangle<int>(bounds.getWidth() - width - padding,
                                 bounds.getHeight() - height - padding, width, height);

        // Apply alpha for fade effect
        float bgAlpha = 0.9f * alpha_;

        // Box background with rounded corners
        g.setColour(ActiveTheme::getColour(ActiveTheme::PANEL_BACKGROUND).withAlpha(bgAlpha));
        ruin::fillRoundedRectangle(g, notificationBounds.toFloat(), 6.0f);

        // Box border
        g.setColour(juce::Colour(0xff4a90d9).withAlpha(bgAlpha));  // Blue accent
        g.drawRoundedRectangle(notificationBounds.toFloat(), 6.0f, 1.5f);

        // Spinner dots animation
        auto spinnerArea = notificationBounds.removeFromLeft(40);
        drawSpinner(g, spinnerArea.reduced(10).toFloat(), alpha_);

        // Message text
        g.setColour(juce::Colours::white.withAlpha(alpha_));
        g.setFont(12.0f);
        ruin::drawFittedText(g, message_, notificationBounds.reduced(8, 4),
                         juce::Justification::centredLeft, 2);
    }

  private:
    juce::String message_ = trEllipsis("main_window.loading.initializing");
    float alpha_ = 1.0f;
    int spinnerFrame_ = 0;

    void timerCallback() override {
        alpha_ -= 0.1f;
        if (alpha_ <= 0.0f) {
            alpha_ = 0.0f;
            setVisible(false);
            stopTimer();
        }
        repaint();
    }

    void drawSpinner(juce::Graphics& g, juce::Rectangle<float> area, float alpha) {
        // Simple animated dots
        spinnerFrame_ = (spinnerFrame_ + 1) % 12;
        const int numDots = 3;
        float dotSize = 4.0f;
        float spacing = 6.0f;

        float startX = area.getCentreX() - (numDots * spacing) / 2.0f;
        float y = area.getCentreY();

        for (int i = 0; i < numDots; ++i) {
            float phase = std::fmod((spinnerFrame_ / 4.0f) + i * 0.3f, 1.0f);
            float dotAlpha = 0.3f + 0.7f * std::sin(phase * juce::MathConstants<float>::pi);
            g.setColour(juce::Colour(0xff4a90d9).withAlpha(dotAlpha * alpha));
            g.fillEllipse(startX + i * spacing, y - dotSize / 2, dotSize, dotSize);
        }
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(LoadingOverlay)
};

// ResizeHandle for panel resizing
class MainWindow::MainComponent::ResizeHandle : public juce::Component {
  public:
    enum Direction { Horizontal, Vertical };

    ResizeHandle(Direction dir) : direction(dir) {
        setMouseCursor(direction == Horizontal ? juce::MouseCursor::LeftRightResizeCursor
                                               : juce::MouseCursor::UpDownResizeCursor);
        setRepaintsOnMouseActivity(true);
    }

    void paint(juce::Graphics& g) override {
        daw::ui::paintResizeSeam(g, *this, direction == Horizontal);
    }

    void mouseDown(const juce::MouseEvent& event) override {
        startDragPosition = direction == Horizontal ? event.x : event.y;
    }

    void mouseDrag(const juce::MouseEvent& event) override {
        auto currentPos = direction == Horizontal ? event.x : event.y;
        auto delta = currentPos - startDragPosition;

        if (onResize) {
            onResize(delta);
        }
    }

    void mouseDoubleClick(const juce::MouseEvent&) override {
        if (onDoubleClick)
            onDoubleClick();
    }

    std::function<void(int)> onResize;
    std::function<void()> onDoubleClick;

  private:
    Direction direction;
    int startDragPosition = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ResizeHandle)
};

// MainWindow implementation
MainWindow::MainWindow(AudioEngine* audioEngine)
    : DocumentWindow(extensions::currentEdition().productName, ActiveTheme::getBackgroundColour(),
                     DocumentWindow::allButtons),
      externalAudioEngine_(audioEngine) {
    juce::Logger::writeToLog("[MainWindow] Constructor started");
    // Use native window decorations on every platform, including Linux. Linux
    // previously forced JUCE-drawn decorations to dodge KWin/Wayland clipping
    // the top of the client area (and hiding the menu bar) for XWayland windows
    // that request native decorations. JUCE's drawn title bar brought its own
    // problems though: its maximise button toggled WM fullscreen instead of a
    // real maximise (#1279). Native decorations let the WM handle maximise
    // correctly. The menu-bar clipping may still surface under Wayland/XWayland.
    setUsingNativeTitleBar(true);
    setResizable(true, true);

    juce::Logger::writeToLog("[MainWindow] Creating MainComponent...");
    mainComponent = new MainComponent(externalAudioEngine_);
    juce::Logger::writeToLog("[MainWindow] MainComponent created");
    setContentOwned(mainComponent, true);  // Window takes ownership

    // Register command manager key mappings on the DocumentWindow so that
    // shortcuts (Cmd+T, Cmd+Z, etc.) work regardless of which child
    // component has keyboard focus. Previously this was on MainComponent,
    // which missed events when a child (e.g. track name label) consumed
    // focus after track creation.
    addKeyListener(mainComponent->getCommandManager().getKeyMappings());

    // Wire QWERTY keyboard toggle to register/unregister on THIS window
    if (mainComponent->getQwertyKeyboard()) {
        // Hand the keyboard pointer to the transport panel so right-clicking
        // its toggle can pop up the keyboard-layout hint.
        mainComponent->transportPanel->setQwertyKeyboard(mainComponent->getQwertyKeyboard());
        mainComponent->transportPanel->onQwertyKeyboardToggled = [this](bool enabled) {
            if (!mainComponent)
                return;
            auto* kb = mainComponent->getQwertyKeyboard();
            if (!kb)
                return;
            kb->setEnabled(enabled);
            // JUCE visits listeners in reverse registration order. Handle notes
            // on the content component before its own command mappings.
            mainComponent->removeKeyListener(kb);
            if (enabled)
                mainComponent->addKeyListener(kb);

            // Enable/disable the QWERTY device and notify the routing
            // selectors to refresh their cached device lists.
            MidiBridge::getInstance().setQwertyEnabled(enabled);
            MidiBridge::getInstance().notifyMidiDeviceListChanged();
            DBG("QWERTY keyboard " << (enabled ? "ON" : "OFF"));
        };
        mainComponent->getQwertyKeyboard()->setBaseOctave(5);
        mainComponent->transportPanel->setQwertyKeyboardEnabled(true);
        mainComponent->transportPanel->onQwertyKeyboardToggled(true);
    }

    // Setup menu bar
    juce::Logger::writeToLog("[MainWindow] Setting up menu bar...");
    setupMenuBar();
    juce::Logger::writeToLog("[MainWindow] Menu bar ready");

    // Size and position the window within the display's work area
    const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
    if (display != nullptr) {
        auto workArea = display->userBounds.toNearestInt();  // Excludes taskbar
        // Leave some margin so the title bar and window frame are fully visible
        int margin = 10;
        int w = juce::jmin(LayoutConfig::defaultWindowWidth, workArea.getWidth() - margin * 2);
        int h = juce::jmin(LayoutConfig::defaultWindowHeight, workArea.getHeight() - margin * 2);
        setBoundsConstrained(workArea.withSizeKeepingCentre(w, h));
    } else {
        setSize(LayoutConfig::defaultWindowWidth, LayoutConfig::defaultWindowHeight);
        centreWithSize(getWidth(), getHeight());
    }
    juce::Logger::writeToLog("[MainWindow] Calling setVisible(true)...");
    setVisible(true);
#if JUCE_LINUX
    // JUCE puts ICON_BIG only in macOS and Windows bundles; without this, a window with no
    // matching desktop entry shows no icon, and one with a stale entry shows its old icon.
    if (auto* peer = getPeer())
        peer->setIcon(juce::ImageCache::getFromMemory(BinaryData::app_icon_png,
                                                      BinaryData::app_icon_pngSize));
#endif
    juce::Logger::writeToLog("[MainWindow] Window is now visible");

    // Listen for project changes to update window title
    ProjectManager::getInstance().addListener(this);
    Config::getInstance().addListener(this);
    if (Config::getInstance().getFlStyleNoteEditing())
        EditToolState::midiEditor().setTool(EditTool::Pencil);
    applyThemeFromConfig();
    applyDensityFromConfig();
    updateWindowTitle();

    // Start modulation engine at 60 FPS (updates LFO values in background)
    magda::ModulatorEngine::getInstance().startTimer(16);
    startTimer(125);
}

MainWindow::~MainWindow() {
    DBG("  [5a] MainWindow::~MainWindow start");
    stopTimer();

    // Remove QWERTY keyboard listener from this window before content is destroyed
    if (mainComponent) {
        if (auto* kb = mainComponent->getQwertyKeyboard()) {
            mainComponent->removeKeyListener(kb);
            kb->setEnabled(false);
        }
    }

    ProjectManager::getInstance().removeListener(this);
    Config::getInstance().removeListener(this);

#if JUCE_DEBUG
    // Print profiling report if enabled, then shutdown to clear JUCE objects
    auto& monitor = magda::PerformanceMonitor::getInstance();
    if (monitor.isEnabled()) {
        auto report = monitor.generateReport();
        DBG("\n" << report.toStdString());
        monitor.shutdown();  // Clear stats map before JUCE cleanup
    }
#endif

#if JUCE_MAC
    DBG("  [5b] Clearing macOS menu bar...");
    juce::MenuBarModel::setMacMainMenu(nullptr);
#else
    DBG("  [5b] Clearing menu bar...");
    setMenuBar(nullptr);
#endif

    removeKeyListener(mainComponent->getCommandManager().getKeyMappings());
    DBG("  [5c] MainWindow::~MainWindow - about to destroy content");
}

void MainWindow::minimisationStateChanged(bool isNowMinimised) {
    floatingWindowOwnerMinimised(isNowMinimised);
}

void MainWindow::timerCallback() {
    if (ruin_prompts::enabled && !ruin_prompts::pending.empty()) return;
    if (!permissionPromptActive_ && !songPromptActive_)
        followOSTSelection();
    if (++focusTicks_ % 4 != 0)
        return;
    focusTicks_ = 0;
    if (mainComponent)
        mainComponent->syncStudioBar();
    if (permissionPromptActive_ || songPromptActive_)
        return;
    checkSongRevision();
    if (songPromptActive_)
        return;
    auto* host = remote::activeHost();
    if (host == nullptr)
        return;
    const auto request = host->clients().nextPermissionRequest();
    if (!request)
        return;

    permissionPromptActive_ = true;
    juce::StringArray requested;
    for (const auto& name : remote::scopeNames(request->scopes))
        requested.add(name);
    const auto transport = request->transports.isEmpty() ? juce::String("remote connection")
                                                         : request->transports.joinIntoString(", ");
    const auto message = request->client + " via " + transport + " requested " +
                         requested.joinIntoString(", ") +
                         " access. The current request was "
                         "denied; any grant applies to future requests.";
    const auto keepLabel =
        host->clients().peekScopes(request->client).value_or(remote::defaultClientScopes()) ==
                remote::defaultClientScopes()
            ? "Keep read-only"
            : "Keep current access";
    const auto safeThis = juce::Component::SafePointer<MainWindow>(this);
    if (ruin_prompts::enabled) {
        auto notice = ruin_prompts::post(
            "Remote client permissions", message, "Review", "Allow and save", keepLabel,
            [safeThis, host, request = *request](int result) {
                if (!safeThis) return;
                if (remote::activeHost() == host) {
                    host->clients().resolvePermissionRequest(request.client, request.scopes, result == 2);
                    if (result == 1) ruin_prompts::reviewClient = request.client;
                }
                safeThis->permissionPromptActive_ = false;
            });
        notice->confirmAlternate = "Confirm access";
        return;
    }
    juce::AlertWindow::showAsync(juce::MessageBoxOptions{}
                                     .withIconType(juce::MessageBoxIconType::QuestionIcon)
                                     .withTitle("Remote client permissions")
                                     .withMessage(message)
                                     .withButton("Allow requested & remember", 1)
                                     .withButton(keepLabel, 2)
                                     .withButton("Review permissions", 0)
                                     .withAssociatedComponent(this),
                                 [safeThis, host, request = *request](int result) {
                                     if (safeThis == nullptr)
                                         return;
                                     if (remote::activeHost() == host)
                                         host->clients().resolvePermissionRequest(
                                             request.client, request.scopes, result == 1);
                                     safeThis->permissionPromptActive_ = false;
                                     if (result == 3)
                                         SettingsWindow::show(SettingsSectionId::Connections,
                                                              "Clients");
                                 });
}

void MainWindow::configChanged() {
    applyThemeFromConfig();
    applyDensityFromConfig();
    applyFontFromConfig();

    if (mainComponent != nullptr)
        mainComponent->applyTooltipsFromConfig();
}

void MainWindow::MainComponent::applyTooltipsFromConfig() {
    if (const bool show = Config::getInstance().getShowTooltips();
        show != (tooltipWindow_ != nullptr))
        tooltipWindow_ = show ? std::make_unique<juce::TooltipWindow>(this) : nullptr;
}

namespace {
// Force a recursive relayout: parent resized() repositions children, but a
// child whose bounds don't change (as with spacing-only density edits) is not
// re-laid-out by JUCE, so descend and resized() every component explicitly.
void relayoutRecursively(juce::Component& c) {
    c.resized();
    for (auto* child : c.getChildren())
        if (child != nullptr)
            relayoutRecursively(*child);
}
}  // namespace

void MainWindow::applyDensityFromConfig() {
    const auto scale = static_cast<float>(Config::getInstance().getUIDensityScale());
    if (scale == appliedDensityScale_)
        return;
    appliedDensityScale_ = scale;

    LayoutConfig::getInstance().applyDensityScale(scale);
    MixerMetrics::getInstance().applyDensityScale(scale);

    // Density touches spacing tokens read throughout the tree; relayout and
    // repaint every open window so the new spacing takes effect immediately.
    for (int i = juce::TopLevelWindow::getNumTopLevelWindows(); --i >= 0;) {
        if (auto* window = juce::TopLevelWindow::getTopLevelWindow(i)) {
            relayoutRecursively(*window);
            window->repaint();
        }
    }
}

void MainWindow::applyFontFromConfig() {
    const auto& config = Config::getInstance();
    const auto& family = config.getUIFontFamily();
    const auto scale = config.getUIFontScale();
    if (family == appliedFontFamily_ && scale == appliedFontScale_)
        return;
    appliedFontFamily_ = family;
    appliedFontScale_ = scale;

    // FontManager resolves the family and scale live; broadcast a look-and-feel
    // change so every component re-fetches its fonts and repaints. Components
    // that fetch fonts in paint()/lookAndFeelChanged update immediately; the few
    // that cache a juce::Font at construction pick it up on their next rebuild.
    refreshThemedLookAndFeels();
}

void MainWindow::applyThemeFromConfig() {
    const auto& requestedTheme = Config::getInstance().getTheme();
    if (requestedTheme == appliedTheme_)
        return;

    const auto result = applyThemeById(requestedTheme);
    for (const auto& warning : result.warnings)
        DBG("[Theme] " << requestedTheme << ": " << warning);
    if (!result.ok)
        DBG("[Theme] Unknown/invalid theme '" << requestedTheme << "'; using dark");

    refreshThemedLookAndFeels();

    // Hot-reload only makes sense for editable user files; built-ins never
    // change on disk, so disarm the watcher when one is selected. After a
    // failed load, keep watching the requested file (sourceFile is the
    // candidate path) so fixing or creating it recovers without a restart.
    if (result.sourceFile != juce::File()) {
        activeThemeFile_ = result.sourceFile;
        if (themeWatcher_ == nullptr)
            themeWatcher_ =
                std::make_unique<ThemeFileWatcher>([this]() { onActiveThemeFileChanged(); });
        themeWatcher_->watch(activeThemeFile_);
    } else if (themeWatcher_ != nullptr) {
        themeWatcher_->stop();
    }

    // Record what is actually installed: the requested theme on success, the
    // dark fallback otherwise. Recording the failed request would make the
    // requested == applied early-return above swallow every later attempt to
    // re-apply the same id after the user fixes the file.
    appliedTheme_ = result.ok ? requestedTheme : ThemeManager::kDarkThemeId;
}

void MainWindow::onActiveThemeFileChanged() {
    const auto warnings = reapplyUserThemeFile(activeThemeFile_);
    if (!warnings)
        return;  // a bad in-progress edit; keep the last good palette on screen

    for (const auto& warning : *warnings)
        DBG("[Theme] hot-reload " << activeThemeFile_.getFileName() << ": " << warning);

    // The watched file always belongs to the currently-configured theme, so a
    // successful (re)load means that theme is now installed. Keep the dedupe
    // key in step: after a failed initial load it still says "dark".
    appliedTheme_ = Config::getInstance().getTheme();

    refreshThemedLookAndFeels();
}

void MainWindow::refreshThemedLookAndFeels() {
    if (auto* lookAndFeel =
            dynamic_cast<juce::LookAndFeel_V4*>(&juce::LookAndFeel::getDefaultLookAndFeel())) {
        ActiveTheme::applyToLookAndFeel(*lookAndFeel);
    }
    ActiveTheme::applyToLookAndFeel(daw::ui::DialogLookAndFeel::getInstance());
    ActiveTheme::applyToLookAndFeel(daw::ui::SettingsLookAndFeel::getInstance());
    ActiveTheme::applyToLookAndFeel(daw::ui::SmallButtonLookAndFeel::getInstance());
    ActiveTheme::applyToLookAndFeel(daw::ui::FlatTabButtonLookAndFeel::getInstance());
    ActiveTheme::applyToLookAndFeel(daw::ui::SmallComboBoxLookAndFeel::getInstance());
    // Not an ActiveTheme::applyToLookAndFeel target: it pushes its own scrollbar
    // colour into its table, which no repaint would refresh.
    daw::ui::FileBrowserLookAndFeel::getInstance().refreshThemeColours();

#if JUCE_WINDOWS
    // Keep native chrome in step with live theme changes. DWM expects FALSE
    // for a light title bar and TRUE for Dark/High Contrast.
    if (auto* peer = getPeer()) {
        if (auto hwnd = static_cast<HWND>(peer->getNativeHandle())) {
            BOOL useDarkMode = ThemeManager::isLightTheme() ? FALSE : TRUE;
            DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &useDarkMode,
                                  sizeof(useDarkMode));
        }
    }
#endif

    // Theme colours live in both JUCE colour IDs and custom paint code. A
    // look-and-feel change reaches every child so controls that cache colours
    // can refresh, while repaint covers direct ActiveTheme lookups at paint time.
    for (int i = juce::TopLevelWindow::getNumTopLevelWindows(); --i >= 0;) {
        if (auto* window = juce::TopLevelWindow::getTopLevelWindow(i))
            window->sendLookAndFeelChange();
    }
}

void MainWindow::closeButtonPressed() {
    juce::JUCEApplication::getInstance()->systemRequestedQuit();
}

// A window's background is a per-component colour override, so it survives the
// look-and-feel change that repaints everything else and would keep the palette
// the window was constructed under. It is not hidden behind the content either:
// the in-window menu bar (Windows and Linux) draws its fill at 40% alpha, so the
// stale colour shows straight through as a strip along the top of the window.
void MainWindow::lookAndFeelChanged() {
    juce::DocumentWindow::lookAndFeelChanged();
    setBackgroundColour(ActiveTheme::getBackgroundColour());
}

void MainWindow::applyPanelVisibilityFromConfig() {
    if (!mainComponent)
        return;
    auto& config = Config::getInstance();
    mainComponent->leftPanelCollapsed = config.getLeftPanelCollapsed();
    mainComponent->rightPanelCollapsed = config.getRightPanelCollapsed();
    mainComponent->bottomPanelCollapsed = config.getBottomPanelCollapsed();
    mainComponent->resized();
}

void MainWindow::applyLayoutFromConfig() {
    if (!mainComponent)
        return;
    MenuManager::getInstance().menuItemsChanged();
    if (mainComponent->mainView)
        mainComponent->mainView->resized();
}

juce::ApplicationCommandManager& MainWindow::getCommandManager() {
    jassert(mainComponent != nullptr);
    return mainComponent->getCommandManager();
}

void MainWindow::updateWindowTitle() {
    auto& pm = ProjectManager::getInstance();
    juce::String title = extensions::currentEdition().productName;
    if (pm.hasOpenProject()) {
        auto name = pm.getProjectName();
        if (name.isNotEmpty())
            title += " - " + name;
        if (pm.isDirty())
            title += " *";
    }
    setName(title);
}

namespace {
/** @brief Whether a track and everything nested under it hold no clips. */
bool holdsNoClips(const TrackManager& tracks, TrackId trackId) {
    if (!ClipManager::getInstance().getClipsOnTrack(trackId).empty())
        return false;
    const auto* track = tracks.getTrack(trackId);
    return track == nullptr || std::ranges::all_of(track->childIds, [&tracks](TrackId child) {
        return holdsNoClips(tracks, child);
    });
}

/** @brief Simple headers open a project with clip-less child rows (drum pads, outputs) folded. */
void collapseEmptyChildRows() {
    auto& tracks = TrackManager::getInstance();
    std::vector<TrackId> toCollapse;
    for (const auto& track : tracks.getTracks()) {
        const auto empty = [&tracks](TrackId child) { return holdsNoClips(tracks, child); };
        if (track.hasChildren() && !track.isCollapsedIn(ViewMode::Arrange) &&
            std::ranges::all_of(track.childIds, empty))
            toCollapse.push_back(track.id);
    }
    for (auto id : toCollapse)
        tracks.setTrackCollapsed(id, true);
}
}  // namespace

void MainWindow::rememberSongRevision() {
    const auto file = ProjectManager::getInstance().getCurrentProjectFile();
    ruin_song::disk.reset(file);
    const bool linked = file.getFileName().equalsIgnoreCase("Song.mgd") &&
                        file.getParentDirectory().getFileName().equalsIgnoreCase("master");
    if (mainComponent && mainComponent->studioBar_ && (!linked || linkedSong_ != file)) {
        const auto scope = file == juce::File{} ? juce::var{} :
            juce::JSON::parse(file.withFileExtension(".ost-scope.json"));
        auto title = scope.getProperty("title", "").toString();
        auto detail = scope.getProperty("detail", "").toString();
        if (linked) {
            title = "SONG  /  GLOBAL";
            detail = "Instrument, FX and mixer: all sections on this track     |     MIDI: clip     |     Automation: lane range     |     Master: entire song";
        }
        const int target = scope.getProperty("track", -1);
        if (ruin_song::current.file != file || ruin_song::current.title != title ||
            ruin_song::current.detail != detail || ruin_song::current.track != target)
            ruin_song::current.set(file, title, detail, target);
        mainComponent->studioBar_->setEditScope(title, detail);
        mainComponent->resized();
    }
    linkedSong_ = linked ? file : juce::File{};
    const bool scoped = file != juce::File{} && file.withFileExtension(".ost-scope.json").existsAsFile();
    reloadable_ = linked || scoped ? file : juce::File{};
    songRevision_ = reloadable_ != juce::File{} ? file.getLastModificationTime() : juce::Time{};
}

void MainWindow::followOSTSelection() {
    if (focusFile_ == juce::File{} || !mainComponent || !mainComponent->mainView)
        return;
    const auto stamp = focusFile_.getLastModificationTime();
    if (stamp == focusStamp_ || stamp == juce::Time{})
        return;
    const auto current = ProjectManager::getInstance().getCurrentProjectFile();
    if (current == juce::File{} || current.withFileExtension(".ost-focus.json") != focusFile_)
        return;
    auto& timeline = mainComponent->mainView->getTimelineController();
    if (!ruin_prompts::enabled && mainComponent->mainView->getWidth() <= 0)
        return;
    focusStamp_ = stamp;
    if (focusFile_.getSize() > 4096)
        return;
    const auto focus = juce::JSON::parse(focusFile_);
    const double first = focus.getProperty("first", -1.0);
    const double last = focus.getProperty("last", -1.0);
    if (!StudioBar::focusSection(timeline, first, last))
        return;
    ruin_song::current.select(current, first, last, focus.getProperty("section", "").toString(),
                              linkedSong_ != juce::File{});
    if (linkedSong_ != juce::File{}) {
        const auto label = focus.getProperty("section", "").toString().substring(0, 45);
        mainComponent->studioBar_->setEditScope("SONG  /  " + label,
            "ALL SECTIONS   Instrument, FX and track mix       |       LOCAL   Clip notes and automation range       |       GLOBAL   Master");
    }
}

void MainWindow::checkSongRevision() {
    if (ruin_prompts::enabled) return;
    if (reloadable_ == juce::File{} || !reloadable_.existsAsFile())
        return;
    const auto revision = reloadable_.getLastModificationTime();
    if (revision == songRevision_ || juce::Time::getCurrentTime() - revision < juce::RelativeTime::seconds(1))
        return;
    auto& projects = ProjectManager::getInstance();
    if (projects.getCurrentProjectFile() != reloadable_)
        return;
    songRevision_ = revision;
    if (projects.isDirty()) {
        daw::ui::Toast::showGlobal("OST Maker changed " + reloadable_.getFileName() +
                                       ". Save As to keep your edits before reopening.", 9000);
        return;
    }
    songPromptActive_ = true;
    ruin_prompts::confirm(juce::MessageBoxIconType::QuestionIcon, "Samurai OST Maker",
        reloadable_.getFileName() + " changed on disk. Reload the updated arrangement and devices?",
        "Reload song", "Keep open",
        [safe = juce::Component::SafePointer<MainWindow>(this), file = reloadable_,
         generation = projectOpenGeneration_, revision](int result) {
            if (!safe)
                return;
            safe->songPromptActive_ = false;
            auto& pm = ProjectManager::getInstance();
            if (result == 1 && safe->projectOpenGeneration_ == generation &&
                pm.getCurrentProjectFile() == file && !pm.isDirty() &&
                file.getLastModificationTime() == revision)
                safe->openProjectFile(file);
        });
}

void MainWindow::projectOpened(const ProjectInfo&) {
    rememberSongRevision();
    const auto opened = ProjectManager::getInstance().getCurrentProjectFile();
    focusStamp_ = juce::Time{};
    focusFile_ = juce::File{};
    if (opened != juce::File{} && mainComponent && mainComponent->studioBar_) {
        if (linkedSong_ != juce::File{} || opened.withFileExtension(".ost-scope.json").existsAsFile())
            focusFile_ = opened.withFileExtension(".ost-focus.json");
        const auto scope = juce::JSON::parse(opened.withFileExtension(".ost-scope.json"));
        const auto id = static_cast<int>(scope.getProperty("track", -1));
        if (id >= 0 && TrackManager::getInstance().getTrack(id)) {
            mainComponent->studioBar_->onTrackChosen(id);
            if (!ruin_prompts::enabled)
                mainComponent->getCommandManager().invokeDirectly(CommandIDs::showTrackChain, true);
        }
    }
    updateWindowTitle();
    if (Config::getInstance().getSimpleTrackHeaders())
        collapseEmptyChildRows();
    const auto generation = ++projectOpenGeneration_;
    if (!ProjectManager::getInstance().interactiveRecoveryAllowedForCurrentOpen())
        return;
    const auto safeThis = juce::Component::SafePointer<MainWindow>(this);
    // The project-open notification arrives before the async completion callback
    // dismisses the loading overlay. Defer the snapshot so recovery UI cannot
    // open behind that overlay, then keep filesystem probes off the message thread.
    juce::MessageManager::callAsync([safeThis, generation] {
        if (safeThis == nullptr || !safeThis->isCurrentProjectGeneration(generation))
            return;

        auto referenced = ProjectManager::getInstance().getReferencedMediaFiles();
        juce::Thread::launch([safeThis, generation, referenced = std::move(referenced)]() mutable {
            auto missing = ProjectManager::findMissingMediaFiles(referenced);
            juce::MessageManager::callAsync(
                [safeThis, generation, missing = std::move(missing)]() mutable {
                    if (safeThis != nullptr && safeThis->isCurrentProjectGeneration(generation))
                        safeThis->offerMissingMediaRecovery(std::move(missing), generation);
                });
        });
    });
}

void MainWindow::projectSaved(const ProjectInfo&) {
    rememberSongRevision();
    updateWindowTitle();
}

void MainWindow::projectClosed() {
    ruin_song::disk.reset({});
    ruin_song::current.set({}, {}, {});
    linkedSong_ = juce::File{};
    reloadable_ = juce::File{};
    focusFile_ = juce::File{};
    if (mainComponent && mainComponent->studioBar_) {
        mainComponent->studioBar_->setEditScope({}, {});
        mainComponent->resized();
    }
    ++projectOpenGeneration_;
    updateWindowTitle();
}

void MainWindow::projectDirtyStateChanged(bool) {
    updateWindowTitle();
}

// MainComponent implementation
MainWindow::MainComponent::MainComponent(AudioEngine* externalEngine) {
    juce::Logger::writeToLog("[MainComponent] Constructor started");
    setWantsKeyboardFocus(true);

    applyTooltipsFromConfig();

    // Register this component as a command target for keyboard shortcuts
    commandManager.registerAllCommandsForTarget(this);

    // Context-aware command resolution (#25): leave the first target unset so
    // ApplicationCommandManager resolves from the focused component up the
    // ApplicationCommandTarget chain. MainComponent is the top-level target
    // every child walks up to, so global shortcuts (Cmd+Z, save, play...)
    // still resolve from anywhere; a focused view that implements
    // ApplicationCommandTarget (and chains getNextCommandTarget() back here)
    // can intercept its own context commands first. With MainComponent as the
    // only target today this is behaviour-neutral.
    commandManager.setFirstCommandTarget(nullptr);

    // Register command manager key mappings on this component so that
    // registered shortcuts (Cmd+Z, Cmd+Shift+Z, etc.) are handled
    // globally when key events bubble up to this top-level component.
    addKeyListener(commandManager.getKeyMappings());

    // Now that the commands (and their default keys) are registered, load any
    // user shortcut remaps and keep them persisted on change (#20).
    keyMappingStore_ = std::make_unique<KeyMappingStore>(commandManager);
    keyMappingStore_->restore();

    // Let the menu bar render its shortcut hints from these (live) mappings
    // instead of hardcoded per-platform strings (#1352).
    MenuManager::getInstance().setCommandManager(&commandManager);

    // Plugin editor windows are separate top-level windows in the engine layer,
    // outside this component's key chain. Inject the command manager so they can
    // route unconsumed keys (Space = play/stop, etc.) back to the transport.
    daw::audio::engine_adapter::EngineExternalDevice::setApplicationCommands(&commandManager, this);
    // MAGDA's own floating windows route unconsumed keys the same way.
    setAppShortcuts(&commandManager, this);
    setFloatingWindowOwner(this);
    EditorAutomation::onCreate = [](const ChainNodePath& path, int slot, float value) {
        createTimelineAutomationClip(ControlTarget::pluginParam(path, slot), value);
    };
    // Each plugin editor is also photographed for its card in the plugin gallery.
    daw::audio::engine_adapter::EngineExternalDevice::setFloatingWindowHooks(
        +[](juce::Component& window) {
            floatOverMainWindow(window);
            plugin_thumbs::editorOpened(window);
        },
        &releaseToMainWindow);

    // Use external engine if provided, otherwise create our own
    if (externalEngine) {
        externalAudioEngine_ = externalEngine;  // Store external engine pointer
        juce::Logger::writeToLog("[MainComponent] Using external audio engine");
    } else {
        // Create audio engine FIRST (before creating views that need it)
        juce::Logger::writeToLog("[MainComponent] Creating internal audio engine...");
        audioEngine_ = createDefaultAudioEngine();
        if (!audioEngine_->initialize()) {
            juce::Logger::writeToLog("[MainComponent] WARNING: Failed to initialize audio engine");
        }
        externalEngine = audioEngine_.get();
        juce::Logger::writeToLog("[MainComponent] Internal audio engine created");
    }

    // Initialize TrackManager with audio engine for routing operations
    TrackManager::getInstance().setAudioEngine(externalEngine);

    // Initialize panel sizes from LayoutConfig, scaled to display size
    auto& layout = LayoutConfig::getInstance();

    // Scale side panel defaults based on screen width
    if (const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()) {
        int screenWidth = display->userBounds.toNearestInt().getWidth();
        if (screenWidth >= 2560) {  // Large display (1440p+)
            leftPanelWidth = rightPanelWidth = 400;
        } else if (screenWidth >= 1920) {  // Full HD
            leftPanelWidth = rightPanelWidth = 350;
        } else {
            leftPanelWidth = rightPanelWidth = layout.defaultLeftPanelWidth;
        }
        bottomPanelHeight = layout.defaultBottomPanelHeight;
    } else {
        leftPanelWidth = rightPanelWidth = layout.defaultLeftPanelWidth;
        bottomPanelHeight = layout.defaultBottomPanelHeight;
    }

    // Listen for debug settings changes
    daw::ui::DebugSettings::getInstance().addListener([this]() {
        bottomPanelHeight = daw::ui::DebugSettings::getInstance().getBottomPanelHeight();
        resized();
    });

    // Initialize panel visibility and collapse state from Config
    auto& config = Config::getInstance();
    leftPanelVisible = config.getShowLeftPanel();
    rightPanelVisible = config.getShowRightPanel();
    bottomPanelVisible = config.getShowBottomPanel();

    // Restore persisted collapse state
    leftPanelCollapsed = config.getLeftPanelCollapsed();
    rightPanelCollapsed = config.getRightPanelCollapsed();
    bottomPanelCollapsed = config.getBottomPanelCollapsed();

    // Restore persisted panel sizes (0 = use defaults already set above)
    // Clamp against layout constraints to handle stale config values
    if (config.getLeftPanelWidth() > 0)
        leftPanelWidth = juce::jmax(layout.minPanelWidth, config.getLeftPanelWidth());
    if (config.getRightPanelWidth() > 0)
        rightPanelWidth = juce::jmax(layout.minPanelWidth, config.getRightPanelWidth());
    if (config.getBottomPanelHeight() > 0)
        bottomPanelHeight = juce::jmax(layout.minBottomPanelHeight, config.getBottomPanelHeight());

    // Create panels
    juce::Logger::writeToLog("[MainComponent] Creating TransportPanel...");
    transportPanel = std::make_unique<TransportPanel>();
    addAndMakeVisible(*transportPanel);
    studioBar_ = std::make_unique<StudioBar>(commandManager);
    studioBar_->onWorkspace = [this](int id) { openProductionView(id); };
    studioBar_->onTrackChosen = [this](TrackId id) {
        SelectionManager::getInstance().selectTrack(id);
        if (currentViewMode == ViewMode::Mix) {
            mixerView->revealChannel(id);
        } else if (showsTimeline(currentViewMode)) {
            const auto& ids = mainView->getTrackContentPanel()->getVisibleTrackIds();
            const auto it = std::ranges::find(ids,id);
            if (it != ids.end())
                mainView->scrollToTrack(static_cast<int>(it - ids.begin()));
        }
    };
    studioBar_->onToggleAI = [this] {
        auto& panels = daw::ui::PanelController::getInstance();
        const auto location = daw::ui::PanelLocation::Right;
        if (leftPanelVisible && !leftPanelCollapsed &&
            panels.getPanelState(location).getActiveContentType() ==
                daw::ui::PanelContentType::AIChatConsole)
            panels.setCollapsed(location, true);
        else
            commandManager.invokeDirectly(CommandIDs::showAIChat, false);
    };
    studioBar_->onToggleAnalyzer = [this] { toggleAnalyzer(); };
    studioBar_->onHidePanel = [this](int id) {
        if (id == CommandIDs::showPluginBrowser)
            showPluginGallery(false);
        else if (id == CommandIDs::showSampleBrowser)
            daw::ui::PanelController::getInstance().setCollapsed(daw::ui::PanelLocation::Left, true);
        else
            setBottomPanelCollapsed(true);
        resized();
    };
    addAndMakeVisible(*studioBar_);

    juce::Logger::writeToLog("[MainComponent] Creating LeftPanel...");
    leftPanel = std::make_unique<LeftPanel>();
    leftPanel->setAudioEngine(externalEngine);
    leftPanel->onActiveContentChanged = [this] { syncStudioBar(); };
    leftPanel->onCollapseChanged = [this](bool collapsed) {
        leftPanelCollapsed = collapsed;
        resized();
    };
    addAndMakeVisible(*leftPanel);

    juce::Logger::writeToLog("[MainComponent] Creating RightPanel...");
    rightPanel = std::make_unique<RightPanel>();
    rightPanel->setAudioEngine(externalEngine);
    rightPanel->onActiveContentChanged = [this] { syncStudioBar(); };
    rightPanel->onCollapseChanged = [this](bool collapsed) {
        rightPanelCollapsed = collapsed;
        resized();
    };
    addAndMakeVisible(*rightPanel);

    juce::Logger::writeToLog("[MainComponent] Creating BottomPanel...");
    bottomPanel = std::make_unique<BottomPanel>();
    bottomPanel->setAudioEngine(externalEngine);
    bottomPanel->onCollapseChanged = [this](bool collapsed) {
        bottomPanelCollapsed = collapsed;
        resized();
    };
    bottomPanel->onFullscreenToggleRequested = [this]() { toggleEditorFullscreen(); };
    // A tab may switch during setup, before the footer and resize handles exist.
    bottomPanel->onActiveContentChanged = [this]() {
        if (footerBar != nullptr && bottomResizer != nullptr)
            resized();
    };
    bottomPanel->onHeaderDoubleClick = [this]() {
        auto& layout = LayoutConfig::getInstance();
        // Ask the active content for its preferred height. Falls back to
        // the layout default if the content returns 0 (no preference).
        int optimalHeight = bottomPanel->getPanelHeightRange().ideal;
        if (auto* content = bottomPanel->getActiveContent(); optimalHeight <= 0 && content)
            optimalHeight = content->getOptimalPanelHeight(getHeight());
        if (optimalHeight <= 0)
            optimalHeight = layout.defaultBottomPanelHeight;
        int maxHeight = static_cast<int>(getHeight() * layout.maxBottomPanelRatio);
        const int minHeight = minimumBottomPanelHeight();
        bottomPanelHeight =
            juce::jlimit(minHeight, juce::jmax(minHeight, maxHeight), optimalHeight);
        setBottomPanelCollapsed(false);
        resized();
    };
    addAndMakeVisible(*bottomPanel);

    juce::Logger::writeToLog("[MainComponent] Creating FooterBar...");
    footerBar = std::make_unique<FooterBar>(&commandManager);
    footerBar->onControllersClicked = [] { SettingsWindow::show(SettingsSectionId::Controllers); };
    footerBar->onLocalModelsClicked = [] { SettingsWindow::show(SettingsSectionId::AI, "Local"); };
    footerBar->onAbletonLinkClicked = [] {
        SettingsWindow::show(SettingsSectionId::Connections,
                             magda::technicalText(magda::TechnicalTextToken::AbletonLink));
    };
    addAndMakeVisible(*footerBar);

    // Create views (now audioEngine is valid - use externalEngine which points to either external
    // or internal)
    juce::Logger::writeToLog("[MainComponent] Creating MainView...");
    mainView = std::make_unique<MainView>(externalEngine);
    addAndMakeVisible(*mainView);
    juce::Logger::writeToLog("[MainComponent] MainView created");

    juce::Logger::writeToLog("[MainComponent] Creating SessionView...");
    sessionView = std::make_unique<SessionView>();
    sessionView->setTimelineController(&mainView->getTimelineController());
    sessionView->setAudioEngine(externalEngine);
    addChildComponent(*sessionView);

    // Wire timeline controller to panels (for inspector tempo updates)
    leftPanel->setTimelineController(&mainView->getTimelineController());
    rightPanel->setTimelineController(&mainView->getTimelineController());
    bottomPanel->setTimelineController(&mainView->getTimelineController());

    juce::Logger::writeToLog("[MainComponent] Creating MixerView...");
    mixerView = std::make_unique<MixerView>(externalEngine);
    addChildComponent(*mixerView);
    masterDesk_ = std::make_unique<MasterDesk>();
    masterDesk_->connect([this] {
        SelectionManager::getInstance().selectTrack(MASTER_TRACK_ID);
        showBottomPanelContent(daw::ui::PanelContentType::TrackChain);
    }, [this] { commandManager.invokeDirectly(CommandIDs::exportAudio, true); });
    addChildComponent(*masterDesk_);
    addChildComponent(mixerView->masterAnalyzer());
    mixerView->onAnalyzerChanged = [this] { resized(); };
    mixerView->masterAnalyzer().onToggleFloating = [this] {
        auto& config = Config::getInstance();
        config.setAnalyzerFloating(!config.getAnalyzerFloating());
        config.save();
        resized();
    };
    daw::ui::PluginBrowserContent::onOpenGallery = [this] { showPluginGallery(true); };
    daw::ui::PluginBrowserContent::onShowTrackChain = [this] {
        showBottomPanelContent(daw::ui::PanelContentType::TrackChain);
    };
    juce::Logger::writeToLog("[MainComponent] MixerView created");

    SettingsWindow::setContext(&commandManager, getAudioEngine());
    setSettingsOpener(&SettingsWindow::show);

    focusTracker_ = std::make_unique<daw::ui::PanelFocusTracker>(*this);
    focusTracker_->addRegion(*mainView, daw::ui::FocusRegion::Content);
    focusTracker_->addRegion(*sessionView, daw::ui::FocusRegion::Content);
    focusTracker_->addRegion(*mixerView, daw::ui::FocusRegion::Content);
    focusTracker_->addRegion(*bottomPanel, daw::ui::FocusRegion::Bottom);
    focusTracker_->addRegion(*leftPanel, daw::ui::FocusRegion::Left);
    focusTracker_->addRegion(*rightPanel, daw::ui::FocusRegion::Right);

    // Wire up callbacks between views and transport
    mainView->onLoopRegionChanged = [this](double start, double end, bool enabled) {
        transportPanel->setLoopRegion(start, end, enabled);
    };
    mainView->onPlayheadPositionChanged = [this](double position) {
        transportPanel->setPlayheadPosition(position);
        // Follow the tempo curve: show the BPM at the playhead, not a static
        // scalar. Walks the tempo map (constant tempo -> unchanged readout).
        // Not under a sync source: the tempo is flat, and the map carries its phase nudges.
        const auto* tm = mainView->getTimelineController().tempoMap();
        const auto synced = (linkSession_ && linkSession_->isEnabled()) ||
                            (clockFollower_ && clockFollower_->isEnabled());
        if (tm != nullptr && !synced)
            transportPanel->setLiveTempoDisplay(tm->bpmAt(tm->timeToBeat(position)));
    };
    mainView->onTimeSelectionChanged = [this](double start, double end, bool hasTimeSelection) {
        transportPanel->setTimeSelection(start, end, hasTimeSelection);
        // Refresh menu enabled state so Copy/Duplicate/Delete reflect time selection
        bool hasSelection = hasTimeSelection;
        if (!hasSelection) {
            // Check if there's still a clip or note selection
            hasSelection = !SelectionManager::getInstance().getSelectedClips().empty() ||
                           SelectionManager::getInstance().getNoteSelection().isValid();
        }
        bool isPlaying = false, isRecording = false, isLooping = false, hasEditCursor = false;
        if (mainView) {
            const auto& ts = mainView->getTimelineController().getState();
            isPlaying = ts.playhead.isPlaying;
            isRecording = ts.playhead.isRecording;
            isLooping = ts.loop.enabled;
            hasEditCursor = ts.editCursorPosition >= 0;
        }
        MenuManager::getInstance().updateMenuStates(
            false, false, hasSelection, hasEditCursor, leftPanelVisible, rightPanelVisible,
            bottomPanelVisible, isPlaying, isRecording, isLooping);
    };
    mainView->onEditCursorChanged = [this](double position) {
        transportPanel->setEditCursorPosition(position);
    };
    mainView->onPunchRegionChanged = [this](double start, double end, bool punchInEnabled,
                                            bool punchOutEnabled) {
        transportPanel->setPunchRegion(start, end, punchInEnabled, punchOutEnabled);
    };
    mainView->onGridQuantizeChanged = [this](bool autoGrid, int numerator, int denominator,
                                             bool isBars) {
        transportPanel->setGridQuantize(autoGrid, numerator, denominator, isBars);
    };
    mainView->onTempoChanged = [this](double bpm) { transportPanel->setTempo(bpm); };
    mainView->onTimeSignatureChanged = [this](int numerator, int denominator) {
        transportPanel->setTimeSignature(numerator, denominator);
    };

    // Wire clip render callback (handles both single and multi-clip render)
    mainView->onClipRenderRequested = [this](ClipId clipId) {
        auto* engine = getAudioEngine();
        if (!engine) {
            DBG("RenderClip: no audio engine available");
            return;
        }

        auto& selectionManager = SelectionManager::getInstance();
        auto& clipManager = ClipManager::getInstance();
        auto selectedClips = selectionManager.getSelectedClips();

        if (selectedClips.size() > 1) {
            // Multi-clip render: filter to audio clips, compound operation
            std::vector<ClipId> audioClips;
            for (auto cid : selectedClips) {
                auto* c = clipManager.getClip(cid);
                if (c && c->isAudio())
                    audioClips.push_back(cid);
            }
            if (audioClips.empty())
                return;

            UndoManager::getInstance().beginCompoundOperation(tr("main_window.undo.render_clips"));
            std::vector<ClipId> newClips;
            for (auto cid : audioClips) {
                auto cmd = std::make_unique<RenderClipCommand>(cid, engine);
                auto* cmdPtr = cmd.get();
                UndoManager::getInstance().executeCommand(std::move(cmd));
                if (cmdPtr->wasSuccessful()) {
                    newClips.push_back(cmdPtr->getNewClipId());
                }
            }
            UndoManager::getInstance().endCompoundOperation();

            if (!newClips.empty()) {
                std::unordered_set<ClipId> newSelection(newClips.begin(), newClips.end());
                selectionManager.selectClips(newSelection);
            }
        } else {
            // Single clip render
            auto cmd = std::make_unique<RenderClipCommand>(clipId, engine);
            auto* cmdPtr = cmd.get();
            UndoManager::getInstance().executeCommand(std::move(cmd));

            if (cmdPtr->wasSuccessful()) {
                selectionManager.selectClip(cmdPtr->getNewClipId());
            }
        }
    };

    // A track header's double-click has already selected it, so the expanded panel shows its chain.
    mainView->onTrackChainRequested = [this]() {
        showBottomPanelContent(daw::ui::PanelContentType::TrackChain);
    };
    // Wire render time selection callback
    mainView->onRenderTimeSelectionRequested = [this]() {
        getCommandManager().invokeDirectly(CommandIDs::renderTimeSelection, false);
    };

    // Wire ripple time-editing callbacks
    mainView->onInsertTimeRequested = [this]() {
        getCommandManager().invokeDirectly(CommandIDs::insertTime, false);
    };
    mainView->onDuplicateTimeRangeRequested = [this]() {
        getCommandManager().invokeDirectly(CommandIDs::duplicateTimeRange, false);
    };
    mainView->onDuplicateLoopRangeRequested = [this]() {
        getCommandManager().invokeDirectly(CommandIDs::duplicateLoopRange, false);
    };
    mainView->onSplitAllTracksAtCursorRequested = [this]() {
        getCommandManager().invokeDirectly(CommandIDs::splitAllTracksAtCursor, false);
    };
    mainView->onCopyTimeRangeRequested = [this]() {
        getCommandManager().invokeDirectly(CommandIDs::copyTimeRange, false);
    };
    mainView->onCutTimeRangeRequested = [this]() {
        getCommandManager().invokeDirectly(CommandIDs::cutTimeRange, false);
    };
    mainView->onDeleteTimeRangeRequested = [this]() {
        getCommandManager().invokeDirectly(CommandIDs::deleteTimeRange, false);
    };
    mainView->onCopyLoopRangeRequested = [this]() {
        getCommandManager().invokeDirectly(CommandIDs::copyLoopRange, false);
    };
    mainView->onCutLoopRangeRequested = [this]() {
        getCommandManager().invokeDirectly(CommandIDs::cutLoopRange, false);
    };
    mainView->onDeleteLoopRangeRequested = [this]() {
        getCommandManager().invokeDirectly(CommandIDs::deleteLoopRange, false);
    };
    mainView->onPasteRippleRequested = [this]() {
        getCommandManager().invokeDirectly(CommandIDs::pasteRipple, false);
    };

    // Time selections and clip placement are authoritative in beats. Keep the
    // bounce range in beats until ClipCommands converts it for the
    // seconds-based renderer.
    auto getBounceRange = [this]() -> BounceRange {
        BounceRange timeSelection;
        bool hasActiveTimeSelection = false;
        if (mainView) {
            const auto& selection = mainView->getTimelineController().getState().selection;
            hasActiveTimeSelection = selection.isVisuallyActive() && !selection.automationOnly;
            if (hasActiveTimeSelection)
                timeSelection = {selection.startBeats, selection.endBeats};
        }

        std::vector<ClipInfo> selectedArrangementClips;
        for (const auto clipId : SelectionManager::getInstance().getSelectedClips()) {
            const auto* clip = ClipManager::getInstance().getClip(clipId);
            if (!clip || clip->view != ClipView::Arrangement)
                continue;
            selectedArrangementClips.push_back(*clip);
        }
        return resolveBounceSelectionRange(timeSelection, hasActiveTimeSelection,
                                           selectedArrangementClips);
    };

    // Wire bounce callbacks
    mainView->onBounceInPlaceRequested = [this, getBounceRange](ClipId clipId) {
        auto* engine = getAudioEngine();
        if (!engine) {
            DBG("BounceInPlace: no audio engine available");
            return;
        }
        auto cmd = std::make_unique<BounceInPlaceCommand>(clipId, engine, getBounceRange());
        // executeCommand always retains the command (undo stack), so reading
        // its error message back afterwards is safe.
        auto* cmdPtr = cmd.get();
        UndoManager::getInstance().executeCommand(std::move(cmd));
        if (auto err = cmdPtr->getErrorMessage(); err.isNotEmpty())
            daw::ui::Toast::showGlobal(err, 5000);
    };

    mainView->onBounceToNewTrackRequested = [this, getBounceRange](ClipId clipId) {
        auto* engine = getAudioEngine();
        if (!engine) {
            DBG("BounceToNewTrack: no audio engine available");
            return;
        }

        // Runs one bounce and returns its error message (empty on success).
        // executeCommand retains the command, so the raw pointer stays valid.
        const auto bounceRange = getBounceRange();
        auto runBounce = [bounceRange](ClipId cid, AudioEngine* eng) -> juce::String {
            auto cmd = std::make_unique<BounceToNewTrackCommand>(cid, eng, bounceRange);
            auto* cmdPtr = cmd.get();
            UndoManager::getInstance().executeCommand(std::move(cmd));
            return cmdPtr->getErrorMessage();
        };

        auto selectedClips = SelectionManager::getInstance().getSelectedClips();
        juce::String error;
        if (selectedClips.size() > 1) {
            // Multi-clip bounce: one new track per selected clip, single undo step.
            UndoManager::getInstance().beginCompoundOperation("Bounce Clips To New Tracks");
            for (auto cid : selectedClips) {
                auto e = runBounce(cid, engine);
                if (error.isEmpty())
                    error = e;  // surface the first failure
            }
            UndoManager::getInstance().endCompoundOperation();
        } else {
            error = runBounce(clipId, engine);
        }
        if (error.isNotEmpty())
            daw::ui::Toast::showGlobal(error, 5000);
    };

    juce::Logger::writeToLog("[MainComponent] Setting up resize handles, view mode, callbacks...");
    setupResizeHandles();
    setupViewModeListener();
    setupAudioEngineCallbacks(externalEngine);
    setupLoadingOverlay();

    // Sync persisted collapse state to PanelController so TabbedPanel UI matches
    // Note: LeftPanel uses PanelLocation::Right and RightPanel uses PanelLocation::Left
    if (leftPanelCollapsed)
        daw::ui::PanelController::getInstance().setCollapsed(daw::ui::PanelLocation::Right, true);
    if (rightPanelCollapsed)
        daw::ui::PanelController::getInstance().setCollapsed(daw::ui::PanelLocation::Left, true);
    if (bottomPanelCollapsed) {
        daw::ui::PanelController::getInstance().setCollapsed(daw::ui::PanelLocation::Bottom, true);
    }

// Enable profiling if environment variable is set
#if JUCE_DEBUG
    if (auto* enableProfiling = std::getenv("MAGDA_ENABLE_PROFILING")) {
        if (std::string(enableProfiling) == "1") {
            magda::PerformanceMonitor::getInstance().setEnabled(true);
            DBG("Performance profiling enabled via MAGDA_ENABLE_PROFILING");
        }
    }
#endif

    // Create and register the global Toast notification overlay
    toast_ = std::make_unique<daw::ui::Toast>();
    addAndMakeVisible(*toast_);
    toast_->toFront(false);
    daw::ui::Toast::setGlobalHost(toast_.get());
    // Bridge non-UI code's notifyUserAlert() to a toast without giving
    // core/engine/audio a link-time dependency on the UI layer (#2395).
    magda::setUserAlertHandler(
        [](const juce::String& message) { daw::ui::Toast::showGlobal(message, 5000); });
    magda::setPluginLoadFailureHandler(
        [this](const juce::String& plugin, const juce::String& reason) {
            if (pendingLoadFailures_.isEmpty())
                juce::MessageManager::callAsync(
                    [safe = juce::Component::SafePointer<MainComponent>(this)] {
                        if (safe != nullptr)
                            safe->warnAboutLoadFailures();
                    });
            pendingLoadFailures_.add(plugin + ": " + reason);
        });

    // Listen for MIDI Learn events to show toast notifications
    magda::MidiLearnCoordinator::getInstance().addListener(this);

    // Select master channel by default so the inspector isn't empty on startup
    SelectionManager::getInstance().selectTrack(MASTER_TRACK_ID);
    juce::Logger::writeToLog("[MainComponent] Constructor complete");
}

void MainWindow::MainComponent::setupResizeHandles() {
    auto& layout = LayoutConfig::getInstance();

    // Left panel resizer
    leftResizer = std::make_unique<ResizeHandle>(ResizeHandle::Horizontal);
    leftResizer->onResize = [this, &layout](int delta) {
        int newWidth = leftPanelWidth + delta;
        if (newWidth < layout.panelCollapseThreshold) {
            leftPanelCollapsed = true;
            leftPanel->setCollapsed(true);
        } else {
            if (leftPanelCollapsed) {
                leftPanelCollapsed = false;
                leftPanel->setCollapsed(false);
            }
            int maxWidth = static_cast<int>(getWidth() * layout.maxLeftPanelRatio);
            leftPanelWidth = juce::jlimit(layout.minPanelWidth, maxWidth, newWidth);
        }
        resized();
    };
    addAndMakeVisible(*leftResizer);

    // Right panel resizer
    rightResizer = std::make_unique<ResizeHandle>(ResizeHandle::Horizontal);
    rightResizer->onResize = [this, &layout](int delta) {
        int newWidth = rightPanelWidth - delta;
        if (newWidth < layout.panelCollapseThreshold) {
            rightPanelCollapsed = true;
            rightPanel->setCollapsed(true);
        } else {
            if (rightPanelCollapsed) {
                rightPanelCollapsed = false;
                rightPanel->setCollapsed(false);
            }
            int maxWidth = static_cast<int>(getWidth() * layout.maxRightPanelRatio);
            rightPanelWidth = juce::jlimit(layout.minPanelWidth, maxWidth, newWidth);
        }
        resized();
    };
    addAndMakeVisible(*rightResizer);

    // Bottom panel resizer
    bottomResizer = std::make_unique<ResizeHandle>(ResizeHandle::Vertical);
    bottomResizer->onDoubleClick=[this]{toggleEditorFullscreen();};
    bottomResizer->onResize = [this, &layout](int delta) {
        // Manual drag exits piano-roll fullscreen so the toggle doesn't
        // jump back to a stale saved height (issue #1282).
        editorFullscreen_ = false;

        int newHeight = bottomPanelHeight - delta;
        if (newHeight < layout.panelCollapseThreshold) {
            setBottomPanelCollapsed(true);
        } else {
            setBottomPanelCollapsed(false);
            int maxHeight = static_cast<int>(getHeight() * layout.maxBottomPanelRatio);
            const int minHeight = minimumBottomPanelHeight();
            bottomPanelHeight =
                juce::jlimit(minHeight, juce::jmax(minHeight, maxHeight), newHeight);
        }
        resized();
    };
    addAndMakeVisible(*bottomResizer);
}

void MainWindow::MainComponent::setupViewModeListener() {
    ViewModeController::getInstance().addListener(this);
    currentViewMode = ViewModeController::getInstance().getViewMode();
    switchToView(currentViewMode);

    // Also listen to selection changes to update menu state
    SelectionManager::getInstance().addListener(this);

    // Listen to track property changes for playback mode updates
    TrackManager::getInstance().addListener(this);
    trackPropertyChanged(INVALID_TRACK_ID);
}

void MainWindow::MainComponent::setupAudioEngineCallbacks(AudioEngine* engine) {
    if (!engine) {
        DBG("Warning: setupAudioEngineCallbacks called with null engine");
        return;
    }

    // Register audio engine as listener on TimelineController
    // This enables the observer pattern: UI -> TimelineController -> AudioEngine
    mainView->getTimelineController().addAudioEngineListener(engine);

    // Inject the position-aware tempo facade (engine -> UI). All beats<->seconds
    // conversions go through this, backed by the engine's tempo sequence.
    mainView->getTimelineController().setTempoMap(engine->tempoMap());

    // Create position timer for playhead updates (AudioEngine -> UI)
    // Timer runs continuously and detects play/stop state changes
    positionTimer_ =
        std::make_unique<PlaybackPositionTimer>(*engine, mainView->getTimelineController());
    positionTimer_->onPlayStateChanged = [this](bool playing) {
        if (transportPanel)
            transportPanel->setPlaybackState(playing);
        if (linkSession_)
            linkSession_->transportChanged(playing);
    };
    positionTimer_->onPhaseWaitChanged = [this](bool waiting) {
        transportPanel->setAbletonLinkWaiting(waiting);
    };
    positionTimer_->onRecordStateChanged = [this](bool recording) {
        if (transportPanel)
            transportPanel->setRecordingState(recording);
    };
    positionTimer_->onSessionPlayheadUpdate =
        [this](const std::unordered_map<ClipId, double>& clipPositions) {
            if (sessionView)
                sessionView->setSessionPlayheadPositions(clipPositions);
        };
    positionTimer_->onCpuUsageUpdate = [this](float cpu, float worstBlock, int xruns,
                                              const juce::String& deviceName, double sampleRate,
                                              int bufferSize) {
        if (transportPanel) {
            transportPanel->setCpuDeadline(worstBlock);
            transportPanel->setCpuUsage(cpu);
            transportPanel->setXrunCount(xruns);
            transportPanel->setAudioDeviceInfo(deviceName, sampleRate, bufferSize);
        }
    };
    transportPanel->onCpuReadoutClicked = [this] {
        auto* engine = getAudioEngine();
        if (engine == nullptr)
            return;
        if (cpuLoadWindow_ == nullptr)
            cpuLoadWindow_ = std::make_unique<daw::ui::CpuLoadWindow>(*engine);
        cpuLoadWindow_->setVisible(true);
        cpuLoadWindow_->toFront(true);
    };
    positionTimer_->onMemoryUpdate = [this](const RecentCaptureMeter& meter) {
        if (transportPanel)
            transportPanel->setMemoryMeter(meter);
    };
    positionTimer_->start();  // Start once and keep running

    // Route Lua-script transport calls through the same TimelineController
    // dispatch the on-screen buttons use, so script play() honours MAGDA's
    // playhead (issue: script play resumed from the engine's stop position
    // instead of editPosition because it bypassed the TimelineController
    // -> locate -> play sequence).
    if (auto* live = dynamic_cast<magda::MagdaApiLive*>(&engine->getMagdaApi())) {
        live->setTransportPlayDispatcher(
            [this]() { mainView->getTimelineController().dispatch(StartPlaybackEvent{}); });
        live->setTransportStopDispatcher(
            [this]() { mainView->getTimelineController().dispatch(StopPlaybackEvent{}); });
        live->setTransportLoopDispatcher([this](bool enabled) {
            // Route straight to the controller event — bypasses
            // MainView::setLoopEnabled's UI-only selection-promotion behavior so
            // a scripted toggle never silently overwrites the saved loop region
            // just because the user happens to have a time selection active.
            mainView->getTimelineController().dispatch(SetLoopEnabledEvent{enabled});
        });
        // While playing, the edit position is only the return point, so the engine moves too.
        live->setTransportSeekDispatcher([this, engine](double beats) {
            auto& timeline = mainView->getTimelineController();
            timeline.dispatch(SetEditPositionBeatsEvent{beats});
            if (engine->isPlaying())
                engine->locate(timeline.getState().beatsToSeconds(beats));
        });
        live->setTransportRecordDispatcher([this, engine](bool recording) {
            if (recording != engine->isRecording())
                mainView->getTimelineController().dispatch(StartRecordEvent{});
        });
        // As the menu's Open and New do: a project opened over the API otherwise kept the
        // previous project's tempo, loop and markers in the timeline, and the engine's loop flag.
        live->setProjectRestorer([this](const ProjectInfo& info) {
            mainView->getTimelineController().restoreProjectState(
                info.tempo, info.timeSignatureNumerator, info.timeSignatureDenominator,
                info.loopEnabled, info.loopStartBeats, info.loopEndBeats, info.markers,
                info.timelineLengthBars);
            mainView->applyInitialZoomForProject(info);
        });
        // A range set behind the controller's back is lost on the next loop toggle.
        live->setProjectLoopRangeDispatcher([this](double startBeats, double endBeats) {
            mainView->getTimelineController().dispatch(
                SetLoopRegionBeatsEvent{startBeats, endBeats, false});
        });
    }

    // Wire transport callbacks - just dispatch events, TimelineController notifies audio engine
    if (capturePanel == nullptr) {
        capturePanel = std::make_unique<CapturePanel>(*engine);
        addChildComponent(*capturePanel);
    }
    transportPanel->onCapture = [this]() { toggleCapturePanel(); };

    transportPanel->onPlay = [this]() {
        mainView->getTimelineController().dispatch(StartPlaybackEvent{});
    };

    transportPanel->onStop = [this]() {
        DBG("[MainWindow] transportPanel->onStop dispatching StopPlaybackEvent");
        mainView->getTimelineController().dispatch(StopPlaybackEvent{});
    };

    transportPanel->onPause = [this]() {
        DBG("[MainWindow] transportPanel->onPause dispatching StopPlaybackEvent");
        mainView->getTimelineController().dispatch(StopPlaybackEvent{});
    };

    transportPanel->onRecord = [this]() {
        mainView->getTimelineController().dispatch(StartRecordEvent{});
    };

    transportPanel->onLoop = [this](bool enabled) {
        mainView->setLoopEnabled(enabled);
        // The button flipped itself first; show what the loop really is now.
        const auto& loop = mainView->getTimelineController().getState().loop;
        transportPanel->setLoopRegion(loop.startTime, loop.endTime, loop.enabled);
    };

    transportPanel->onBackToArrangement = [this]() {
        if (auto* engine = getAudioEngine())
            engine->deactivateAllSessionClips();
    };

    // QWERTY MIDI keyboard — created here, wired to MainWindow via the
    // onQwertyKeyboardToggled callback set in the MainWindow constructor
    // (after setContentOwned) so the key listener registers on the
    // DocumentWindow, not on MainComponent.
    qwertyKeyboard_ = std::make_unique<QwertyMidiKeyboard>();

    transportPanel->onTempoChange = [this](double bpm) {
        mainView->getTimelineController().dispatch(SetTempoEvent{bpm});
    };

    // Both sync sources ask rather than tell, so switching from one to the other leaves the
    // engine with whichever is on, in either order of the two hearing it (#3190).
    linkSession_ = std::make_unique<AbletonLinkSession>(AbletonLinkSession::Hooks{
        .setProjectTempo =
            [this](double bpm) { mainView->getTimelineController().dispatch(SetTempoEvent{bpm}); },
        .followTempoLane = [this](bool) { applySyncSource(); },
        .setPhaseSource = [this](PhaseSource*) { applySyncSource(); },
        .setTransportPlaying =
            [this](bool playing) {
                auto& timeline = mainView->getTimelineController();
                if (playing)
                    timeline.dispatch(StartPlaybackEvent{});
                else
                    timeline.dispatch(StopPlaybackEvent{});
            },
    });
    linkSession_->onStateChanged = [this] {
        transportPanel->setAbletonLink(linkSession_->isEnabled());
        footerBar->setAbletonLink(linkSession_->isEnabled(), linkSession_->numPeers());
    };
    linkSession_->onStateChanged();
    transportPanel->setAbletonLinkPhase([this]() -> std::optional<double> {
        return linkSession_ ? linkSession_->barPhase() : std::nullopt;
    });

    clockFollower_ = std::make_unique<MidiClockFollower>(MidiClockFollower::Hooks{
        .setProjectTempo =
            [this](double bpm) { mainView->getTimelineController().dispatch(SetTempoEvent{bpm}); },
        .playFrom =
            [this](double beat) {
                auto& timeline = mainView->getTimelineController();
                timeline.dispatch(StopPlaybackEvent{});
                timeline.dispatch(SetEditPositionBeatsEvent{beat});
                timeline.dispatch(StartPlaybackEvent{});
            },
        .stopPlaying = [this] { mainView->getTimelineController().dispatch(StopPlaybackEvent{}); },
        .locate =
            [this](double beat) {
                mainView->getTimelineController().dispatch(SetEditPositionBeatsEvent{beat});
            },
    });
    clockFollower_->onStateChanged = [this] { applySyncSource(); };
    applySyncSource();

    transportPanel->onTimeSignatureChange = [this](int numerator, int denominator) {
        mainView->getTimelineController().dispatch(SetTimeSignatureEvent{numerator, denominator});
    };

    transportPanel->onMetronomeToggle = [engine](bool enabled) {
        // Metronome is audio-engine only, not part of timeline state
        engine->setMetronomeEnabled(enabled);
    };

    transportPanel->onCountInModeChange = [engine](int mode) { engine->setCountInMode(mode); };

    // Initialize count-in UI from engine state
    transportPanel->setCountInMode(engine->getCountInMode());

    transportPanel->onSnapToggle = [this](bool enabled) {
        mainView->getTimelineController().dispatch(SetSnapEnabledEvent{enabled});
        // Sync timeline component's snap state
        mainView->syncSnapState();
    };

    transportPanel->onGridQuantizeChange = [this](bool autoGrid, int numerator, int denominator) {
        mainView->getTimelineController().dispatch(
            SetGridQuantizeEvent{autoGrid, numerator, denominator});
    };

    transportPanel->onAutomationWriteToggle = [](bool enabled) {
        AutomationManager::getInstance().setAutomationMode(enabled ? AutomationMode::Write
                                                                   : AutomationMode::Off);
    };
    transportPanel->onAutomationModeChanged = [](AutomationMode mode) {
        AutomationManager::getInstance().setAutomationMode(mode);
    };

    // Navigation callbacks
    transportPanel->onGoHome = [this]() {
        mainView->getTimelineController().dispatch(SetEditPositionEvent{0.0});
    };
    transportPanel->onGoToPrev = [this]() {
        mainView->getTimelineController().dispatch(GoToPreviousMarkerEvent{});
    };
    transportPanel->onGoToNext = [this]() {
        mainView->getTimelineController().dispatch(GoToNextMarkerEvent{});
    };
    transportPanel->onPlayheadEdit = [this](double beats) {
        double bpm = mainView->getTimelineController().getState().tempo.bpm;
        double seconds = (beats * 60.0) / bpm;
        mainView->getTimelineController().dispatch(SetEditPositionEvent{seconds});
    };
    transportPanel->onLoopRegionEdit = [this](double startSec, double endSec) {
        mainView->getTimelineController().dispatch(SetLoopRegionEvent{startSec, endSec});
    };
    transportPanel->onTimeSelectionEdit = [this](double startSec, double endSec) {
        mainView->getTimelineController().dispatch(SetTimeSelectionEvent{startSec, endSec, {}});
    };
    transportPanel->onEditCursorEdit = [this](double positionBeats) {
        mainView->getTimelineController().dispatch(SetEditCursorEvent{positionBeats});
    };

    // Punch in/out callbacks
    transportPanel->onPunchInToggle = [this](bool enabled) {
        mainView->getTimelineController().dispatch(SetPunchInEnabledEvent{enabled});
    };
    transportPanel->onPunchOutToggle = [this](bool enabled) {
        mainView->getTimelineController().dispatch(SetPunchOutEnabledEvent{enabled});
    };
    transportPanel->onPunchRegionEdit = [this](double startSec, double endSec) {
        mainView->getTimelineController().dispatch(SetPunchRegionEvent{startSec, endSec});
    };
}

void MainWindow::MainComponent::setupLoadingOverlay() {
    // Create loading notification (non-blocking, bottom-right corner)
    loadingOverlay_ = std::make_unique<LoadingOverlay>();
    addChildComponent(*loadingOverlay_);

    // Stem separation shows it: live percent while a split runs, fading out
    // when it completes (#1288). Fires on the message thread.
    magda::stems::StemSeparationService::getInstance().setActivityCallback(
        [this](bool running, float progress) {
            if (running) {
                showLoadingMessage(trEllipsis("main_window.loading.splitting_stems") + " " +
                                   juce::String(static_cast<int>(progress * 100.0F)) + "%");
            } else {
                hideLoadingMessage();
            }
        });
}

void MainWindow::MainComponent::warnAboutLoadFailures() {
    const auto failures = std::exchange(pendingLoadFailures_, {});
    const auto single = failures.size() == 1;
    ruin_prompts::alert(juce::MessageBoxIconType::WarningIcon,
        tr(single ? "plugin_settings.dialog.load_failed_title" : "plugin_settings.dialog.load_failed_title_other"),
        tr(single ? "plugin_settings.dialog.load_failed_message" : "plugin_settings.dialog.load_failed_message_other") +
            "\n\n" + failures.joinIntoString("\n"));
}

void MainWindow::MainComponent::applySyncSource() {
    auto* engine = getAudioEngine();
    if (engine == nullptr)
        return;

    PhaseSource* source = nullptr;
    if (linkSession_ && linkSession_->isEnabled())
        source = linkSession_.get();
    else if (clockFollower_ && clockFollower_->isEnabled())
        source = clockFollower_.get();
    engine->setTempoLaneFollowed(source == nullptr);
    engine->setPhaseSource(source);
}

MainWindow::MainComponent::~MainComponent() {
    plugin_thumbs::stopBatch();
    daw::ui::PluginBrowserContent::onShowTrackChain = nullptr;
    daw::ui::PluginBrowserContent::onOpenGallery = nullptr;
    pluginGallery_.reset();
    analyzerWidget_.reset();
    for (auto& window : detached_) if(window){
        window->removeKeyListener(commandManager.getKeyMappings());
        window->clearContentComponent();
        window.reset();
    }
    DBG("    [5d] MainComponent::~MainComponent start");
    // Link's session lets the engine go itself; the follower is let go of here.
    if (clockFollower_ != nullptr && clockFollower_->isEnabled())
        if (auto* engine = getAudioEngine())
            engine->setPhaseSource(nullptr);
    clockFollower_.reset();
    linkSession_.reset();
    setSettingsOpener({});
    SettingsWindow::closeIfOpen();
    SettingsWindow::setContext(nullptr, nullptr);
    focusTracker_.reset();
    cpuLoadWindow_.reset();

    // The stem service outlives us (static singleton); drop its reference to
    // this before members die.
    magda::stems::StemSeparationService::getInstance().setActivityCallback(nullptr);

    // Drop the menu bar's reference to our command manager before it dies.
    MenuManager::getInstance().setCommandManager(nullptr);

    // Save panel collapse state and sizes to Config for persistence. The
    // save() is not optional: nothing else flushes Config on the way out, and
    // the app ends in _exit(), so without it these writes only ever reached
    // the in-memory singleton and every session started on the defaults.
    auto& config = Config::getInstance();
    config.setLeftPanelCollapsed(leftPanelCollapsed);
    config.setRightPanelCollapsed(rightPanelCollapsed);
    config.setBottomPanelCollapsed(bottomPanelCollapsed);
    config.setLeftPanelWidth(leftPanelWidth);
    config.setRightPanelWidth(rightPanelWidth);
    config.setBottomPanelHeight(bottomPanelHeight);
    config.save();

    // Remove command manager key listener before destruction
    removeKeyListener(commandManager.getKeyMappings());
    commandManager.setFirstCommandTarget(nullptr);

    // Stop plugin editor windows referencing this command manager once it's gone.
    daw::audio::engine_adapter::EngineExternalDevice::setApplicationCommands(nullptr, nullptr);
    setAppShortcuts(nullptr, nullptr);
    EditorAutomation::onCreate = nullptr;
    daw::audio::engine_adapter::EngineExternalDevice::setFloatingWindowHooks(nullptr, nullptr);
    setFloatingWindowOwner(nullptr);

    // Stop position timer before destroying
    DBG("    [5e] Stopping position timer...");
    if (positionTimer_) {
        positionTimer_->stop();
        positionTimer_.reset();
    }

    // Unregister audio engine listener before destruction
    DBG("    [5f] Removing audio engine listener...");
    if (audioEngine_ && mainView) {
        mainView->getTimelineController().removeAudioEngineListener(audioEngine_.get());
    }

    DBG("    [5g] Removing ViewModeController listener...");
    ViewModeController::getInstance().removeListener(this);

    DBG("    [5g.1] Removing SelectionManager listener...");
    SelectionManager::getInstance().removeListener(this);

    DBG("    [5g.2] Removing TrackManager listener...");
    TrackManager::getInstance().removeListener(this);

    magda::MidiLearnCoordinator::getInstance().removeListener(this);

    // Clear Toast global host before destroying
    magda::setUserAlertHandler(nullptr);
    magda::setPluginLoadFailureHandler(nullptr);
    daw::ui::Toast::setGlobalHost(nullptr);
    toast_.reset();

    // Explicitly reset unique_ptrs in order to see which one crashes
    DBG("    [5h] Destroying loadingOverlay_...");
    loadingOverlay_.reset();

    // Destroy bottomPanel before mainView — BottomPanel has a ScopedListener
    // on TimelineController (owned by MainView), so it must unregister first.
    DBG("    [5i] Destroying bottomPanel...");
    bottomPanel.reset();

    DBG("    [5j] Destroying mainView...");
    mainView.reset();

    DBG("    [5k] Destroying sessionView...");
    sessionView.reset();

    DBG("    [5l] Destroying mixerView...");
    masterDesk_.reset();
    mixerView.reset();

    DBG("    [5m] Destroying panels...");
    capturePanel.reset();
    studioBar_.reset();
    transportPanel.reset();
    leftPanel.reset();
    rightPanel.reset();
    footerBar.reset();

    DBG("    [5m] Destroying resize handles...");
    leftResizer.reset();
    rightResizer.reset();
    bottomResizer.reset();

    DBG("    [5n] Destroying internal audioEngine_...");
    audioEngine_.reset();

    DBG("    [5o] MainComponent::~MainComponent complete");
}

// ============================================================================
// ApplicationCommandTarget Implementation
// ============================================================================

juce::ApplicationCommandTarget* MainWindow::MainComponent::getNextCommandTarget() {
    // We're the top-level command target
    return nullptr;
}

void MainWindow::MainComponent::paint(juce::Graphics& g) {
    ruin::surface(g, getLocalBounds(), ruin::Surface::panel, ActiveTheme::getBackgroundColour());
}

void MainWindow::MainComponent::resized() {
    auto& layout = LayoutConfig::getInstance();

    // Re-clamp panel sizes to current window dimensions
    const int maxLeftWidth = static_cast<int>(getWidth() * layout.maxLeftPanelRatio);
    const int maxRightWidth = static_cast<int>(getWidth() * layout.maxRightPanelRatio);
    // Fullscreen mode lets the bottom panel exceed the normal 60% cap.
    // The final clamp lives in layoutBottomPanel(), which also reserves the
    // resize-handle row.
    const int maxBottomHeight = editorFullscreen_
                                    ? getHeight()
                                    : static_cast<int>(getHeight() * layout.maxBottomPanelRatio);

    // Enforce both minimum and maximum so non-collapsed panels stay within valid range
    const int minLeftWidth = leftPanelCollapsed ? 0 : layout.minPanelWidth;
    const int minRightWidth = rightPanelCollapsed ? 0 : layout.minPanelWidth;
    // The active content's minimum is measured once laid out, so the first pass may undershoot.
    const int minBottomHeight = bottomPanelCollapsed ? 0 : minimumBottomPanelHeight();

    leftPanelWidth =
        juce::jlimit(minLeftWidth, std::max(minLeftWidth, maxLeftWidth), leftPanelWidth);
    rightPanelWidth =
        juce::jlimit(minRightWidth, std::max(minRightWidth, maxRightWidth), rightPanelWidth);
    bottomPanelHeight = juce::jlimit(minBottomHeight, std::max(minBottomHeight, maxBottomHeight),
                                     bottomPanelHeight);

    auto bounds = getLocalBounds();

    // Loading overlay covers entire component
    if (loadingOverlay_) {
        loadingOverlay_->setBounds(getLocalBounds());
    }

    // Toast: top-right corner, sized dynamically by Toast::show()
    if (toast_) {
        const int toastPad = 12;
        toast_->setBounds(getWidth() - toast_->getWidth() - toastPad, toastPad, toast_->getWidth(),
                          toast_->getHeight());
        toast_->toFront(false);
    }

    // The chrome occupies fixed rows around the flexible editing workspace.
    const int bar = getHeight() < 610 || editorFullscreen_ ? 0 : studioBar_->barHeight(getWidth());
    const int captions = getHeight() >= 740 && !editorFullscreen_ ? 16 : 0;
    const int capture = capturePanel && capturePanel->isVisible() ? CapturePanel::kHeight : 0;
    const std::array<int,6> heights{bar, layout.transportHeight + TransportPanel::switchSpace + captions,
        capture, layout.panelPadding, -1, layout.footerHeight};
    std::array<ruin::Rect,6> chrome;
    if (ruin::flow(bounds, ruin::Axis::column, heights, chrome)) {
        studioBar_->setBounds(chrome[0]);
        transportPanel->setBounds(chrome[1]);
        if (capture) capturePanel->setBounds(chrome[2]);
        bounds = chrome[4];
        footerBar->setBounds(chrome[5]);
    } else {
        layoutTransportArea(bounds);
        layoutFooterArea(bounds);
    }
    layoutBottomPanel(bounds);
    layoutSidePanels(bounds);
    layoutContentArea(bounds);
    syncStudioBar();

    if (!relayingOut_ && !bottomPanelCollapsed && bottomPanelHeight < minimumBottomPanelHeight() &&
        bottomPanelHeight < maxBottomHeight) {
        const juce::ScopedValueSetter<bool> once(relayingOut_, true);
        resized();
    }
}

void MainWindow::MainComponent::toggleCapturePanel() {
    if (capturePanel == nullptr)
        return;
    capturePanel->setVisible(!capturePanel->isVisible());
    transportPanel->setCapturePanelOpen(capturePanel->isVisible());
    resized();
}

void MainWindow::MainComponent::layoutTransportArea(juce::Rectangle<int>& bounds) {
    auto& layout = LayoutConfig::getInstance();

    studioBar_->setBounds(bounds.removeFromTop(getHeight() < 610 || editorFullscreen_ ? 0 : studioBar_->barHeight(getWidth())));
    const int captions = getHeight() >= 740 && !editorFullscreen_ ? 16 : 0;
    transportPanel->setBounds(bounds.removeFromTop(layout.transportHeight + TransportPanel::switchSpace + captions));
    if (capturePanel != nullptr && capturePanel->isVisible())
        capturePanel->setBounds(bounds.removeFromTop(CapturePanel::kHeight));
    bounds.removeFromTop(layout.panelPadding);  // Spacing below transport
}

void MainWindow::MainComponent::layoutFooterArea(juce::Rectangle<int>& bounds) {
    auto& layout = LayoutConfig::getInstance();

    footerBar->setBounds(bounds.removeFromBottom(layout.footerHeight));
}

void MainWindow::MainComponent::layoutBottomPanel(juce::Rectangle<int>& bounds) {
    if(detached_[2]){bottomResizer->setVisible(false);detached_[2]->setVisible(bottomPanelVisible&&!bottomPanelCollapsed);return;}
    auto& layout = LayoutConfig::getInstance();

    if (!bottomPanelVisible) {
        bottomPanel->setVisible(false);
        bottomResizer->setVisible(false);
        return;
    }

    if (bottomPanelCollapsed) {
        bottomPanel->setBounds(bounds.removeFromBottom(layout.collapsedPanelSize));
        bottomPanel->setCollapsed(true);
        bottomPanel->setVisible(true);
        bottomResizer->setVisible(false);
        return;
    }

    // Always reserve a row for the resize handle above the panel.
    // Without this, dragging (or fullscreen) up to the very top makes the
    // handle 0px tall and unreachable, leaving the panel stuck (issue #1282).
    const int reserved = layout.resizeHandleSize;
    const int maxAllowed = std::max(layout.minBottomPanelHeight, bounds.getHeight() - reserved);
    bottomPanelHeight = std::min(bottomPanelHeight, maxAllowed);

    const std::array<int,3> heights{-1, layout.resizeHandleSize, bottomPanelHeight};
    std::array<ruin::Rect,3> stack;
    if (ruin::flow(bounds, ruin::Axis::column, heights, stack)) {
        bottomPanel->setBounds(stack[2]);
        bottomResizer->setBounds(stack[1]);
        bounds = stack[0];
    } else {
        bottomPanel->setBounds(bounds.removeFromBottom(bottomPanelHeight));
        bottomResizer->setBounds(bounds.removeFromBottom(layout.resizeHandleSize));
    }
    bottomPanel->setCollapsed(false);
    bottomPanel->setVisible(true);
    bottomResizer->setVisible(true);
}

int MainWindow::MainComponent::minimumBottomPanelHeight() const {
    const int layoutMinimum = LayoutConfig::getInstance().minBottomPanelHeight;
    return bottomPanel ? juce::jmax(layoutMinimum, bottomPanel->getPanelHeightRange().minimum)
                       : layoutMinimum;
}

void MainWindow::MainComponent::showBottomPanelContent(daw::ui::PanelContentType content) {
    bottomPanelVisible = true;
    setBottomPanelCollapsed(false);
    if (content != daw::ui::PanelContentType::Empty)
        daw::ui::PanelController::getInstance().setActiveTabByType(
            daw::ui::PanelLocation::Bottom, content);
    resized();
    if(detached_[2])detached_[2]->toFront(true);
}

void MainWindow::MainComponent::applyFlStudioWorkflowSettings() {
    auto& config = Config::getInstance();
    config.setTheme("slate-studio");
    config.setMixerShowFxChain(true);
    config.setFlStyleNoteEditing(true);
    config.save();  // Broadcasts, which applies the theme and relays the mixer out.
    EditToolState::midiEditor().setTool(EditTool::Pencil);
}

TrackId MainWindow::MainComponent::navigationTrack() const {
    if (const auto trackId = TrackManager::getInstance().getSelectedTrack();
        trackId != INVALID_TRACK_ID)
        return trackId;
    const auto* clip =
        ClipManager::getInstance().getClip(ClipManager::getInstance().getSelectedClip());
    return clip != nullptr ? clip->trackId : INVALID_TRACK_ID;
}

void MainWindow::MainComponent::setBottomPanelCollapsed(bool collapsed) {
    if (collapsed == bottomPanelCollapsed)
        return;
    bottomPanelCollapsed = collapsed;
    bottomPanel->setCollapsed(collapsed);
}

void MainWindow::MainComponent::toggleEditorFullscreen() {
    if(detached_[2]) { detached_[2]->setFullScreen(!detached_[2]->isFullScreen());return; }
    if (!bottomPanel)
        return;

    if (!editorFullscreen_) {
        prevBottomPanelHeight_ = bottomPanelHeight;
        prevBottomPanelVisible_ = bottomPanelVisible;
        prevBottomPanelCollapsed_ = bottomPanelCollapsed;

        bottomPanelVisible = true;
        bottomPanelCollapsed = false;
        // Request the maximum height; layoutBottomPanel() clamps it to the
        // available space minus the resize handle row.
        bottomPanelHeight = getHeight();
        editorFullscreen_ = true;
    } else {
        bottomPanelHeight = prevBottomPanelHeight_;
        bottomPanelVisible = prevBottomPanelVisible_;
        bottomPanelCollapsed = prevBottomPanelCollapsed_;
        editorFullscreen_ = false;
    }

    if (bottomPanel)
        bottomPanel->setPianoRollFullscreenActive(editorFullscreen_);
    resized();
}

#include "StudioWorkspaces.inc"

void MainWindow::MainComponent::toggleAnalyzer() {
    mixerView->toggleAnalyzer();
}

void MainWindow::MainComponent::showPluginGallery(bool show) {
    if (show && pluginGallery_ == nullptr) {
        pluginGallery_ = std::make_unique<PluginGalleryWindow>(*this);
        pluginGallery_->onVisibilityChanged = [this] { syncStudioBar(); };
    }
    if (pluginGallery_ == nullptr)
        return;
    if (show)
        pluginGallery_->open();
    else if (pluginGallery_->isVisible())
        pluginGallery_->close();
}

void MainWindow::MainComponent::syncStudioBar() {
    if (!studioBar_ || !mixerView || !bottomPanel || !rightPanel || !leftPanel)
        return;
    using namespace daw::ui;
    const auto& panels = PanelController::getInstance();
    const auto bottom = bottomPanelVisible && !bottomPanelCollapsed
        ? panels.getPanelState(PanelLocation::Bottom).getActiveContentType()
        : PanelContentType::Empty;
    studioBar_->setAIVisible(leftPanelVisible && !leftPanelCollapsed &&
        panels.getPanelState(PanelLocation::Right).getActiveContentType() == PanelContentType::AIChatConsole);
    const auto& automation = AutomationManager::getInstance();
    const bool lanesShown = std::ranges::any_of(automation.getLanes(), [&](const auto& lane) {
        return lane.visible && automation.areLanesShownFor(lane.target.isEditScoped() ? MASTER_TRACK_ID : lane.target.devicePath.trackId);
    });
    studioBar_->setPanels(pluginGallery_ != nullptr && pluginGallery_->isVisible(),
        bottom == PanelContentType::ChannelRack, bottom == PanelContentType::PianoRoll,
        bottom == PanelContentType::TrackChain,
        showsTimeline(currentViewMode) && lanesShown,
        mixerView->masterAnalyzer().isVisible(),
        rightPanel->isVisible() && !rightPanelCollapsed &&
        panels.getPanelState(PanelLocation::Left).getActiveContentType() == PanelContentType::MediaExplorer);
}

void MainWindow::MainComponent::layoutSidePanels(juce::Rectangle<int>& bounds) {
    auto& layout = LayoutConfig::getInstance();

    // Left panel
    if(detached_[0]){leftResizer->setVisible(false);detached_[0]->setVisible(leftPanelVisible&&!leftPanelCollapsed);}else if(leftPanelVisible){
        int effectiveWidth = leftPanelCollapsed ? layout.collapsedPanelSize : leftPanelWidth;
        const int handle = leftPanelCollapsed ? 0 : layout.resizeHandleSize;
        const std::array<int,3> widths{effectiveWidth, handle, -1};
        std::array<ruin::Rect,3> columns;
        const bool styled = ruin::flow(bounds, ruin::Axis::row, widths, columns);
        leftPanel->setBounds(styled ? columns[0] : bounds.removeFromLeft(effectiveWidth));
        if (styled) bounds = columns[2];
        leftPanel->setCollapsed(leftPanelCollapsed);
        leftPanel->setVisible(true);

        if (!leftPanelCollapsed) {
            leftResizer->setBounds(styled ? columns[1] : bounds.removeFromLeft(layout.resizeHandleSize));
            leftResizer->setVisible(true);
        } else {
            leftResizer->setVisible(false);
        }
    } else {
        leftPanel->setVisible(false);
        leftResizer->setVisible(false);
    }

    // The analyzer is the same in every view: a floating widget, or a column of its own at the
    // right edge. Either way it leaves the browser panel alone.
    auto& analyzer = mixerView->masterAnalyzer();
    auto& config = Config::getInstance();
    const bool analyzing = config.getMixerShowAnalyzer();
    bool floating = analyzing && config.getAnalyzerFloating();
    if (ruin_prompts::enabled) {
        if (analyzerWidget_) analyzerWidget_->setVisible(false);
        analyzer.setVisible(false);
    } else if (floating && analyzerWidget_ == nullptr && !isShowing()) {
        // No main window on screen yet to place the widget over: come back once there is.
        floating = false;
        if (!analyzerWidgetPending_) {
            analyzerWidgetPending_ = true;
            juce::Timer::callAfterDelay(
                300, [safe = juce::Component::SafePointer<MainComponent>(this)] {
                    if (safe != nullptr) {
                        safe->analyzerWidgetPending_ = false;
                        safe->resized();
                    }
                });
        }
        analyzer.setVisible(false);
    } else {
        if (analyzing && !analyzer.isVisible()) {
            MasterAnalyzerPanel::ensureDevices();
            analyzer.refreshSources();
        }
        analyzer.setFloating(floating);
        if (floating) {
            if (analyzerWidget_ == nullptr) {
                removeChildComponent(&analyzer);
                analyzerWidget_ = std::make_unique<AnalyzerWidgetWindow>(
                    analyzer, *this, [safe = juce::Component::SafePointer<MainComponent>(this)] {
                        if (safe != nullptr)
                            safe->toggleAnalyzer();
                    });
            }
            analyzer.setVisible(true);
            analyzerWidget_->setVisible(true);
        } else {
            if (analyzerWidget_ != nullptr) {
                analyzerWidget_.reset();
                config.save();
                addChildComponent(analyzer);
            }
            analyzer.setVisible(analyzing);
            if (analyzing)
                analyzer.setBounds(bounds.removeFromRight(
                    juce::jlimit(MasterAnalyzerPanel::kWidth, 380, getWidth() / 6)));
        }
    }
    if(detached_[1]){rightResizer->setVisible(false);detached_[1]->setVisible(rightPanelVisible&&!rightPanelCollapsed);return;}
    if(rightPanelVisible) {
        int effectiveWidth = rightPanelCollapsed ? layout.collapsedPanelSize : rightPanelWidth;
        const int handle = rightPanelCollapsed ? 0 : layout.resizeHandleSize;
        const std::array<int,3> widths{-1, handle, effectiveWidth};
        std::array<ruin::Rect,3> columns;
        const bool styled = ruin::flow(bounds, ruin::Axis::row, widths, columns);
        rightPanel->setBounds(styled ? columns[2] : bounds.removeFromRight(effectiveWidth));
        if (styled) bounds = columns[0];
        rightPanel->setCollapsed(rightPanelCollapsed);
        rightPanel->setVisible(true);

        if (!rightPanelCollapsed) {
            rightResizer->setBounds(styled ? columns[1] : bounds.removeFromRight(layout.resizeHandleSize));
            rightResizer->setVisible(true);
        } else {
            rightResizer->setVisible(false);
        }
    } else {
        rightPanel->setVisible(false);
        rightResizer->setVisible(false);
    }
}

void MainWindow::MainComponent::layoutContentArea(juce::Rectangle<int>& bounds) {
    if (masterDesk_ && masterDesk_->isVisible()) {
        const int height = juce::jlimit(165, 230, bounds.getHeight()/2);
        const std::array<int,2> heights{height, -1};
        std::array<ruin::Rect,2> stack;
        if (ruin::flow(bounds, ruin::Axis::column, heights, stack)) {
            masterDesk_->setBounds(stack[0]);
            bounds = stack[1];
        } else {
            masterDesk_->setBounds(bounds.removeFromTop(height));
        }
    }
    mainView->setBounds(bounds);
    sessionView->setBounds(bounds);
    mixerView->setBounds(bounds);
}

void MainWindow::MainComponent::viewModeChanged(ViewMode mode,
                                                const AudioEngineProfile& /*profile*/) {
    if (mode != currentViewMode) {
        currentViewMode = mode;
        switchToView(mode);
    }
}

void MainWindow::MainComponent::selectionTypeChanged(SelectionType newType) {
    // Deliberately does NOT expand the bottom panel. Selecting a clip, track or
    // device is not a request to reopen a panel the user collapsed (issue
    // #1963); the panel stays collapsed until an explicit gesture — the footer
    // collapse button, the resizer, a clip double-click — reopens it.

    // Update menu state based on selection
    auto& selectionManager = SelectionManager::getInstance();
    bool hasSelection = ((newType == SelectionType::Clip || newType == SelectionType::MultiClip) &&
                         selectionManager.getSelectedClipCount() > 0) ||
                        (newType == SelectionType::Note && selectionManager.hasNoteSelection());

    // Time selection also counts as "has selection" for copy/duplicate/delete
    if (!hasSelection && mainView) {
        const auto& sel = mainView->getTimelineController().getState().selection;
        if (sel.isActive() && !sel.visuallyHidden)
            hasSelection = true;
    }

    // Get transport and edit cursor state (if available)
    bool isPlaying = false;
    bool isRecording = false;
    bool isLooping = false;
    bool hasEditCursor = false;
    if (mainView) {
        const auto& timelineState = mainView->getTimelineController().getState();
        isPlaying = timelineState.playhead.isPlaying;
        isRecording = timelineState.playhead.isRecording;
        isLooping = timelineState.loop.enabled;
        hasEditCursor = timelineState.editCursorPosition >= 0;
    }

    MenuManager::getInstance().updateMenuStates(
        false, false, hasSelection, hasEditCursor, leftPanelVisible, rightPanelVisible,
        bottomPanelVisible, isPlaying, isRecording, isLooping);
}

void MainWindow::MainComponent::tracksChanged() {
    trackPropertyChanged(INVALID_TRACK_ID);
}

void MainWindow::MainComponent::trackPropertyChanged(int /*trackId*/) {
    if (transportPanel)
        transportPanel->setAnyTrackInSessionMode(
            TrackManager::getInstance().isAnyTrackInSessionMode());
}

void MainWindow::MainComponent::switchToView(ViewMode mode) {
    masterDesk_->setVisible(mode == ViewMode::Master);
    // Hide all views first
    mainView->setVisible(false);
    sessionView->setVisible(false);
    mixerView->setVisible(false);

    // Show the appropriate view
    switch (mode) {
        case ViewMode::Live:
            sessionView->setVisible(true);
            break;
        case ViewMode::Mix:
            mixerView->setVisible(true);
            break;
        case ViewMode::Arrange:
        case ViewMode::Master:
            // Arrange and Master use MainView (timeline)
            mainView->setVisible(true);
            break;
    }

    resized();
    DBG("Switched to view mode: " << getViewModeName(mode));
}

void MainWindow::MainComponent::showLoadingMessage(const juce::String& message) {
    if (loadingOverlay_) {
        loadingOverlay_->setMessage(message);
        loadingOverlay_->showWithFade();
        loadingOverlay_->toFront(false);
    }
}

void MainWindow::MainComponent::hideLoadingMessage() {
    if (loadingOverlay_) {
        loadingOverlay_->hideWithFade();
    }
}

void MainWindow::setupMenuBar() {
    setupMenuCallbacks();

#if JUCE_MAC
    // On macOS, use the native menu bar
    const auto appleMenu = MenuManager::getInstance().getAppleMenuItems();
    juce::MenuBarModel::setMacMainMenu(MenuManager::getInstance().getMenuBarModel(), &appleMenu);
#else
    // On other platforms, show menu bar in window
    setMenuBar(MenuManager::getInstance().getMenuBarModel());
#endif
}

// ============================================================================
// MidiLearnCoordinatorListener
// ============================================================================

void MainWindow::MainComponent::midiLearnStateChanged(const magda::ChainNodePath& /*path*/,
                                                      int /*paramIndex*/,
                                                      magda::ControlTarget::Kind /*owner*/,
                                                      bool learning) {
    if (learning) {
        daw::ui::Toast::showGlobal("MIDI Learn armed - move a controller...", 5000);
    }
}

void MainWindow::MainComponent::midiLearnCompleted(const magda::ChainNodePath& /*path*/,
                                                   int /*paramIndex*/,
                                                   magda::ControlTarget::Kind /*owner*/,
                                                   const magda::Binding& binding) {
    juce::String msg = "MIDI mapped";
    if (binding.source.msgType == magda::BindingMsgType::CC)
        msg = "MIDI CC " + juce::String(binding.source.number) + " mapped";
    else if (binding.source.msgType == magda::BindingMsgType::Note)
        msg = "MIDI Note " + juce::String(binding.source.number) + " mapped";
    daw::ui::Toast::showGlobal(msg, 2500);
}

void MainWindow::MainComponent::midiLearnCleared(const magda::ChainNodePath& /*path*/,
                                                 int /*paramIndex*/,
                                                 magda::ControlTarget::Kind /*owner*/,
                                                 int numRemoved) {
    juce::String msg = numRemoved == 1 ? "MIDI mapping cleared"
                                       : juce::String(numRemoved) + " MIDI mappings cleared";
    daw::ui::Toast::showGlobal(msg, 2000);
}

}  // namespace magda

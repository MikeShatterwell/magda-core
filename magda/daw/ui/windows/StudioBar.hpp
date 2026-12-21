// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../themes/RuinPaint.hpp"
#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <functional>
#include <vector>

#include "../components/common/Toast.hpp"
#include "../panels/content/PatternOps.hpp"
#include "../themes/ActiveTheme.hpp"
#include "../state/TimelineController.hpp"
#include "core/ClipManager.hpp"
#include "core/SelectionManager.hpp"
#include "../themes/ControlState.hpp"
#include "../themes/FontManager.hpp"
#include "../themes/StudioIcons.hpp"
#include "../themes/Ruin.hpp"
#include "CommandIDs.hpp"
#include "core/ChainWalk.hpp"
#include "core/TrackManager.hpp"
#include "core/AutomationManager.hpp"
#include "core/UndoManager.hpp"
#include "core/ViewModeController.hpp"
#include "LiveEditStrip.hpp"

namespace magda {

// Take shortcuts from the user's current map each time the finder opens.
class StudioFinder final : public juce::Component,
                           private juce::ListBoxModel,
                           private juce::KeyListener {
    struct Entry {
        int id;
        juce::String title, category, shortcut, keywords, description;
        std::function<void()> jump;
        juce::Colour colour{};
    };
    std::vector<Entry> commands;
    std::vector<int> matches;
    juce::TextEditor query;
    juce::ListBox list;
    std::function<void(int)> invoke;

    void filter() {
        auto words = juce::StringArray::fromTokens(query.getText().toLowerCase(), " ", "");
        matches.clear();
        for (int i = 0; i < static_cast<int>(commands.size()); ++i)
            if (std::all_of(words.begin(), words.end(),
                            [&](const auto& word) { return commands[i].keywords.contains(word); }))
                matches.push_back(i);
        // An exact track name should win over a passing mention in a description.
        const auto term = query.getText().trim();
        if (term.isNotEmpty())
            std::stable_partition(matches.begin(), matches.end(),
                                  [&](int i) { return commands[i].title.equalsIgnoreCase(term); });
        list.deselectAllRows();
        list.updateContent();
        if (!matches.empty())
            list.selectRow(0);
        repaint();
    }

    int getNumRows() override {
        return static_cast<int>(matches.size());
    }
    void paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected) override {
        if (!juce::isPositiveAndBelow(row, getNumRows()))
            return;
        auto& entry = commands[matches[row]];
        if (selected)
            ruin::fillAll(g, ActiveTheme::getAccentColour().withAlpha(0.19f));
        auto area = juce::Rectangle<int>(w, h).reduced(10, 0);
        g.setColour(ActiveTheme::getSecondaryTextColour());
        g.setFont(FontManager::getInstance().getUIFont(12));
        if (entry.jump) {
            g.setColour(entry.colour);
            ruin::fillRoundedRectangle(g, area.removeFromLeft(5).reduced(0, 5).toFloat(), 2);
            area.removeFromLeft(4);
            g.setColour(ActiveTheme::getSecondaryTextColour());
        }
        if (ruin::command(g, area, entry.category, entry.title, entry.shortcut))
            return;
        ruin::drawText(g, entry.category, area.removeFromLeft(84), juce::Justification::centredLeft);
        ruin::drawText(g, entry.shortcut, area.removeFromRight(115), juce::Justification::centredRight);
        g.setColour(ActiveTheme::getTextColour());
        g.setFont(FontManager::getInstance().getUIFont(14));
        ruin::drawText(g, entry.title, area, juce::Justification::centredLeft);
    }
    void selectedRowsChanged(int) override {
        repaint();
    }
    void run(int row) {
        if (!juce::isPositiveAndBelow(row, getNumRows()))
            return;
        auto entry = commands[matches[row]];
        if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
            box->dismiss();
        juce::MessageManager::callAsync([action = invoke, entry] {
            if (entry.jump)
                entry.jump();
            else
                action(entry.id);
        });
    }
    void listBoxItemClicked(int row, const juce::MouseEvent&) override {
        run(row);
    }
    void returnKeyPressed(int row) override {
        run(row);
    }
    bool keyPressed(const juce::KeyPress& key, juce::Component*) override {
        if (key != juce::KeyPress::upKey && key != juce::KeyPress::downKey)
            return false;
        if (!matches.empty())
            list.selectRow(
                juce::jlimit(0, getNumRows() - 1,
                             list.getSelectedRow() + (key == juce::KeyPress::upKey ? -1 : 1)));
        return true;
    }

  public:
    StudioFinder(juce::ApplicationCommandManager& manager, std::function<void(int)> callback)
        : invoke(std::move(callback)) {
        for (int i = 0; i < manager.getNumCommands(); ++i) {
            if (auto* info = manager.getCommandForIndex(i)) {
                const auto id = info->commandID;
                if (id == CommandIDs::findCommand)
                    continue;
                const auto keys = manager.getKeyMappings()->getKeyPressesAssignedToCommand(id);
                juce::StringArray shortcuts;
                for (const auto& key : keys)
                    shortcuts.add(key.getTextDescription());
                commands.push_back({id, info->shortName, info->categoryName,
                                    keys.isEmpty() ? juce::String{} : keys[0].getTextDescription(),
                                    (info->shortName + " " + info->categoryName + " " +
                                     info->description + " " + shortcuts.joinIntoString(" "))
                                        .toLowerCase(),
                                    info->description});
            }
        }
        addAndMakeVisible(query);
        query.setTextToShowWhenEmpty("Find tracks, routing, commands or shortcuts",
                                     ActiveTheme::getSecondaryTextColour());
        query.setSelectAllWhenFocused(true);
        query.addKeyListener(this);
        query.onTextChange = [this] { filter(); };
        query.onReturnKey = [this] { run(list.getSelectedRow()); };
        query.onEscapeKey = [this] {
            if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
                box->dismiss();
        };
        addAndMakeVisible(list);
        list.setModel(this);
        list.setRowHeight(30);
        list.setColour(juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
        setSize(520, 360);
        filter();
    }
    void addTracks(std::function<void(TrackId)> select) {
        int number = 0;
        for (const auto& track : TrackManager::getInstance().getTracks()) {
            if (track.isSeparator())
                continue;
            auto label = "Track " + juce::String(++number);
            auto name = track.name;
            auto output = track.audioOutputDevice.isEmpty() ? juce::String("Master")
                                                            : track.audioOutputDevice;
            commands.push_back({0, name, label, "Select", (label + " " + name).toLowerCase(),
                                "Select track and reveal its visible lane or mixer strip",
                                [select, id = track.id] { select(id); }, track.colour});
            auto deviceRow = [&](const DeviceInfo& d) {
                const bool failed = d.loadState == DeviceLoadState::Failed ||
                                    d.loadState == DeviceLoadState::Unavailable;
                auto status = failed ? juce::String("Needs attention")
                              : d.loadState == DeviceLoadState::Loading ? juce::String("Loading")
                                                                        : d.presetName;
                auto category = failed ? juce::String("Missing")
                                       : juce::String(d.isInstrument ? "Instrument" : "Effect");
                commands.push_back(
                    {0, d.name + "  /  " + name, category, status,
                     ("device " + category + " " + name + " " + d.name + " " + status)
                         .toLowerCase(),
                     "Reveal " + name + " in the project", [select, id = track.id] { select(id); },
                     failed ? juce::Colours::orange : track.colour});
            };
            chain_walk::forEachDevice(
                track.chain.fxChainElements, ChainNodePath::trackLevel(track.id),
                chain_walk::Pads::Enter,
                [&](const DeviceInfo& d, const ChainNodePath&) { deviceRow(d); });
            for (auto& slot : track.chain.postFxChainElements)
                deviceRow(slot.device);
            auto route = [&](juce::String kind, juce::String target, juce::String detail) {
                commands.push_back(
                    {0, name + "  >  " + target, kind, detail,
                     ("routing " + kind + " " + name + " " + target + " " + detail).toLowerCase(),
                     "Select " + name + "   /   " + kind + " to " + target,
                     [select, id = track.id] { select(id); }, track.colour});
            };
            route("Output", output, "Select source");
            for (const auto& send : track.sends) {
                const auto* bus = TrackManager::getInstance().getTrack(send.destTrackId);
                route(send.preFader ? "Pre send" : "Post send",
                      bus ? bus->name : "Bus " + juce::String(send.busIndex + 1),
                      send.enabled
                          ? juce::Decibels::toString(juce::Decibels::gainToDecibels(send.level), 1)
                          : juce::String("Off"));
            }
        }
        filter();
    }

    ~StudioFinder() override {
        list.setModel(nullptr);
    }
    void useHistory() {
        commands.clear();
        query.setTextToShowWhenEmpty("Find an edit or checkpoint",
                                     ActiveTheme::getSecondaryTextColour());
        auto& undo = UndoManager::getInstance();
        commands.push_back(
            {0, "Name current checkpoint...", "History", "", "name checkpoint bookmark",
             "Checkpoints last while the edit is in undo history",
             [id = undo.currentState()] {
                 auto* dialog = new juce::AlertWindow(
                     "Name checkpoint", "Keep a label on this edit in session history.",
                     juce::MessageBoxIconType::NoIcon);
                 dialog->addTextEditor("label", "");
                 dialog->addButton("Save", 1, juce::KeyPress(juce::KeyPress::returnKey));
                 dialog->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
                 dialog->enterModalState(
                     true, juce::ModalCallbackFunction::create([id, dialog](int r) {
                         auto& manager = UndoManager::getInstance();
                         if (r && manager.currentState() == id)
                             manager.nameCheckpoint(dialog->getTextEditorContents("label"));
                     }),
                     true);
             },
             ActiveTheme::getAccentColour()});
        auto steps = undo.history();
        for (auto it = steps.rbegin(); it != steps.rend(); ++it) {
            const auto& step = *it;
            auto name = step.checkpoint.isEmpty() ? step.description : step.checkpoint;
            commands.push_back({0, name,
                                step.current                ? "Current"
                                : step.saved                ? "Saved"
                                : step.checkpoint.isEmpty() ? "Edit"
                                                            : "Checkpoint",
                                step.current ? "" : "Go to",
                                (name + " " + step.description).toLowerCase(), step.description,
                                [id = step.id] { UndoManager::getInstance().goToState(id); },
                                step.current ? ActiveTheme::getAccentColour()
                                             : ActiveTheme::getSecondaryTextColour()});
        }
        filter();
    }
    void focusSearch() {
        query.grabKeyboardFocus();
    }
    void resized() override {
        auto area = getLocalBounds().reduced(8);
        query.setBounds(area.removeFromTop(32));
        area.removeFromTop(6);
        area.removeFromBottom(34);
        list.setBounds(area);
    }
    void paint(juce::Graphics& g) override {
        ruin::fillAll(g, ActiveTheme::getPanelBackgroundColour());
        auto footer = getLocalBounds().reduced(12, 6).removeFromBottom(32);
        g.setColour(ActiveTheme::getBorderColour());
        g.fillRect(footer.removeFromTop(1));
        g.setColour(ActiveTheme::getSecondaryTextColour());
        g.setFont(FontManager::getInstance().getUIFont(12));
        ruin::drawText(g, "Enter to run    Esc to close", footer.removeFromRight(150),
                   juce::Justification::centredRight);
        const auto row = list.getSelectedRow();
        if (juce::isPositiveAndBelow(row, getNumRows()))
            ruin::drawText(g, commands[matches[row]].description, footer,
                       juce::Justification::centredLeft);
        if (matches.empty()) {
            g.setColour(ActiveTheme::getSecondaryTextColour());
            ruin::drawText(g, "No matching commands", list.getBounds(), juce::Justification::centred);
        }
    }
};

class StudioBar final : public juce::Component,
                        private ViewModeListener,
                        private AutomationManagerListener,
                        private TrackManagerListener,
                        private ClipManagerListener,
                        private SelectionManagerListener,
                        private UndoManagerListener {
    enum class Role { action, panel, view, menu };
    struct Tab final : juce::TextButton {
        Role role = Role::action;
        bool locked = false;
        juce::String getTooltip() override {
            if (locked)
                return pattern_ops::pianoRollLockedHint;
            if (role == Role::panel)
                return (getToggleState() ? "Hide " : "Show ") + getButtonText() + "\n" +
                       juce::TextButton::getTooltip();
            return juce::TextButton::getTooltip();
        }
        std::unique_ptr<juce::Drawable> icon;
        studio_icons::Glyph glyph = studio_icons::Glyph::count;
        bool wide = false;
        void setIcon(studio_icons::Glyph value) {
            glyph = value;
            icon = studio_icons::icon(value);
        }
        void lookAndFeelChanged() override {
            juce::TextButton::lookAndFeelChanged();
            if (glyph != studio_icons::Glyph::count)
                setIcon(glyph);
        }
        void paintButton(juce::Graphics& g, bool hover, bool down) override {
            const bool active = getToggleState();
            const auto accent = ActiveTheme::getAccentColour();
            const auto fg = ActiveTheme::getTextColour();
            const bool action = role == Role::action || role == Role::menu;
            const bool iconOnly = getWidth() < 40;
            auto box = getLocalBounds().toFloat().reduced(2, 2);
            const auto fill = action ? fg.withAlpha(!isEnabled() ? .025f : down ? .16f : hover ? .11f : .055f)
                                     : accent.withAlpha(down ? .32f : active ? .21f : hover ? .09f : 0.f);
            const auto edge = action ? fg.withAlpha(isEnabled() ? .17f : .07f)
                                     : accent.withAlpha(active ? .35f : 0.f);
            if ((action || active || hover || down) &&
                !ruin::face(g, box.toNearestInt(), fill, edge, 5)) {
                g.setColour(fill);
                ruin::fillRoundedRectangle(g, box, 5);
                g.setColour(edge);
                g.drawRoundedRectangle(box.reduced(.5f), 5, 1);
            }
            if (role == Role::view && active) {
                g.setColour(accent);
                ruin::fillRoundedRectangle(g, 8.f, float(getHeight() - 4), float(getWidth() - 16), 2.f,
                                       1.f);
            }
            auto text = getLocalBounds();
            const auto font = FontManager::getInstance().getUIFont(wide ? 13.5f : 12.5f).boldened();
            if (wide && !iconOnly) {
                const int label = juce::GlyphArrangement::getStringWidthInt(font, getButtonText());
                const int tail = role == Role::panel ? 32 : role == Role::menu ? 17 : 6;
                text = text.withSizeKeepingCentre(juce::jmin(getWidth(), 30 + label + 2 + tail),
                                                  getHeight());
            }
            auto symbol = iconOnly ? text
                          : wide   ? text.removeFromLeft(30)
                                   : text.removeFromTop(getHeight() - 19);
            if (role == Role::panel) {
                auto slot = wide ? text.removeFromRight(32)
                                 : symbol.withSizeKeepingCentre(44, 18).removeFromRight(20);
                if (locked) {
                    const auto c = slot.getCentre().toFloat();
                    g.setColour(fg.withAlpha(hover ? 1.f : .8f));
                    g.drawRoundedRectangle(c.x - 3, c.y - 7, 6, 10, 3, 1.6f);
                    ruin::fillRoundedRectangle(g, c.x - 5.5f, c.y - 2, 11, 8, 1.8f);
                } else {
                    drawStateSwitch(g, slot.toFloat().withSizeKeepingCentre(20, 11), active,
                                    isEnabled());
                }
                if (!wide)
                    symbol.translate(-13, 0);
            }
            if (role == Role::menu) {
                auto slot = wide ? text.removeFromRight(17)
                                 : symbol.withSizeKeepingCentre(32, 16).removeFromRight(8);
                const auto c = slot.getCentre().toFloat();
                g.setColour(fg);
                g.drawLine(c.x - 3, c.y - 1, c.x, c.y + 2, 1.5f);
                g.drawLine(c.x, c.y + 2, c.x + 3, c.y - 1, 1.5f);
                if (!wide)
                    symbol.translate(-6, 0);
            }
            if (icon)
                icon->drawWithin(g, symbol.toFloat().withSizeKeepingCentre(18, 18),
                                 juce::RectanglePlacement::centred,
                                 !isEnabled() || locked ? .38f
                                 : hover || active      ? 1.f
                                                        : .86f);
            if (iconOnly)
                return;
            g.setColour(fg.withMultipliedAlpha(locked ? .68f : isEnabled() ? 1.f : .42f));
            g.setFont(font);
            if (!wide)
                text.translate(0, -2);
            if (!ruin::label(g, text, getButtonText(),
                             fg.withMultipliedAlpha(locked ? .68f : isEnabled() ? 1.f : .42f),
                             wide ? 12.f : 11.f, true, !wide))
                ruin::drawText(g, getButtonText(), text,
                           wide ? juce::Justification::centredLeft : juce::Justification::centred);
        }
    };
    juce::ApplicationCommandManager& manager;
    Tab live, arrange, mix, master, browser, samples, rack, piano, chain, automation, undo, redo,
        layoutButton, find, ai, exportAudio, analyzer;
    juce::Label history;
    LiveEditStrip partner;
    juce::String scopeTitle, scopeDetail;
    static constexpr int scopeHeight = 23;
    void bind(Tab& tab, juce::String label, int id) {
        addAndMakeVisible(tab);
        tab.setButtonText(label);
        tab.setWantsKeyboardFocus(false);
        tab.setMouseCursor(juce::MouseCursor::PointingHandCursor);
        if (auto* info = manager.getCommandForID(id)) {
            auto keys = manager.getKeyMappings()->getKeyPressesAssignedToCommand(id);
            tab.setTooltip(info->description + (keys.isEmpty()
                                                    ? juce::String{}
                                                    : "   " + keys[0].getTextDescription()));
        }
        tab.onClick = [this, id, &tab] {
            if (&tab == &piano) {
                updatePianoLock();
                if (piano.locked) {
                    daw::ui::Toast::showGlobal(pattern_ops::pianoRollLockedHint, 4200);
                    return;
                }
            }
            if (onHidePanel && tab.getToggleState() &&
                (&tab == &browser || &tab == &samples || &tab == &rack || &tab == &piano ||
                 &tab == &chain))
                onHidePanel(id);
            else
                manager.invokeDirectly(id, true);
        };
    }
    void updatePianoLock() {
        const bool locked =
            !piano.getToggleState() && pattern_ops::pianoRollTarget() == INVALID_CLIP_ID;
        if (piano.locked == locked)
            return;
        piano.locked = locked;
        piano.setDescription(locked ? pattern_ops::pianoRollLockedHint : "Toggle the piano roll");
        piano.repaint();
    }
    void tracksChanged() override {
        updatePianoLock();
    }
    void trackSelectionChanged(TrackId) override {
        updatePianoLock();
    }
    void selectionTypeChanged(SelectionType) override {
        updatePianoLock();
    }
    void clipSelectionChanged(ClipId) override {
        updatePianoLock();
    }
    void clipsChanged() override {
        updatePianoLock();
    }
    void clipPropertyChanged(ClipId) override {
        updatePianoLock();
    }
    void clipPropertiesChanged(const std::vector<ClipId>&) override {
        updatePianoLock();
    }

    void updateView(ViewMode mode) {
        automationLanesChanged();
        live.setToggleState(mode == ViewMode::Live, juce::dontSendNotification);
        arrange.setToggleState(mode == ViewMode::Arrange, juce::dontSendNotification);
        mix.setToggleState(mode == ViewMode::Mix, juce::dontSendNotification);
        master.setToggleState(mode == ViewMode::Master, juce::dontSendNotification);
    }
    void viewModeChanged(ViewMode mode, const AudioEngineProfile&) override {
        updateView(mode);
    }
    void automationLanesChanged() override {
        auto& am = AutomationManager::getInstance();
        const bool shown =
            showsTimeline(ViewModeController::getInstance().getViewMode()) &&
            std::ranges::any_of(am.getLanes(), [&](const auto& lane) {
                return lane.visible && am.areLanesShownFor(lane.target.isEditScoped()
                                                               ? MASTER_TRACK_ID
                                                               : lane.target.devicePath.trackId);
            });
        automation.setToggleState(shown, juce::dontSendNotification);
    }
    void automationLanePropertyChanged(AutomationLaneId) override {
        automationLanesChanged();
    }
    void undoStateChanged() override {
        auto& edits = UndoManager::getInstance();
        undo.setEnabled(edits.canUndo());
        redo.setEnabled(edits.canRedo());
        auto last = edits.getUndoDescription();
        undo.setTooltip("Undo " + last);
        redo.setTooltip("Redo " + edits.getRedoDescription());
        history.setText(last.isEmpty() ? juce::String{} : "Last edit   " + last,
                        juce::dontSendNotification);
        history.setTooltip(last);
    }

  public:
    static bool focusSection(TimelineController& timeline, double first, double last) {
        if (!(first >= 0.0 && last > first && last < 10000000.0))
            return false;
        if (last > timeline.getState().timelineLengthBeats)
            timeline.dispatch(SetTimelineLengthBeatsEvent{last + 4.0});
        timeline.dispatch(SetTimeSelectionBeatsEvent::allTracks(first, last));
        timeline.dispatch(ZoomToFitBeatsEvent{first, last, 0.12});
        if (!timeline.getState().playhead.isPlaying)
            timeline.dispatch(SetEditPositionBeatsEvent{first});
        return true;
    }
    void setEditScope(const juce::String& title, const juce::String& detail) {
        scopeTitle = title;
        scopeDetail = detail;
        resized();
        repaint();
    }
    int barHeight(int width) const {
        return preferredHeight(width) + (scopeTitle.isEmpty() ? 0 : scopeHeight) + partner.stripHeight();
    }
    std::function<void(TrackId)> onTrackChosen;
    std::function<void(int)> onWorkspace;
    std::function<void()> onToggleAI;
    std::function<void()> onToggleAnalyzer;
    std::function<void(int)> onHidePanel;
    void setPanels(bool plugins, bool channelRack, bool pianoRoll, bool devices, bool lanes,
                   bool analyzing, bool browsingSamples = false) {
        samples.setToggleState(browsingSamples, juce::dontSendNotification);
        browser.setToggleState(plugins, juce::dontSendNotification);
        rack.setToggleState(channelRack, juce::dontSendNotification);
        piano.setToggleState(pianoRoll, juce::dontSendNotification);
        updatePianoLock();
        chain.setToggleState(devices, juce::dontSendNotification);
        automation.setToggleState(lanes, juce::dontSendNotification);
        analyzer.setToggleState(analyzing, juce::dontSendNotification);
    }
    void setAIVisible(bool visible) {
        ai.setToggleState(visible, juce::dontSendNotification);
    }
    void openHistory() {
        auto finder = std::make_unique<StudioFinder>(manager, [](int) {});
        finder->useHistory();
        auto* ptr = finder.get();
        if (auto* host = getParentComponent()) {
            ptr->setSize(juce::jlimit(200, 540, host->getWidth() - 56),
                         juce::jlimit(130, 500, host->getHeight() - 92));
            juce::CallOutBox::launchAsynchronously(std::move(finder),
                                                   host->getLocalArea(this, getLocalBounds()), host)
                .setDismissalMouseClicksAreAlwaysConsumed(true);
            ptr->focusSearch();
        }
    }
    void openFinder() {
        find.onClick();
    }
    static constexpr int preferredHeight(int width) {
        return width >= 1800 ? 44 : 50;
    }
    explicit StudioBar(juce::ApplicationCommandManager& m) : manager(m) {
        for (auto* tab : {&live, &arrange, &mix, &master}) {
            tab->role = Role::view;
            tab->setRadioGroupId(1, juce::dontSendNotification);
        }
        for (auto* tab : {&browser, &samples, &rack, &piano, &chain, &automation, &analyzer, &ai}) {
            tab->role = Role::panel;
            tab->setToggleable(true);
        }
        layoutButton.role = Role::menu;
        bind(live, "Live", CommandIDs::showLiveView);
        bind(arrange, "Arrange", CommandIDs::showArrangeView);
        bind(mix, "Mix", CommandIDs::showMixView);
        addAndMakeVisible(master);
        master.setButtonText("Master");
        master.setWantsKeyboardFocus(false);
        master.setTooltip("Master chain, loudness, reference and export");
        master.setMouseCursor(juce::MouseCursor::PointingHandCursor);
        master.onClick = [this] { if (onWorkspace) onWorkspace(5); };
        bind(browser, "Plugins", CommandIDs::showPluginBrowser);
        browser.setTooltip("Browse instruments and effects in the plugin gallery   F8");
        bind(samples, "Samples", CommandIDs::showSampleBrowser);
        bind(rack, "Channel rack", CommandIDs::showChannelRack);
        bind(piano, "Piano roll", CommandIDs::showPianoRoll);
        bind(chain, "Devices", CommandIDs::showTrackChain);
        bind(automation, "Automation", CommandIDs::toggleAutomationLanes);
        bind(layoutButton, "Layout", CommandIDs::workspaces);
        bind(undo, "Undo", CommandIDs::undo);
        bind(redo, "Redo", CommandIDs::redo);
        addAndMakeVisible(analyzer);
        analyzer.setButtonText("Analyzers");
        analyzer.setTooltip("Spectrum, spectrogram, stereo field and loudness, as a widget that stays up");
        analyzer.setWantsKeyboardFocus(false);
        analyzer.setMouseCursor(juce::MouseCursor::PointingHandCursor);
        analyzer.onClick = [this] {
            if (onToggleAnalyzer)
                onToggleAnalyzer();
        };
        bind(ai, "AI Studio", CommandIDs::showAIChat);
        ai.onClick = [this] {
            if (onToggleAI)
                onToggleAI();
            else
                manager.invokeDirectly(CommandIDs::showAIChat, true);
        };
        bind(exportAudio, "Export", CommandIDs::exportAudio);
        bind(find, "Commands", CommandIDs::findCommand);
        find.onClick = [this] {
            auto finder = std::make_unique<StudioFinder>(
                manager, [safe = juce::Component::SafePointer<StudioBar>(this)](int id) {
                    if (safe)
                        safe->manager.invokeDirectly(id, true);
                });
            finder->addTracks([safe = juce::Component::SafePointer<StudioBar>(this)](TrackId id) {
                if (safe && safe->onTrackChosen && TrackManager::getInstance().getTrack(id))
                    safe->onTrackChosen(id);
            });
            auto* ptr = finder.get();
            auto* host = getParentComponent();
            if (!host)
                return;
            const auto anchor = getHeight() > 0 ? host->getLocalArea(&find, find.getLocalBounds())
                                                : host->getLocalBounds().removeFromTop(2);
            ptr->setSize(juce::jlimit(200, 520, host->getWidth() - 56),
                         juce::jlimit(130, 360, host->getHeight() - 92));
            auto& box = juce::CallOutBox::launchAsynchronously(std::move(finder), anchor, host);
            box.setDismissalMouseClicksAreAlwaysConsumed(true);
            ptr->focusSearch();
        };
        using G = studio_icons::Glyph;
        live.setIcon(G::grid);
        arrange.setIcon(G::arrange);
        mix.setIcon(G::mixer);
        master.setIcon(G::meter);
        browser.setIcon(G::plugin);
        samples.setIcon(G::audio);
        rack.setIcon(G::beat);
        piano.setIcon(G::piano);
        chain.setIcon(G::rack);
        automation.setIcon(G::automation);
        analyzer.setIcon(G::meter);
        ai.setIcon(G::ai);
        undo.setIcon(G::undo);
        redo.setIcon(G::redo);
        layoutButton.setIcon(G::layout);
        find.setIcon(G::search);
        exportAudio.setIcon(G::exportFile);
        addChildComponent(partner);
        partner.onLayout = [this] {
            if (auto* parent = getParentComponent())
                parent->resized();
        };
        addAndMakeVisible(history);
        history.setFont(FontManager::getInstance().getUIFont(13));
        history.setMinimumHorizontalScale(1.f);
        ViewModeController::getInstance().addListener(this);
        automation.setTooltip("Show or hide all automation. Use Auto on a track to unfold its lanes.");
        TrackManager::getInstance().addListener(this);
        ClipManager::getInstance().addListener(this);
        SelectionManager::getInstance().addListener(this);
        updatePianoLock();
        AutomationManager::getInstance().addListener(this);
        UndoManager::getInstance().addListener(this);
        updateView(ViewModeController::getInstance().getViewMode());
        undoStateChanged();
    }
    ~StudioBar() override {
        ViewModeController::getInstance().removeListener(this);
        SelectionManager::getInstance().removeListener(this);
        ClipManager::getInstance().removeListener(this);
        TrackManager::getInstance().removeListener(this);
        AutomationManager::getInstance().removeListener(this);
        UndoManager::getInstance().removeListener(this);
    }
    void resized() override {
        auto rows = getLocalBounds().withTrimmedBottom(scopeTitle.isEmpty() ? 0 : scopeHeight);
        partner.setBounds(rows.removeFromBottom(partner.stripHeight()));
        auto area = rows.reduced(8, 3);
        const int extra = getWidth() >= 1800 ? 24 : 0;
        const int panelExtra = extra ? (getWidth() >= 1920 ? 54 : 44) : 0;
        for (auto* tab : {&live, &arrange, &mix, &master, &browser, &samples, &rack, &piano, &chain,
                          &automation, &analyzer, &ai, &find, &layoutButton, &exportAudio})
            tab->wide = extra != 0;
        ai.setBounds(area.removeFromRight(88 + panelExtra));
        find.setBounds(area.removeFromRight(98 + extra));
        live.setBounds(area.removeFromLeft(getWidth() >= 1350 ? 54 + extra : 0));
        arrange.setBounds(area.removeFromLeft(80 + extra));
        mix.setBounds(area.removeFromLeft(54 + extra));
        master.setBounds(area.removeFromLeft(70 + extra));
        area.removeFromLeft(15);
        analyzer.setBounds(area.removeFromRight(getWidth() >= 640 ? 91 + panelExtra : 0));
        exportAudio.setBounds(area.removeFromRight(getWidth() >= 1220 ? 68 + extra : 0));
        layoutButton.setBounds(
            area.removeFromLeft(getWidth() >= 550 ? 56 + (extra ? extra + 14 : 0) : 0));
        undo.setBounds(area.removeFromLeft(getWidth() >= 550 ? 26 : 0));
        redo.setBounds(area.removeFromLeft(getWidth() >= 550 ? 26 : 0));
        area.removeFromLeft(12);
        browser.setBounds(area.removeFromLeft(getWidth() >= 720 ? 72 + panelExtra : 0));
        samples.setBounds(area.removeFromLeft(getWidth() >= 1150 ? 80 + panelExtra : 0));
        rack.setBounds(area.removeFromLeft(getWidth() >= 830 ? 106 + panelExtra : 0));
        piano.setBounds(area.removeFromLeft(getWidth() >= 920 ? 82 + panelExtra : 0));
        chain.setBounds(area.removeFromLeft(getWidth() >= 1000 ? 76 + panelExtra : 0));
        automation.setBounds(area.removeFromLeft(getWidth() >= 1100 ? 102 + panelExtra : 0));
        history.setBounds(area.getWidth() > 155 ? area.reduced(15, 0) : juce::Rectangle<int>{});
    }
    void paint(juce::Graphics& g) override {
        ruin::fillAll(g, ActiveTheme::getPanelBackgroundColour());
        g.setColour(ActiveTheme::getTextColour().withAlpha(.06f));
        ruin::fillRoundedRectangle(g, arrange.getBounds().getUnion(master.getBounds()).toFloat(), 6);
        g.setColour(ActiveTheme::getBorderColour());
        g.fillRect(0, getHeight() - 1, getWidth(), 1);
        if (scopeTitle.isNotEmpty()) {
            auto strip = getLocalBounds().removeFromBottom(scopeHeight);
            const auto accent = ActiveTheme::getAccentColour();
            g.setColour(accent.withAlpha(.09f));
            g.fillRect(strip);
            strip.reduce(12, 0);
            g.setFont(juce::FontOptions(12.0f, juce::Font::bold));
            g.setColour(accent);
            ruin::drawText(g, scopeTitle, strip.removeFromLeft(juce::jmin(185, strip.getWidth()/3)),
                       juce::Justification::centredLeft, true);
            g.setColour(ActiveTheme::getTextColour());
            ruin::drawText(g, scopeDetail, strip, juce::Justification::centredLeft, true);
        }
        g.fillRect(master.getRight() + 7, master.getBounds().getCentreY() - 11, 1, 22);
        if (browser.getWidth() > 0)
            g.fillRect(redo.getRight() + 6, master.getBounds().getCentreY() - 11, 1, 22);
        if (exportAudio.getWidth() > 0)
            g.fillRect(exportAudio.getX() - 2, master.getBounds().getCentreY() - 11, 1, 22);
    }
};
}  // namespace magda

// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include <juce_gui_basics/juce_gui_basics.h>

#include "JuceTestStateGuard.hpp"
#include "magda/daw/core/TrackManager.hpp"
#include "magda/daw/core/ViewModeController.hpp"
#include "magda/daw/ui/components/clips/ClipComponent.hpp"
#include "magda/daw/ui/components/tracks/TrackContentPanel.hpp"
#include "magda/daw/ui/utils/ParkedWatcher.hpp"
#include "magda/daw/ui/utils/TrackNamesSnapshot.hpp"

/**
 * The arrangement rebuilds for the modes it is on screen in, and only those.
 *
 * Every view used to rebuild its rows for whichever mode was picked, hidden or not, which on
 * a 150-track project held the message thread for seconds per switch.
 */

using namespace magda;

namespace {

class ViewModeRebuildTest final : public juce::UnitTest {
  public:
    ViewModeRebuildTest() : juce::UnitTest("View Mode Rebuild Tests", "magda") {}

    void runTest() override {
        test::runWithCleanJuceState([this] { testArrangementIgnoresTheMixer(); });
        test::runWithCleanJuceState([this] { testRenameIsSeenWhenShown(); });
        test::runWithCleanJuceState([this] { testParkedViewHearsWhatIsAboveIt(); });
        test::runWithCleanJuceState([this] { testParkedArrangementBuildsClipsWhenShown(); });
    }

  private:
    static int clipComponentCount(const juce::Component& panel) {
        int count = 0;
        for (const auto* child : panel.getChildren())
            count += dynamic_cast<const ClipComponent*>(child) != nullptr ? 1 : 0;
        return count;
    }

    void testParkedArrangementBuildsClipsWhenShown() {
        beginTest("A parked arrangement builds a new clip's component when it is shown");

        const auto track = TrackManager::getInstance().createTrack("Lead", TrackType::Media);
        auto& clips = ClipManager::getInstance();
        clips.createMidiClipBeats(track, 0, 4);

        juce::Component window;
        juce::Component root;
        window.setBounds(0, 0, 32, 32);
        window.addAndMakeVisible(root);
        TrackContentPanel panel;
        panel.setSize(2000, 400);
        root.addAndMakeVisible(panel);
        window.setVisible(true);
        window.addToDesktop(juce::ComponentPeer::windowIsTemporary |
                            juce::ComponentPeer::windowIgnoresKeyPresses);
        expectEquals(clipComponentCount(panel), 1, "built while shown");

        // What the Ruin workspace does to the root of the old UI.
        root.setVisible(false);
        clips.createMidiClipBeats(track, 8, 4);
        expectEquals(clipComponentCount(panel), 0, "nothing is built for a view nobody sees");

        root.setVisible(true);
        expectEquals(clipComponentCount(panel), 2, "both are there once it is shown");

        window.removeFromDesktop();
    }

    void testParkedViewHearsWhatIsAboveIt() {
        beginTest("A view in a window hears a component above it being hidden and shown");

        juce::Component window;
        juce::Component root;
        juce::Component view;
        window.setBounds(0, 0, 32, 32);
        window.addAndMakeVisible(root);
        root.addAndMakeVisible(view);

        int changes = 0;
        ParkedWatcher watcher(view, [&changes] { ++changes; });

        root.setVisible(false);
        expect(!watcher.isParked(), "on no desktop nothing is parked");
        expectEquals(changes, 0);
        root.setVisible(true);

        window.setVisible(true);
        window.addToDesktop(juce::ComponentPeer::windowIsTemporary |
                            juce::ComponentPeer::windowIgnoresKeyPresses);
        expect(!watcher.isParked(), "shown in a window");
        expectEquals(changes, 0);

        // What the Ruin workspace does to the root of the old UI.
        root.setVisible(false);
        expect(watcher.isParked(), "hidden from above");
        expectEquals(changes, 1, "the view's own flag never moved, yet it is told");

        view.setVisible(false);
        root.setVisible(true);
        expect(watcher.isParked(), "its own flag keeps it parked");
        expectEquals(changes, 1);
        view.setVisible(true);
        expect(!watcher.isParked(), "shown again");
        expectEquals(changes, 2);

        juce::Component other;
        window.addChildComponent(other);
        other.addAndMakeVisible(view);
        expect(watcher.isParked(), "moved under a hidden parent");
        expectEquals(changes, 3);
        other.setVisible(true);
        expectEquals(changes, 4, "the new parent is the one watched");
        root.setVisible(false);
        expectEquals(changes, 4, "and the old one no longer is");

        window.removeFromDesktop();
        expect(!watcher.isParked(), "off the desktop again");
    }

    void testRenameIsSeenWhenShown() {
        beginTest("A view kept built while hidden sees a rename it was not told about");

        auto& trackManager = TrackManager::getInstance();
        const auto renamed = trackManager.createTrack("Bass", TrackType::Media);
        trackManager.createTrack("Send", TrackType::Media);

        TrackNamesSnapshot names;
        names.take();
        expect(!names.isStale(), "nothing has moved");

        trackManager.setTrackName(renamed, "Sub");
        expect(names.isStale(), "the rename is seen");

        names.take();
        trackManager.createTrack("Third", TrackType::Media);
        expect(names.isStale(), "so is a new track");
    }

    void testArrangementIgnoresTheMixer() {
        beginTest("The arrangement keeps its rows through the mixer and follows Master");

        auto& modes = ViewModeController::getInstance();
        modes.setViewMode(ViewMode::Arrange);

        auto& trackManager = TrackManager::getInstance();
        const auto shown = trackManager.createTrack("Shown everywhere", TrackType::Media);
        // Master hides tracks unless told otherwise.
        trackManager.setTrackVisible(shown, ViewMode::Master, true);
        const auto hidden = trackManager.createTrack("Hidden in Mix and Master", TrackType::Media);
        trackManager.setTrackVisible(hidden, ViewMode::Mix, false);

        TrackContentPanel panel;
        panel.setSize(2000, 400);
        expectEquals(panel.getNumTracks(), 2, "both tracks have rows in Arrange");

        modes.setViewMode(ViewMode::Mix);
        expectEquals(panel.getNumTracks(), 2, "the mixer's settings are not the arrangement's");

        modes.setViewMode(ViewMode::Master);
        expectEquals(panel.getNumTracks(), 1, "Master is on the timeline, so it rebuilds");

        modes.setViewMode(ViewMode::Arrange);
        expectEquals(panel.getNumTracks(), 2, "and back");
    }
};

ViewModeRebuildTest viewModeRebuildTest;

}  // namespace

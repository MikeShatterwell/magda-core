// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include <juce_gui_basics/juce_gui_basics.h>

#include "JuceTestStateGuard.hpp"
#include "magda/daw/core/AutomationManager.hpp"
#include "magda/daw/core/Config.hpp"
#include "magda/daw/ui/components/automation/AutomationLaneHeader.hpp"
#include "magda/daw/core/ClipManager.hpp"
#include "magda/daw/core/SelectionManager.hpp"
#include "magda/daw/core/TrackManager.hpp"
#include "magda/daw/core/UndoManager.hpp"
#include "magda/daw/ui/components/tracks/TrackContentPanel.hpp"
#include "magda/daw/ui/components/clips/ClipComponent.hpp"
#include "magda/daw/ui/state/TimelineController.hpp"
#include "magda/daw/ui/state/TimelineEvents.hpp"

/**
 * Clip drag destinations (#2179)
 *
 * A clip dragged over a lane that cannot hold it used to follow the pointer
 * onto that lane, show a ghost there and be declined on release: the gesture
 * said yes for as long as it lasted and said no at the only moment the user
 * could no longer change their mind.
 *
 * What is pinned here is that the drag steps over such a lane the way the
 * keyboard nudge already does, and -- the part that made the old behaviour a
 * bug rather than a preference -- that the preview and the release agree. The
 * pure index rules underneath are covered headless in
 * test_clip_drag_targets.cpp; this drives the panel's real drag entry points
 * over a stack with a refusing lane in the middle of it.
 */

using namespace magda;

namespace {

constexpr double testTempoBPM = 120.0;
constexpr double testZoomPixelsPerBeat = 40.0;

TrackId trackOf(ClipId clipId) {
    const auto* clip = ClipManager::getInstance().getClip(clipId);
    return clip ? clip->trackId : INVALID_TRACK_ID;
}

// Media / Separator / Media / Media, so a clip on the top track has a lane it
// cannot land on directly beneath it and two it can below that. The chord track
// would be the other refusing lane, but it always has the top row (#3228).
struct DragFixture {
    TimelineController controller;
    TrackContentPanel panel;
    TrackId topTrack = INVALID_TRACK_ID;
    TrackId refusingTrack = INVALID_TRACK_ID;
    TrackId middleTrack = INVALID_TRACK_ID;
    TrackId bottomTrack = INVALID_TRACK_ID;

    DragFixture() {
        auto& trackManager = TrackManager::getInstance();
        topTrack = trackManager.createTrack("Top", TrackType::Media);
        refusingTrack = trackManager.createTrack("", TrackType::Separator);
        middleTrack = trackManager.createTrack("Middle", TrackType::Media);
        bottomTrack = trackManager.createTrack("Bottom", TrackType::Media);

        panel.setSize(2000, 600);
        panel.setTempo(testTempoBPM);
        panel.setZoom(testZoomPixelsPerBeat);
        panel.setController(&controller);
        controller.dispatch(SetSnapEnabledEvent{false});
    }

    /// Open an automation lane under @p trackId, so its row is taller than its
    /// track and there is a band of Y inside the stack that is not any track's
    /// own lane area.
    AutomationLaneId showAutomationLaneOn(TrackId trackId) {
        AutomationTarget target;
        target.kind = ControlTarget::Kind::TrackVolume;
        target.devicePath = ChainNodePath::trackLevel(trackId);
        const auto laneId =
            AutomationManager::getInstance().createLane(target, AutomationLaneType::Absolute);
        AutomationManager::getInstance().setLaneVisible(laneId, true);
        return laneId;
    }

    ClipId addClip(TrackId trackId, double startBeats, double lengthBeats = 4.0) {
        return ClipManager::getInstance().createMidiClipBeats(trackId, startBeats, lengthBeats,
                                                              ClipView::Arrangement);
    }

    /// A pointer position in the middle of a lane, which is where a user
    /// dragging onto that lane leaves the mouse.
    int centreOfLane(int lane) const {
        return panel.getTrackYPosition(lane) + panel.getTrackTotalHeight(lane) / 2;
    }

    // Asked of the panel rather than assumed from creation order: display
    // order is the panel's to decide, and a test that hard-codes it is testing
    // its own arithmetic.
    TrackId trackIdAtLane(int lane) const {
        const auto& lanes = panel.getVisibleTrackIds();
        return (lane >= 0 && lane < static_cast<int>(lanes.size()))
                   ? lanes[static_cast<size_t>(lane)]
                   : INVALID_TRACK_ID;
    }

    int laneOf(TrackId trackId) const {
        const auto& lanes = panel.getVisibleTrackIds();
        for (int lane = 0; lane < static_cast<int>(lanes.size()); ++lane)
            if (lanes[static_cast<size_t>(lane)] == trackId)
                return lane;
        return -1;
    }
};

}  // namespace

class ClipDragTargetsJuceTest final : public juce::UnitTest {
  public:
    ClipDragTargetsJuceTest() : juce::UnitTest("Clip Drag Targets Tests", "magda") {}

    void runTest() override {
        testDragStepsOverARefusingLane();
        testPreviewAndReleaseAgree();
        testSelectionKeepsItsSpreadAcrossARefusingLane();
        testDragPinsWhenNoLaneAccepts();
        testFrozenLanesAreSteppedOver();
        testAnAutomationLaneBelongsToItsOwnTrack();
#if !JUCE_MAC
        testCtrlClickTogglesAndCtrlDragCopies();
#endif
    }

  private:
    static ClipComponent* componentFor(DragFixture& f, ClipId id) {
        for (auto* child : f.panel.getChildren())
            if (auto* clip = dynamic_cast<ClipComponent*>(child); clip && clip->getClipId() == id)
                return clip;
        return nullptr;
    }

    // Ctrl is the Windows copy modifier: a click still toggles the selection,
    // a drag leaves the original where it is and drops a copy.
    void testCtrlClickTogglesAndCtrlDragCopies() {
        beginTest("Ctrl+click toggles a clip, Ctrl+drag copies it");
        magda::test::runWithCleanJuceState([this] {
            DragFixture f;
            const auto a = f.addClip(f.topTrack, 0.0);
            const auto b = f.addClip(f.topTrack, 8.0);
            auto* component = componentFor(f, b);
            expect(component != nullptr);
            if (component == nullptr)
                return;
            auto& selection = SelectionManager::getInstance();
            selection.selectClip(a);

            const auto mods = juce::ModifierKeys(juce::ModifierKeys::commandModifier |
                                                 juce::ModifierKeys::leftButtonModifier);
            const juce::Point<float> down{static_cast<float>(component->getWidth()) / 2.0f, 8.0f};
            auto event = [&](juce::Point<float> p) {
                return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), p, mods,
                                        0, 0, 0, 0, 0, component, component,
                                        juce::Time::getCurrentTime(), down,
                                        juce::Time::getCurrentTime(), 1, p != down);
            };

            component->mouseDown(event(down));
            component->mouseUp(event(down));
            expect(selection.isClipSelected(a) && selection.isClipSelected(b),
                   "Ctrl+click adds the clip to the selection");

            component->mouseDown(event(down));
            component->mouseUp(event(down));
            expect(selection.isClipSelected(a) && !selection.isClipSelected(b),
                   "a second Ctrl+click takes it out again");

            auto& clips = ClipManager::getInstance();
            const auto before = clips.getArrangementClips().size();
            selection.selectClip(b);
            component = componentFor(f, b);
            const juce::Point<float> up = down + juce::Point<float>{100.0f, 0.0f};
            component->mouseDown(event(down));
            component->mouseDrag(event(up));
            component->mouseUp(event(up));
            expectEquals(static_cast<int>(clips.getArrangementClips().size()),
                         static_cast<int>(before) + 1, "Ctrl+drag makes one copy");
            expectWithinAbsoluteError(clips.getClip(b)->placement.startBeat, 8.0, 1.0e-9,
                                      "the original stays put");
        });
    }

    // The ghost the drag is showing, expressed as the lane it sits on, which is
    // the thing the user is reading off the screen.
    int ghostLane(const DragFixture& f, ClipId clipId) {
        const auto bounds = f.panel.getClipGhostBounds(clipId);
        if (bounds.isEmpty())
            return -1;
        return f.panel.getTrackIndexAtY(bounds.getCentreY());
    }

    void testDragStepsOverARefusingLane() {
        beginTest("A drag onto a lane that cannot hold the clip lands past it");

        magda::test::runWithCleanJuceState([this] {
            DragFixture f;
            const ClipId clip = f.addClip(f.topTrack, 0.0);
            SelectionManager::getInstance().selectClip(clip);

            // The premise, asserted rather than assumed: a refusing lane with a
            // usable one either side of it. Without this the case degenerates
            // into clamping at the end of the stack, which is a different rule
            // and would pass while testing nothing.
            expect(f.laneOf(f.topTrack) < f.laneOf(f.refusingTrack) &&
                       f.laneOf(f.refusingTrack) < f.laneOf(f.middleTrack),
                   "the refusing lane should sit between the two media lanes, got " +
                       juce::String(f.laneOf(f.topTrack)) + "/" +
                       juce::String(f.laneOf(f.refusingTrack)) + "/" +
                       juce::String(f.laneOf(f.middleTrack)));

            // The panel resolves the destination for both the ghost and the
            // commit; a single-clip drag asks it exactly this way.
            f.panel.beginClipDragTargets({clip}, clip);

            // Pointer on the lane that cannot hold it.
            const int delta = f.panel.clipDragSlotDelta(f.centreOfLane(f.laneOf(f.refusingTrack)));
            const TrackId target = f.panel.clipDragTargetTrackId(f.topTrack, delta);
            expect(target != f.refusingTrack, "the refusing lane must never be a destination");
            expect(target == f.topTrack,
                   "halfway onto the refusing lane the clip stays on its own track");

            // Pointer on the lane below it: the usable lane the step-over reaches.
            const int pastDelta =
                f.panel.clipDragSlotDelta(f.centreOfLane(f.laneOf(f.middleTrack)));
            expect(f.panel.clipDragTargetTrackId(f.topTrack, pastDelta) == f.middleTrack,
                   "the drag should reach the track below the refusing lane");
        });
    }

    void testPreviewAndReleaseAgree() {
        beginTest("Right-drag from a clip erases crossed clips in one undo step");
        magda::test::runWithCleanJuceState([this] {
            DragFixture f;
            const auto a = f.addClip(f.topTrack, 0.0);
            const auto b = f.addClip(f.topTrack, 5.0);
            const auto c = f.addClip(f.topTrack, 10.0);
            const auto untouched = f.addClip(f.bottomTrack, 0.0);
            ClipComponent* start = nullptr;
            ClipComponent* end = nullptr;
            for (auto* child : f.panel.getChildren()) {
                if (auto* clip = dynamic_cast<ClipComponent*>(child)) {
                    if (clip->getClipId() == a)
                        start = clip;
                    if (clip->getClipId() == c)
                        end = clip;
                }
            }
            expect(start && end);
            if (!start || !end)
                return;
            const auto down = start->getLocalBounds().getCentre().toFloat();
            const auto up = (end->getBounds().getCentre() - start->getPosition()).toFloat();
            auto press = [&](juce::Point<float> p) {
                return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), p,
                                        juce::ModifierKeys::rightButtonModifier, 0, 0, 0, 0, 0,
                                        start, start, juce::Time::getCurrentTime(), down,
                                        juce::Time::getCurrentTime(), 1, p != down);
            };
            start->mouseDown(press(down));
            start->mouseDrag(press(up));
            start->mouseUp(press(up));
            auto& cm = ClipManager::getInstance();
            expect(!cm.getClip(a) && !cm.getClip(b) && !cm.getClip(c) && cm.getClip(untouched));
            expect(UndoManager::getInstance().undo());
            expect(cm.getClip(a) && cm.getClip(b) && cm.getClip(c) && cm.getClip(untouched));
        });
        beginTest("Small vertical slips stay in lane. Occupied lanes take the drop on top");
        magda::test::runWithCleanJuceState([this] {
            DragFixture f;
            const auto clip = f.addClip(f.middleTrack, 0.0);
            const auto other = f.addClip(f.middleTrack, 32.0);
            const auto existing = f.addClip(f.bottomTrack, 0.0);
            const int y = f.centreOfLane(f.laneOf(f.middleTrack));
            SelectionManager::getInstance().selectClips({clip, other});
            f.panel.startMultiClipDrag(clip, {100, y});
            const int edge = f.panel.getTrackYPosition(f.laneOf(f.bottomTrack));
            expectEquals(f.panel.clipDragSlotDelta(edge + 3), 0);
            f.panel.updateMultiClipDrag({100, f.centreOfLane(f.laneOf(f.bottomTrack))});
            f.panel.finishMultiClipDrag();
            auto& cm = ClipManager::getInstance();
            for (auto id : {clip, other, existing}) {
                const auto* result = cm.getClip(id);
                expect(result && result->trackId == f.bottomTrack);
            }
            // Stacked like a same-lane drop: the covered clip stays, below the moved one.
            const auto* moved = cm.getClip(clip);
            const auto* covered = cm.getClip(existing);
            expect(moved && covered && clipSitsBelow(*covered, *moved));
        });

        beginTest("The lane the ghost sits on at release is the lane the clip lands on");

        // Every lane in the stack, including the refusing one, because the
        // disagreement this replaced only appeared over that lane. Each pass
        // gets its own clean state: sharing one would stack a second set of
        // tracks under the first and leave the lane indices meaning something
        // else on every iteration after the first.
        for (int lane = 0; lane < 4; ++lane) {
            magda::test::runWithCleanJuceState([this, lane] {
                DragFixture f;
                expect(static_cast<int>(f.panel.getVisibleTrackIds().size()) == 4,
                       "the fixture should be four lanes, got " +
                           juce::String(static_cast<int>(f.panel.getVisibleTrackIds().size())));

                const ClipId clip = f.addClip(f.topTrack, 0.0);
                const ClipId partner = f.addClip(f.middleTrack, 32.0);
                SelectionManager::getInstance().selectClips({clip, partner});

                f.panel.startMultiClipDrag(clip, {100, f.centreOfLane(f.laneOf(f.topTrack))});
                f.panel.updateMultiClipDrag({100, f.centreOfLane(lane)});

                const int previewLane = ghostLane(f, clip);
                f.panel.finishMultiClipDrag();

                const TrackId landed = trackOf(clip);
                if (previewLane < 0) {
                    expect(landed == f.topTrack,
                           "no ghost means the clip did not move, lane " + juce::String(lane));
                } else {
                    expect(f.trackIdAtLane(previewLane) == landed,
                           "ghost lane " + juce::String(previewLane) +
                               " disagreed with the committed track, pointer on lane " +
                               juce::String(lane));
                }
                expect(landed != f.refusingTrack, "a clip must never land on the refusing lane");
            });
        }
    }

    void testSelectionKeepsItsSpreadAcrossARefusingLane() {
        beginTest("A selection either side of a refusing lane keeps its spread");

        magda::test::runWithCleanJuceState([this] {
            DragFixture f;
            // Two clips two usable lanes apart: top and middle, with the refusing
            // lane between them. A delta in raw lane indices would move them by
            // different amounts once one has stepped over and the other has not.
            const ClipId upper = f.addClip(f.topTrack, 0.0);
            const ClipId lower = f.addClip(f.middleTrack, 32.0);
            SelectionManager::getInstance().selectClips({upper, lower});

            f.panel.startMultiClipDrag(upper, {100, f.centreOfLane(f.laneOf(f.topTrack))});
            f.panel.updateMultiClipDrag({100, f.centreOfLane(f.laneOf(f.middleTrack))});
            f.panel.finishMultiClipDrag();

            // One usable lane down for both: top -> middle, middle -> bottom.
            // The pair is now against the end of the stack, which is what stops
            // it, and neither clip has been pulled onto the other's lane.
            expect(trackOf(upper) == f.middleTrack, "the upper clip should move one usable lane");
            expect(trackOf(lower) == f.bottomTrack, "the lower clip should move with it");
        });
    }

    void testDragPinsWhenNoLaneAccepts() {
        beginTest("A drag with nowhere to go keeps its vertical position");

        magda::test::runWithCleanJuceState([this] {
            auto& trackManager = TrackManager::getInstance();
            TimelineController controller;
            TrackContentPanel panel;
            const TrackId media = trackManager.createTrack("Only", TrackType::Media);
            trackManager.createTrack("Chords", TrackType::Chord);
            panel.setSize(2000, 600);
            panel.setTempo(testTempoBPM);
            panel.setZoom(testZoomPixelsPerBeat);
            panel.setController(&controller);

            const ClipId clip = ClipManager::getInstance().createMidiClipBeats(
                media, 0.0, 4.0, ClipView::Arrangement);
            SelectionManager::getInstance().selectClip(clip);
            panel.beginClipDragTargets({clip}, clip);

            // Anywhere in the stack, and off the bottom of it: the only other
            // lane refuses the clip, so vertical movement has nothing to offer.
            for (int y : {0, 40, 200, 5000}) {
                const int delta = panel.clipDragSlotDelta(y);
                expect(panel.clipDragTargetTrackId(media, delta) == media,
                       "the clip should stay on its own track at y=" + juce::String(y));
            }
        });
    }

    void testFrozenLanesAreSteppedOver() {
        beginTest("A frozen lane is stepped over rather than dropped into");

        magda::test::runWithCleanJuceState([this] {
            DragFixture f;
            auto& trackManager = TrackManager::getInstance();
            if (auto* track = trackManager.getTrack(f.middleTrack))
                track->frozen = true;

            const ClipId clip = f.addClip(f.topTrack, 0.0);
            SelectionManager::getInstance().selectClip(clip);
            f.panel.beginClipDragTargets({clip}, clip);

            // Lanes 1 and 2 both refuse now — the separator by type, the
            // middle track by being rendered to audio — so the drag reaches
            // the bottom track or stays put, never either of them.
            for (int lane = 1; lane < 4; ++lane) {
                const int delta = f.panel.clipDragSlotDelta(f.centreOfLane(lane));
                const TrackId target = f.panel.clipDragTargetTrackId(f.topTrack, delta);
                expect(target == f.topTrack || target == f.bottomTrack,
                       "a frozen or refusing lane must not be a destination, pointer on lane " +
                           juce::String(lane));
            }

            // ...and it does reach past both of them.
            const int delta = f.panel.clipDragSlotDelta(f.centreOfLane(3));
            expect(f.panel.clipDragTargetTrackId(f.topTrack, delta) == f.bottomTrack,
                   "the drag should reach the bottom track");
        });
    }

    // getTrackIndexAtY answers -1 both for a pointer below the arrangement and
    // for one inside a track's automation lanes, and a drag that reads the
    // second as the first sends the ghost to the bottom of the stack from a
    // position the user is holding halfway up it.
    void testAnAutomationLaneBelongsToItsOwnTrack() {
        beginTest("Per-track disclosure, lane titles and global hide keep rows aligned");
        magda::test::runWithCleanJuceState([this] {
            DragFixture f;
            auto& am = AutomationManager::getInstance();
            auto& config = Config::getInstance();
            const auto saved = config.getSimpleTrackHeaders();
            const int row = f.laneOf(f.topTrack);
            const auto height = [&] { return f.panel.getTrackTotalHeight(row); };
            const int base = height();
            const auto id = f.showAutomationLaneOn(f.topTrack);
            f.showAutomationLaneOn(f.middleTrack);
            am.setLaneName(id, "Swell");
            expect(automationDestination(*am.getLane(id)).contains("Top"));
            expect(automationDestination(*am.getLane(id)).contains("Track Volume"));
            juce::Component host;
            auto buttons = makeAutoLaneHeaderButtons(id, host);
            const int full = height();
            buttons->titleBtn->onClick();
            expect(height() > base && height() < full);
            buttons->titleBtn->onClick();
            expectEquals(height(), full);
            for (bool simple : {false, true}) {
                config.setSimpleTrackHeaders(simple);
                am.setTrackLanesFolded(f.topTrack, true);
                expectEquals(height(), base);
                expect(am.areLanesShownFor(f.middleTrack));
                am.setGlobalLaneVisibility(false);
                am.setTrackLanesFolded(f.topTrack, false);
                expectEquals(height(), full);
                expect(!am.areLanesShownFor(f.middleTrack));
                am.setLaneVisible(id, false);
                expectEquals(height(), base);
                am.setTrackLanesFolded(f.topTrack, false);
                expectEquals(height(), full);
                am.showAllTrackLanes();
                expect(am.areLanesShownFor(f.middleTrack));
                expectEquals(am.getLane(id)->name, juce::String("Swell"));
            }
            config.setSimpleTrackHeaders(saved);
        });

        beginTest("A pointer over an automation lane resolves to the track above it");

        magda::test::runWithCleanJuceState([this] {
            DragFixture f;
            f.showAutomationLaneOn(f.topTrack);

            // The automation band is whatever part of the top track's row no
            // track's own lane area claims. Found by probing rather than
            // computed, so the test does not have to know how the row is laid
            // out -- only that a gap exists inside the stack.
            const int topLane = f.laneOf(f.topTrack);
            const int rowStart = f.panel.getTrackYPosition(topLane);
            const int rowEnd = rowStart + f.panel.getTrackTotalHeight(topLane);
            int automationY = -1;
            for (int y = rowStart; y < rowEnd; ++y)
                if (f.panel.getTrackIndexAtY(y) < 0) {
                    automationY = y;
                    break;
                }

            expect(automationY >= 0,
                   "the fixture needs a visible automation lane to have a gap at all");
            expect(automationY > rowStart && automationY < rowEnd,
                   "the gap should be inside the top track's row, not past the stack");
            if (automationY < 0)
                return;

            const ClipId clip = f.addClip(f.middleTrack, 0.0);
            SelectionManager::getInstance().selectClip(clip);
            f.panel.beginClipDragTargets({clip}, clip);

            const int delta = f.panel.clipDragSlotDelta(automationY);
            expect(f.panel.clipDragTargetTrackId(f.middleTrack, delta) == f.topTrack,
                   "an automation lane belongs to the track it was opened under, "
                   "not to the bottom of the arrangement");
        });
    }
};

static ClipDragTargetsJuceTest clipDragTargetsJuceTest;

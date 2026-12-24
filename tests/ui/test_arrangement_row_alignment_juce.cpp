// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include <juce_gui_basics/juce_gui_basics.h>

#include "JuceTestStateGuard.hpp"
#include "magda/daw/core/SelectionManager.hpp"
#include "magda/daw/ui/components/clips/ClipComponent.hpp"
#include "magda/daw/core/TrackManager.hpp"
#include "magda/daw/ui/components/tracks/ArrangementRows.hpp"
#include "magda/daw/ui/components/tracks/TrackContentPanel.hpp"
#include "magda/daw/ui/components/tracks/TrackControlsPolicy.hpp"
#include "magda/daw/ui/components/tracks/TrackHeadersPanel.hpp"

/**
 * The arrangement's two columns agree on which tracks have rows.
 *
 * The header column and the content column are separate viewports driven to one
 * scroll offset, so they are only ever aligned because they lay out the same
 * tracks at the same heights. A track present in one and absent from the other
 * shifts everything below it by that track's height, and the columns drift
 * further apart the more you scroll.
 *
 * That is what aux returns did. They gained their own fixed strip below the
 * arrangement, the header column learned to skip them, and the content column
 * kept giving them a lane — so it rendered every aux track twice and pushed the
 * rest of its lanes down. It survived six months because it needs an aux track
 * to exist with something below it, and nothing in the UI creates one by
 * default.
 *
 * Both columns now build from `arrangementRows`, so the assertions here are on
 * the predicate it consults and on each column's own rows. Pinning the shared
 * walk is what matters: the bug was one condition written in one panel and not
 * the other, and it can only come back by someone reintroducing that split.
 */

using namespace magda;

namespace {

class ArrangementRowAlignmentTest final : public juce::UnitTest {
  public:
    ArrangementRowAlignmentTest() : juce::UnitTest("Arrangement Row Alignment Tests", "magda") {}

    void runTest() override {
        testMiddleDragOnClip();
        testResizeEndsWhenTheLaneIsRebuilt();
        testDeleteSkipsClipsAlreadyGone();
        testAuxIsTheOnlyTypeWithoutARow();
        testContentColumnGivesNoLaneToAux();
        testAuxDoesNotDisplaceTheTracksBelowIt();
        testChordTrackLeadsTheRows();
        testModelRowsMatchTheContentColumn();
        testHeaderGesturesEndWhenRowsAreRenumbered();
        testSeparatorHasAThinRow();
        testWhatEachTypeExposes();
    }

  private:
    void testMiddleDragOnClip() {
        beginTest("A middle drag on either half of a clip only scrolls the viewport");
        test::resetJuceProjectState();
        auto id = TrackManager::getInstance().createTrack("Keys", TrackType::Media);
        // The panel sizes itself to its tracks. Provide real vertical scroll space.
        for (int i = 0; i < 12; ++i)
            TrackManager::getInstance().createTrack("Below", TrackType::Media);
        auto& clips = ClipManager::getInstance();
        auto first = clips.createMidiClipBeats(id, 1, 2);
        auto second = clips.createMidiClipBeats(id, 6, 2);
        TrackContentPanel panel;
        panel.setSize(2000, 800);
        juce::Viewport viewport;
        viewport.setSize(400, 240);
        viewport.setViewedComponent(&panel, false);
        ClipComponent clip(second, &panel);
        panel.addAndMakeVisible(clip);
        clip.setBounds(200, 100, 200, 80);
        auto& selection = SelectionManager::getInstance();
        selection.selectClip(first);
        for (float y : {12.0f, 68.0f}) {
            viewport.setViewPosition(100, 60);
            auto now = juce::Time::getCurrentTime();
            auto event = [&](float x, float py, int mods) {
                return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),
                                        {x, py}, juce::ModifierKeys(mods), 0, 0, 0, 0, 0,
                                        &clip, &clip, now, {90.0f, y}, now, 1, x != 90.0f);
            };
            clip.mouseDown(event(90, y, juce::ModifierKeys::middleButtonModifier));
            clip.mouseDrag(event(40, y - 20, juce::ModifierKeys::middleButtonModifier));
            clip.mouseUp(event(90, y, 0));
            expectEquals(viewport.getViewPositionX(), 150, "horizontal");
            expectEquals(viewport.getViewPositionY(), 80, "vertical");
            expect(selection.isClipSelected(first) && !selection.isClipSelected(second));
            expect(clips.getClipsOnTrack(id).size() == 2 && clips.getClip(second) != nullptr);
        }
    }

    static ClipComponent* componentFor(TrackContentPanel& panel, ClipId id) {
        for (auto* child : panel.getChildren())
            if (auto* clip = dynamic_cast<ClipComponent*>(child);
                clip != nullptr && clip->getClipId() == id)
                return clip;
        return nullptr;
    }

    void testResizeEndsWhenTheLaneIsRebuilt() {
        beginTest("A resize whose lane is rebuilt under it puts the clip back");
        test::resetJuceProjectState();
        const auto track = TrackManager::getInstance().createTrack("Keys", TrackType::Media);
        auto& clips = ClipManager::getInstance();
        const auto id = clips.createMidiClipBeats(track, 4, 4);
        TrackContentPanel panel;
        panel.setSize(2000, 400);
        panel.setZoom(40.0);
        auto* clip = componentFor(panel, id);
        expect(clip != nullptr, "the lane built the clip");
        if (clip == nullptr)
            return;

        const auto x = static_cast<float>(clip->getWidth() - 2);
        const auto y = static_cast<float>(clip->getHeight() / 2);
        const auto now = juce::Time::getCurrentTime();
        const auto event = [&](float px) {
            return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), {px, y},
                                    juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier), 0,
                                    0, 0, 0, 0, clip, clip, now, {x, y}, now, 1, px != x);
        };
        clip->mouseDown(event(x));
        clip->mouseDrag(event(x + 80.0f));
        expect(clip->isCurrentlyDragging(), "the right edge is being dragged");
        expect(clips.getClip(id)->placement.lengthBeats > 4.5, "and the model previews it");

        // What an agent's API call does in the middle of the drag: the release never arrives.
        clips.createMidiClipBeats(track, 20, 2);
        expectWithinAbsoluteError(clips.getClip(id)->placement.lengthBeats, 4.0, 1.0e-6);
        const auto* rebuilt = componentFor(panel, id);
        expect(rebuilt != nullptr && !rebuilt->isCurrentlyDragging(), "no drag is left running");
    }

    void testDeleteSkipsClipsAlreadyGone() {
        beginTest("Delete leaves out a selected clip that something else already removed");
        test::resetJuceProjectState();
        const auto track = TrackManager::getInstance().createTrack("Keys", TrackType::Media);
        auto& clips = ClipManager::getInstance();
        const auto gone = clips.createMidiClipBeats(track, 0, 2);
        const auto kept = clips.createMidiClipBeats(track, 4, 2);
        TrackContentPanel panel;
        panel.setSize(2000, 400);
        SelectionManager::getInstance().selectClips({gone, kept});
        // An API call or an undo: the selection is not told.
        clips.deleteClip(gone);

        auto& undo = UndoManager::getInstance();
        expect(panel.keyPressed(juce::KeyPress(juce::KeyPress::deleteKey)));
        expect(clips.getArrangementClips().empty(), "the clip still there is deleted");
        expectEquals(undo.getUndoDescription(), juce::String("Delete Clip"), "as one plain step");

        undo.undo();
        const auto restored = clips.getArrangementClips();
        expect(restored.size() == 1 && restored.front().id == kept, "undo restores only that one");
    }

    void testAuxIsTheOnlyTypeWithoutARow() {
        beginTest("Aux is the only track type without an arrangement row");

        expect(!occupiesArrangementRow(TrackType::Aux), "aux belongs in its own strip");

        for (const auto type : {TrackType::Media, TrackType::Group, TrackType::Chord,
                                TrackType::Master, TrackType::MultiOut, TrackType::Separator}) {
            expect(occupiesArrangementRow(type),
                   "every non-aux type keeps its row: " + juce::String(static_cast<int>(type)));
        }
    }

    void testContentColumnGivesNoLaneToAux() {
        beginTest("The content column gives an aux return no lane");

        test::resetJuceProjectState();
        auto& trackManager = TrackManager::getInstance();
        trackManager.createTrack("Audio", TrackType::Media);
        trackManager.createTrack("Send", TrackType::Aux);
        trackManager.createTrack("Below", TrackType::Media);

        TrackContentPanel panel;
        panel.setSize(2000, 400);

        // Three tracks exist; two of them have lanes here. The aux return is
        // rendered by MainView's aux strip instead.
        expectEquals(panel.getNumTracks(), 2, "aux should not occupy a lane");
    }

    void testAuxDoesNotDisplaceTheTracksBelowIt() {
        beginTest("An aux return does not push the lanes below it down");

        test::resetJuceProjectState();
        auto& trackManager = TrackManager::getInstance();
        trackManager.createTrack("First", TrackType::Media);
        trackManager.createTrack("Second", TrackType::Media);

        TrackContentPanel withoutAux;
        withoutAux.setSize(2000, 400);
        const int secondRowY = withoutAux.getTrackYPosition(1);
        expect(secondRowY > 0, "the second lane should sit below the first");

        // The same two audio tracks, with an aux return created between them.
        // Its row must not exist, so the second audio track keeps its position —
        // which is what keeps it level with its header.
        test::resetJuceProjectState();
        trackManager.createTrack("First", TrackType::Media);
        trackManager.createTrack("Send", TrackType::Aux);
        trackManager.createTrack("Second", TrackType::Media);

        TrackContentPanel withAux;
        withAux.setSize(2000, 400);
        expectEquals(withAux.getNumTracks(), 2, "aux should not occupy a lane");
        // The last lane, not index 1: with the bug present index 1 *is* the aux
        // row and sits exactly where the second audio track should, so an
        // assertion there passes either way. What moves is the track after it.
        expectEquals(withAux.getTrackYPosition(withAux.getNumTracks() - 1), secondRowY,
                     "an aux return between two tracks must not move the lower one");
    }

    void testWhatEachTypeExposes() {
        beginTest("Each track type exposes its own controls and no others");

        // #3228: volume and the audition control; #3325: record-arm.
        const auto chord = TrackControlsPolicy::forType(TrackType::Chord);
        expect(chord.gain && chord.mute && chord.record, "volume, audition and record-arm");
        expect(chord.muteStyle == TrackControlsPolicy::MuteStyle::ChordAudition);
        expect(!chord.pan && !chord.solo && !chord.monitor && !chord.automation);
        expect(!chord.anyRouting() && !chord.sends && !chord.meter);

        for (const auto type : {TrackType::Aux, TrackType::Group}) {
            const auto bus = TrackControlsPolicy::forType(type);
            expect(!bus.record && !bus.monitor, "a bus has no input to record or monitor");
            expect(bus.gain && bus.pan && bus.mute && bus.solo);
        }

        const auto aux = TrackControlsPolicy::forType(TrackType::Aux);
        expect(!aux.anyRouting() && !aux.sends, "an aux return has no routing or sends");

        const auto media = TrackControlsPolicy::forType(TrackType::Media);
        expect(media.record && media.monitor, "the regular track keeps them");
        expect(media.anyRouting() && media.sends);

        const auto separator = TrackControlsPolicy::forType(TrackType::Separator);
        expect(!separator.gain && !separator.mute && !separator.meter, "a separator has none");
    }

    void testChordTrackLeadsTheRows() {
        beginTest("The chord track has the top row wherever it sits in the track list");

        test::resetJuceProjectState();
        auto& trackManager = TrackManager::getInstance();
        const auto first = trackManager.createTrack("First", TrackType::Media);
        const auto chord = trackManager.createTrack("", TrackType::Chord);
        const auto second = trackManager.createTrack("Second", TrackType::Media);

        TrackContentPanel panel;
        panel.setSize(2000, 400);

        const auto& rows = panel.getVisibleTrackIds();
        expect(rows == std::vector<TrackId>{chord, first, second}, "chord should lead the rows");
        expect(trackManager.getTracks().front().id == first, "the track list keeps its order");
    }

    void testModelRowsMatchTheContentColumn() {
        beginTest("The rows read from the model are the rows both columns build");

        test::resetJuceProjectState();
        auto& trackManager = TrackManager::getInstance();
        const auto first = trackManager.createTrack("First", TrackType::Media);
        trackManager.createTrack("Send", TrackType::Aux);
        trackManager.createTrack("", TrackType::Chord);
        trackManager.createTrack("", TrackType::Separator);
        const auto group = trackManager.createGroupTrack("Group");
        const auto child = trackManager.createTrack("Child", TrackType::Media);
        trackManager.addTrackToGroup(child, group);
        trackManager.setTrackHeight(first, ViewMode::Arrange, 120);

        // A parked header column answers layout questions from these rows alone.
        const auto sameRows = [this](const juce::String& when) {
            TrackContentPanel panel;
            panel.setSize(2000, 400);
            TrackHeadersPanel headers;
            headers.setSize(300, 400);
            const auto rows = arrangementRows(ViewMode::Arrange);
            const auto& built = panel.getVisibleTrackIds();
            expectEquals(rows.size(), built.size(), when);
            expectEquals(static_cast<size_t>(headers.getNumTracks()), rows.size(), when);
            int top = 0;
            for (size_t i = 0; i < rows.size() && i < built.size(); ++i) {
                const auto row = static_cast<int>(i);
                expect(rows[i].trackId == built[i], when + ", row " + juce::String(row));
                expectEquals(rows[i].height, panel.getTrackHeight(row), when);
                expectEquals(headers.getTrackHeight(row), rows[i].height, when + ", header");
                expectEquals(headers.getTrackYPosition(row), top, when + ", header top");
                top += rows[i].height;
            }
            return rows.size();
        };
        const auto open = sameRows("open group");
        expect(open >= 4, "the aux return has no row and the others do");
        const auto rows = arrangementRows(ViewMode::Arrange);
        expect(rows.back().trackId == child && rows.back().depth == 1, "the child is nested");
        expect(rows.front().depth == 0, "a top-level track is not");

        trackManager.setTrackCollapsed(group, true);
        expectEquals(sameRows("collapsed group"), open - 1, "the child's row goes");
    }

    void testHeaderGesturesEndWhenRowsAreRenumbered() {
        beginTest("A header resize, reorder or deferred select ends when its rows are renumbered");

        test::resetJuceProjectState();
        auto& trackManager = TrackManager::getInstance();
        auto& selection = SelectionManager::getInstance();
        const auto height = [&](TrackId id) {
            return trackManager.getTrack(id)->viewSettings.getHeight(ViewMode::Arrange);
        };
        const auto order = [&] {
            std::vector<TrackId> ids;
            for (const auto& track : trackManager.getTracks())
                ids.push_back(track.id);
            return ids;
        };
        const auto build = [&] {
            test::resetJuceProjectState();
            std::vector<TrackId> ids;
            for (const auto* name : {"A", "B", "C", "D"})
                ids.push_back(trackManager.createTrack(name, TrackType::Media));
            return ids;
        };
        auto time = juce::Time::getCurrentTime();
        // mouseDown drops a second delivery with the same event time, so each event has its own.
        const auto event = [&time](TrackHeadersPanel& headers, float y, float downY) {
            time += juce::RelativeTime::milliseconds(20);
            return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),
                                    {150.0f, y},
                                    juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier), 0,
                                    0, 0, 0, 0, &headers, &headers, time, {150.0f, downY}, time,
                                    1, y != downY);
        };
        const auto rowTop = [](TrackHeadersPanel& headers, int row) {
            return static_cast<float>(headers.getTrackYPosition(row));
        };

        {
            const auto ids = build();
            TrackHeadersPanel headers;
            headers.setSize(300, 600);
            juce::Component& mouse = headers;  // the handlers are private on the panel
            const float handle = rowTop(headers, 2) - 2.0f;  // the bottom edge of B's row
            mouse.mouseDown(event(headers, handle, handle));
            mouse.mouseDrag(event(headers, handle + 10.0f, handle));
            expect(height(ids[1]) != height(ids[2]), "the drag resizes B");

            // An agent deletes the row above mid-drag: row 1 is now C.
            const auto heightOfB = height(ids[1]);
            const auto heightOfC = height(ids[2]);
            trackManager.deleteTrack(ids[0]);
            mouse.mouseDrag(event(headers, handle + 40.0f, handle));
            mouse.mouseUp(event(headers, handle + 40.0f, handle));
            expectEquals(height(ids[2]), heightOfC, "the row that moved under the index");
            expectEquals(height(ids[1]), heightOfB, "the row the drag started on");
        }
        {
            const auto ids = build();
            TrackHeadersPanel headers;
            headers.setSize(300, 600);
            juce::Component& mouse = headers;  // the handlers are private on the panel
            // In a multi-selection the press selects nothing, so only the drag is under test.
            selection.selectTracks({ids[1], ids[2]});
            const float body = rowTop(headers, 1) + 4.0f;  // B
            mouse.mouseDown(event(headers, body, body));
            trackManager.deleteTrack(ids[0]);
            const auto before = order();
            const float below = static_cast<float>(headers.getTotalTracksHeight() + 20);
            mouse.mouseDrag(event(headers, below, body));
            mouse.mouseUp(event(headers, below, body));
            expect(order() == before, "no track is moved by a drag that started on other rows");
        }
        {
            const auto ids = build();
            TrackHeadersPanel headers;
            headers.setSize(300, 600);
            juce::Component& mouse = headers;  // the handlers are private on the panel
            selection.selectTracks({ids[1], ids[2], ids[3]});
            const float body = rowTop(headers, 2) + 4.0f;  // C, inside the multi-selection
            mouse.mouseDown(event(headers, body, body));
            trackManager.deleteTrack(ids[0]);
            const auto before = selection.getSelectedTracks();
            mouse.mouseUp(event(headers, body, body));
            expect(selection.getSelectedTracks() == before, "the release selects no other row");
        }
        test::resetJuceProjectState();
    }

    void testSeparatorHasAThinRow() {
        beginTest("A separator's row is thin and only a little resizable");

        test::resetJuceProjectState();
        auto& trackManager = TrackManager::getInstance();
        trackManager.createTrack("First", TrackType::Media);
        const auto separator = trackManager.createTrack("", TrackType::Separator);

        TrackContentPanel panel;
        panel.setSize(2000, 400);

        expectEquals(panel.getNumTracks(), 2, "a separator has a row");
        expectEquals(panel.getTrackHeight(1), kSeparatorRowHeight, "thin to start with");

        // Row heights above its range are refused, in the model and in the lane.
        trackManager.setTrackHeight(separator, ViewMode::Arrange, 200);
        panel.setTrackHeight(1, 200);
        const auto* track = trackManager.getTrack(separator);
        expectEquals(track->viewSettings.getHeight(ViewMode::Arrange), kMaxSeparatorRowHeight);
        expectEquals(panel.getTrackHeight(1), kMaxSeparatorRowHeight);

        // Below a regular track's minimum is its own range.
        trackManager.setTrackHeight(separator, ViewMode::Arrange, kSeparatorRowHeight);
        panel.setTrackHeight(1, kSeparatorRowHeight);
        expectEquals(panel.getTrackHeight(1), kSeparatorRowHeight);
    }
};

ArrangementRowAlignmentTest arrangementRowAlignmentTest;

}  // namespace

// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include <juce_core/juce_core.h>

#include <atomic>

#include "magda/daw/audio/MidiBridge.hpp"
#include "magda/daw/core/MidiTypes.hpp"

// Covers the note-event fan-out shared by the real-MIDI path
// (handleIncomingMidiMessage) and the synthesized QWERTY path
// (broadcastSynthesizedNote). The latter is public, so it exercises the shared
// MidiBridge::notifyNoteEventIfMonitored helper directly: note listeners must fire
// only for tracks that are both routed to the source device and monitored.
class MidiBridgeNoteEventsTest final : public juce::UnitTest {
  public:
    MidiBridgeNoteEventsTest() : juce::UnitTest("MidiBridge Note Events Tests", "magda") {}

    void runTest() override {
        testSynthesizedNoteFiresForMonitoredTrack();
        testSynthesizedNoteSilentWhenNotMonitored();
        testSynthesizedNoteSilentForUnroutedDevice();
        testAllRoutingMatchesSynthesizedNote();
        testListenersAreKeyedByOwner();
        testRecordingQueueTakesArmedTracksOnly();

        // The callbacks above close over stack frames that are gone.
        magda::MidiBridge::getInstance().resetTestState();
    }

  private:
    static constexpr magda::TrackId kTrackId = 778801;
    static constexpr const char* kDeviceId = "qwerty-note-events-test-device";

    struct Capture {
        int noteOnCount = 0;
        int noteOffCount = 0;
        magda::TrackId lastTrack = magda::INVALID_TRACK_ID;
        magda::MidiNoteEvent lastEvent{};
    };

    /// The one service, with the previous case's routes and callbacks cleared off it.
    static magda::MidiBridge& freshBridge() {
        auto& bridge = magda::MidiBridge::getInstance();
        bridge.resetTestState();
        return bridge;
    }

    // Registers a note listener, owned by the capture, that records what it receives.
    static void captureInto(magda::MidiBridge& bridge, Capture& capture) {
        bridge.addNoteEventListener(&capture, [&capture](magda::TrackId trackId,
                                                         const magda::MidiNoteEvent& event) {
            capture.lastTrack = trackId;
            capture.lastEvent = event;
            if (event.isNoteOn)
                ++capture.noteOnCount;
            else
                ++capture.noteOffCount;
        });
    }

    void testSynthesizedNoteFiresForMonitoredTrack() {
        beginTest("Synthesized note fires the note listener for a monitored, routed track");

        auto& bridge = freshBridge();
        bridge.setTrackMidiInput(kTrackId, kDeviceId);
        bridge.startMonitoring(kTrackId);

        Capture capture;
        captureInto(bridge, capture);

        bridge.broadcastSynthesizedNote(kDeviceId, 60, 100, /*isNoteOn=*/true);
        expectEquals(capture.noteOnCount, 1, "Note-on should fire exactly once");
        expectEquals(static_cast<int>(capture.lastTrack), static_cast<int>(kTrackId),
                     "Callback should carry the routed track id");
        expectEquals(capture.lastEvent.noteNumber, 60, "Note number should be forwarded");
        expectEquals(capture.lastEvent.velocity, 100, "Velocity should be forwarded");
        expect(capture.lastEvent.isNoteOn, "Event should be flagged as note-on");

        bridge.broadcastSynthesizedNote(kDeviceId, 60, 0, /*isNoteOn=*/false);
        expectEquals(capture.noteOffCount, 1, "Note-off should fire exactly once");
        expect(!capture.lastEvent.isNoteOn, "Final event should be flagged as note-off");
    }

    void testSynthesizedNoteSilentWhenNotMonitored() {
        beginTest("Synthesized note does not fire when the track is not monitored");

        auto& bridge = freshBridge();
        bridge.setTrackMidiInput(kTrackId, kDeviceId);
        // Deliberately no startMonitoring(): routed but not monitored.

        Capture capture;
        captureInto(bridge, capture);

        bridge.broadcastSynthesizedNote(kDeviceId, 64, 100, /*isNoteOn=*/true);
        expectEquals(capture.noteOnCount, 0, "Unmonitored track must not receive note callbacks");

        // And once monitoring stops mid-session, callbacks stop too.
        bridge.startMonitoring(kTrackId);
        bridge.broadcastSynthesizedNote(kDeviceId, 64, 100, /*isNoteOn=*/true);
        expectEquals(capture.noteOnCount, 1, "Monitoring should re-enable callbacks");
        bridge.stopMonitoring(kTrackId);
        bridge.broadcastSynthesizedNote(kDeviceId, 64, 0, /*isNoteOn=*/false);
        expectEquals(capture.noteOffCount, 0, "Stopping monitoring should silence callbacks");
    }

    void testSynthesizedNoteSilentForUnroutedDevice() {
        beginTest("Synthesized note does not fire when the device is not routed to the track");

        auto& bridge = freshBridge();
        bridge.setTrackMidiInput(kTrackId, kDeviceId);
        bridge.startMonitoring(kTrackId);

        Capture capture;
        captureInto(bridge, capture);

        bridge.broadcastSynthesizedNote("some-other-device", 67, 100, /*isNoteOn=*/true);
        expectEquals(capture.noteOnCount, 0,
                     "A non-matching source device must not fire callbacks");
    }

    void testAllRoutingMatchesSynthesizedNote() {
        beginTest("\"all\" input routing matches any synthesized source device");

        auto& bridge = freshBridge();
        bridge.setTrackMidiInput(kTrackId, "all");
        bridge.startMonitoring(kTrackId);

        Capture capture;
        captureInto(bridge, capture);

        bridge.broadcastSynthesizedNote(kDeviceId, 72, 90, /*isNoteOn=*/true);
        expectEquals(capture.noteOnCount, 1, "\"all\" routing should match any source device");
        expectEquals(capture.lastEvent.noteNumber, 72,
                     "Note number should be forwarded under \"all\"");
    }

    void testListenersAreKeyedByOwner() {
        beginTest("Note listeners register and unregister by owner, in any order");

        auto& bridge = freshBridge();
        bridge.setTrackMidiInput(kTrackId, kDeviceId);
        bridge.startMonitoring(kTrackId);

        Capture first;
        Capture second;
        captureInto(bridge, first);
        captureInto(bridge, second);

        bridge.broadcastSynthesizedNote(kDeviceId, 60, 100, /*isNoteOn=*/true);
        expectEquals(first.noteOnCount, 1, "First listener should hear the note");
        expectEquals(second.noteOnCount, 1, "Second listener should hear the note");

        // The first one to register goes first: the second must stay connected.
        bridge.removeNoteEventListener(&first);
        bridge.broadcastSynthesizedNote(kDeviceId, 62, 100, /*isNoteOn=*/true);
        expectEquals(first.noteOnCount, 1, "A removed listener must not be called");
        expectEquals(second.noteOnCount, 2, "Removing another owner must keep this listener");

        // Re-registering an owner replaces its listener rather than adding a second.
        captureInto(bridge, first);
        captureInto(bridge, first);
        bridge.broadcastSynthesizedNote(kDeviceId, 64, 100, /*isNoteOn=*/true);
        expectEquals(first.noteOnCount, 2, "One owner should hold one listener");
        expectEquals(second.noteOnCount, 3, "Second listener should still hear the note");

        // And the other order.
        bridge.removeNoteEventListener(&second);
        bridge.removeNoteEventListener(&first);
        bridge.removeNoteEventListener(&first);  // a second removal is a no-op
        bridge.broadcastSynthesizedNote(kDeviceId, 65, 100, /*isNoteOn=*/true);
        expectEquals(first.noteOnCount, 2, "No stale listener after both are removed");
        expectEquals(second.noteOnCount, 3, "No stale listener after both are removed");
    }

    void testRecordingQueueTakesArmedTracksOnly() {
        beginTest("While recording, a note is queued for the armed track only");

        constexpr magda::TrackId kOtherTrackId = kTrackId + 1;
        auto& bridge = freshBridge();
        bridge.setTrackMidiInput(kTrackId, kDeviceId);
        bridge.setTrackMidiInput(kOtherTrackId, kDeviceId);
        bridge.setArmedTracks({kTrackId});

        magda::RecordingNoteQueue queue;
        std::atomic<double> position{1.5};
        bridge.setRecordingQueue(&queue, &position);

        bridge.broadcastSynthesizedNote(kDeviceId, 60, 100, /*isNoteOn=*/true);

        magda::RecordingNoteEvent event;
        expect(queue.pop(event), "The armed track's note should be queued");
        expectEquals(event.trackId, static_cast<int>(kTrackId), "Queued for the armed track");
        expectEquals(event.noteNumber, 60, "Note number should be queued");
        expect(!queue.pop(event), "The unarmed track's note must not be queued");

        bridge.setTrackArmed(kTrackId, false);
        bridge.broadcastSynthesizedNote(kDeviceId, 61, 100, /*isNoteOn=*/true);
        expect(!queue.pop(event), "Nothing is queued once the track is disarmed");

        bridge.setRecordingQueue(nullptr, nullptr);
    }
};

static MidiBridgeNoteEventsTest midiBridgeNoteEventsTest;

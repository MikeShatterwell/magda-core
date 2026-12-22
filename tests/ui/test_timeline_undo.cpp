// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_test_macros.hpp>

#include "RemoteTestScopes.hpp"
#include "magda/daw/api/magda_api_live.hpp"
#include "magda/daw/api/remote_service.hpp"
#include "magda/daw/core/AutomationCommands.hpp"
#include "magda/daw/core/AutomationManager.hpp"
#include "magda/daw/core/TrackManager.hpp"
#include "magda/daw/core/UndoManager.hpp"
#include "magda/daw/project/ProjectManager.hpp"
#include "magda/daw/ui/state/MarkerEditCommand.hpp"

using namespace magda;

TEST_CASE("Marker edits undo and redo", "[timeline][undo]") {
    auto& undo = UndoManager::getInstance();
    undo.clearHistory();
    TimelineController controller;
    const auto& markers = controller.getState().markers;

    editMarkers(AddMarkerBeatsEvent{8.0, "Verse", juce::Colours::orange}, "Add Marker");
    REQUIRE(markers.size() == 1);
    const auto id = markers[0].id;
    editMarkers(UpdateMarkerEvent{id, 16.0, "Drop", juce::Colours::red}, "Edit Marker");
    editMarkers(RemoveMarkerEvent{id}, "Delete Marker");
    REQUIRE(markers.empty());

    REQUIRE(undo.undo());
    REQUIRE(markers.size() == 1);
    CHECK(markers[0].name == "Drop");
    CHECK(markers[0].positionBeats == 16.0);
    REQUIRE(undo.undo());
    CHECK(markers[0].name == "Verse");
    CHECK(markers[0].positionBeats == 8.0);
    REQUIRE(undo.undo());
    CHECK(markers.empty());

    REQUIRE(undo.redo());
    REQUIRE(undo.redo());
    REQUIRE(markers.size() == 1);
    CHECK(markers[0].id == id);
    CHECK(markers[0].name == "Drop");

    // An edit that changes nothing leaves no step to undo.
    const auto state = undo.currentState();
    editMarkers(UpdateMarkerEvent{id, 16.0, "Drop", juce::Colours::red}, "Edit Marker");
    CHECK(undo.currentState() == state);
    undo.clearHistory();
}

TEST_CASE("Tempo and time signature edits undo and redo", "[timeline][undo]") {
    auto& undo = UndoManager::getInstance();
    auto& project = ProjectManager::getInstance();
    project.setTempo(120.0);
    project.setTimeSignature(4, 4);
    undo.clearHistory();
    const auto& info = project.getCurrentProjectInfo();

    // The live facade outlives its commands in the app, so the test keeps one too.
    MagdaApiLive api;
    remote::RemoteApiService service{api};
    const auto send = [&](const char* operation, const juce::NamedValueSet& fields) {
        auto* input = new juce::DynamicObject();
        for (const auto& field : fields)
            input->setProperty(field.name, field.value);
        bool ok = false;
        service.dispatch(operation, juce::var(input), test::fullyGrantedContext(),
                         [&](remote::Response value) { ok = value.ok; });
        REQUIRE(ok);
    };
    send("project.setTempo", {{"tempo", 90.0}});
    send("project.setTimeSignature", {{"numerator", 7}, {"denominator", 8}});
    REQUIRE(info.tempo == 90.0);
    REQUIRE(info.timeSignatureNumerator == 7);

    REQUIRE(undo.undo());
    CHECK(info.timeSignatureNumerator == 4);
    CHECK(info.timeSignatureDenominator == 4);
    REQUIRE(undo.undo());
    CHECK(info.tempo == 120.0);
    REQUIRE(undo.redo());
    CHECK(info.tempo == 90.0);

    undo.clearHistory();
    project.setTempo(120.0);
    project.setTimeSignature(4, 4);
}

TEST_CASE("Creating an automation lane undoes and redoes", "[timeline][undo]") {
    auto& undo = UndoManager::getInstance();
    auto& automation = AutomationManager::getInstance();
    auto& tracks = TrackManager::getInstance();
    automation.clearAll();
    tracks.clearAllTracks();
    undo.clearHistory();
    const auto track = tracks.createTrack("A", TrackType::Media);
    AutomationTarget target;
    target.kind = ControlTarget::Kind::TrackVolume;
    target.devicePath = ChainNodePath::trackLevel(track);

    undo.executeCommand(
        std::make_unique<CreateAutomationLaneCommand>(target, AutomationLaneType::Absolute));
    const auto lane = automation.getLaneForTarget(target);
    REQUIRE(lane != INVALID_AUTOMATION_LANE_ID);
    const auto points = automation.getLane(lane)->absolutePoints.size();

    REQUIRE(undo.undo());
    CHECK(automation.getLaneForTarget(target) == INVALID_AUTOMATION_LANE_ID);
    REQUIRE(undo.redo());
    REQUIRE(automation.getLaneForTarget(target) == lane);
    CHECK(automation.getLane(lane)->absolutePoints.size() == points);
    REQUIRE(undo.undo());
    CHECK(automation.getLanes().empty());

    undo.clearHistory();
    tracks.clearAllTracks();
}

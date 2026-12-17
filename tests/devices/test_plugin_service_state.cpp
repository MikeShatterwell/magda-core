// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <vector>

#include "magda/daw/core/ChainNodePath.hpp"
#include "magda/daw/core/ClipManager.hpp"
#include "magda/daw/core/SelectionManager.hpp"
#include "magda/daw/core/TrackCommands.hpp"
#include "magda/daw/core/TrackManager.hpp"
#include "magda/daw/core/UndoManager.hpp"
#include "magda/daw/engine/PluginService.hpp"

namespace {

class RecordingStateProvider final : public magda::PluginStateProvider {
  public:
    void captureAllPluginStates() override {
        ++captureAllCalls;
    }

    void capturePluginStateAt(const magda::ChainNodePath& devicePath) override {
        ++captureOneCalls;
        lastCaptured = devicePath;
        captured.push_back(devicePath);
    }

    void applyPluginStateAt(const magda::ChainNodePath& devicePath) override {
        ++applyOneCalls;
        lastApplied = devicePath;
    }

    void projectAuthoredStateAt(const magda::ChainNodePath& devicePath) override {
        ++projectOneCalls;
        lastProjected = devicePath;
    }

    int captureAllCalls = 0;
    int captureOneCalls = 0;
    int applyOneCalls = 0;
    int projectOneCalls = 0;
    magda::ChainNodePath lastCaptured;
    magda::ChainNodePath lastApplied;
    magda::ChainNodePath lastProjected;
    std::vector<magda::ChainNodePath> captured;
};

class ScopedStateProvider {
  public:
    explicit ScopedStateProvider(RecordingStateProvider& provider) : provider_(provider) {
        REQUIRE(magda::PluginService::getInstance().useStateProvider(provider_) == nullptr);
    }

    ~ScopedStateProvider() {
        magda::PluginService::getInstance().forgetStateProvider(provider_);
    }

    ScopedStateProvider(const ScopedStateProvider&) = delete;
    ScopedStateProvider& operator=(const ScopedStateProvider&) = delete;

  private:
    RecordingStateProvider& provider_;
};

magda::DeviceInfo effect(const juce::String& name) {
    magda::DeviceInfo device;
    device.name = name;
    device.pluginId = "delay";
    device.format = magda::PluginFormat::Internal;
    return device;
}

void resetProject() {
    magda::ClipManager::getInstance().clearAllClips();
    magda::TrackManager::getInstance().clearAllTracks();
    magda::SelectionManager::getInstance().clearSelection();
    magda::UndoManager::getInstance().clearHistory();
}

}  // namespace

TEST_CASE("PluginService sends state operations to the current renderer",
          "[plugin][state-service]") {
    auto& service = magda::PluginService::getInstance();
    RecordingStateProvider first;
    ScopedStateProvider firstRegistration(first);

    const auto firstPath = magda::ChainNodePath::topLevelDevice(2, 7);
    service.captureAllPluginStates();
    service.capturePluginStateAt(firstPath);

    CHECK(first.captureAllCalls == 1);
    CHECK(first.captureOneCalls == 1);
    CHECK(first.lastCaptured == firstPath);

    const auto appliedPath = magda::ChainNodePath::topLevelDevice(4, 11);
    service.applyPluginStateAt(appliedPath);

    CHECK(first.applyOneCalls == 1);
    CHECK(first.lastApplied == appliedPath);
}

TEST_CASE("PluginService state operations are silent without a renderer",
          "[plugin][state-service]") {
    auto& service = magda::PluginService::getInstance();
    RecordingStateProvider placeholder;
    ScopedStateProvider registration(placeholder);
    service.forgetStateProvider(placeholder);

    const auto path = magda::ChainNodePath::topLevelDevice(5, 13);
    service.captureAllPluginStates();
    service.capturePluginStateAt(path);
    service.applyPluginStateAt(path);

    CHECK(placeholder.captureAllCalls == 0);
    CHECK(placeholder.captureOneCalls == 0);
    CHECK(placeholder.applyOneCalls == 0);
}

TEST_CASE("PluginService never falls back to a replaced renderer", "[plugin][state-service]") {
    auto& service = magda::PluginService::getInstance();
    RecordingStateProvider first;
    ScopedStateProvider firstRegistration(first);
    RecordingStateProvider second;

    CHECK(service.useStateProvider(second) == &first);
    service.forgetStateProvider(second);
    service.captureAllPluginStates();

    CHECK(first.captureAllCalls == 0);
    CHECK(second.captureAllCalls == 0);

    // A provider also clears itself if its owner is destroyed without an explicit shutdown.
    auto temporary = std::make_unique<RecordingStateProvider>();
    CHECK(service.useStateProvider(*temporary) == nullptr);
    temporary.reset();
    service.captureAllPluginStates();
    CHECK(first.captureAllCalls == 0);
}

TEST_CASE("Duplicating a track captures only the source track's plugins",
          "[plugin][state-service]") {
    using magda::ChainNodePath;
    resetProject();
    auto& tm = magda::TrackManager::getInstance();

    const auto trackId = tm.createTrack("Source");
    const auto first = tm.addDeviceToTrack(trackId, effect("First"));
    const auto second = tm.addDeviceToTrack(trackId, effect("Second"));
    const auto rackId = tm.addRackToTrack(trackId, "Rack");
    const auto chainId = tm.addChainToRack(ChainNodePath::rack(trackId, rackId));
    const auto nested =
        tm.addDeviceToChainByPath(ChainNodePath::chain(trackId, rackId, chainId), effect("Nested"));
    const auto otherTrack = tm.createTrack("Other");
    tm.addDeviceToTrack(otherTrack, effect("Elsewhere"));

    RecordingStateProvider provider;
    ScopedStateProvider registration(provider);

    auto& undo = magda::UndoManager::getInstance();
    undo.executeCommand(std::make_unique<magda::DuplicateTrackCommand>(trackId));

    std::vector<ChainNodePath> expected{
        ChainNodePath::trackLevel(trackId).withDevice(first),
        ChainNodePath::trackLevel(trackId).withDevice(second),
        ChainNodePath::chainDevice(trackId, rackId, chainId, nested),
    };
    auto captured = provider.captured;
    std::sort(expected.begin(), expected.end());
    std::sort(captured.begin(), captured.end());

    CHECK(provider.captureAllCalls == 0);
    CHECK(captured == expected);

    // Redo restores the stored duplicate rather than capturing again.
    undo.undo();
    undo.redo();
    CHECK(provider.captureAllCalls == 0);
    CHECK(provider.captureOneCalls == 3);

    resetProject();
}

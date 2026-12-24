// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "AppServices.hpp"

#include <juce_events/juce_events.h>

#include <cstdlib>

#include "../audio/DeviceParameterDisplayTextProvider.hpp"
#include "../core/ChainWalk.hpp"
#include "../core/Config.hpp"
#include "../core/TrackManager.hpp"
#include "../core/ViewModeController.hpp"
#include "../core/controllers/BindingRegistry.hpp"
#include "../core/controllers/ControllerProfileRegistry.hpp"
#include "../project/ProjectManager.hpp"
#include "../ui/state/TimelineController.hpp"
#include "../ui/state/TimelineEvents.hpp"
#include "PluginService.hpp"
#include "host/EngineHost.hpp"

namespace magda::app_services {

namespace {

/// Every hosted (non-internal) plugin's address, for an autosave that reads them one at a time.
std::vector<ChainNodePath> hostedPluginPaths() {
    std::vector<ChainNodePath> paths;
    TrackManager::getInstance().forEachTrackIncludingMaster([&paths](const TrackInfo& track) {
        // A device with pads is read with its pads, so they are not walked into.
        const auto visit = [&paths](const DeviceInfo& device, const ChainNodePath& path) {
            if (device.format != PluginFormat::Internal || device.pads)
                paths.push_back(path);
        };
        chain_walk::forEachDevice(track.chain.fxChainElements, ChainNodePath::trackLevel(track.id),
                                  chain_walk::Pads::Skip, visit);
        for (const auto& slot : track.chain.postFxChainElements)
            visit(slot.device, ChainNodePath::postFxDevice(track.id, slot.device.id));
    });
    return paths;
}

/// The UI and binding state a save records beside the model. Cheap: no plugin is read.
void captureSessionState() {
    // Capture zoom/scroll state
    if (auto* tc = TimelineController::getCurrent()) {
        const auto& timelineState = tc->getState();
        const auto& zoom = timelineState.zoom;
        auto& proj = ProjectManager::getInstance().getMutableProjectInfo();
        proj.horizontalZoom = zoom.horizontalZoom;
        proj.verticalZoom = zoom.verticalZoom;
        proj.scrollX = zoom.scrollX;
        proj.scrollY = zoom.scrollY;

        proj.markers.clear();
        proj.markers.reserve(timelineState.markers.size());
        for (const auto& marker : timelineState.markers) {
            ProjectTimelineMarker projectMarker;
            projectMarker.id = marker.id;
            projectMarker.positionBeats = marker.positionBeats;
            projectMarker.name = marker.name;
            projectMarker.colourArgb = marker.colour.getARGB();
            proj.markers.push_back(projectMarker);
        }
    }

    // Capture active view mode
    auto viewMode = ViewModeController::getInstance().getViewMode();
    ProjectManager::getInstance().getMutableProjectInfo().activeView = static_cast<int>(viewMode);

    // Capture project-scoped bindings
    ProjectManager::getInstance().getMutableProjectInfo().projectBindings =
        BindingRegistry::getInstance().saveProject();
}

void hookProjectState() {
    // Wire up state capture before project save
    ProjectManager::getInstance().onBeforeSave = []() {
        // The service is fed by whichever engine renders: only that instance
        // holds the chunk a project saves (#2758).
        PluginService::getInstance().captureAllPluginStates();
        captureSessionState();
    };

    // The timer's autosave reads the plugins itself, one per message-loop turn,
    // so the UI keeps running between them; then it records the rest.
    ProjectManager::getInstance().onBeforeAutosave = captureSessionState;
    ProjectManager::getInstance().pluginStateCaptures = []() {
        std::vector<std::function<void()>> steps;
        for (const auto& path : hostedPluginPaths())
            steps.emplace_back([path] { PluginService::getInstance().capturePluginStateAt(path); });
        return steps;
    };

    ProjectManager::getInstance().isTransportRunning = []() {
        // A bounce stops the playhead but waits on every plugin read, so an autosave during
        // one keeps the states it already has.
        if (daw::engine_host::EngineHost::offlineRenderOpen())
            return true;
        if (auto* tc = TimelineController::getCurrent()) {
            const auto& playhead = tc->getState().playhead;
            return playhead.isPlaying || playhead.isRecording;
        }
        return false;
    };

    // Wire up state restore after project load
    ProjectManager::getInstance().onAfterLoad = [](const ProjectInfo& info) {
        // Restore active view mode
        auto viewMode = static_cast<ViewMode>(info.activeView);
        ViewModeController::getInstance().setViewMode(viewMode);

        // Restore project-scoped bindings
        BindingRegistry::getInstance().loadProject(info.projectBindings);

        // Restore zoom/scroll state
        if (info.horizontalZoom > 0.0) {
            double hz = info.horizontalZoom;
            int sx = info.scrollX;
            int sy = info.scrollY;
            // Try immediate dispatch first
            if (auto* tc = TimelineController::getCurrent()) {
                tc->dispatch(SetZoomEvent{hz});
                tc->dispatch(SetScrollPositionEvent{sx, sy});
            }
            // Also defer to catch cases where UI isn't ready yet
            juce::MessageManager::callAsync([hz, sx, sy]() {
                if (auto* tc = TimelineController::getCurrent()) {
                    tc->dispatch(SetZoomEvent{hz});
                    tc->dispatch(SetScrollPositionEvent{sx, sy});
                }
            });
        }
    };
}

}  // namespace

bool isHeadless(bool asked) {
    if (asked)
        return true;

    if (const auto* value = std::getenv("MAGDA_HEADLESS")) {
        const auto flag = juce::String(value).trim().toLowerCase();
        return flag.isNotEmpty() && flag != "0" && flag != "false" && flag != "off" && flag != "no";
    }
    return false;
}

void bringUp() {
    static bool done = false;
    if (std::exchange(done, true))
        return;

    // Asked of whichever engine renders a device, so registered with nothing tied to one.
    installDeviceParameterDisplayTextProviderFactory();

    juce::Logger::writeToLog("[Init] Loading config...");
    Config::getInstance().load();

    juce::Logger::writeToLog("[Init] Loading controller profiles...");
    ControllerProfileRegistry::getInstance().load();

    hookProjectState();
}

}  // namespace magda::app_services

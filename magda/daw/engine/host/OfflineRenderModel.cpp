// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "OfflineRenderModel.hpp"

#include <algorithm>
#include <set>

#include "core/ChainWalk.hpp"
#include "plan/TrackRouting.hpp"

namespace magda::daw::engine_host {

namespace {

bool listed(const std::vector<TrackId>& ids, TrackId id) {
    return std::ranges::find(ids, id) != ids.end();
}

bool rendersTrack(const OfflineRenderRequest& request, TrackId id) {
    if (!request.trackIds.empty())
        return listed(request.trackIds, id);

    return !listed(request.excludedTrackIds, id);
}

bool hasHardwareOutput(const juce::String& output) {
    return output.isNotEmpty() && output != "master" &&
           engine::parseTrackRoute(output).kind == engine::RouteKind::External;
}

bool namesKeptTrack(const juce::String& device, const std::set<TrackId>& kept) {
    const auto route = engine::parseTrackRoute(device);
    return route.namesTrack() && kept.contains(route.trackId);
}

void routeHardwareOutputToOfflineMaster(TrackInfo& track) {
    if (hasHardwareOutput(track.audioOutputDevice))
        track.audioOutputDevice = "master";
}

/** @brief The aux track @p send reaches, the way the plan compiler resolves it. */
TrackId sendDestination(const SendInfo& send, const std::vector<TrackInfo>& tracks) {
    if (send.destTrackId != INVALID_TRACK_ID)
        return send.destTrackId;

    const auto aux = std::ranges::find(tracks, send.busIndex, &TrackInfo::auxBusIndex);
    return aux != tracks.end() ? aux->id : INVALID_TRACK_ID;
}

/** @brief Point whatever @p track routes to a dropped track at the master instead. */
void detachFromDropped(TrackInfo& track, const std::set<TrackId>& kept,
                       const std::vector<TrackInfo>& original) {
    if (const auto route = engine::parseTrackRoute(track.audioOutputDevice);
        route.namesTrack() && !kept.contains(route.trackId))
        track.audioOutputDevice = "master";

    if (track.parentId != INVALID_TRACK_ID && !kept.contains(track.parentId))
        track.parentId = INVALID_TRACK_ID;

    std::erase_if(track.childIds, [&kept](TrackId child) { return !kept.contains(child); });
    std::erase_if(track.sends, [&](const SendInfo& send) {
        return !kept.contains(sendDestination(send, original));
    });
}

bool holdsInstrument(const ChainElement& element) {
    if (isDevice(element))
        return getDevice(element).isInstrument;

    return std::ranges::any_of(getRack(element).chains, [](const auto& chain) {
        return std::ranges::any_of(chain.elements, holdsInstrument);
    });
}

/** @brief Cut @p chain after its last instrument, and everything after the fader. */
void keepInstrumentOnly(TrackChain& chain) {
    auto& elements = chain.fxChainElements;
    const auto last = std::find_if(elements.rbegin(), elements.rend(), holdsInstrument);
    elements.erase(last.base(), elements.end());
    chain.postFxChainElements.clear();
}

void removePlugins(TrackChain& chain) {
    chain.fxChainElements.clear();
    chain.postFxChainElements.clear();
}

/// A chain rendered without plugins renders at unity.
void faderToUnity(TrackInfo& track) {
    track.volume = 1.0f;
    track.pan = 0.0f;
}

/** @brief Cut @p track at its fader, the way a freeze renders it. */
void keepPreFader(TrackInfo& track) {
    faderToUnity(track);
    track.muted = false;

    if (track.chain.postFxPostFader)
        track.chain.postFxChainElements.clear();
}

/** @brief Send a stem's track to the master, and cut every other output that leaves the stem. */
void isolateStem(TrackInfo& track, TrackId stemTrackId, const std::set<TrackId>& kept) {
    track.soloed = false;

    if (track.id == stemTrackId) {
        track.audioOutputDevice = "master";
        return;
    }

    // A track that reaches the stem through a send alone plays nothing out of its output.
    if (const auto route = engine::parseTrackRoute(track.audioOutputDevice);
        !route.namesTrack() || route.trackId == MASTER_TRACK_ID || !kept.contains(route.trackId))
        track.audioOutputDevice = engine::kNoRoute;
}

bool routesTo(const juce::String& device, TrackId trackId) {
    const auto route = engine::parseTrackRoute(device);
    return route.namesTrack() && route.trackId == trackId;
}

bool keysFrom(const TrackInfo& track, TrackId source) {
    if (std::ranges::any_of(track.chain.postFxChainElements, [source](const auto& element) {
            return element.device.sidechain.sourceTrackId == source;
        }))
        return true;

    auto keyed = false;
    chain_walk::forEachDevice(track.chain.fxChainElements, ChainNodePath::trackLevel(track.id),
                              chain_walk::Pads::Enter,
                              [&](const DeviceInfo& device, const ChainNodePath&) {
                                  keyed = device.sidechain.sourceTrackId == source;
                                  return !keyed;
                              });
    return keyed;
}

/** @brief Whether anything @p from plays, audio or MIDI, can reach @p to. Generous by design. */
bool feeds(const TrackInfo& from, const TrackInfo& to, const std::vector<TrackInfo>& tracks) {
    if (routesTo(from.audioOutputDevice, to.id) || routesTo(from.midiOutputDevice, to.id) ||
        routesTo(to.midiInputDevice, from.id) || routesTo(to.audioInputDevice, from.id) ||
        from.parentId == to.id || to.parentId == from.id)
        return true;

    if (to.multiOutLink && to.multiOutLink->sourceTrackId == from.id)
        return true;

    if (std::ranges::any_of(from.sends, [&](const SendInfo& send) {
            return sendDestination(send, tracks) == to.id;
        }))
        return true;

    return keysFrom(to, from.id);
}

/**
 * @brief The tracks holding @p clipIds and every track they reach.
 *
 * The rest play nothing in a clip-restricted render but still cost their
 * plugins' processing; a stem pass of three Serum 2 tracks spent most of its
 * time on the two that had no clips.
 */
std::set<TrackId> reachedByClips(const OfflineRenderModel& model,
                                 const std::vector<ClipId>& clipIds) {
    std::set<TrackId> reached;
    for (const auto& lane : model.lanes)
        if (std::ranges::any_of(lane.clips, [&](const ClipInfo& clip) {
                return std::ranges::find(clipIds, clip.id) != clipIds.end();
            }))
            reached.insert(lane.trackId);

    for (auto grew = true; grew;) {
        grew = false;
        for (const auto& to : model.tracks) {
            if (reached.contains(to.id))
                continue;
            if (std::ranges::any_of(model.tracks, [&](const TrackInfo& from) {
                    return reached.contains(from.id) && feeds(from, to, model.tracks);
                }))
                grew = reached.insert(to.id).second || grew;
        }
    }
    return reached;
}

bool automatesFader(const AutomationLaneInfo& lane, TrackId trackId) {
    return lane.target.devicePath.trackId == trackId &&
           (lane.target.kind == ControlTarget::Kind::TrackVolume ||
            lane.target.kind == ControlTarget::Kind::TrackPan);
}

}  // namespace

OfflineRenderModel narrowForRender(OfflineRenderModel model, const OfflineRenderRequest& request) {
    const auto original = model.tracks;

    std::erase_if(model.tracks,
                  [&request](const TrackInfo& track) { return !rendersTrack(request, track.id); });

    if (!request.clipIds.empty()) {
        const auto reached = reachedByClips(model, request.clipIds);
        std::erase_if(model.tracks,
                      [&reached](const TrackInfo& track) { return !reached.contains(track.id); });
    }

    std::set<TrackId> kept{model.master.id};
    for (const auto& track : model.tracks)
        kept.insert(track.id);

    std::set<TrackId> unityFaders;

    for (auto& track : model.tracks) {
        detachFromDropped(track, kept, original);
        routeHardwareOutputToOfflineMaster(track);
        // A render plays nothing to the outside world (#3048). MIDI to a kept track is the mix.
        if (!namesKeptTrack(track.midiOutputDevice, kept))
            track.midiOutputDevice.clear();

        // Live input is monitoring, and a render has nobody to monitor. A layer playing another
        // track's MIDI is not live input, so its switch stays as the mix has it.
        if (!namesKeptTrack(track.midiInputDevice, kept))
            track.inputMonitor = InputMonitorMode::Off;
        else if (track.monitorsInput())
            track.inputMonitor = InputMonitorMode::In;
        track.recordArmed = false;

        if (!request.usePlugins)
            removePlugins(track.chain);
        else if (!request.useTrackEffects)
            keepInstrumentOnly(track.chain);

        // A stem keeps its faders: it is the track as the mix plays it (#54).
        if ((!request.usePlugins || !request.useTrackEffects) &&
            request.stemTrackId == INVALID_TRACK_ID) {
            faderToUnity(track);
            unityFaders.insert(track.id);
        }

        if (request.stemTrackId != INVALID_TRACK_ID)
            isolateStem(track, request.stemTrackId, kept);

        if (request.freezeTrackId != INVALID_TRACK_ID) {
            track.soloed = false;

            if (track.id == request.freezeTrackId) {
                keepPreFader(track);
                unityFaders.insert(track.id);
            }
        }
    }

    if (hasHardwareOutput(model.master.audioOutputDevice))
        model.master.audioOutputDevice.clear();

    // The mix as it reaches the master: the master's mute is what is heard, not what is rendered.
    if (!request.useMasterPlugins) {
        removePlugins(model.master.chain);
        faderToUnity(model.master);
        model.master.muted = false;
        unityFaders.insert(model.master.id);
    }

    std::erase_if(model.lanes,
                  [&kept](const engine::ClipLane& lane) { return !kept.contains(lane.trackId); });

    for (auto& lane : model.lanes) {
        lane.playbackMode = TrackPlaybackMode::Arrangement;
        lane.session.clear();
        lane.recordSlots.clear();

        if (!request.clipIds.empty())
            std::erase_if(lane.clips, [&request](const ClipInfo& clip) {
                return std::ranges::find(request.clipIds, clip.id) == request.clipIds.end();
            });
    }

    std::erase_if(model.automation, [&](const AutomationLaneInfo& lane) {
        if (lane.target.isEditScoped())
            return false;

        const auto trackId = lane.target.devicePath.trackId;
        return !kept.contains(trackId) ||
               (unityFaders.contains(trackId) && automatesFader(lane, trackId));
    });

    return model;
}

}  // namespace magda::daw::engine_host

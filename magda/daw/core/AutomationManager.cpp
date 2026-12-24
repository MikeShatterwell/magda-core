// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "AutomationManager.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <magda/sdk/curve/AutomationCurve.hpp>
#include <ranges>
#include <utility>

#include "ClipLaneFlattener.hpp"
#include "Config.hpp"
#include "GridDivision.hpp"
#include "ParameterInfo.hpp"
#include "ParameterUtils.hpp"
#include "RangesHelpers.hpp"
#include "TrackManager.hpp"

namespace magda {

namespace {

/// The highest id in a range, or 0 when it is empty: ids count from 1, so the
/// counters below still land on 1 for a project with nothing in it.
int highestId(std::ranges::input_range auto&& ids) {
    const auto larger = [](int a, int b) { return std::max(a, b); };
    return std::ranges::fold_left(ids, 0, larger);
}

auto baselineFor(const AutomationTarget& target) {
    return [&target](const std::pair<AutomationTarget, double>& entry) {
        return entry.first == target;
    };
}

bool isPostFxAutomationTarget(const AutomationTarget& target) {
    switch (target.kind) {
        case ControlTarget::Kind::PluginParam:
        case ControlTarget::Kind::DeviceMacro:
        case ControlTarget::Kind::ModParam:
        case ControlTarget::Kind::RackChainSelector:
            return target.devicePath.isPostFx();
        case ControlTarget::Kind::TrackVolume:
        case ControlTarget::Kind::TrackPan:
        case ControlTarget::Kind::SendLevel:
        case ControlTarget::Kind::Tempo:
            return false;
    }
    return false;
}

// Convert linear gain to dB
float gainToDb(float gain) {
    constexpr float MIN_DB = -60.0f;
    if (gain <= 0.0f)
        return MIN_DB;
    return 20.0f * std::log10(gain);
}

double deviceCurrentValueToLaneNormalized(float currentValue, const ParameterInfo& paramInfo) {
    // Symmetric inverse of the playback writeback (normalizedToModelValue), so
    // the seed point matches where the curve will drive the parameter in its
    // declared value convention.
    return static_cast<double>(
        ParameterUtils::modelToNormalizedValue(ParameterModelValue{currentValue}, paramInfo).value);
}

// Get current normalized value for an automation target
std::optional<double> getCurrentTargetValueImpl(const AutomationTarget& target) {
    // Get parameter info for proper conversion
    ParameterInfo paramInfo = getParameterInfoForTarget(target);

    switch (target.kind) {
        case ControlTarget::Kind::TrackVolume: {
            const auto* track = TrackManager::getInstance().getTrack(target.devicePath.trackId);
            if (track) {
                float db = gainToDb(track->volume);
                return static_cast<double>(ParameterUtils::realToNormalized(db, paramInfo));
            }
            return 0.75;  // Default to unity (0dB)
        }
        case ControlTarget::Kind::TrackPan: {
            const auto* track = TrackManager::getInstance().getTrack(target.devicePath.trackId);
            if (track) {
                return static_cast<double>(ParameterUtils::realToNormalized(track->pan, paramInfo));
            }
            return 0.5;  // Default to center
        }
        case ControlTarget::Kind::SendLevel: {
            const auto* track = TrackManager::getInstance().getTrack(target.devicePath.trackId);
            if (!track)
                return 0.75;
            const auto matchesBus = [&target](const SendInfo& send) {
                return send.busIndex == target.sendBusIndex;
            };
            const auto found = std::ranges::find_if(track->sends, matchesBus);
            if (found == track->sends.end())
                return 0.75;  // Default to unity when bus not found
            const float db = gainToDb(found->level);
            return static_cast<double>(ParameterUtils::realToNormalized(db, paramInfo));
        }
        case ControlTarget::Kind::RackChainSelector: {
            const auto* rack = TrackManager::getInstance().getRackByPath(target.devicePath);
            if (rack == nullptr)
                return std::nullopt;
            return static_cast<double>(
                ParameterUtils::realToNormalized(rack->chainSelector, paramInfo));
        }
        case ControlTarget::Kind::PluginParam: {
            auto resolved = TrackManager::getInstance().resolvePath(target.devicePath);
            if (!resolved.valid || !resolved.device)
                return std::nullopt;
            const auto* stored = resolved.device->findParameterByIndex(target.paramIndex);
            if (!stored)
                return std::nullopt;
            return deviceCurrentValueToLaneNormalized(stored->currentValue, paramInfo);
        }
        case ControlTarget::Kind::DeviceMacro: {
            const auto* track = TrackManager::getInstance().getTrack(target.devicePath.trackId);
            if (!track)
                return std::nullopt;

            if (target.devicePath.isValid()) {
                auto resolved = TrackManager::getInstance().resolvePath(target.devicePath);
                if (resolved.valid && target.paramIndex >= 0) {
                    if (resolved.rack &&
                        target.paramIndex < static_cast<int>(resolved.rack->macros.size())) {
                        return static_cast<double>(
                            resolved.rack->macros[static_cast<size_t>(target.paramIndex)].value);
                    }
                    if (resolved.device &&
                        target.paramIndex < static_cast<int>(resolved.device->macros.size())) {
                        return static_cast<double>(
                            resolved.device->macros[static_cast<size_t>(target.paramIndex)].value);
                    }
                }
            }

            if (target.paramIndex >= 0 &&
                target.paramIndex < static_cast<int>(track->macros.size())) {
                return static_cast<double>(
                    track->macros[static_cast<size_t>(target.paramIndex)].value);
            }
            return std::nullopt;
        }
        case ControlTarget::Kind::ModParam: {
            // Resolve the ModInfo by scope — same shape as the playback
            // resolver in PluginManager. Without this, new sync-division /
            // rate lanes would be created with a default 0.5 normalized
            // initial point that doesn't match the modulator's current
            // state — the lane would drift the LFO away from the slider as
            // soon as transport starts.
            const auto* track = TrackManager::getInstance().getTrack(target.devicePath.trackId);
            if (!track)
                return std::nullopt;
            const auto matchesModId = [&target](const ModInfo& m) { return m.id == target.modId; };
            const ModInfo* mod = nullptr;
            if (target.devicePath.isValid()) {
                auto resolved = TrackManager::getInstance().resolvePath(target.devicePath);
                if (resolved.valid && resolved.rack) {
                    const auto found = std::ranges::find_if(resolved.rack->mods, matchesModId);
                    if (found != resolved.rack->mods.end())
                        mod = &(*found);
                } else if (resolved.valid && resolved.device) {
                    const auto found = std::ranges::find_if(resolved.device->mods, matchesModId);
                    if (found != resolved.device->mods.end())
                        mod = &(*found);
                }
            }
            if (!mod) {
                const auto found = std::ranges::find_if(track->mods, matchesModId);
                if (found != track->mods.end())
                    mod = &(*found);
            }
            if (!mod)
                return std::nullopt;

            // Single Rate lane: read either the Hz value or the sync-division
            // ordinal depending on the LFO's current mode. paramInfo (built
            // from the same mode flag in getParameterInfo) determines how the
            // normalized value is interpreted, so the two stay in lockstep.
            if (target.modParamIndex == 0) {
                if (mod->tempoSync) {
                    // Lane stores 0-based display index (rate ordinal - 1) so
                    // it never resolves "Hertz" (ordinal 0) at the bottom.
                    auto displayIdx =
                        static_cast<float>(syncDivisionToTeRateOrdinal(mod->syncDivision) - 1);
                    return static_cast<double>(
                        ParameterUtils::realToNormalized(displayIdx, paramInfo));
                }
                return static_cast<double>(ParameterUtils::realToNormalized(mod->rate, paramInfo));
            }
            return std::nullopt;
        }
        case ControlTarget::Kind::Tempo:
            // Edit-scoped: no live engine read here (that is the BPM bridge's
            // job). Seed the lane at the default tempo so the first point lands
            // on a sensible musical value instead of the range midpoint.
            return static_cast<double>(
                ParameterUtils::realToNormalized(paramInfo.defaultValue, paramInfo));
        default:
            return std::nullopt;
    }
}
}  // namespace

AutomationManager& AutomationManager::getInstance() {
    static AutomationManager instance;
    return instance;
}

AutomationManager::AutomationManager() {
    // Register to receive track property changes (volume/pan updates)
    TrackManager::getInstance().addListener(this);
}

AutomationManager::~AutomationManager() {
    TrackManager::getInstance().removeListener(this);
}

// ============================================================================
// TrackManagerListener - Updates automation when faders move
// ============================================================================

void AutomationManager::trackPropertyChanged(int trackId) {
    // Suppress feedback when automation playback is driving parameter values.
    // Without this guard, automation sets volume → TrackManager fires
    // trackPropertyChanged → we'd overwrite the automation point with the
    // value we just set, corrupting the curve.
    if (playbackActive_)
        return;

    // When a track's volume or pan changes, update any automation lanes
    // that target those parameters (if they have points)
    auto tid = static_cast<TrackId>(trackId);

    for (auto& lane : lanes_) {
        // Only update lanes for this track
        if (lane.target.devicePath.trackId != tid)
            continue;

        // Only process track-level targets driven from TrackInfo
        if (lane.target.kind != ControlTarget::Kind::TrackVolume &&
            lane.target.kind != ControlTarget::Kind::TrackPan &&
            lane.target.kind != ControlTarget::Kind::SendLevel)
            continue;

        // Only update absolute lanes with points
        if (!lane.isAbsolute() || lane.absolutePoints.empty())
            continue;

        // Get current value from track
        auto newValue = getCurrentTargetValueImpl(lane.target);
        if (!newValue)
            continue;

        // Update the first point (or all points if single-point lane)
        // This provides real-time feedback when moving faders
        if (lane.absolutePoints.size() == 1) {
            lane.absolutePoints[0].value = *newValue;
            notifyPointsChanged(lane.id);
        }
    }
}

// ============================================================================
// Lane Management
// ============================================================================

AutomationLaneId AutomationManager::createLane(const AutomationTarget& target,
                                               AutomationLaneType type) {
    if (isPostFxAutomationTarget(target))
        return INVALID_AUTOMATION_LANE_ID;

    // Enforce lane singletons: at most one lane per (target) pair. A duplicate
    // volume/pan/param lane is always a bug — either the caller forgot to
    // check, or two code paths raced. Return the existing id either way.
    if (auto existing = getLaneForTarget(target); existing != INVALID_AUTOMATION_LANE_ID)
        return existing;

    AutomationLaneInfo lane;
    lane.id = nextLaneId_++;
    lane.target = target;
    lane.type = type;
    if (isTargetUserTouched(target)) {
        lane.authorityState = isWriteModeEnabled() ? AutomationAuthorityState::Writing
                                                   : AutomationAuthorityState::Touching;
    }

    // For absolute lanes, add an initial point at the current target value
    if (type == AutomationLaneType::Absolute) {
        double initialValue = getCurrentTargetValueImpl(target).value_or(0.5);
        AutomationPoint point;
        point.id = nextPointId_++;
        point.beatPosition = 0.0;
        point.value = initialValue;
        point.curveType = AutomationCurveType::Linear;
        lane.absolutePoints.push_back(point);
    }

    lanes_.push_back(lane);
    notifyLanesChanged();

    return lane.id;
}

AutomationLaneId AutomationManager::getOrCreateLane(const AutomationTarget& target,
                                                    AutomationLaneType type) {
    AutomationLaneId existingId = getLaneForTarget(target);
    if (existingId != INVALID_AUTOMATION_LANE_ID) {
        return existingId;
    }
    return createLane(target, type);
}

AutomationClipId AutomationManager::convertLaneToClipBased(AutomationLaneId laneId,
                                                           double minLengthBeats) {
    auto* lane = getLane(laneId);
    if (!lane || !lane->isAbsolute())
        return INVALID_AUTOMATION_CLIP_ID;

    if (lane->absolutePoints.empty()) {
        lane->type = AutomationLaneType::ClipBased;
        notifyLanesChanged();
        return INVALID_AUTOMATION_CLIP_ID;
    }

    // Wrap the existing curve into one clip spanning the data range. Points
    // are sorted by beat, so front/back bound the data.
    const double start = lane->absolutePoints.front().beatPosition;
    const double length = juce::jmax(lane->absolutePoints.back().beatPosition - start,
                                     juce::jmax(minLengthBeats, 0.1));

    AutomationClipInfo clip;
    clip.id = nextClipId_++;
    clip.laneId = laneId;
    clip.startBeats = start;
    clip.lengthBeats = length;
    // Default colour inherits from the track (like other clips).
    clip.colour = getLaneTrackColour(laneId).value_or(
        AutomationClipInfo::getDefaultColor(static_cast<int>(clips_.size())));
    clip.name = "Automation " + juce::String(clip.id);
    clip.points = std::move(lane->absolutePoints);
    for (auto& point : clip.points)
        point.beatPosition -= start;

    lane->absolutePoints.clear();
    lane->type = AutomationLaneType::ClipBased;
    lane->clipIds = {clip.id};
    clips_.push_back(std::move(clip));

    notifyLanesChanged();
    notifyClipsChanged(laneId);
    return lane->clipIds.front();
}

void AutomationManager::convertLaneToAbsolute(AutomationLaneId laneId) {
    auto* lane = getLane(laneId);
    if (!lane || !lane->isClipBased())
        return;

    auto flattened = flattenClipLane(
        *lane, [this](AutomationClipId clipId) { return getClip(clipId); },
        [this, laneId](double beat) { return getValueAtBeat(laneId, beat); });

    std::erase_if(clips_, [laneId](const AutomationClipInfo& c) { return c.laneId == laneId; });
    lane->clipIds.clear();
    lane->type = AutomationLaneType::Absolute;
    lane->absolutePoints.clear();
    lane->absolutePoints.reserve(flattened.size());
    for (auto point : flattened) {
        point.id = nextPointId_++;
        lane->absolutePoints.push_back(point);
    }

    notifyLanesChanged();
    notifyPointsChanged(laneId);
}

void AutomationManager::restoreLaneState(const AutomationLaneInfo& laneState,
                                         const std::vector<AutomationClipInfo>& clips) {
    auto* lane = getLane(laneState.id);
    if (!lane)
        return;

    *lane = laneState;
    lane->authorityState = automationAuthorityForPersistence(lane->authorityState);
    std::erase_if(clips_,
                  [&laneState](const AutomationClipInfo& c) { return c.laneId == laneState.id; });
    for (const auto& clip : clips)
        clips_.push_back(clip);

    notifyLanesChanged();
    notifyClipsChanged(laneState.id);
}

void AutomationManager::deleteLane(AutomationLaneId laneId) {
    auto* lane = getLane(laneId);
    if (!lane)
        return;

    // Delete associated clips if clip-based
    if (lane->isClipBased()) {
        for (auto clipId : lane->clipIds)
            std::erase_if(clips_, [clipId](const AutomationClipInfo& c) { return c.id == clipId; });
    }

    std::erase_if(lanes_, [laneId](const AutomationLaneInfo& l) { return l.id == laneId; });

    notifyLanesChanged();
}

AutomationLaneInfo* AutomationManager::getLane(AutomationLaneId laneId) {
    const auto matchesId = [laneId](const AutomationLaneInfo& lane) { return lane.id == laneId; };
    const auto found = std::ranges::find_if(lanes_, matchesId);
    return found == lanes_.end() ? nullptr : &(*found);
}

const AutomationLaneInfo* AutomationManager::getLane(AutomationLaneId laneId) const {
    const auto matchesId = [laneId](const AutomationLaneInfo& lane) { return lane.id == laneId; };
    const auto found = std::ranges::find_if(lanes_, matchesId);
    return found == lanes_.end() ? nullptr : &(*found);
}

std::vector<AutomationLaneId> AutomationManager::getLanesForTrack(TrackId trackId) const {
    const auto onTrack = [trackId](const AutomationLaneInfo& lane) {
        return lane.target.devicePath.trackId == trackId;
    };

    return lanes_ | std::views::filter(onTrack) | std::views::transform(&AutomationLaneInfo::id) |
           toStd<std::vector<AutomationLaneId>>();
}

std::vector<AutomationLaneId> AutomationManager::getEditScopedLanes() const {
    const auto isEditScoped = [](const AutomationLaneInfo& lane) {
        return lane.target.isEditScoped();
    };

    return lanes_ | std::views::filter(isEditScoped) |
           std::views::transform(&AutomationLaneInfo::id) | toStd<std::vector<AutomationLaneId>>();
}

AutomationLaneId AutomationManager::getLaneForTarget(const AutomationTarget& target) const {
    const auto hasTarget = [&target](const AutomationLaneInfo& lane) {
        return lane.target == target;
    };
    const auto found = std::ranges::find_if(lanes_, hasTarget);
    return found == lanes_.end() ? INVALID_AUTOMATION_LANE_ID : found->id;
}

// ============================================================================
// Lane Properties
// ============================================================================

void AutomationManager::setLaneName(AutomationLaneId laneId, const juce::String& name) {
    if (auto* lane = getLane(laneId)) {
        lane->name = name;
        notifyLanePropertyChanged(laneId);
    }
}

void AutomationManager::setLaneVisible(AutomationLaneId laneId, bool visible) {
    if (auto* lane = getLane(laneId)) {
        lane->visible = visible;
        // Showing a lane opens its track's fold; tempo and the like live with the master.
        if (visible) {
            revealTrack(lane->target.isEditScoped() ? MASTER_TRACK_ID
                                                    : lane->target.devicePath.trackId);
        }
        notifyLanePropertyChanged(laneId);
    }
}

void AutomationManager::setGlobalLaneVisibility(bool enabled) {
    if (globalLaneVisibilityEnabled_ == enabled)
        return;
    globalLaneVisibilityEnabled_ = enabled;
    notifyLanesChanged();
}

bool AutomationManager::areTrackLanesFolded(TrackId trackId) const {
    if (auto it = trackFolds_.find(trackId); it != trackFolds_.end())
        return it->second;
    return Config::getInstance().getSimpleTrackHeaders();
}

void AutomationManager::revealTrack(TrackId trackId) {
    if (!globalLaneVisibilityEnabled_) {
        // Convert the global hide to individual folds before opening just this track.
        for (const auto& lane : lanes_)
            trackFolds_[lane.target.isEditScoped() ? MASTER_TRACK_ID
                                                   : lane.target.devicePath.trackId] = true;
        globalLaneVisibilityEnabled_ = true;
    }
    trackFolds_[trackId] = false;
}

void AutomationManager::setTrackLanesFolded(TrackId trackId, bool folded) {
    if (folded) {
        trackFolds_[trackId] = true;
    } else {
        revealTrack(trackId);
        // Preserve a partial filter. If everything was hidden, restore the track.
        const auto belongs = [trackId](const AutomationLaneInfo& lane) {
            return (lane.target.isEditScoped() ? MASTER_TRACK_ID
                                               : lane.target.devicePath.trackId) == trackId;
        };
        if (std::none_of(lanes_.begin(), lanes_.end(),
                         [&](const auto& lane) { return belongs(lane) && lane.visible; }))
            for (auto& lane : lanes_)
                if (belongs(lane))
                    lane.visible = true;
    }
    notifyLanesChanged();
}

void AutomationManager::showAllTrackLanes() {
    globalLaneVisibilityEnabled_ = true;
    for (auto& lane : lanes_) {
        lane.visible = true;
        trackFolds_[lane.target.isEditScoped() ? MASTER_TRACK_ID : lane.target.devicePath.trackId] =
            false;
    }
    notifyLanesChanged();
}

void AutomationManager::setLaneExpanded(AutomationLaneId laneId, bool expanded) {
    if (auto* lane = getLane(laneId)) {
        lane->expanded = expanded;
        notifyLanePropertyChanged(laneId);
    }
}

void AutomationManager::setLaneEnabled(AutomationLaneId laneId, bool enabled) {
    dispatchAuthorityEvent(laneId, enabled ? AutomationAuthorityEvent::Enable
                                           : AutomationAuthorityEvent::Disable);
}

void AutomationManager::dispatchAuthorityEvent(AutomationLaneId laneId,
                                               AutomationAuthorityEvent event) {
    auto* lane = getLane(laneId);
    if (!lane)
        return;

    const auto previous = lane->authorityState;
    const auto next = transitionAutomationAuthority(previous, event);
    if (next == previous)
        return;

    lane->authorityState = next;
    if (authorityStateListener_)
        authorityStateListener_(laneId, previous, next);
    notifyLanePropertyChanged(laneId);
}

void AutomationManager::setTargetUserTouched(const AutomationTarget& target, bool touched) {
    auto it = std::ranges::find(userTouchedTargets_, target);
    if (touched) {
        if (it == userTouchedTargets_.end())
            userTouchedTargets_.push_back(target);
    } else if (it != userTouchedTargets_.end()) {
        userTouchedTargets_.erase(it);
    }
}

bool AutomationManager::isTargetUserTouched(const AutomationTarget& target) const {
    return std::ranges::find(userTouchedTargets_, target) != userTouchedTargets_.end();
}

std::vector<AutomationTarget> AutomationManager::getUserTouchedTargets() const {
    return userTouchedTargets_;
}

void AutomationManager::setTouchBaseline(const AutomationTarget& target, double normalizedValue) {
    const auto found = std::ranges::find_if(touchBaselines_, baselineFor(target));
    if (found == touchBaselines_.end())
        touchBaselines_.emplace_back(target, normalizedValue);
    else
        found->second = normalizedValue;
}

std::optional<double> AutomationManager::getTouchBaseline(const AutomationTarget& target) const {
    const auto found = std::ranges::find_if(touchBaselines_, baselineFor(target));
    if (found == touchBaselines_.end())
        return std::nullopt;
    return found->second;
}

void AutomationManager::clearTouchBaseline(const AutomationTarget& target) {
    std::erase_if(touchBaselines_, baselineFor(target));
}

AutomationVisualState AutomationManager::getVisualState(const AutomationTarget& target) const {
    AutomationLaneId laneId = getLaneForTarget(target);
    if (laneId == INVALID_AUTOMATION_LANE_ID)
        return AutomationVisualState::None;
    const auto* lane = getLane(laneId);
    if (!lane)
        return AutomationVisualState::None;
    if (isAutomationPlaybackSuppressed(lane->authorityState))
        return AutomationVisualState::Overridden;
    return AutomationVisualState::Active;
}

void AutomationManager::beginTargetGesture(const AutomationTarget& target) {
    const auto laneId = getLaneForTarget(target);
    if (laneId == INVALID_AUTOMATION_LANE_ID)
        return;
    dispatchAuthorityEvent(laneId, isWriteModeEnabled() ? AutomationAuthorityEvent::BeginWrite
                                                        : AutomationAuthorityEvent::BeginTouch);
}

void AutomationManager::endTargetGesture(const AutomationTarget& target) {
    const auto laneId = getLaneForTarget(target);
    if (laneId != INVALID_AUTOMATION_LANE_ID)
        dispatchAuthorityEvent(laneId, AutomationAuthorityEvent::EndGesture);
}

void AutomationManager::setAutomationMode(AutomationMode mode) {
    if (mode == automationMode_)
        return;
    automationMode_ = mode;
    listeners_.call([mode](AutomationManagerListener& l) { l.automationModeChanged(mode); });
}

std::optional<double> AutomationManager::getCurrentTargetValue(const AutomationTarget& target) {
    return getCurrentTargetValueImpl(target);
}

void AutomationManager::resetRuntimeAuthorityStates() {
    const auto isGesturing = [](const AutomationLaneInfo& lane) {
        return isAutomationGestureActive(lane.authorityState);
    };

    // Collected first: dispatching moves lanes through their authority states.
    const auto runtimeLanes = lanes_ | std::views::filter(isGesturing) |
                              std::views::transform(&AutomationLaneInfo::id) |
                              toStd<std::vector<AutomationLaneId>>();
    for (const auto laneId : runtimeLanes)
        dispatchAuthorityEvent(laneId, AutomationAuthorityEvent::ResetRuntime);
}

void AutomationManager::setLaneSnapEditsToBeatGrid(AutomationLaneId laneId, bool snap) {
    if (auto* lane = getLane(laneId)) {
        if (lane->snapEditsToBeatGrid == snap)
            return;
        lane->snapEditsToBeatGrid = snap;
        notifyLanePropertyChanged(laneId);
    }
}

void AutomationManager::setLaneSnapValue(AutomationLaneId laneId, bool snap) {
    if (auto* lane = getLane(laneId)) {
        if (lane->snapValue == snap)
            return;
        lane->snapValue = snap;
        notifyLanePropertyChanged(laneId);
    }
}

void AutomationManager::setLaneHeight(AutomationLaneId laneId, int height) {
    if (auto* lane = getLane(laneId)) {
        lane->height = juce::jmax(30, height);
        notifyLanePropertyChanged(laneId);
    }
}

// ============================================================================
// Automation Clips
// ============================================================================

AutomationClipId AutomationManager::createClip(AutomationLaneId laneId, double startBeats,
                                               double lengthBeats) {
    auto* lane = getLane(laneId);
    if (!lane || !lane->isClipBased())
        return INVALID_AUTOMATION_CLIP_ID;

    AutomationClipInfo clip;
    clip.id = nextClipId_++;
    clip.laneId = laneId;
    clip.startBeats = startBeats;
    clip.lengthBeats = lengthBeats;
    // Default colour inherits from the track (like other clips).
    clip.colour = getLaneTrackColour(laneId).value_or(
        AutomationClipInfo::getDefaultColor(static_cast<int>(clips_.size())));
    clip.name = "Automation " + juce::String(clip.id);

    clips_.push_back(clip);
    lane->clipIds.push_back(clip.id);

    notifyClipsChanged(laneId);
    return clip.id;
}

void AutomationManager::deleteClip(AutomationClipId clipId) {
    auto* clip = getClip(clipId);
    if (!clip)
        return;

    AutomationLaneId laneId = clip->laneId;

    // Remove from lane's clip list
    if (auto* lane = getLane(laneId)) {
        std::erase(lane->clipIds, clipId);
    }

    // Remove clip
    std::erase_if(clips_, [clipId](const AutomationClipInfo& c) { return c.id == clipId; });

    notifyClipsChanged(laneId);
}

AutomationClipInfo* AutomationManager::getClip(AutomationClipId clipId) {
    for (auto& clip : clips_) {
        if (clip.id == clipId)
            return &clip;
    }
    return nullptr;
}

const AutomationClipInfo* AutomationManager::getClip(AutomationClipId clipId) const {
    for (const auto& clip : clips_) {
        if (clip.id == clipId)
            return &clip;
    }
    return nullptr;
}

void AutomationManager::moveClip(AutomationClipId clipId, double newStartBeats) {
    if (auto* clip = getClip(clipId)) {
        clip->startBeats = juce::jmax(0.0, newStartBeats);
        notifyClipsChanged(clip->laneId);
    }
}

void AutomationManager::resizeClip(AutomationClipId clipId, double newLength, bool fromStart) {
    if (auto* clip = getClip(clipId)) {
        double minLength = 0.1;
        newLength = juce::jmax(minLength, newLength);

        if (fromStart) {
            double endBeats = clip->getEndBeats();
            clip->startBeats = endBeats - newLength;
            if (clip->startBeats < 0.0) {
                clip->startBeats = 0.0;
                newLength = endBeats;
            }
        }
        clip->lengthBeats = newLength;
        notifyClipsChanged(clip->laneId);
    }
}

AutomationClipId AutomationManager::duplicateClip(AutomationClipId clipId) {
    auto* sourceClip = getClip(clipId);
    if (!sourceClip)
        return INVALID_AUTOMATION_CLIP_ID;

    AutomationClipInfo newClip = *sourceClip;
    newClip.id = nextClipId_++;
    newClip.startBeats = sourceClip->getEndBeats();
    newClip.name = sourceClip->name + " copy";

    // Generate new point IDs
    for (auto& point : newClip.points) {
        point.id = nextPointId_++;
    }

    clips_.push_back(newClip);

    if (auto* lane = getLane(newClip.laneId)) {
        lane->clipIds.push_back(newClip.id);
    }

    notifyClipsChanged(newClip.laneId);
    return newClip.id;
}

// ============================================================================
// Clip Properties
// ============================================================================

void AutomationManager::setClipName(AutomationClipId clipId, const juce::String& name) {
    if (auto* clip = getClip(clipId)) {
        clip->name = name;
        notifyClipsChanged(clip->laneId);
    }
}

void AutomationManager::setClipColour(AutomationClipId clipId, juce::Colour colour) {
    if (auto* clip = getClip(clipId)) {
        clip->colour = colour;
        notifyClipsChanged(clip->laneId);
    }
}

std::optional<juce::Colour> AutomationManager::getLaneTrackColour(AutomationLaneId laneId) const {
    const auto* lane = getLane(laneId);
    if (lane == nullptr || lane->target.isEditScoped())
        return std::nullopt;
    if (const auto* track = TrackManager::getInstance().getTrack(lane->target.devicePath.trackId))
        return track->colour;
    return std::nullopt;
}

void AutomationManager::setClipLooping(AutomationClipId clipId, bool looping) {
    if (auto* clip = getClip(clipId)) {
        clip->looping = looping;
        notifyClipsChanged(clip->laneId);
    }
}

void AutomationManager::setClipLoopLength(AutomationClipId clipId, double length) {
    if (auto* clip = getClip(clipId)) {
        clip->loopLengthBeats = juce::jmax(0.1, length);
        notifyClipsChanged(clip->laneId);
    }
}

void AutomationManager::setClipSnapX(AutomationClipId clipId, bool enabled, int numerator,
                                     int denominator) {
    if (auto* clip = getClip(clipId)) {
        const auto [num, den] = grid::normaliseFraction(numerator, denominator);
        clip->snapXEnabled = enabled;
        clip->snapXNumerator = num;
        clip->snapXDenominator = den;
        notifyClipsChanged(clip->laneId);
    }
}

void AutomationManager::setClipSnapY(AutomationClipId clipId, bool enabled, int numerator,
                                     int denominator) {
    if (auto* clip = getClip(clipId)) {
        const auto [num, den] = grid::normaliseFraction(numerator, denominator);
        clip->snapYEnabled = enabled;
        clip->snapYNumerator = num;
        clip->snapYDenominator = den;
        notifyClipsChanged(clip->laneId);
    }
}

void AutomationManager::setClipPoints(AutomationClipId clipId,
                                      std::vector<AutomationPoint> points) {
    auto* clip = getClip(clipId);
    if (clip == nullptr)
        return;
    std::sort(points.begin(), points.end(), [](const AutomationPoint& a, const AutomationPoint& b) {
        return a.beatPosition < b.beatPosition;
    });
    for (auto& point : points)
        point.id = nextPointId_++;
    clip->points = std::move(points);
    notifyClipsChanged(clip->laneId);
}

bool AutomationManager::retypeEmptyLane(AutomationLaneId laneId, AutomationLaneType type) {
    auto* lane = getLane(laneId);
    if (lane == nullptr)
        return false;
    if (lane->type == type)
        return true;
    if (!lane->absolutePoints.empty() || !lane->clipIds.empty())
        return false;
    lane->type = type;
    notifyLanesChanged();
    return true;
}

void AutomationManager::moveClipToFront(AutomationClipId clipId) {
    const auto* clip = getClip(clipId);
    if (clip == nullptr)
        return;
    auto* lane = getLane(clip->laneId);
    if (lane == nullptr)
        return;
    auto& ids = lane->clipIds;
    auto it = std::ranges::find(ids, clipId);
    if (it == ids.end() || it == ids.begin())
        return;
    ids.erase(it);
    ids.insert(ids.begin(), clipId);
    notifyClipsChanged(lane->id);
}

// ============================================================================
// Point Management
// ============================================================================

AutomationPointId AutomationManager::addPoint(AutomationLaneId laneId, double beatPosition,
                                              double value, AutomationCurveType curveType) {
    auto* lane = getLane(laneId);
    if (!lane || !lane->isAbsolute())
        return INVALID_AUTOMATION_POINT_ID;

    AutomationPoint point;
    point.id = nextPointId_++;
    point.beatPosition = juce::jmax(0.0, beatPosition);
    point.value = juce::jlimit(0.0, 1.0, value);
    point.curveType = curveType;

    lane->absolutePoints.push_back(point);
    sortPoints(lane->absolutePoints);
    notifyPointsChanged(laneId);

    return point.id;
}

AutomationPointId AutomationManager::addPointToClip(AutomationClipId clipId,
                                                    double localBeatPosition, double value,
                                                    AutomationCurveType curveType) {
    auto* clip = getClip(clipId);
    if (!clip)
        return INVALID_AUTOMATION_POINT_ID;

    AutomationPoint point;
    point.id = nextPointId_++;
    point.beatPosition = juce::jlimit(0.0, clip->lengthBeats, localBeatPosition);
    point.value = juce::jlimit(0.0, 1.0, value);
    point.curveType = curveType;

    clip->points.push_back(point);
    sortPoints(clip->points);
    notifyClipsChanged(clip->laneId);

    return point.id;
}

void AutomationManager::deletePoint(AutomationLaneId laneId, AutomationPointId pointId) {
    auto* lane = getLane(laneId);
    if (!lane || !lane->isAbsolute())
        return;

    std::erase_if(lane->absolutePoints,
                  [pointId](const AutomationPoint& p) { return p.id == pointId; });

    notifyPointsChanged(laneId);
}

void AutomationManager::clearLanePoints(AutomationLaneId laneId) {
    auto* lane = getLane(laneId);
    if (!lane || !lane->isAbsolute() || lane->absolutePoints.empty())
        return;

    lane->absolutePoints.clear();
    notifyPointsChanged(laneId);
}

void AutomationManager::replaceLanePoints(AutomationLaneId laneId,
                                          const std::vector<AutomationPoint>& points) {
    auto* lane = getLane(laneId);
    if (!lane || !lane->isAbsolute())
        return;

    lane->absolutePoints.clear();
    lane->absolutePoints.reserve(points.size());
    for (auto p : points) {
        p.id = nextPointId_++;
        p.beatPosition = juce::jmax(0.0, p.beatPosition);
        p.value = juce::jlimit(0.0, 1.0, p.value);
        lane->absolutePoints.push_back(p);
    }
    sortPoints(lane->absolutePoints);
    notifyPointsChanged(laneId);
}

std::vector<AutomationPoint> AutomationManager::replacePointsInRange(
    AutomationLaneId laneId, double startBeat, double endBeat,
    const std::vector<AutomationPoint>& points) {
    auto* lane = getLane(laneId);
    if (!lane || !lane->isAbsolute())
        return {};

    auto& lanePoints = lane->absolutePoints;
    const auto inRange = [startBeat, endBeat](const AutomationPoint& p) {
        return p.beatPosition >= startBeat && p.beatPosition <= endBeat;
    };

    std::vector<AutomationPoint> removed;
    std::copy_if(lanePoints.begin(), lanePoints.end(), std::back_inserter(removed), inRange);
    std::erase_if(lanePoints, inRange);

    lanePoints.reserve(lanePoints.size() + points.size());
    for (auto p : points) {
        if (p.id == INVALID_AUTOMATION_POINT_ID)
            p.id = nextPointId_++;
        p.beatPosition = juce::jmax(0.0, p.beatPosition);
        p.value = juce::jlimit(0.0, 1.0, p.value);
        lanePoints.push_back(p);
    }
    sortPoints(lanePoints);
    notifyPointsChanged(laneId);
    return removed;
}

void AutomationManager::deletePointFromClip(AutomationClipId clipId, AutomationPointId pointId) {
    auto* clip = getClip(clipId);
    if (!clip)
        return;

    std::erase_if(clip->points, [pointId](const AutomationPoint& p) { return p.id == pointId; });

    notifyClipsChanged(clip->laneId);
}

void AutomationManager::movePoint(AutomationLaneId laneId, AutomationPointId pointId,
                                  double newBeatPosition, double newValue) {
    auto* lane = getLane(laneId);
    if (!lane || !lane->isAbsolute())
        return;

    if (auto* point = findPoint(lane->absolutePoints, pointId)) {
        point->beatPosition = juce::jmax(0.0, newBeatPosition);
        point->value = juce::jlimit(0.0, 1.0, newValue);
        sortPoints(lane->absolutePoints);
        notifyPointsChanged(laneId);
    }
}

void AutomationManager::movePointInClip(AutomationClipId clipId, AutomationPointId pointId,
                                        double newBeatPosition, double newValue) {
    auto* clip = getClip(clipId);
    if (!clip)
        return;

    if (auto* point = findPoint(clip->points, pointId)) {
        point->beatPosition = juce::jlimit(0.0, clip->lengthBeats, newBeatPosition);
        point->value = juce::jlimit(0.0, 1.0, newValue);
        sortPoints(clip->points);
        notifyClipsChanged(clip->laneId);
    }
}

void AutomationManager::setPointHandles(AutomationLaneId laneId, AutomationPointId pointId,
                                        const BezierHandle& inHandle,
                                        const BezierHandle& outHandle) {
    auto* lane = getLane(laneId);
    if (!lane || !lane->isAbsolute())
        return;

    if (auto* point = findPoint(lane->absolutePoints, pointId)) {
        point->inHandle = inHandle;
        point->outHandle = outHandle;
        notifyPointsChanged(laneId);
    }
}

void AutomationManager::setPointHandlesInClip(AutomationClipId clipId, AutomationPointId pointId,
                                              const BezierHandle& inHandle,
                                              const BezierHandle& outHandle) {
    auto* clip = getClip(clipId);
    if (!clip)
        return;

    if (auto* point = findPoint(clip->points, pointId)) {
        point->inHandle = inHandle;
        point->outHandle = outHandle;
        notifyClipsChanged(clip->laneId);
    }
}

void AutomationManager::setPointCurveType(AutomationLaneId laneId, AutomationPointId pointId,
                                          AutomationCurveType curveType) {
    auto* lane = getLane(laneId);
    if (!lane || !lane->isAbsolute())
        return;

    if (auto* point = findPoint(lane->absolutePoints, pointId)) {
        point->curveType = curveType;
        notifyPointsChanged(laneId);
    }
}

void AutomationManager::setPointCurveTypeInClip(AutomationClipId clipId, AutomationPointId pointId,
                                                AutomationCurveType curveType) {
    auto* clip = getClip(clipId);
    if (!clip)
        return;

    if (auto* point = findPoint(clip->points, pointId)) {
        point->curveType = curveType;
        notifyClipsChanged(clip->laneId);
    }
}

void AutomationManager::setPointTension(AutomationLaneId laneId, AutomationPointId pointId,
                                        double tension) {
    auto* lane = getLane(laneId);
    if (!lane || !lane->isAbsolute())
        return;

    if (auto* point = findPoint(lane->absolutePoints, pointId)) {
        // Allow -3 to +3 for extreme curves (Shift+drag)
        point->tension = juce::jlimit(-3.0, 3.0, tension);
        notifyPointsChanged(laneId);
    }
}

void AutomationManager::setPointTensionInClip(AutomationClipId clipId, AutomationPointId pointId,
                                              double tension) {
    auto* clip = getClip(clipId);
    if (!clip)
        return;

    if (auto* point = findPoint(clip->points, pointId)) {
        // Allow -3 to +3 for extreme curves (Shift+drag)
        point->tension = juce::jlimit(-3.0, 3.0, tension);
        notifyClipsChanged(clip->laneId);
    }
}

// ============================================================================
// Value Interpolation
// ============================================================================

double AutomationManager::getValueAtBeat(AutomationLaneId laneId, double beatPosition) const {
    const auto* lane = getLane(laneId);
    if (!lane)
        return 0.5;

    return sdk::automation::laneValueAtBeat(
        lane->isAbsolute(), lane->absolutePoints, lane->clipIds,
        [this](int clipId) { return getClip(clipId); }, beatPosition);
}

double AutomationManager::getClipValueAtBeat(AutomationClipId clipId,
                                             double localBeatPosition) const {
    const auto* clip = getClip(clipId);
    if (!clip)
        return 0.5;

    return interpolatePoints(clip->points, localBeatPosition);
}

double AutomationManager::interpolatePoints(const std::vector<AutomationPoint>& points,
                                            double beatPosition) {
    return sdk::automation::valueAtBeat(points, beatPosition);
}

// ============================================================================
// Listener Management
// ============================================================================

void AutomationManager::addListener(AutomationManagerListener* listener) {
    listeners_.add(listener);
}

void AutomationManager::removeListener(AutomationManagerListener* listener) {
    listeners_.remove(listener);
}

namespace {
void addPendingLane(std::vector<AutomationLaneId>& pending, AutomationLaneId laneId) {
    if (std::ranges::find(pending, laneId) == pending.end())
        pending.push_back(laneId);
}
}  // namespace

void AutomationManager::notifyLanesChanged() {
    if (notificationBatchDepth_ > 0) {
        pendingLanesChanged_ = true;
        return;
    }
    listeners_.call([](AutomationManagerListener& l) { l.automationLanesChanged(); });
}

void AutomationManager::notifyLanePropertyChanged(AutomationLaneId laneId) {
    if (notificationBatchDepth_ > 0) {
        addPendingLane(pendingLanePropertyLanes_, laneId);
        return;
    }
    listeners_.call(
        [laneId](AutomationManagerListener& l) { l.automationLanePropertyChanged(laneId); });
}

void AutomationManager::notifyClipsChanged(AutomationLaneId laneId) {
    if (notificationBatchDepth_ > 0) {
        addPendingLane(pendingClipsChangedLanes_, laneId);
        return;
    }
    listeners_.call([laneId](AutomationManagerListener& l) { l.automationClipsChanged(laneId); });
}

void AutomationManager::notifyPointsChanged(AutomationLaneId laneId) {
    if (notificationBatchDepth_ > 0) {
        addPendingLane(pendingPointsChangedLanes_, laneId);
        return;
    }
    listeners_.call([laneId](AutomationManagerListener& l) { l.automationPointsChanged(laneId); });
}

void AutomationManager::beginNotificationBatch() {
    ++notificationBatchDepth_;
}

void AutomationManager::endNotificationBatch() {
    if (notificationBatchDepth_ == 0)
        return;
    --notificationBatchDepth_;
    if (notificationBatchDepth_ > 0)
        return;
    // Take everything first so notifications raised during the flush fire normally.
    const bool lanesChanged = std::exchange(pendingLanesChanged_, false);
    auto laneProperties = std::exchange(pendingLanePropertyLanes_, {});
    auto clipsChanged = std::exchange(pendingClipsChangedLanes_, {});
    auto pointsChanged = std::exchange(pendingPointsChangedLanes_, {});

    if (lanesChanged)
        listeners_.call([](AutomationManagerListener& l) { l.automationLanesChanged(); });
    for (auto laneId : laneProperties) {
        listeners_.call(
            [laneId](AutomationManagerListener& l) { l.automationLanePropertyChanged(laneId); });
    }
    for (auto laneId : clipsChanged) {
        listeners_.call(
            [laneId](AutomationManagerListener& l) { l.automationClipsChanged(laneId); });
    }
    for (auto laneId : pointsChanged) {
        listeners_.call(
            [laneId](AutomationManagerListener& l) { l.automationPointsChanged(laneId); });
    }
}

void AutomationManager::notifyValueChanged(AutomationLaneId laneId, double normalizedValue) {
    listeners_.call([laneId, normalizedValue](AutomationManagerListener& l) {
        l.automationValueChanged(laneId, normalizedValue);
    });
}

void AutomationManager::notifyPointDragPreview(AutomationLaneId laneId, AutomationPointId pointId,
                                               double previewTime, double previewValue) {
    listeners_.call([laneId, pointId, previewTime, previewValue](AutomationManagerListener& l) {
        l.automationPointDragPreview(laneId, pointId, previewTime, previewValue);
    });
}

// ============================================================================
// Project Management
// ============================================================================

void AutomationManager::clearAll() {
    lanes_.clear();
    clips_.clear();
    detachedLanes_.clear();
    trackFolds_.clear();
    userTouchedTargets_.clear();
    touchBaselines_.clear();
    nextLaneId_ = 1;
    nextClipId_ = 1;
    nextPointId_ = 1;
    notifyLanesChanged();
}

void AutomationManager::restoreLane(AutomationLaneInfo& lane) {
    if (isPostFxAutomationTarget(lane.target))
        return;

    // Dedup at restore time too — a saved project with duplicate lanes for
    // the same target is always corrupt data from a pre-singleton-enforcement
    // session. Keep the first one and drop the rest. Undo-driven restore is
    // unaffected: undo restores a lane that was just deleted, so no existing
    // lane for that target can be present.
    if (getLaneForTarget(lane.target) != INVALID_AUTOMATION_LANE_ID)
        return;
    lane.authorityState = automationAuthorityForPersistence(lane.authorityState);
    lanes_.push_back(std::move(lane));
    notifyLanesChanged();
}

bool AutomationManager::insertLaneAt(AutomationLaneInfo& lane, size_t index) {
    // A lane made outside the history since the delete now owns the target.
    if (getLaneForTarget(lane.target) != INVALID_AUTOMATION_LANE_ID)
        return false;
    index = std::min(index, lanes_.size());
    lane.authorityState = automationAuthorityForPersistence(lane.authorityState);
    lanes_.insert(lanes_.begin() + static_cast<std::ptrdiff_t>(index), std::move(lane));
    notifyLanesChanged();
    return true;
}

void AutomationManager::detachLanes(const std::function<bool(const AutomationTarget&)>& gone) {
    bool any = false;
    // Back to front, so each recorded index is the lane's place in the list as it stood.
    for (size_t index = lanes_.size(); index-- > 0;) {
        if (!gone(lanes_[index].target))
            continue;

        DetachedLane detached{std::move(lanes_[index]), index, {}};
        const auto ofLane = [laneId = detached.lane.id](const AutomationClipInfo& clip) {
            return clip.laneId == laneId;
        };
        std::ranges::copy_if(clips_, std::back_inserter(detached.clips), ofLane);
        std::erase_if(clips_, ofLane);
        lanes_.erase(lanes_.begin() + static_cast<std::ptrdiff_t>(index));
        detachedLanes_.push_back(std::move(detached));
        any = true;
    }
    if (any)
        notifyLanesChanged();
}

void AutomationManager::reattachLanes(const std::function<bool(const AutomationTarget&)>& back) {
    bool any = false;
    // Newest first, the order undo runs in, so each lane lands on its recorded index.
    for (size_t i = detachedLanes_.size(); i-- > 0;) {
        if (!back(detachedLanes_[i].lane.target))
            continue;

        auto detached = std::move(detachedLanes_[i]);
        detachedLanes_.erase(detachedLanes_.begin() + static_cast<std::ptrdiff_t>(i));
        // A lane made for the target since it left owns it: one target has one lane.
        if (getLaneForTarget(detached.lane.target) != INVALID_AUTOMATION_LANE_ID ||
            getLane(detached.lane.id) != nullptr)
            continue;

        detached.lane.authorityState =
            automationAuthorityForPersistence(detached.lane.authorityState);
        const auto at = std::min(detached.index, lanes_.size());
        lanes_.insert(lanes_.begin() + static_cast<std::ptrdiff_t>(at), std::move(detached.lane));
        std::ranges::move(detached.clips, std::back_inserter(clips_));
        any = true;
    }
    if (any)
        notifyLanesChanged();
}

void AutomationManager::discardDetachedLanes() {
    detachedLanes_.clear();
}

void AutomationManager::readdressLanes(const std::function<bool(AutomationTarget&)>& move) {
    bool any = false;
    for (auto& lane : lanes_) {
        auto target = lane.target;
        // One target has one lane, so an address another lane holds is not taken.
        if (!move(target) || target == lane.target ||
            getLaneForTarget(target) != INVALID_AUTOMATION_LANE_ID)
            continue;
        lane.target = target;
        any = true;
    }
    if (any)
        notifyLanesChanged();
}

bool AutomationManager::restorePoint(AutomationLaneId laneId, const AutomationPoint& point) {
    auto* lane = getLane(laneId);
    if (!lane || !lane->isAbsolute() || point.id == INVALID_AUTOMATION_POINT_ID ||
        std::ranges::contains(lane->absolutePoints, point.id, &AutomationPoint::id))
        return false;

    lane->absolutePoints.push_back(point);
    sortPoints(lane->absolutePoints);
    nextPointId_ = std::max(nextPointId_, point.id + 1);
    notifyPointsChanged(laneId);
    return true;
}

bool AutomationManager::restorePointInClip(AutomationClipId clipId, const AutomationPoint& point) {
    auto* clip = getClip(clipId);
    if (!clip || point.id == INVALID_AUTOMATION_POINT_ID ||
        std::ranges::contains(clip->points, point.id, &AutomationPoint::id))
        return false;

    clip->points.push_back(point);
    sortPoints(clip->points);
    nextPointId_ = std::max(nextPointId_, point.id + 1);
    notifyClipsChanged(clip->laneId);
    return true;
}

void AutomationManager::restoreClip(AutomationClipInfo& clip) {
    const AutomationClipId clipId = clip.id;
    const AutomationLaneId laneId = clip.laneId;
    clips_.push_back(std::move(clip));

    // Re-link into the owning lane when missing: a single-clip delete undo
    // must restore the reference too. The lane-restore path (undo of a lane
    // delete) re-inserts the lane with its clipIds intact, so this is a
    // no-op there.
    if (auto* lane = getLane(laneId)) {
        if (std::ranges::find(lane->clipIds, clipId) == lane->clipIds.end())
            lane->clipIds.push_back(clipId);
    }

    notifyClipsChanged(laneId);
}

bool AutomationManager::restoreClipState(const AutomationClipInfo& state) {
    auto* clip = getClip(state.id);
    if (clip == nullptr || clip->laneId != state.laneId)
        return false;
    *clip = state;
    notifyClipsChanged(clip->laneId);
    return true;
}

void AutomationManager::refreshIdCountersFromLanes() {
    auto laneIds = lanes_ | std::views::transform(&AutomationLaneInfo::id);
    auto lanePointIds = lanes_ | std::views::transform(&AutomationLaneInfo::absolutePoints) |
                        std::views::join | std::views::transform(&AutomationPoint::id);
    auto laneClipIds =
        lanes_ | std::views::transform(&AutomationLaneInfo::clipIds) | std::views::join;
    auto clipIds = clips_ | std::views::transform(&AutomationClipInfo::id);
    auto clipPointIds = clips_ | std::views::transform(&AutomationClipInfo::points) |
                        std::views::join | std::views::transform(&AutomationPoint::id);

    nextLaneId_ = highestId(laneIds) + 1;
    nextClipId_ = std::max(highestId(laneClipIds), highestId(clipIds)) + 1;
    nextPointId_ = std::max(highestId(lanePointIds), highestId(clipPointIds)) + 1;
}

// ============================================================================
// Helpers
// ============================================================================

AutomationPoint* AutomationManager::findPoint(std::vector<AutomationPoint>& points,
                                              AutomationPointId pointId) {
    for (auto& point : points) {
        if (point.id == pointId)
            return &point;
    }
    return nullptr;
}

const AutomationPoint* AutomationManager::findPoint(const std::vector<AutomationPoint>& points,
                                                    AutomationPointId pointId) {
    for (const auto& point : points) {
        if (point.id == pointId)
            return &point;
    }
    return nullptr;
}

void AutomationManager::sortPoints(std::vector<AutomationPoint>& points) {
    std::sort(points.begin(), points.end());
}

}  // namespace magda

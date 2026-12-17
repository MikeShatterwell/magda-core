// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ArrangementPaste.hpp"

#include <algorithm>
#include <cmath>

#include "../components/common/Toast.hpp"
#include "../state/TimelineController.hpp"
#include "../state/TimelineEvents.hpp"
#include "core/ClipCommands.hpp"
#include "core/ClipManager.hpp"
#include "core/SelectionManager.hpp"
#include "core/UndoManager.hpp"

namespace magda {

namespace {

void setEditCursorBeats(double beats) {
    if (auto* controller = TimelineController::getCurrent())
        controller->dispatch(SetEditCursorEvent{beats});
}

}  // namespace

std::vector<ClipId> pasteClipsIntoArrangement(double beat, TrackId trackId) {
    auto cmd = std::make_unique<PasteClipCommand>(BeatPosition{std::max(0.0, beat)}, trackId,
                                                  ClipView::Arrangement);
    cmd->setFindFreeSpace(true);
    auto* cmdPtr = cmd.get();
    UndoManager::getInstance().executeCommand(std::move(cmd));

    const auto pasted = cmdPtr->getPastedClipIds();
    if (pasted.empty())
        return pasted;

    SelectionManager::getInstance().selectClips({pasted.begin(), pasted.end()});
    setEditCursorBeats(cmdPtr->getPastedEndBeat());
    reportMovedToFreeSpace(cmdPtr->getRequestedBeat(), cmdPtr->getPasteBeat(), "Pasted");
    return pasted;
}

void placeEditCursorAfterClips(const std::unordered_set<ClipId>& clipIds) {
    auto& clipManager = ClipManager::getInstance();
    double end = -1.0;
    for (const auto id : clipIds)
        if (const auto* clip = clipManager.getClip(id); clip && clip->view == ClipView::Arrangement)
            end = std::max(end, clip->placement.startBeat + clip->placement.lengthBeats);
    if (end >= 0.0)
        setEditCursorBeats(end);
}

void reportMovedToFreeSpace(double requestedBeat, double landedBeat, const char* what) {
    if (landedBeat - requestedBeat < 1.0e-6)
        return;
    double beatsPerBar = 4.0;
    if (auto* controller = TimelineController::getCurrent())
        beatsPerBar = controller->getState().tempo.beatsPerBar();
    if (beatsPerBar <= 0.0)
        beatsPerBar = 4.0;
    const auto bar = [beatsPerBar](double beats) {
        return juce::String(beats / beatsPerBar + 1.0, std::fmod(beats, beatsPerBar) > 1.0e-6 ? 2 : 0);
    };
    daw::ui::Toast::showGlobal(juce::String(what) + " at bar " + bar(landedBeat) +
                               ": bar " + bar(requestedBeat) +
                               " was taken, so nothing was covered.");
}

size_t countClipsHiddenBeneath(const std::vector<ClipId>& clipIds) {
    auto& clipManager = ClipManager::getInstance();
    size_t count = 0;
    for (const auto id : clipIds)
        count += clipManager.getClipsHiddenBeneath(id).size();
    return count;
}

void reportNewlyHiddenClips(const std::vector<ClipId>& clipIds, size_t hiddenBefore) {
    const auto hidden = countClipsHiddenBeneath(clipIds);
    if (hidden <= hiddenBefore)
        return;
    const auto n = static_cast<int>(hidden);
    daw::ui::Toast::showGlobal(juce::String(n) + (n == 1 ? " clip is" : " clips are") +
                               " now hidden underneath, not deleted. Drag the top clip away or "
                               "undo to bring " + (n == 1 ? "it" : "them") + " back.",
                               4500);
}

}  // namespace magda

// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <unordered_set>

#include "magda/daw/core/ClipCommands.hpp"
#include "magda/daw/core/ClipManager.hpp"
#include "magda/daw/core/PasteTargetResolver.hpp"
#include "magda/daw/core/SelectionManager.hpp"
#include "magda/daw/core/TrackManager.hpp"

// Paste and duplicate land where they cover nothing, so neither can hide a clip.

using namespace magda;

namespace {

void resetState() {
    SelectionManager::getInstance().clearSelection();
    ClipManager::getInstance().clearAllClips();
    ClipManager::getInstance().clearClipboard();
    TrackManager::getInstance().clearAllTracks();
}

TrackId makeTrack() {
    return TrackManager::getInstance().createTrack("Track", TrackType::Media);
}

ClipId midiAt(TrackId track, double startBeat, double lengthBeats) {
    return ClipManager::getInstance().createMidiClipBeats(
        track, startBeat, lengthBeats, ClipView::Arrangement, ClipOverlapPolicy::ResolveOverlaps);
}

double startOf(ClipId id) {
    return ClipManager::getInstance().getClip(id)->placement.startBeat;
}

}  // namespace

TEST_CASE("findFreeArrangementOffset skips past every clip the block would cover",
          "[clip][paste][free-space]") {
    resetState();
    auto& cm = ClipManager::getInstance();
    const auto a = makeTrack();
    const auto b = makeTrack();
    midiAt(a, 4.0, 4.0);   // 4..8
    midiAt(a, 10.0, 2.0);  // 10..12
    midiAt(b, 12.0, 4.0);  // 12..16

    // A free spot is kept as asked.
    REQUIRE(cm.findFreeArrangementOffset({{a, 0.0, 4.0}}, 0.0) == Catch::Approx(0.0));
    // Touching neighbours do not count as covering.
    REQUIRE(cm.findFreeArrangementOffset({{a, 0.0, 2.0}}, 8.0) == Catch::Approx(8.0));
    // Too long for the 8..10 gap: moves past the clip at 10..12.
    REQUIRE(cm.findFreeArrangementOffset({{a, 0.0, 4.0}}, 6.0) == Catch::Approx(12.0));
    // A two-lane block has to clear both lanes at once.
    REQUIRE(cm.findFreeArrangementOffset({{a, 0.0, 2.0}, {b, 0.0, 2.0}}, 10.0) ==
            Catch::Approx(16.0));
}

TEST_CASE("Paste with free space never lands on a clip", "[clip][paste][free-space]") {
    resetState();
    auto& cm = ClipManager::getInstance();
    const auto track = makeTrack();
    const auto source = midiAt(track, 0.0, 4.0);
    const auto neighbour = midiAt(track, 4.0, 4.0);
    cm.copyToClipboard({source});

    PasteClipCommand paste(BeatPosition{2.0}, track);
    paste.setFindFreeSpace(true);
    paste.execute();
    REQUIRE(paste.getPastedClipIds().size() == 1);
    REQUIRE(paste.getRequestedBeat() == Catch::Approx(2.0));
    REQUIRE(paste.getPasteBeat() == Catch::Approx(8.0));
    REQUIRE(startOf(paste.getPastedClipIds().front()) == Catch::Approx(8.0));
    REQUIRE(paste.getPastedEndBeat() == Catch::Approx(12.0));
    REQUIRE(cm.getClipsHiddenBeneath(paste.getPastedClipIds().front()).empty());

    // Redo lands where the first execute did.
    paste.undo();
    paste.execute();
    REQUIRE(startOf(paste.getPastedClipIds().front()) == Catch::Approx(8.0));
    REQUIRE(cm.getClip(neighbour) != nullptr);
}

TEST_CASE("Plain paste still lands where asked", "[clip][paste][free-space]") {
    resetState();
    auto& cm = ClipManager::getInstance();
    const auto track = makeTrack();
    const auto source = midiAt(track, 0.0, 4.0);
    cm.copyToClipboard({source});

    PasteClipCommand paste(BeatPosition{0.0}, track);
    paste.execute();
    REQUIRE(startOf(paste.getPastedClipIds().front()) == Catch::Approx(0.0));
    REQUIRE(cm.getClipsHiddenBeneath(paste.getPastedClipIds().front()) ==
            std::vector<ClipId>{source});
}

TEST_CASE("Duplicate with free space moves past what follows the selection",
          "[clip][duplicate][free-space]") {
    resetState();
    const auto track = makeTrack();
    const auto other = makeTrack();
    const auto first = midiAt(track, 0.0, 4.0);
    const auto second = midiAt(other, 2.0, 2.0);
    midiAt(track, 4.0, 4.0);  // right after the block on the first lane

    auto commands = createArrangementBlockDuplicateCommands({first, second}, 120.0, false, true);
    REQUIRE(commands.size() == 2);
    std::unordered_set<double> starts;
    for (auto& cmd : commands) {
        cmd->execute();
        starts.insert(startOf(cmd->getDuplicatedClipId()));
    }
    // The block (0..4) is pushed past the 4..8 clip, and keeps its shape.
    REQUIRE(starts == std::unordered_set<double>{8.0, 10.0});

    // A single clip with room after it goes straight after.
    const auto lone = midiAt(other, 20.0, 2.0);
    auto single = createArrangementBlockDuplicateCommands({lone}, 120.0, false, true);
    REQUIRE(single.size() == 1);
    single.front()->execute();
    REQUIRE(startOf(single.front()->getDuplicatedClipId()) == Catch::Approx(22.0));
}

TEST_CASE("getClipsHiddenBeneath lists only fully covered clips below",
          "[clip][overlap][free-space]") {
    resetState();
    auto& cm = ClipManager::getInstance();
    const auto track = makeTrack();
    const auto under = midiAt(track, 2.0, 2.0);
    const auto partly = midiAt(track, 7.0, 4.0);
    const auto top = midiAt(track, 0.0, 8.0);  // created last, so on top
    REQUIRE(cm.getClipsHiddenBeneath(top) == std::vector<ClipId>{under});
    REQUIRE(cm.getClipsHiddenBeneath(under).empty());
    REQUIRE(cm.getClipsHiddenBeneath(partly).empty());
}

TEST_CASE("Paste target follows the selected clip when no track is selected",
          "[clip][paste][target]") {
    resetState();
    const auto first = makeTrack();
    const auto second = makeTrack();
    const auto clip = midiAt(second, 0.0, 4.0);
    juce::ignoreUnused(first);

    SelectionManager::getInstance().selectClip(clip);
    const auto target = resolvePasteTarget(ViewMode::Arrange, PasteTrackMode::PinToResolvedTrack,
                                           PasteInvocation::fromSelection());
    REQUIRE(target.ok);
    REQUIRE(target.trackId == second);
}

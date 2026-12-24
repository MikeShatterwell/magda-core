// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/RackInfo.hpp"
#include "core/TrackInfo.hpp"
#include "exec/EngineSession.hpp"
#include "param/ParamResolve.hpp"
#include "param/ParamTableCompiler.hpp"
#include "param/ParamTableDump.hpp"
#include "plan/PlanCompiler.hpp"

/**
 * @file test_param_table.cpp
 * @brief Addressing, the link graph and publication (#2117).
 *
 * The lane itself is #2116's; what is asserted here is that the right parameter
 * is at the right address, that a macro reaches what it is linked to, that the
 * order a chain of them resolves in is the order that makes each of them right,
 * and that everything the model can ask for and this cannot do is said out loud.
 */

using namespace magda;
using magda::engine::compileParamTable;
using magda::engine::compileRenderPlan;
using magda::engine::dumpParamTable;
using magda::engine::INVALID_PARAM_ID;
using magda::engine::ModContribution;
using magda::engine::ParamKey;
using magda::engine::paramKeyFor;
using magda::engine::patchParamTable;
using magda::engine::ParamStep;
using magda::engine::ParamTable;
using magda::engine::ResolvedParams;
using magda::engine::resolveParams;

namespace {

Catch::Approx approx(float value) {
    return Catch::Approx(value).margin(1e-5);
}

TrackInfo makeTrack(TrackId id) {
    TrackInfo track;
    track.id = id;
    track.name = "Track " + juce::String(id);
    track.audioOutputDevice = "master";
    track.macros = createDefaultMacros(2);
    track.mods = createDefaultMods(0);
    return track;
}

TrackInfo makeMaster() {
    auto master = makeTrack(MASTER_TRACK_ID);
    master.type = TrackType::Master;
    master.audioOutputDevice = {};
    return master;
}

/// A device whose parameters read 0 to 100, so a normalised position and the
/// value a device is handed cannot be mistaken for each other.
DeviceInfo makeDevice(DeviceId id, int numParameters = 2) {
    DeviceInfo device;
    device.id = id;
    device.name = "Effect " + juce::String(id);
    device.deviceType = DeviceType::Effect;
    device.macros = createDefaultMacros(2);
    device.mods = createDefaultMods(0);

    for (int index = 0; index < numParameters; ++index) {
        ParameterInfo info(index, "P" + juce::String(index), "%", 0.0f, 100.0f, 0.0f);
        info.currentValue = 0.0f;
        device.parameters.push_back(info);
    }

    return device;
}

/// The table for one project, compiled against its own plan.
ParamTable tableFor(std::vector<TrackInfo> tracks, TrackInfo master = makeMaster()) {
    const auto plan = compileRenderPlan(tracks, master);
    return compileParamTable(plan, tracks, master);
}

/// One block resolved out of a table, with the room the resolver needs.
/// A block of @p numSamples starting where the transport is, which for most of
/// these is the beginning and does not matter: a parameter with no curve reads
/// the same wherever the block is.
magda::engine::BlockInfo blockAt(double startBeat, int numSamples = 64, double beats = 1.0) {
    magda::engine::BlockInfo block;
    block.numSamples = numSamples;
    block.playing = true;
    block.beats.start = startBeat;
    block.beats.end = startBeat + beats;
    return block;
}

ResolvedParams resolved(const ParamTable& table, magda::engine::BlockInfo block = blockAt(0.0)) {
    ResolvedParams values;
    values.prepare(table.size());

    std::vector<ModContribution> links(
        static_cast<std::size_t>(std::max(table.maxLinksPerParam, 1)));
    std::vector<magda::engine::ParamSegment> segments(
        static_cast<std::size_t>(values.segmentCapacity()));
    resolveParams(table, values, links, segments, block);
    return values;
}

/// The window @p device reads, as the executor assembles it.
magda::engine::DeviceParams deviceWindow(const ParamTable& table, const ResolvedParams& values,
                                         DeviceId device, ChainSegment segment = ChainSegment::Fx) {
    const auto window = table.windowFor(magda::engine::DeviceKey{segment, device});
    return values.device(window.first, window.count, table.slotsIn(window), table.drivenIn(window));
}

ParamKey deviceParam(TrackId track, DeviceId device, int index,
                     ChainSegment segment = ChainSegment::Fx) {
    ParamKey key;
    key.kind = ParamKey::Kind::DeviceParam;
    key.scope = ParamKey::Scope::Device;
    key.trackId = track;
    key.device = magda::engine::DeviceKey{segment, device};
    key.index = index;
    return key;
}

ParamKey trackMacro(TrackId track, int index) {
    ParamKey key;
    key.kind = ParamKey::Kind::Macro;
    key.scope = ParamKey::Scope::Track;
    key.trackId = track;
    key.index = index;
    return key;
}

bool mentions(const ParamTable& table, const std::string& fragment) {
    for (const auto& message : table.diagnostics)
        if (message.find(fragment) != std::string::npos)
            return true;
    return false;
}

}  // namespace

TEST_CASE("A hosted plugin's stored value is seeded as its normalised position",
          "[engine][param][table][2623]") {
    auto device = makeDevice(7, 0);
    device.format = magda::PluginFormat::VST3;

    // A configured parameter: the model holds the normalised value and the
    // range is what it displays through. Serum 2's detected Main Vol starts at
    // minus infinity, which no read through the range survives.
    ParameterInfo info(2, "Main Vol", "dB", -std::numeric_limits<float>::infinity(), 3.0f, 0.0f);
    info.valueConvention = ParameterValueConvention::Normalized;
    info.currentValue = 0.75f;
    device.parameters.push_back(info);

    auto track = makeTrack(1);
    track.chain.fxChainElements.push_back(makeDeviceElement(device));

    const auto table = tableFor({track});
    const auto values = resolved(table);
    const auto params = deviceWindow(table, values, 7);
    REQUIRE(params.size() == 1);
    CHECK(params[2].position() == approx(0.75f));
}

TEST_CASE("A device's parameters are a window indexed from zero", "[engine][param][table]") {
    auto track = makeTrack(1);
    track.chain.fxChainElements.push_back(makeDeviceElement(makeDevice(7, 3)));

    const auto table = tableFor({track});

    const auto window = table.windowFor(magda::engine::DeviceKey{ChainSegment::Fx, 7});
    REQUIRE(window.count == 3);
    CHECK(table.find(deviceParam(1, 7, 0)) == window.first);
    CHECK(table.find(deviceParam(1, 7, 2)) == window.first + 2);

    const auto values = resolved(table);
    const auto device = deviceWindow(table, values, 7);
    REQUIRE(device.size() == 3);
    CHECK(device[0].value() == approx(0.0f));
    CHECK(device.slotAt(2) == 2);
}

TEST_CASE("A sparse device window carries only what the device declared",
          "[engine][param][table]") {
    // The shape the first real project hosting a plugin arrived in (#2175). A
    // project saved before the wet/dry pair was persisted has no parameters at
    // indices 0 and 1, and the host's list is a filtered view of the instance's
    // anyway, so a sparse array is the normal shape of a hosted plugin rather
    // than a model to correct.
    auto device = makeDevice(7, 0);
    device.format = magda::PluginFormat::VST3;

    for (int index = 2; index < 5; ++index) {
        ParameterInfo info(index, "P" + juce::String(index), "%", 0.0f, 100.0f, 0.0f);
        info.currentValue = 100.0f;
        device.parameters.push_back(info);
    }

    auto track = makeTrack(1);
    track.chain.fxChainElements.push_back(makeDeviceElement(device));

    const auto table = tableFor({track});
    const auto window = table.windowFor(magda::engine::DeviceKey{ChainSegment::Fx, 7});
    REQUIRE(window.count == 3);

    const auto values = resolved(table);
    const auto params = deviceWindow(table, values, 7);
    REQUIRE(params.size() == 3);

    // Each entry says which slot it stands for.
    CHECK(params.slotAt(0) == 2);
    CHECK(params.slotAt(2) == 4);

    // An index nothing declared: empty rather than a fabricated zero, which at
    // slots zero and one is a wet/dry pair set fully dry (#2175).
    CHECK(params[0].empty());
    CHECK(params[1].empty());

    // And the declared ones, read by slot.
    CHECK_FALSE(params[2].empty());
    CHECK(params[2].value() == approx(100.0f));
    CHECK_FALSE(params[4].empty());

    // Not diagnosed, because for a hosted plugin it is not a fault. A project
    // reported as unmeasurable for having been saved by an older build is a
    // project the corpus cannot use.
    CHECK_FALSE(mentions(table, "not contiguous"));
}

TEST_CASE("An internal device with a gap in its indices is reported", "[engine][param][table]") {
    // The mirror, and the reason the check is scoped rather than removed. An
    // internal device declares its own parameters, so a gap is a device that
    // skipped an index, and nothing can address what it skipped.
    auto device = makeDevice(7, 0);
    device.format = magda::PluginFormat::Internal;

    for (const int index : {0, 2}) {
        ParameterInfo info(index, "P" + juce::String(index), "%", 0.0f, 100.0f, 0.0f);
        info.currentValue = 0.0f;
        device.parameters.push_back(info);
    }

    auto track = makeTrack(1);
    track.chain.fxChainElements.push_back(makeDeviceElement(device));

    const auto table = tableFor({track});
    CHECK(mentions(table, "not contiguous"));

    // Reported and still carried the same way: the diagnostic says the model is
    // wrong, and the index nobody declared is silent either way.
    const auto values = resolved(table);
    const auto params = deviceWindow(table, values, 7);
    REQUIRE(params.size() == 2);
    CHECK(params[1].empty());
}

TEST_CASE("A device's entries say which of them the host drives", "[engine][param][table]") {
    auto track = makeTrack(1);
    track.chain.fxChainElements.push_back(makeDeviceElement(makeDevice(7, 4)));
    track.mods = createDefaultMods(1);

    const auto path = ChainNodePath::topLevelDevice(1, 7);
    track.macros[0].links.push_back(MacroLink{ControlTarget::pluginParam(path, 0), 0.5f, false});
    track.mods[0].links.push_back(ModLink{ControlTarget::pluginParam(path, 1), 1.0f, false, true});

    AutomationPoint point;
    point.id = 1;
    point.beatPosition = 0.0;
    point.value = 0.5f;

    AutomationLaneInfo lane;
    lane.id = 1;
    lane.target = ControlTarget::pluginParam(path, 2);
    lane.type = AutomationLaneType::Absolute;
    lane.authorityState = AutomationAuthorityState::Reading;
    lane.absolutePoints = {point};

    const std::vector<TrackInfo> tracks{track};
    const auto master = makeMaster();
    const std::vector<AutomationLaneInfo> lanes{lane};
    const auto table = compileParamTable(compileRenderPlan(tracks, master), tracks, master, lanes);

    const auto values = resolved(table);
    const auto params = deviceWindow(table, values, 7);
    REQUIRE(params.size() == 4);

    CHECK(params.drivenAt(0));
    CHECK(params.drivenAt(1));
    CHECK(params.drivenAt(2));

    // Slot 3, which only ever reads its stored value.
    CHECK_FALSE(params.drivenAt(3));
}

TEST_CASE("A table resolved again re-resolves only what moves", "[engine][param][table][2786]") {
    const auto tableWith = [](float storedValue) {
        auto track = makeTrack(1);
        auto device = makeDevice(7, 2);
        device.parameters[1].currentValue = storedValue;
        track.chain.fxChainElements.push_back(makeDeviceElement(device));

        AutomationPoint from;
        from.id = 1;
        from.beatPosition = 0.0;
        from.value = 0.2f;
        auto to = from;
        to.id = 2;
        to.beatPosition = 4.0;
        to.value = 0.8f;

        AutomationLaneInfo lane;
        lane.id = 1;
        lane.target = ControlTarget::pluginParam(ChainNodePath::topLevelDevice(1, 7), 0);
        lane.type = AutomationLaneType::Absolute;
        lane.authorityState = AutomationAuthorityState::Reading;
        lane.absolutePoints = {from, to};

        const std::vector<TrackInfo> tracks{track};
        const auto master = makeMaster();
        const std::vector<AutomationLaneInfo> lanes{lane};
        return compileParamTable(compileRenderPlan(tracks, master), tracks, master, lanes);
    };

    const auto table = tableWith(30.0f);
    const auto automated = table.find(deviceParam(1, 7, 0));
    const auto stored = table.find(deviceParam(1, 7, 1));
    REQUIRE(automated != INVALID_PARAM_ID);
    REQUIRE(stored != INVALID_PARAM_ID);

    const auto moves = [&table](magda::engine::ParamId param) {
        return std::ranges::any_of(table.movingOrder, [param](const ParamStep& step) {
            return step.kind == ParamStep::Kind::Parameter && step.index == param;
        });
    };
    CHECK(moves(automated));
    CHECK_FALSE(moves(stored));

    ResolvedParams values;
    values.prepare(table.size());
    std::vector<ModContribution> links(
        static_cast<std::size_t>(std::max(table.maxLinksPerParam, 1)));
    std::vector<magda::engine::ParamSegment> segments(
        static_cast<std::size_t>(values.segmentCapacity()));

    resolveParams(table, values, links, segments, blockAt(0.0));
    CHECK(values[automated].value() == approx(20.0f));
    CHECK(values[stored].value() == approx(30.0f));

    // The same table a block later: the lane has moved, the stored value is kept.
    resolveParams(table, values, links, segments, blockAt(2.0));
    CHECK(values[automated].value() == approx(50.0f));
    CHECK(values[stored].value() == approx(30.0f));

    // A knob move is a new table, and nothing resolved from the old one is kept.
    const auto moved = tableWith(60.0f);
    REQUIRE(moved.serial != table.serial);
    resolveParams(moved, values, links, segments, blockAt(2.0));
    CHECK(values[stored].value() == approx(60.0f));
}

TEST_CASE("A knob move resolves what it moved and keeps the rest", "[engine][param][table]") {
    // Three stored parameters and one a macro drives, so the table has both kinds.
    const auto tableWith = [](float first, float second, float macro) {
        auto track = makeTrack(1);
        auto device = makeDevice(7, 4);
        device.parameters[0].currentValue = first;
        device.parameters[1].currentValue = second;
        device.parameters[2].currentValue = 70.0f;
        track.chain.fxChainElements.push_back(makeDeviceElement(device));
        track.macros[0].value = macro;
        track.macros[0].links.push_back(MacroLink{
            ControlTarget::pluginParam(ChainNodePath::topLevelDevice(1, 7), 3), 0.5f, false});
        return tableFor({track});
    };

    using magda::engine::extendParamTableDelta;
    using magda::engine::ParamTableDelta;

    const auto first = tableWith(10.0f, 20.0f, 0.0f);
    const auto p0 = first.find(deviceParam(1, 7, 0));
    const auto p1 = first.find(deviceParam(1, 7, 1));
    REQUIRE(p0 != INVALID_PARAM_ID);
    REQUIRE(p1 != INVALID_PARAM_ID);

    ResolvedParams values;
    values.prepare(first.size());
    std::vector<ModContribution> links(
        static_cast<std::size_t>(std::max(first.maxLinksPerParam, 1)));
    std::vector<magda::engine::ParamSegment> segments(
        static_cast<std::size_t>(values.segmentCapacity()));
    resolveParams(first, values, links, segments, blockAt(0.0));
    REQUIRE(values.resolvedSerial() == first.serial);

    const auto sameAsWhole = [&](const ParamTable& table) {
        const auto whole = resolved(table);
        for (int param = 0; param < table.size(); ++param) {
            INFO("param " << param);
            REQUIRE(values[param].empty() == whole[param].empty());
            if (!whole[param].empty())
                CHECK(values[param].value() == approx(whole[param].value()));
        }
    };

    // One knob: the delta names that parameter and nothing else.
    const auto second = tableWith(40.0f, 20.0f, 0.0f);
    const auto toSecond = extendParamTableDelta(first, nullptr, second);
    REQUIRE(toSecond != nullptr);
    CHECK(toSecond->changed == std::vector<magda::engine::ParamId>{p0});
    REQUIRE(toSecond->owedSince(first.serial, second.serial).has_value());
    CHECK_FALSE(toSecond->owedSince(first.serial, first.serial).has_value());
    CHECK_FALSE(toSecond->owedSince(0, second.serial).has_value());

    resolveParams(second, values, links, segments, blockAt(0.0), nullptr, toSecond.get());
    CHECK(values.resolvedSerial() == second.serial);
    CHECK(values[p0].value() == approx(40.0f));
    sameAsWhole(second);

    SECTION("only what the delta names is resolved again") {
        // A delta that leaves the second knob out leaves it where it was, which is what says
        // the block did not walk the table.
        const auto third = tableWith(40.0f, 90.0f, 0.0f);
        ParamTableDelta partial;
        partial.serial = third.serial;
        partial.from.push_back({second.serial, 0});
        resolveParams(third, values, links, segments, blockAt(0.0), nullptr, &partial);
        CHECK(values[p1].value() == approx(20.0f));

        // Nothing connects that table to the next, so it resolves whole.
        const auto fourth = tableWith(40.0f, 95.0f, 0.0f);
        resolveParams(fourth, values, links, segments, blockAt(0.0), nullptr, &partial);
        sameAsWhole(fourth);
    }

    SECTION("publishes the block never saw are owed together") {
        // Two publishes between blocks: the values are still the second table's.
        const auto third = tableWith(40.0f, 90.0f, 0.0f);
        const auto toThird = extendParamTableDelta(second, toSecond, third);
        const auto fourth = tableWith(15.0f, 90.0f, 1.0f);
        const auto toFourth = extendParamTableDelta(third, toThird, fourth);
        REQUIRE(toFourth != nullptr);
        REQUIRE(toFourth->from.size() == 3);

        resolveParams(fourth, values, links, segments, blockAt(0.0), nullptr, toFourth.get());
        sameAsWhole(fourth);
        CHECK(values[p1].value() == approx(90.0f));
    }

    SECTION("a table of another layout carries nothing") {
        auto track = makeTrack(1);
        track.chain.fxChainElements.push_back(makeDeviceElement(makeDevice(7, 2)));
        const auto other = tableFor({track});
        CHECK(extendParamTableDelta(second, toSecond, other) == nullptr);
    }

    SECTION("the remembered tables are bounded") {
        auto previous = second;
        auto delta = toSecond;
        for (int step = 0; step < 100; ++step) {
            auto next = tableWith(40.0f, static_cast<float>(step), 0.0f);
            delta = extendParamTableDelta(previous, delta, next);
            REQUIRE(delta != nullptr);
            previous = std::move(next);
        }
        // This table is smaller than the bound, so its own size is what cuts the chain short.
        CHECK(delta->from.size() <= ParamTableDelta::kMaxFrom);
        CHECK(delta->changed.size() <= static_cast<std::size_t>(previous.size()));

        // Too far back for the delta to say, so the block resolves whole and is still right.
        resolveParams(previous, values, links, segments, blockAt(0.0), nullptr, delta.get());
        sameAsWhole(previous);
    }

    SECTION("and by their count in a table wider than it") {
        const auto wide = [](float value) {
            auto track = makeTrack(1);
            auto device = makeDevice(7, 64);
            device.parameters[1].currentValue = value;
            track.chain.fxChainElements.push_back(makeDeviceElement(device));
            return tableFor({track});
        };

        auto previous = wide(-1.0f);
        REQUIRE(static_cast<std::size_t>(previous.size()) > ParamTableDelta::kMaxFrom);

        ResolvedParams wideValues;
        wideValues.prepare(previous.size());
        std::vector<ModContribution> wideLinks(
            static_cast<std::size_t>(std::max(previous.maxLinksPerParam, 1)));
        std::vector<magda::engine::ParamSegment> wideSegments(
            static_cast<std::size_t>(wideValues.segmentCapacity()));
        resolveParams(previous, wideValues, wideLinks, wideSegments, blockAt(0.0));

        std::shared_ptr<const ParamTableDelta> delta;
        for (int step = 0; step < 100; ++step) {
            auto next = wide(static_cast<float>(step));
            delta = extendParamTableDelta(previous, delta, next);
            REQUIRE(delta != nullptr);
            previous = std::move(next);
        }
        CHECK(delta->from.size() == ParamTableDelta::kMaxFrom);
        CHECK(delta->changed.size() == ParamTableDelta::kMaxFrom);

        // The values are from before the oldest table it remembers, so the block resolves whole.
        const auto moved = previous.find(deviceParam(1, 7, 1));
        REQUIRE(moved != INVALID_PARAM_ID);
        resolveParams(previous, wideValues, wideLinks, wideSegments, blockAt(0.0), nullptr,
                      delta.get());
        CHECK(wideValues.resolvedSerial() == previous.serial);
        CHECK(wideValues[moved].value() == approx(99.0f));
    }
}

TEST_CASE("One device id in two sections is two parameters", "[engine][param][table]") {
    // The collision #2089 found in the plan, asked of the table: the FX and
    // post-FX sections allocate device ids independently, so the section is
    // half of a device's identity here too.
    auto track = makeTrack(1);
    track.chain.fxChainElements.push_back(makeDeviceElement(makeDevice(7, 1)));

    PostFxChainElement postFx;
    postFx.device = makeDevice(7, 1);
    track.chain.postFxChainElements.push_back(postFx);

    const auto table = tableFor({track});

    const auto fx = table.find(deviceParam(1, 7, 0, ChainSegment::Fx));
    const auto post = table.find(deviceParam(1, 7, 0, ChainSegment::PostFx));
    REQUIRE(fx != INVALID_PARAM_ID);
    REQUIRE(post != INVALID_PARAM_ID);
    CHECK(fx != post);
}

TEST_CASE("A macro reaches the parameter it is linked to", "[engine][param][table]") {
    auto track = makeTrack(1);
    track.chain.fxChainElements.push_back(makeDeviceElement(makeDevice(7, 1)));
    track.macros[0].value = 0.5f;
    track.macros[0].links.push_back(
        MacroLink{ControlTarget::pluginParam(ChainNodePath::topLevelDevice(1, 7), 0), 0.5f, false});

    const auto table = tableFor({track});
    REQUIRE(table.diagnostics.empty());

    const auto param = table.find(deviceParam(1, 7, 0));
    REQUIRE(param != INVALID_PARAM_ID);
    REQUIRE(table.linksFor(param).size() == 1);

    // Base 0, macro at half, depth a half: a quarter of the way up a range that
    // reads 0 to 100.
    const auto values = resolved(table);
    CHECK(values[param].value() == approx(25.0f));
}

TEST_CASE("A macro driving a macro resolves in the order that makes both right",
          "[engine][param][table]") {
    auto track = makeTrack(1);
    track.chain.fxChainElements.push_back(makeDeviceElement(makeDevice(7, 1)));

    // Macro 0 drives macro 1, and macro 1 drives the device. Read the other way
    // round in one pass, the device would see macro 1 as it was stored rather
    // than as macro 0 leaves it.
    track.macros[0].value = 1.0f;
    track.macros[0].links.push_back(
        MacroLink{ControlTarget::deviceMacro(ChainNodePath::trackLevel(1), 1), 0.5f, false});
    track.macros[1].value = 0.0f;
    track.macros[1].links.push_back(
        MacroLink{ControlTarget::pluginParam(ChainNodePath::topLevelDevice(1, 7), 0), 1.0f, false});

    const auto table = tableFor({track});
    REQUIRE(table.diagnostics.empty());

    const auto first = table.find(trackMacro(1, 0));
    const auto second = table.find(trackMacro(1, 1));
    const auto param = table.find(deviceParam(1, 7, 0));

    // The order is the claim: the source before whatever reads it.
    const auto position = [&](magda::engine::ParamId id) {
        const auto step = magda::engine::ParamStep{ParamStep::Kind::Parameter, id};
        return std::find(table.order.begin(), table.order.end(), step) - table.order.begin();
    };
    CHECK(position(first) < position(second));
    CHECK(position(second) < position(param));

    const auto values = resolved(table);
    CHECK(values[second].value() == approx(0.5f));
    CHECK(values[param].value() == approx(50.0f));
}

TEST_CASE("A modulation cycle is reported and broken", "[engine][param][table]") {
    auto track = makeTrack(1);
    track.macros[0].links.push_back(
        MacroLink{ControlTarget::deviceMacro(ChainNodePath::trackLevel(1), 1), 1.0f, false});
    track.macros[1].links.push_back(
        MacroLink{ControlTarget::deviceMacro(ChainNodePath::trackLevel(1), 0), 1.0f, false});

    const auto table = tableFor({track});

    CHECK(mentions(table, "modulation cycle"));

    // Every parameter still resolves, and every parameter is still in the
    // order: a link that cannot be honoured costs the link rather than the
    // parameters it was between.
    CHECK(static_cast<int>(table.order.size()) == table.size());
    CHECK(table.linksFor(table.find(trackMacro(1, 0))).empty());
    CHECK(table.linksFor(table.find(trackMacro(1, 1))).empty());

    const auto values = resolved(table);
    CHECK_FALSE(values[table.find(trackMacro(1, 0))].empty());
}

TEST_CASE("Breaking a cycle costs the cycle and not what hangs off it", "[engine][param][table]") {
    auto track = makeTrack(1);
    track.chain.fxChainElements.push_back(makeDeviceElement(makeDevice(7, 1)));

    // Two macros driving each other, and one of them also driving a device
    // parameter. The device parameter waits on the cycle without being in one:
    // once the cycle's own links are gone, macro 1 sits at its stored value and
    // the link reading it is perfectly answerable.
    track.macros[0].value = 1.0f;
    track.macros[0].links.push_back(
        MacroLink{ControlTarget::deviceMacro(ChainNodePath::trackLevel(1), 1), 1.0f, false});
    track.macros[1].value = 0.5f;
    track.macros[1].links.push_back(
        MacroLink{ControlTarget::deviceMacro(ChainNodePath::trackLevel(1), 0), 1.0f, false});
    track.macros[1].links.push_back(
        MacroLink{ControlTarget::pluginParam(ChainNodePath::topLevelDevice(1, 7), 0), 1.0f, false});

    const auto table = tableFor({track});

    const auto param = table.find(deviceParam(1, 7, 0));
    REQUIRE(param != INVALID_PARAM_ID);
    CHECK(table.linksFor(param).size() == 1);
    CHECK(resolved(table)[param].value() == approx(50.0f));

    // And the diagnostic names the parameters that are actually in the cycle.
    CHECK(mentions(table, "T1:macro0: part of a modulation cycle"));
    CHECK(mentions(table, "T1:macro1: part of a modulation cycle"));
    CHECK_FALSE(mentions(table, "T1/D7:param0: part of a modulation cycle"));
}

TEST_CASE("A link the table cannot carry is reported rather than dropped",
          "[engine][param][table]") {
    SECTION("a target this table does not resolve") {
        // The tempo is the one target left that belongs somewhere else: it is
        // the transport's, and no table of parameters carries it.
        auto track = makeTrack(1);
        track.macros[0].links.push_back(MacroLink{ControlTarget::tempo(), 1.0f, false});

        const auto table = tableFor({track});
        CHECK(mentions(table, "does not carry yet"));
    }

    SECTION("a parameter the project does not have") {
        auto track = makeTrack(1);
        track.macros[0].links.push_back(MacroLink{
            ControlTarget::pluginParam(ChainNodePath::topLevelDevice(1, 99), 0), 1.0f, false});

        const auto table = tableFor({track});
        CHECK(mentions(table, "which the project does not have"));
    }

    SECTION("a modifier parameter that is not the rate") {
        auto track = makeTrack(1);
        track.mods = createDefaultMods(1);
        track.macros[0].links.push_back(
            MacroLink{ControlTarget::modParam(ChainNodePath::trackLevel(1), 0, 3), 1.0f, false});

        const auto table = tableFor({track});
        CHECK(mentions(table, "Rate is the only parameter a modifier has"));
    }

    SECTION("the rate of a modifier the project does not have") {
        auto track = makeTrack(1);
        track.macros[0].links.push_back(
            MacroLink{ControlTarget::modParam(ChainNodePath::trackLevel(1), 4, 0), 1.0f, false});

        const auto table = tableFor({track});
        CHECK(mentions(table, "which the project does not have"));
    }
}

TEST_CASE("A modifier is a source with the model's own reading", "[engine][param][table]") {
    auto track = makeTrack(1);
    track.chain.fxChainElements.push_back(makeDeviceElement(makeDevice(7, 1)));
    track.mods = createDefaultMods(1);
    track.mods[0].value = 0.25f;
    track.mods[0].links.push_back(ModLink{
        ControlTarget::pluginParam(ChainNodePath::topLevelDevice(1, 7), 0), 1.0f, false, true});

    SECTION("running") {
        const auto table = tableFor({track});
        REQUIRE(table.modifiers.size() == 1);
        CHECK(table.modifiers.front().value == approx(0.25f));

        const auto values = resolved(table);
        CHECK(values[table.find(deviceParam(1, 7, 0))].value() == approx(25.0f));
    }

    SECTION("switched off, which is not the same as sitting at zero") {
        track.mods[0].enabled = false;

        const auto table = tableFor({track});
        CHECK(table.modifiers.front().value == approx(0.0f));
        CHECK(resolved(table)[table.find(deviceParam(1, 7, 0))].value() == approx(0.0f));
    }

    SECTION("drawn as a level, applied as its complement") {
        track.mods[0].invertOutput = true;

        const auto table = tableFor({track});
        CHECK(table.modifiers.front().value == approx(0.75f));
    }

    SECTION("a link the model keeps but does not apply") {
        track.mods[0].links[0].enabled = false;

        const auto table = tableFor({track});
        CHECK(table.linksFor(table.find(deviceParam(1, 7, 0))).empty());
        CHECK(table.diagnostics.empty());
    }
}

TEST_CASE("A macro nothing uses is not worth a slot", "[engine][param][table]") {
    auto track = makeTrack(1);
    track.chain.fxChainElements.push_back(makeDeviceElement(makeDevice(7, 1)));

    // Every scope in the model comes with macros whether or not anything uses
    // them, and a project of any size would spend most of its table on knobs
    // with nothing behind them.
    const auto bare = tableFor({track});
    CHECK(bare.find(trackMacro(1, 0)) == INVALID_PARAM_ID);

    // Driven by something rather than driving something: still a parameter,
    // because a modifier writing to it needs somewhere to write.
    track.mods = createDefaultMods(1);
    track.mods[0].links.push_back(
        ModLink{ControlTarget::deviceMacro(ChainNodePath::trackLevel(1), 0), 1.0f, false, true});

    const auto driven = tableFor({track});
    CHECK(driven.find(trackMacro(1, 0)) != INVALID_PARAM_ID);
    CHECK(driven.diagnostics.empty());
}

TEST_CASE("A macro inside a rack addresses the device inside it", "[engine][param][table]") {
    RackInfo rack;
    rack.id = 4;
    rack.macros = createDefaultMacros(1);
    rack.mods = createDefaultMods(0);

    ChainInfo chain;
    chain.id = 10;
    chain.elements.push_back(makeDeviceElement(makeDevice(90, 1)));
    rack.chains.push_back(std::move(chain));

    rack.macros[0].value = 1.0f;
    rack.macros[0].links.push_back(MacroLink{
        ControlTarget::pluginParam(ChainNodePath::chainDevice(1, 4, 10, 90), 0), 1.0f, false});

    auto track = makeTrack(1);
    track.chain.fxChainElements.push_back(makeRackElement(std::move(rack)));

    const auto table = tableFor({track});
    REQUIRE(table.diagnostics.empty());

    ParamKey key = deviceParam(1, 90, 0);
    key.rackId = 4;

    const auto param = table.find(key);
    REQUIRE(param != INVALID_PARAM_ID);
    CHECK(resolved(table)[param].value() == approx(100.0f));
}

TEST_CASE("An address the model cannot mean resolves to nothing", "[engine][param][table]") {
    CHECK_FALSE(paramKeyFor(ControlTarget::tempo()).has_value());

    // The mixer values are addresses this table carries (#2118), so they
    // resolve; whether the project allocates one is a separate question.
    const auto volume = paramKeyFor(ControlTarget::trackVolume(1));
    REQUIRE(volume.has_value());
    CHECK(volume->kind == ParamKey::Kind::TrackVolume);
    CHECK(volume->trackId == 1);

    const auto send = paramKeyFor(ControlTarget::sendLevel(1, 2));
    REQUIRE(send.has_value());
    CHECK(send->kind == ParamKey::Kind::SendLevel);
    CHECK(send->index == 2);

    // A chain owns no macros and no modifiers: they live on tracks, racks and
    // devices, and a chain is what sits between two of them.
    CHECK_FALSE(
        paramKeyFor(ControlTarget::deviceMacro(ChainNodePath::chain(1, 4, 10), 0)).has_value());

    const auto device =
        paramKeyFor(ControlTarget::pluginParam(ChainNodePath::postFxDevice(1, 7), 3));
    REQUIRE(device.has_value());
    CHECK(device->device.segment == ChainSegment::PostFx);
    CHECK(device->index == 3);
}

TEST_CASE("A table belongs to the plan it was resolved against", "[engine][param][table]") {
    auto track = makeTrack(1);
    track.chain.fxChainElements.push_back(makeDeviceElement(makeDevice(7, 1)));

    const std::vector<TrackInfo> tracks{track};
    const auto master = makeMaster();
    const auto plan = compileRenderPlan(tracks, master);
    const auto table = compileParamTable(plan, tracks, master);

    CHECK(table.planFingerprint == planFingerprint(plan));

    // Answers prepared for a different size are refused whole rather than
    // resolved partly: the two are indexed by the same ParamId.
    ResolvedParams values;
    values.prepare(table.size() + 1);
    values.beginBlock(32);

    std::vector<ModContribution> links(1);
    std::vector<magda::engine::ParamSegment> segments(
        static_cast<std::size_t>(values.segmentCapacity()));
    resolveParams(table, values, links, segments, blockAt(0.0, 32));
    CHECK(values[0].empty());
}

TEST_CASE("The table dumps as canonical text", "[engine][param][table]") {
    auto track = makeTrack(1);
    track.chain.fxChainElements.push_back(makeDeviceElement(makeDevice(7, 1)));
    track.macros[0].value = 0.5f;
    track.macros[0].links.push_back(
        MacroLink{ControlTarget::pluginParam(ChainNodePath::topLevelDevice(1, 7), 0), 0.5f, false});

    const auto text = dumpParamTable(tableFor({track}));

    CHECK(text.find("magda-param-table v1") == 0);
    CHECK(text.find("T1:macro0") != std::string::npos);
    CHECK(text.find("T1/D7:param0") != std::string::npos);
    CHECK(text.find("amount=0.500") != std::string::npos);
    CHECK(text.find("order:") != std::string::npos);

    // Twice from one model is twice the same text, which is what a golden
    // needs of it.
    CHECK(dumpParamTable(tableFor({track})) == text);
}

namespace {

/// A device that reports what its first parameter was worth when it ran, which
/// is the only way to ask whether the table reached the audio thread at all.
class RecordingDevice final : public magda::engine::EngineDevice {
  public:
    void process(magda::engine::DeviceBlock& block) override {
        sawParameters = block.params.size();
        firstValue = block.params[0].value();
    }

    int sawParameters = -1;
    float firstValue = -1.0f;
};

class RecordingFactory final : public magda::engine::RuntimeStateFactory {
  public:
    std::unique_ptr<magda::engine::EngineDevice> createDevice(
        magda::engine::DeviceKey key) override {
        auto device = std::make_unique<RecordingDevice>();
        devices[key] = device.get();
        return device;
    }

    std::map<magda::engine::DeviceKey, RecordingDevice*> devices;
};

}  // namespace

TEST_CASE("A published table reaches the device that reads it", "[engine][param][table]") {
    auto track = makeTrack(1);
    track.chain.fxChainElements.push_back(makeDeviceElement(makeDevice(7, 1)));
    track.macros[0].value = 1.0f;
    track.macros[0].links.push_back(
        MacroLink{ControlTarget::pluginParam(ChainNodePath::topLevelDevice(1, 7), 0), 0.5f, false});

    const std::vector<TrackInfo> tracks{track};
    const auto master = makeMaster();
    const auto plan =
        std::make_shared<const magda::engine::RenderPlan>(compileRenderPlan(tracks, master));

    magda::engine::PlanValues values;
    magda::engine::resolvePlanValues(*plan, tracks, master, values);
    REQUIRE(values.params != nullptr);

    RecordingFactory factory;
    magda::engine::EngineSession session(factory);

    const magda::engine::RenderContext context{44100.0, 64, 2};
    const auto result = session.publish(
        plan, context, magda::engine::collectRuntimeStateIds(tracks, master), values);
    REQUIRE(result.published);

    juce::AudioBuffer<float> output(2, 64);
    session.process(64, output);

    auto* device = factory.devices[magda::engine::DeviceKey{ChainSegment::Fx, 7}];
    REQUIRE(device != nullptr);
    CHECK(device->sawParameters == 1);

    // Base at nothing, macro at everything, depth a half: halfway up a range
    // that reads 0 to 100, resolved on the audio thread out of a table that
    // travelled with the values.
    CHECK(device->firstValue == approx(50.0f));
}

TEST_CASE("A knob dragged through values publishes reaches the device each block",
          "[engine][param][table]") {
    auto track = makeTrack(1);
    track.chain.fxChainElements.push_back(makeDeviceElement(makeDevice(7, 2)));

    std::vector<TrackInfo> tracks{track};
    const auto master = makeMaster();
    const auto plan =
        std::make_shared<const magda::engine::RenderPlan>(compileRenderPlan(tracks, master));

    const auto valuesAt = [&](float knob) {
        magda::getDevice(tracks[0].chain.fxChainElements[0]).parameters[0].currentValue = knob;
        magda::engine::PlanValues values;
        magda::engine::resolvePlanValues(*plan, tracks, master, values);
        return values;
    };

    RecordingFactory factory;
    magda::engine::EngineSession session(factory);
    const magda::engine::RenderContext context{44100.0, 64, 2};
    REQUIRE(session
                .publish(plan, context, magda::engine::collectRuntimeStateIds(tracks, master),
                         valuesAt(10.0f))
                .published);

    juce::AudioBuffer<float> output(2, 64);
    session.process(64, output);

    auto* device = factory.devices[magda::engine::DeviceKey{ChainSegment::Fx, 7}];
    REQUIRE(device != nullptr);
    REQUIRE(device->firstValue == approx(10.0f));

    // One publish a block, then several between two blocks, then the same value again.
    for (const auto knob : {20.0f, 35.0f, 35.0f, 5.0f}) {
        REQUIRE(session.publishValues(valuesAt(knob)).published);
        session.process(64, output);
        CHECK(device->firstValue == approx(knob));
    }

    for (const auto knob : {50.0f, 60.0f, 70.0f})
        REQUIRE(session.publishValues(valuesAt(knob)).published);
    session.process(64, output);
    CHECK(device->firstValue == approx(70.0f));
}

TEST_CASE("A refused table renders empty rather than stale", "[engine][param][table]") {
    auto track = makeTrack(1);
    track.chain.fxChainElements.push_back(makeDeviceElement(makeDevice(7, 1)));
    track.macros[0].value = 1.0f;
    track.macros[0].links.push_back(
        MacroLink{ControlTarget::pluginParam(ChainNodePath::topLevelDevice(1, 7), 0), 1.0f, false});

    const auto table = tableFor({track});

    ResolvedParams values;
    values.prepare(table.size());
    std::vector<ModContribution> links(
        static_cast<std::size_t>(std::max(table.maxLinksPerParam, 1)));
    std::vector<magda::engine::ParamSegment> segments(
        static_cast<std::size_t>(values.segmentCapacity()));

    resolveParams(table, values, links, segments, blockAt(0.0));
    REQUIRE_FALSE(values[0].empty());

    // A table of another shape is refused, and what the last block resolved
    // goes with it: those values belong to a parameter set this table does not
    // have, and a device reading them would be holding a frozen project.
    ParamTable other;
    other.keys.resize(table.size() + 1);
    other.specs.resize(table.size() + 1);
    other.base.resize(table.size() + 1, 0.0f);
    other.linkOffsets.assign(table.size() + 2, 0);

    resolveParams(other, values, links, segments, blockAt(0.0));
    for (int param = 0; param < values.size(); ++param)
        CHECK(values[param].empty());
}

TEST_CASE("A values publish that changes the parameter shape becomes a structural one",
          "[engine][param][table]") {
    auto track = makeTrack(1);
    track.chain.fxChainElements.push_back(makeDeviceElement(makeDevice(7, 1)));

    std::vector<TrackInfo> tracks{track};
    const auto master = makeMaster();
    const auto plan =
        std::make_shared<const magda::engine::RenderPlan>(compileRenderPlan(tracks, master));

    magda::engine::PlanValues values;
    magda::engine::resolvePlanValues(*plan, tracks, master, values);

    RecordingFactory factory;
    magda::engine::EngineSession session(factory);
    const magda::engine::RenderContext context{44100.0, 64, 2};

    REQUIRE(
        session
            .publish(plan, context, magda::engine::collectRuntimeStateIds(tracks, master), values)
            .published);

    juce::AudioBuffer<float> output(2, 64);
    session.process(64, output);

    auto* device = factory.devices[magda::engine::DeviceKey{ChainSegment::Fx, 7}];
    REQUIRE(device != nullptr);
    REQUIRE(device->firstValue == approx(0.0f));

    // Linking a macro for the first time gives it a parameter. The plan does
    // not change, so this is a values publish by every test the fingerprint can
    // make, and the table it carries does not fit the room the epoch allocated.
    tracks[0].macros[0].value = 1.0f;
    tracks[0].macros[0].links.push_back(
        MacroLink{ControlTarget::pluginParam(ChainNodePath::topLevelDevice(1, 7), 0), 1.0f, false});

    magda::engine::PlanValues linked;
    magda::engine::resolvePlanValues(*plan, tracks, master, linked);
    REQUIRE(linked.params->size() == values.params->size() + 1);

    const auto result = session.publishValues(linked);
    CHECK(result.published);
    CHECK_FALSE(result.messages.empty());

    session.process(64, output);
    CHECK(device->firstValue == approx(100.0f));
}

TEST_CASE("A table of the same size at different addresses is a structural change",
          "[engine][param][table]") {
    // The shape that a count cannot see. Two tracks, each with a device and a
    // macro; the macro that is used moves from the first track to the second.
    // The table has the same number of parameters and the same widest link
    // list, and every device window after the change has moved.
    auto first = makeTrack(1);
    first.chain.fxChainElements.push_back(makeDeviceElement(makeDevice(7, 1)));
    first.macros[0].value = 1.0f;
    first.macros[0].links.push_back(
        MacroLink{ControlTarget::pluginParam(ChainNodePath::topLevelDevice(1, 7), 0), 1.0f, false});

    auto second = makeTrack(2);
    second.chain.fxChainElements.push_back(makeDeviceElement(makeDevice(8, 1)));

    std::vector<TrackInfo> tracks{first, second};
    const auto master = makeMaster();
    const auto plan =
        std::make_shared<const magda::engine::RenderPlan>(compileRenderPlan(tracks, master));

    magda::engine::PlanValues values;
    magda::engine::resolvePlanValues(*plan, tracks, master, values);

    RecordingFactory factory;
    magda::engine::EngineSession session(factory);
    const magda::engine::RenderContext context{44100.0, 64, 2};
    REQUIRE(
        session
            .publish(plan, context, magda::engine::collectRuntimeStateIds(tracks, master), values)
            .published);

    juce::AudioBuffer<float> output(2, 64);
    session.process(64, output);

    auto* early = factory.devices[magda::engine::DeviceKey{ChainSegment::Fx, 7}];
    auto* late = factory.devices[magda::engine::DeviceKey{ChainSegment::Fx, 8}];
    REQUIRE(early != nullptr);
    REQUIRE(late != nullptr);
    CHECK(early->firstValue == approx(100.0f));
    CHECK(late->firstValue == approx(0.0f));

    tracks[0].macros[0].links.clear();
    tracks[1].macros[0].value = 1.0f;
    tracks[1].macros[0].links.push_back(
        MacroLink{ControlTarget::pluginParam(ChainNodePath::topLevelDevice(2, 8), 0), 1.0f, false});

    magda::engine::PlanValues moved;
    magda::engine::resolvePlanValues(*plan, tracks, master, moved);
    REQUIRE(moved.params->size() == values.params->size());
    REQUIRE(moved.params->maxLinksPerParam == values.params->maxLinksPerParam);
    REQUIRE(moved.params->layoutFingerprint != values.params->layoutFingerprint);

    const auto result = session.publishValues(moved);
    CHECK(result.published);
    CHECK_FALSE(result.messages.empty());

    session.process(64, output);

    // Each device reads its own parameter rather than the one that used to sit
    // at its index.
    CHECK(early->firstValue == approx(0.0f));
    CHECK(late->firstValue == approx(100.0f));
}

TEST_CASE("A lane added in a values publish goes on moving", "[engine][param][table][1898]") {
    // A lane makes its parameter one the block re-resolves, and the table says so in its own
    // order; a block resolving from the order the epoch was prepared with would hold the value
    // the lane had on the first block and never move it again.
    auto track = makeTrack(1);
    track.chain.fxChainElements.push_back(makeDeviceElement(makeDevice(7, 1)));

    std::vector<TrackInfo> tracks{track};
    const auto master = makeMaster();
    const auto plan =
        std::make_shared<const magda::engine::RenderPlan>(compileRenderPlan(tracks, master));

    magda::engine::PlanValues values;
    magda::engine::resolvePlanValues(*plan, tracks, master, values);

    RecordingFactory factory;
    magda::engine::EngineSession session(factory);
    const magda::engine::RenderContext context{44100.0, 64, 2};
    REQUIRE(
        session
            .publish(plan, context, magda::engine::collectRuntimeStateIds(tracks, master), values)
            .published);

    magda::engine::TransportSnapshot transport;
    transport.request.generation = 1;
    transport.request.playing = true;
    session.publishTransport(transport);

    juce::AudioBuffer<float> output(2, 64);
    session.process(64, output);

    AutomationPoint start;
    start.id = 1;
    start.beatPosition = 0.0;
    start.value = 0.0f;
    AutomationPoint end = start;
    end.id = 2;
    end.beatPosition = 4.0;
    end.value = 1.0f;
    AutomationLaneInfo lane;
    lane.id = 1;
    lane.target = ControlTarget::pluginParam(ChainNodePath::topLevelDevice(1, 7), 0);
    lane.type = AutomationLaneType::Absolute;
    lane.authorityState = AutomationAuthorityState::Reading;
    lane.absolutePoints = {start, end};
    const std::vector<AutomationLaneInfo> lanes{lane};

    magda::engine::PlanValues laned;
    magda::engine::resolvePlanValues(*plan, tracks, master, laned, lanes);
    REQUIRE(session.publishValues(laned).published);

    auto* device = factory.devices[magda::engine::DeviceKey{ChainSegment::Fx, 7}];
    REQUIRE(device != nullptr);
    session.process(64, output);
    const auto first = device->firstValue;
    for (int block = 0; block < 200; ++block)
        session.process(64, output);
    CHECK(device->firstValue > first);
}

TEST_CASE("A rack macro reaches the rack's chain selector", "[engine][param][table]") {
    RackInfo rack;
    rack.id = 4;
    rack.macros = createDefaultMacros(1);
    rack.mods = createDefaultMods(0);
    rack.chainSelector = 10.0f;

    ChainInfo chain;
    chain.id = 10;
    rack.chains.push_back(std::move(chain));

    rack.macros[0].value = 1.0f;
    rack.macros[0].links.push_back(
        MacroLink{ControlTarget::rackChainSelector(ChainNodePath::rack(1, 4)), 0.5f, false});

    auto track = makeTrack(1);
    track.chain.fxChainElements.push_back(makeRackElement(std::move(rack)));

    const auto table = tableFor({track});
    REQUIRE(table.diagnostics.empty());

    const auto key = paramKeyFor(ControlTarget::rackChainSelector(ChainNodePath::rack(1, 4)));
    REQUIRE(key.has_value());
    CHECK(key->kind == ParamKey::Kind::ChainSelector);
    CHECK(key->rackId == 4);

    const auto param = table.find(*key);
    REQUIRE(param != INVALID_PARAM_ID);
    // The macro sets it outright: the stored 10 is for an unlinked rack.
    CHECK(resolved(table)[param].value() == approx(63.5f));
}

TEST_CASE("A rack nothing reaches carries no chain selector", "[engine][param][table]") {
    RackInfo rack;
    rack.id = 4;
    rack.macros = createDefaultMacros(1);
    rack.mods = createDefaultMods(0);

    auto track = makeTrack(1);
    track.chain.fxChainElements.push_back(makeRackElement(std::move(rack)));

    const auto table = tableFor({track});
    const auto key = paramKeyFor(ControlTarget::rackChainSelector(ChainNodePath::rack(1, 4)));
    REQUIRE(key.has_value());
    CHECK(table.find(*key) == INVALID_PARAM_ID);
}

namespace {

/// A project with one of everything a table carries, and the lanes playing over it.
struct PatchProject {
    std::vector<TrackInfo> tracks;
    TrackInfo master = makeMaster();
    std::vector<AutomationLaneInfo> lanes;

    DeviceInfo& device(std::size_t track, std::size_t slot) {
        return magda::getDevice(tracks[track].chain.fxChainElements[slot]);
    }
};

AutomationLaneInfo rampLane(AutomationLaneId id, const ControlTarget& target) {
    AutomationPoint from;
    from.id = id * 10;
    from.beatPosition = 0.0;
    from.value = 0.2;
    auto to = from;
    to.id = id * 10 + 1;
    to.beatPosition = 4.0;
    to.value = 0.8;

    AutomationLaneInfo lane;
    lane.id = id;
    lane.target = target;
    lane.type = AutomationLaneType::Absolute;
    lane.authorityState = AutomationAuthorityState::Reading;
    lane.absolutePoints = {from, to};
    return lane;
}

PatchProject patchProject() {
    PatchProject project;
    const auto seven = ChainNodePath::topLevelDevice(1, 7);

    auto first = makeTrack(1);
    first.chain.fxChainElements.push_back(makeDeviceElement(makeDevice(7, 4)));
    first.chain.fxChainElements.push_back(makeDeviceElement(makeDevice(8, 2)));
    first.mods = createDefaultMods(2);
    first.macros[0].links.push_back(MacroLink{ControlTarget::pluginParam(seven, 0), 0.5f, false});
    first.macros[1].links.push_back(
        MacroLink{ControlTarget::modParam(ChainNodePath::trackLevel(1), 0, 0), 0.25f, false});
    first.mods[0].links.push_back(ModLink{ControlTarget::pluginParam(seven, 1), 1.0f, false, true});
    first.mods[1].links.push_back(ModLink{ControlTarget::pluginParam(seven, 1), 0.5f, true, true});

    auto second = makeTrack(2);
    second.chain.fxChainElements.push_back(makeDeviceElement(makeDevice(9, 3)));

    project.tracks.push_back(std::move(first));
    project.tracks.push_back(std::move(second));
    project.lanes = {
        rampLane(1, ControlTarget::pluginParam(ChainNodePath::topLevelDevice(1, 8), 0)),
        rampLane(2, ControlTarget::trackVolume(2)),
    };
    return project;
}

/// Every field of a table but its serial, which no two tables share.
void checkSameTable(const ParamTable& got, const ParamTable& want) {
    using magda::engine::ParamLink;
    using magda::engine::ParamModifier;

    CHECK(got.planFingerprint == want.planFingerprint);
    CHECK((got.keys == want.keys));
    CHECK((got.specs == want.specs));
    CHECK(got.base == want.base);
    CHECK(got.slots == want.slots);
    CHECK(got.driven == want.driven);
    CHECK(got.linkOffsets == want.linkOffsets);
    CHECK(std::ranges::equal(got.links, want.links, [](const ParamLink& a, const ParamLink& b) {
        return a.source == b.source && a.amount == b.amount && a.bipolar == b.bipolar;
    }));
    CHECK(std::ranges::equal(
        got.modifiers, want.modifiers, [](const ParamModifier& a, const ParamModifier& b) {
            return a.key == b.key && a.value == b.value && a.kind == b.kind &&
                   a.enabled == b.enabled && a.source == b.source && a.tap == b.tap &&
                   a.rate == b.rate && a.lfo.wave == b.lfo.wave && a.lfo.trigger == b.lfo.trigger &&
                   a.lfo.phaseOffset == b.lfo.phaseOffset && a.lfo.startGated == b.lfo.startGated &&
                   a.adsr.attackMs == b.adsr.attackMs && a.adsr.trigger == b.adsr.trigger &&
                   a.random.shape == b.random.shape && a.random.trigger == b.random.trigger &&
                   a.follower.attackMs == b.follower.attackMs;
        }));
    CHECK(got.modCurveOffsets == want.modCurveOffsets);
    CHECK(std::ranges::equal(got.modCurvePoints, want.modCurvePoints,
                             [](const CurvePointData& a, const CurvePointData& b) {
                                 return a.phase == b.phase && a.value == b.value &&
                                        a.tension == b.tension && a.curveType == b.curveType;
                             }));
    CHECK(got.curveOffsets == want.curveOffsets);
    CHECK(std::ranges::equal(got.curvePoints, want.curvePoints,
                             [](const AutomationPoint& a, const AutomationPoint& b) {
                                 return a.id == b.id && a.beatPosition == b.beatPosition &&
                                        a.value == b.value && a.curveType == b.curveType &&
                                        a.tension == b.tension;
                             }));
    CHECK((got.order == want.order));
    CHECK((got.movingOrder == want.movingOrder));
    CHECK((got.sideOrder == want.sideOrder));
    CHECK((got.sideMovingOrder == want.sideMovingOrder));
    CHECK(got.paramSide == want.paramSide);
    CHECK(got.modifierSide == want.modifierSide);
    CHECK(got.opSide == want.opSide);
    CHECK(got.sidesAgree == want.sidesAgree);
    CHECK(got.maxLinksPerParam == want.maxLinksPerParam);
    CHECK(got.layoutFingerprint == want.layoutFingerprint);
    CHECK(got.modifierFingerprint == want.modifierFingerprint);
    CHECK(got.diagnostics == want.diagnostics);
    CHECK((got.byKey == want.byKey));

    REQUIRE(got.deviceWindows.size() == want.deviceWindows.size());
    for (const auto& [device, window] : want.deviceWindows) {
        CHECK(got.windowFor(device).first == window.first);
        CHECK(got.windowFor(device).count == window.count);
    }

    CHECK(dumpParamTable(got) == dumpParamTable(want));
}

struct PatchEdit {
    const char* what;

    /// Whether the last table's order and sides still stand after it.
    bool patches;

    std::function<void(PatchProject&)> apply;
};

}  // namespace

TEST_CASE("A table made from the last one is the table a whole compile gives",
          "[engine][param][table][patch]") {
    const auto seven = ChainNodePath::topLevelDevice(1, 7);
    const auto nine = ChainNodePath::topLevelDevice(2, 9);
    const auto trackMacros = ChainNodePath::trackLevel(1);

    const std::vector<PatchEdit> edits{
        {"nothing", true, [](PatchProject&) {}},
        {"a knob nothing drives", true,
         [](PatchProject& p) { p.device(1, 0).parameters[2].currentValue = 40.0f; }},
        {"a knob a macro drives", true,
         [](PatchProject& p) { p.device(0, 0).parameters[0].currentValue = 55.0f; }},
        {"a knob under a lane", true,
         [](PatchProject& p) { p.device(0, 1).parameters[0].currentValue = 70.0f; }},
        {"every knob at once", true,
         [](PatchProject& p) {
             for (std::size_t track = 0; track < p.tracks.size(); ++track)
                 for (auto& element : p.tracks[track].chain.fxChainElements)
                     for (auto& info : magda::getDevice(element).parameters)
                         info.currentValue += 12.5f;
         }},
        {"a macro", true, [](PatchProject& p) { p.tracks[0].macros[0].value = 0.9f; }},
        {"a macro nothing uses", true, [](PatchProject& p) { p.tracks[1].macros[0].value = 0.9f; }},
        {"a fader and a pan under a lane", true,
         [](PatchProject& p) {
             p.tracks[1].volume = 0.25f;
             p.tracks[1].pan = -0.5f;
         }},
        {"a fader nothing drives", true, [](PatchProject& p) { p.tracks[0].volume = 0.25f; }},
        {"a modifier's output and gate, moved with nothing said", true,
         [](PatchProject& p) {
             p.tracks[0].mods[0].value = 0.125f;
             p.tracks[0].mods[0].running = true;
         }},
        {"a modifier's rate and settings", true,
         [](PatchProject& p) {
             p.tracks[0].mods[0].rate = 3.0f;
             p.tracks[0].mods[0].phaseOffset = 0.25f;
             p.tracks[0].mods[1].waveform = LFOWaveform::Square;
         }},
        {"a modifier's drawn cycle", true,
         [](PatchProject& p) {
             p.tracks[0].mods[1].waveform = LFOWaveform::Custom;
             p.tracks[0].mods[1].curvePoints = {CurvePointData{0.0f, 0.0f},
                                                CurvePointData{0.5f, 1.0f}};
         }},
        {"a point on a lane", true,
         [](PatchProject& p) { p.lanes[0].absolutePoints[1].value = 0.4; }},
        {"a point added to a lane", true,
         [](PatchProject& p) {
             auto point = p.lanes[0].absolutePoints[1];
             point.id = 99;
             point.beatPosition = 8.0;
             p.lanes[0].absolutePoints.push_back(point);
         }},

        {"a link's amount", false,
         [](PatchProject& p) { p.tracks[0].macros[0].links[0].amount = 0.75f; }},
        {"a link's polarity", false,
         [](PatchProject& p) { p.tracks[0].mods[0].links[0].bipolar = true; }},
        {"a link switched off", false,
         [](PatchProject& p) { p.tracks[0].mods[1].links[0].enabled = false; }},
        {"a link moved to another parameter", false,
         [seven](PatchProject& p) {
             p.tracks[0].macros[0].links[0].target = ControlTarget::pluginParam(seven, 3);
         }},
        {"a link added", false,
         [nine](PatchProject& p) {
             p.tracks[0].mods[0].links.push_back(
                 ModLink{ControlTarget::pluginParam(nine, 0), 1.0f, false, true});
         }},
        {"a link removed", false, [](PatchProject& p) { p.tracks[0].mods[1].links.clear(); }},
        {"a macro linked for the first time", false,
         [nine](PatchProject& p) {
             p.tracks[1].macros[0].links.push_back(
                 MacroLink{ControlTarget::pluginParam(nine, 1), 1.0f, false});
         }},
        {"a modulation cycle", false,
         [trackMacros](PatchProject& p) {
             p.tracks[0].macros[0].links.push_back(
                 MacroLink{ControlTarget::deviceMacro(trackMacros, 1), 1.0f, false});
             p.tracks[0].macros[1].links.push_back(
                 MacroLink{ControlTarget::deviceMacro(trackMacros, 0), 1.0f, false});
         }},
        {"a modifier switched off", false,
         [](PatchProject& p) { p.tracks[0].mods[0].enabled = false; }},
        {"a modifier of another kind", false,
         [](PatchProject& p) { p.tracks[0].mods[1].type = ModType::Random; }},
        {"a modifier added", false,
         [](PatchProject& p) { p.tracks[1].mods = createDefaultMods(1); }},
        {"a modifier removed", false, [](PatchProject& p) { p.tracks[0].mods.pop_back(); }},
        {"a lane drawn on a knob nothing drove", false,
         [nine](PatchProject& p) {
             p.lanes.push_back(rampLane(3, ControlTarget::pluginParam(nine, 1)));
         }},
        {"a lane drawn on a fader the table did not carry", false,
         [](PatchProject& p) { p.lanes.push_back(rampLane(3, ControlTarget::trackVolume(1))); }},
        {"a lane removed", false, [](PatchProject& p) { p.lanes.erase(p.lanes.begin()); }},
        {"a lane with a hand on it", false,
         [](PatchProject& p) { p.lanes[0].authorityState = AutomationAuthorityState::Touching; }},
        {"a device added", false,
         [](PatchProject& p) {
             p.tracks[1].chain.fxChainElements.push_back(makeDeviceElement(makeDevice(10, 2)));
         }},
        {"a device removed", false,
         [](PatchProject& p) { p.tracks[0].chain.fxChainElements.pop_back(); }},
        {"a parameter added to a device", false,
         [](PatchProject& p) {
             ParameterInfo info(3, "P3", "%", 0.0f, 100.0f, 0.0f);
             p.device(1, 0).parameters.push_back(info);
         }},
        {"a parameter taken from a device", false,
         [](PatchProject& p) { p.device(1, 0).parameters.pop_back(); }},
    };

    for (const auto& edit : edits) {
        INFO("the edit: " << edit.what);

        auto project = patchProject();
        const auto planBefore = compileRenderPlan(project.tracks, project.master);
        magda::engine::PlanValues before;
        magda::engine::resolvePlanValues(planBefore, project.tracks, project.master, before,
                                         project.lanes);
        REQUIRE(before.params != nullptr);

        edit.apply(project);
        const auto plan = compileRenderPlan(project.tracks, project.master);

        magda::engine::PlanValues whole;
        magda::engine::resolvePlanValues(plan, project.tracks, project.master, whole,
                                         project.lanes);
        REQUIRE(whole.params != nullptr);

        // Asked directly, so the test knows which of the two roads the publish below took.
        const auto patched =
            patchParamTable(*before.params, project.tracks, project.master, project.lanes);
        CHECK(patched.has_value() == edit.patches);
        if (patched.has_value()) {
            REQUIRE(planFingerprint(plan) == planFingerprint(planBefore));
            CHECK(patched->serial != 0);
            CHECK(patched->serial != before.params->serial);
            checkSameTable(*patched, *whole.params);
        }

        magda::engine::PlanValues again;
        magda::engine::resolvePlanValues(plan, project.tracks, project.master, again,
                                         project.lanes, {}, before.params.get());
        REQUIRE(again.params != nullptr);
        CHECK(again.params->serial != before.params->serial);
        checkSameTable(*again.params, *whole.params);
        CHECK(std::ranges::equal(again.ops, whole.ops, {}, &magda::engine::OpValue::required,
                                 &magda::engine::OpValue::required));
    }
}

TEST_CASE("A table is only made from one a compile made", "[engine][param][table][patch]") {
    auto project = patchProject();
    const auto plan = compileRenderPlan(project.tracks, project.master);
    auto table = compileParamTable(plan, project.tracks, project.master, project.lanes);
    REQUIRE(patchParamTable(table, project.tracks, project.master, project.lanes).has_value());

    SECTION("a hand-built one has no serial") {
        table.serial = 0;
        CHECK_FALSE(
            patchParamTable(table, project.tracks, project.master, project.lanes).has_value());
    }

    SECTION("one with no sides for this plan is compiled, and gets them") {
        // compileParamTable alone assigns none, which is what resolvePlanValues looks for.
        REQUIRE(table.opSide.empty());

        magda::engine::PlanValues whole;
        magda::engine::resolvePlanValues(plan, project.tracks, project.master, whole,
                                         project.lanes);
        magda::engine::PlanValues again;
        magda::engine::resolvePlanValues(plan, project.tracks, project.master, again,
                                         project.lanes, {}, &table);
        REQUIRE(again.params != nullptr);
        CHECK(again.params->opSide.size() == plan.ops.size());
        checkSameTable(*again.params, *whole.params);
    }

    SECTION("one made for another plan is compiled: its sides are that plan's") {
        magda::engine::PlanValues whole;
        magda::engine::resolvePlanValues(plan, project.tracks, project.master, whole,
                                         project.lanes);
        auto other = *whole.params;
        other.planFingerprint ^= 1;

        // The table alone cannot tell, which is why the plan is the caller's to answer for.
        const auto patched =
            patchParamTable(other, project.tracks, project.master, project.lanes);
        REQUIRE(patched.has_value());
        CHECK(patched->planFingerprint == other.planFingerprint);

        magda::engine::PlanValues again;
        magda::engine::resolvePlanValues(plan, project.tracks, project.master, again,
                                         project.lanes, {}, &other);
        REQUIRE(again.params != nullptr);
        checkSameTable(*again.params, *whole.params);
    }

    SECTION("one a cycle was cut from is compiled every time") {
        const auto trackMacros = ChainNodePath::trackLevel(1);
        project.tracks[0].macros[0].links.push_back(
            MacroLink{ControlTarget::deviceMacro(trackMacros, 1), 1.0f, false});
        project.tracks[0].macros[1].links.push_back(
            MacroLink{ControlTarget::deviceMacro(trackMacros, 0), 1.0f, false});

        const auto cut = compileParamTable(plan, project.tracks, project.master, project.lanes);
        REQUIRE(mentions(cut, "cycle"));
        CHECK_FALSE(
            patchParamTable(cut, project.tracks, project.master, project.lanes).has_value());
    }

    SECTION("a chain of them stays the table a compile gives") {
        magda::engine::PlanValues values;
        magda::engine::resolvePlanValues(plan, project.tracks, project.master, values,
                                         project.lanes);
        auto held = values.params;

        for (int turn = 1; turn <= 4; ++turn) {
            project.device(0, 0).parameters[1].currentValue = 10.0f * static_cast<float>(turn);
            project.tracks[0].macros[0].value = 0.2f * static_cast<float>(turn);

            auto next = patchParamTable(*held, project.tracks, project.master, project.lanes);
            REQUIRE(next.has_value());

            magda::engine::PlanValues whole;
            magda::engine::resolvePlanValues(plan, project.tracks, project.master, whole,
                                             project.lanes);
            checkSameTable(*next, *whole.params);
            held = std::make_shared<const ParamTable>(std::move(*next));
        }
    }
}

// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "param/ParamTable.hpp"

#include <algorithm>

namespace magda::engine {

namespace {

/// FNV-1a, as the plan's fingerprint is: it has to separate layouts that
/// differ, and it runs off the audio thread once per compile.
class Fingerprint {
  public:
    void mix(std::uint64_t value) {
        for (int byte = 0; byte < 8; ++byte) {
            hash_ ^= (value >> (byte * 8)) & 0xff;
            hash_ *= 1099511628211ULL;
        }
    }

    void mix(const ParamKey& key) {
        mix(static_cast<std::uint64_t>(key.kind));
        mix(static_cast<std::uint64_t>(key.scope));
        mix(static_cast<std::uint64_t>(key.trackId));
        mix(static_cast<std::uint64_t>(key.rackId));
        mix(static_cast<std::uint64_t>(key.device.segment));
        mix(static_cast<std::uint64_t>(key.device.deviceId));
        mix(static_cast<std::uint64_t>(key.modId));
        mix(static_cast<std::uint64_t>(key.index));
    }

    std::uint64_t value() const {
        return hash_;
    }

  private:
    std::uint64_t hash_ = 14695981039346656037ULL;
};

}  // namespace

std::uint64_t paramLayoutFingerprint(const std::vector<ParamKey>& keys) {
    Fingerprint hash;
    hash.mix(keys.size());

    for (const auto& key : keys)
        hash.mix(key);

    return hash.value();
}

std::uint64_t paramModifierFingerprint(const std::vector<ParamModifier>& modifiers) {
    Fingerprint hash;
    hash.mix(modifiers.size());

    for (const auto& modifier : modifiers) {
        hash.mix(modifier.key);

        // The kind as well as the address, because the model changes one
        // without moving the other: switching a modifier from an LFO to a
        // random is an edit in place, and it would otherwise travel as a
        // values publish that the runtime is never re-prepared for. The engine
        // behind an address is structural even when the address is not.
        hash.mix(static_cast<std::uint64_t>(modifier.kind));

        // And the track it listens to: the executor caches who is on the far end of each
        // modulation tap at prepare, so a new source has to re-prepare it too.
        hash.mix(static_cast<std::uint64_t>(modifier.source));
    }

    return hash.value();
}

std::optional<std::span<const ParamId>> ParamTableDelta::owedSince(std::uint64_t resolved,
                                                                   std::uint64_t table) const {
    if (resolved == 0 || table != serial)
        return std::nullopt;

    for (const auto& entry : from)
        if (entry.serial == resolved && entry.first >= 0 &&
            static_cast<std::size_t>(entry.first) <= changed.size())
            return std::span<const ParamId>{changed}.subspan(static_cast<std::size_t>(entry.first));

    return std::nullopt;
}

std::shared_ptr<const ParamTableDelta> extendParamTableDelta(
    const ParamTable& previous, std::shared_ptr<const ParamTableDelta> carried,
    const ParamTable& next) {
    // The same table again owes what it owed.
    if (previous.serial == next.serial)
        return carried != nullptr && carried->serial == next.serial ? carried : nullptr;

    // The same parameter at every index, on the same side, or the kept values are another
    // table's. A hand-built table has no serial and resolves whole.
    const auto count = static_cast<std::size_t>(next.size());
    if (previous.serial == 0 || next.serial == 0 ||
        previous.layoutFingerprint != next.layoutFingerprint ||
        static_cast<std::size_t>(previous.size()) != count || previous.paramSide != next.paramSide)
        return nullptr;

    for (const auto* table : {&previous, &next})
        if (table->base.size() != count || table->specs.size() != count ||
            table->driven.size() != count)
            return nullptr;

    auto delta = std::make_shared<ParamTableDelta>();
    delta->serial = next.serial;

    if (carried != nullptr && carried->serial == previous.serial) {
        // The oldest go first, so the walk a block does over them stays short.
        const auto drop = carried->from.size() >= ParamTableDelta::kMaxFrom
                              ? carried->from.size() + 1 - ParamTableDelta::kMaxFrom
                              : std::size_t{0};
        const auto skip = drop < carried->from.size() ? carried->from[drop].first
                                                      : static_cast<int>(carried->changed.size());
        for (auto i = drop; i < carried->from.size(); ++i)
            delta->from.push_back({carried->from[i].serial, carried->from[i].first - skip});
        delta->changed.assign(carried->changed.begin() + skip, carried->changed.end());
    }

    delta->from.push_back({previous.serial, static_cast<int>(delta->changed.size())});

    // A driven parameter is resolved every block anyway. An undriven one resolves to its stored
    // value through its scale, so it is owed when either moved or when it used to be driven.
    for (std::size_t i = 0; i < count; ++i)
        if (next.driven[i] == 0 && (previous.driven[i] != 0 || previous.base[i] != next.base[i] ||
                                    !(previous.specs[i] == next.specs[i])))
            delta->changed.push_back(static_cast<ParamId>(i));

    // Past the table's own size the full walk is the cheaper one, so only the newest is kept.
    if (delta->changed.size() > count) {
        const auto first = delta->from.back().first;
        delta->changed.erase(delta->changed.begin(), delta->changed.begin() + first);
        delta->from.assign(1, {previous.serial, 0});
    }

    return delta;
}

std::span<const ParamLink> ParamTable::linksFor(ParamId param) const {
    if (param < 0 || param + 1 >= static_cast<ParamId>(linkOffsets.size()))
        return {};

    const auto first = static_cast<std::size_t>(linkOffsets[static_cast<std::size_t>(param)]);
    const auto last = static_cast<std::size_t>(linkOffsets[static_cast<std::size_t>(param) + 1]);
    if (last <= first || last > links.size())
        return {};

    return std::span<const ParamLink>{links}.subspan(first, last - first);
}

std::span<const magda::AutomationPoint> ParamTable::curveFor(ParamId param) const {
    if (param < 0 || param + 1 >= static_cast<ParamId>(curveOffsets.size()))
        return {};

    const auto first = static_cast<std::size_t>(curveOffsets[static_cast<std::size_t>(param)]);
    const auto last = static_cast<std::size_t>(curveOffsets[static_cast<std::size_t>(param) + 1]);
    if (last <= first || last > curvePoints.size())
        return {};

    return std::span<const magda::AutomationPoint>{curvePoints}.subspan(first, last - first);
}

std::span<const int> ParamTable::slotsIn(const DeviceWindow& window) const {
    if (window.count <= 0 || window.first < 0 ||
        window.first + window.count > static_cast<ParamId>(slots.size()))
        return {};

    return std::span<const int>{slots}.subspan(static_cast<std::size_t>(window.first),
                                               static_cast<std::size_t>(window.count));
}

std::span<const std::uint8_t> ParamTable::drivenIn(const DeviceWindow& window) const {
    if (window.count <= 0 || window.first < 0 ||
        window.first + window.count > static_cast<ParamId>(driven.size()))
        return {};

    return std::span<const std::uint8_t>{driven}.subspan(static_cast<std::size_t>(window.first),
                                                         static_cast<std::size_t>(window.count));
}

ParamId ParamTable::deviceParam(const DeviceKey& device, int slot) const {
    const auto window = windowFor(device);
    const auto carried = slotsIn(window);

    const auto found = std::ranges::lower_bound(carried, slot);
    if (found == carried.end() || *found != slot)
        return INVALID_PARAM_ID;

    return window.first + static_cast<ParamId>(std::distance(carried.begin(), found));
}

std::span<const magda::CurvePointData> ParamTable::modCurveFor(int modifier) const {
    if (modifier < 0 || modifier + 1 >= static_cast<int>(modCurveOffsets.size()))
        return {};

    const auto first =
        static_cast<std::size_t>(modCurveOffsets[static_cast<std::size_t>(modifier)]);
    const auto last =
        static_cast<std::size_t>(modCurveOffsets[static_cast<std::size_t>(modifier) + 1]);
    if (last <= first || last > modCurvePoints.size())
        return {};

    return std::span<const magda::CurvePointData>{modCurvePoints}.subspan(first, last - first);
}

}  // namespace magda::engine

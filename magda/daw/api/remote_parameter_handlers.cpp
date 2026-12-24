// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cmath>
#include <deque>
#include <optional>
#include <vector>

#include "device_api.hpp"
#include "magda_api.hpp"
#include "remote_handlers.hpp"

namespace magda::remote::handlers {

namespace {

struct ParameterWrite {
    ChainNodePath path;
    int index = -1;
    float value = 0.0f;
    bool guarded = false;
};

/// Each device's list, built once per pass over a request: a live list asks the plugin
/// about every slot, which a batch of writes to one Kontakt otherwise repeats per write.
class ParameterLists {
  public:
    const std::vector<DeviceParameterDto>& of(const DeviceInfo& device, const ChainNodePath& path,
                                              bool live) {
        for (const auto& entry : entries_)
            if (entry.path == path && entry.live == live)
                return entry.parameters;
        entries_.push_back({path, live, makeDeviceParameterDtos(device, path, false, live)});
        return entries_.back().parameters;
    }

  private:
    struct Entry {
        ChainNodePath path;
        bool live = false;
        std::vector<DeviceParameterDto> parameters;
    };
    std::deque<Entry> entries_;
};

/// One write checked by devices.setParameter's rules; a refusal's message starts with @p where.
std::optional<ParameterWrite> resolveParameterWrite(MagdaApi& api, const juce::var& write,
                                                    const juce::String& where,
                                                    ParameterLists& lists,
                                                    HandlerResult& failure) {
    const auto refuse = [&](ErrorCode code, const juce::String& message) {
        failure = HandlerResult::fail(code, where + message);
        return std::optional<ParameterWrite>{};
    };
    const auto path = toChainNodePath(devicePathFromJson(write["devicePath"]));
    if (!path)
        return refuse(ErrorCode::ValidationFailed, "devicePath does not resolve");
    const auto* device = api.devices().getDevice(*path);
    if (device == nullptr)
        return refuse(ErrorCode::NotFound, "no device at devicePath");

    const auto parameterIndex = static_cast<int>(write["parameterIndex"]);
    // A slot can acquire a different meaning when an instrument finishes loading.
    // A guarded write must never trust a saved document in place of a live plugin.
    const bool guarded = write.hasProperty("expectedName");
    const auto& parameters = lists.of(*device, *path, guarded);
    if (guarded && parameters.empty())
        return refuse(ErrorCode::Conflict, "no live parameters available");
    const auto named = std::ranges::find(parameters, parameterIndex, &DeviceParameterDto::index);
    if (named == parameters.end())
        return refuse(ErrorCode::NotFound,
                      "parameter " + juce::String(parameterIndex) + " not found");

    if (guarded && named->name != write["expectedName"].toString())
        return refuse(ErrorCode::Conflict, "parameter name changed, list live parameters again");

    // DeviceApi::setDeviceParameter enforces the user's per-parameter opt-in
    // for every facade consumer; this pre-check only exists to classify the
    // refusal as PermissionDenied with a useful message, which the facade's
    // bare bool cannot convey (#2296).
    if (!named->aiAgentEnabled)
        return refuse(ErrorCode::PermissionDenied,
                      "parameter " + juce::String(parameterIndex) +
                          " is not enabled for AI agent control; enable it under "
                          "Configure Parameters");

    // Reject rather than clamp, for the same reason the facade does: a clamped
    // write reports success while setting a value the caller did not ask for.
    const auto value = static_cast<double>(write["value"]);
    if (!std::isfinite(value) || value < named->minValue || value > named->maxValue)
        return refuse(ErrorCode::ValidationFailed,
                      "value " + juce::String(value) + " is outside [" +
                          juce::String(named->minValue) + ", " + juce::String(named->maxValue) +
                          "] " + named->unit);
    return ParameterWrite{*path, parameterIndex, static_cast<float>(value), guarded};
}

/// Guarded writes echo the live projection. Delivery can still be pending at this point.
std::optional<juce::var> writtenParameter(MagdaApi& api, const ParameterWrite& write,
                                          ParameterLists& lists) {
    if (const auto* updated = api.devices().getDevice(write.path))
        for (const auto& parameter : lists.of(*updated, write.path, write.guarded))
            if (parameter.index == write.index)
                return toJson(parameter);
    return std::nullopt;
}

}  // namespace

HandlerResult devicesSetParameter(MagdaApi& api, const juce::var& input, const RequestContext&) {
    HandlerResult failure = HandlerResult::fail(ErrorCode::InternalError, "unreachable");
    ParameterLists checked;
    const auto write = resolveParameterWrite(api, input, {}, checked, failure);
    if (!write)
        return failure;
    if (!api.devices().setDeviceParameter(write->path, write->index, write->value))
        return HandlerResult::fail(ErrorCode::Conflict, "parameter write was rejected");
    ParameterLists written;
    if (auto parameter = writtenParameter(api, *write, written))
        return HandlerResult::ok(std::move(*parameter));
    return HandlerResult::fail(ErrorCode::InternalError, "parameter vanished after write");
}

HandlerResult devicesSetParameters(MagdaApi& api, const juce::var& input, const RequestContext&) {
    HandlerResult failure = HandlerResult::fail(ErrorCode::InternalError, "unreachable");
    std::vector<ParameterWrite> writes;
    ParameterLists checked;
    const auto& items = *input["writes"].getArray();
    for (int i = 0; i < items.size(); ++i) {
        auto write = resolveParameterWrite(api, items.getReference(i),
                                           "writes[" + juce::String(i) + "]: ", checked, failure);
        if (!write)
            return failure;
        writes.push_back(*write);
    }

    // Validation is all-or-none. A runtime refusal cannot undo earlier queued edits.
    for (size_t i = 0; i < writes.size(); ++i) {
        const auto& write = writes[i];
        if (!api.devices().setDeviceParameter(write.path, write.index, write.value))
            return HandlerResult::fail(ErrorCode::Conflict,
                                       "writes[" + juce::String(static_cast<int>(i)) +
                                           "] rejected after " + juce::String(static_cast<int>(i)) +
                                           " accepted edits, re-read before retrying");
    }
    std::vector<juce::var> results;
    ParameterLists afterWrites;
    for (const auto& write : writes) {
        auto parameter = writtenParameter(api, write, afterWrites);
        if (!parameter)
            return HandlerResult::fail(ErrorCode::InternalError, "parameter vanished after write");
        results.push_back(std::move(*parameter));
    }
    juce::Array<juce::var> written;
    for (auto& result : results)
        written.add(std::move(result));
    return HandlerResult::ok(juce::var(written));
}

}  // namespace magda::remote::handlers

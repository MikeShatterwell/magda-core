// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../api/remote_service.hpp"
#include "../../core/UndoManager.hpp"
#include "RuinSettings.hpp"

// One gesture made of several edits. They undo together, and a failed one takes back the rest.
namespace magda::ruin_steps {
/// `{"$ref":"N.field"}` stands for a value that step N answered.
inline juce::var resolve(const juce::var& value, const juce::Array<juce::var>& results,
                         juce::String& missing) {
    if (const auto* items = value.getArray()) {
        juce::Array<juce::var> copy;
        for (const auto& item : *items)
            copy.add(resolve(item, results, missing));
        return copy;
    }
    const auto* object = value.getDynamicObject();
    if (!object)
        return value;
    if (object->getProperties().size() == 1 && object->hasProperty("$ref")) {
        const auto text = object->getProperty("$ref").toString();
        const auto step = text.upToFirstOccurrenceOf(".", false, false);
        juce::var found;
        if (step.isNotEmpty() && step.containsOnly("0123456789") &&
            step.getIntValue() < results.size())
            found = results[step.getIntValue()][juce::Identifier(
                text.fromFirstOccurrenceOf(".", false, false))];
        if (found.isVoid())
            missing = text;
        return found;
    }
    auto copy = ruin_settings::object();
    for (const auto& property : object->getProperties())
        ruin_settings::put(copy, property.name, resolve(property.value, results, missing));
    return copy;
}
/// The error, or nothing. `results` holds what each step answered.
inline juce::String run(remote::RemoteApiService& service, const juce::var& args,
                        remote::RequestContext context, juce::Array<juce::var>& results) {
    const auto* steps = args["steps"].getArray();
    if (!steps || steps->isEmpty() || steps->size() > 256)
        return "Nothing to do.";
    const auto name = args["name"].toString();
    auto& undo = UndoManager::getInstance();
    const CompoundOperationScope scope(name.isEmpty() ? juce::String("Edit") : name);
    for (const auto& step : *steps) {
        juce::String error;
        const auto params = resolve(step["params"], results, error);
        if (error.isEmpty()) {
            const auto response = service.dispatchSync(step["method"].toString(), params, context);
            if (response.ok) {
                results.add(response.result);
                context.expectedRevision = service.currentRevision();
                continue;
            }
            error = response.error.message;
        } else {
            error = "Step has no value for " + error;
        }
        undo.rollbackCompoundOperation();
        return error;
    }
    return {};
}
}  // namespace magda::ruin_steps

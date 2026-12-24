// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "SettingsSection.hpp"

#include "core/Config.hpp"

namespace magda {

namespace {
// var::operator== compares objects by pointer, so two toVar() trees never match.
bool sameValue(const juce::var& a, const juce::var& b) {
    if (a.isArray() && b.isArray()) {
        if (a.size() != b.size())
            return false;
        for (int i = 0; i < a.size(); ++i)
            if (!sameValue(a[i], b[i]))
                return false;
        return true;
    }
    return SettingsSection::countDifferences(a, b) == 0;
}

bool isObject(const juce::var& value) {
    return value.getDynamicObject() != nullptr;
}

// True when a value held directly by this object, not by a nested one, was edited.
bool ownValueEdited(const juce::var& base, const juce::var& edited) {
    const auto differs = [&](const juce::Identifier& name) {
        return !isObject(base[name]) && !isObject(edited[name]) &&
               SettingsSection::countDifferences(base[name], edited[name]) > 0;
    };
    for (const auto* object : {base.getDynamicObject(), edited.getDynamicObject()})
        if (object != nullptr)
            for (const auto& property : object->getProperties())
                if (differs(property.name))
                    return true;
    return false;
}

juce::var keepUneditedIn(const juce::var& after, const juce::var& before, const juce::var& base,
                         const juce::var& edited, bool grouped) {
    auto* objAfter = after.getDynamicObject();
    auto* objBefore = before.getDynamicObject();
    if (objAfter == nullptr || objBefore == nullptr)
        return SettingsSection::countDifferences(base, edited) == 0 ? before : after;

    // Below the root an object's own values belong together (a route and its thread, a
    // provider and its model), so an edit to one keeps them all as written.
    const bool keepOwn = grouped && ownValueEdited(base, edited);
    const auto wasEdited = [&](const juce::Identifier& name) {
        return keepOwn || SettingsSection::countDifferences(base[name], edited[name]) > 0;
    };

    // A new object each level: toVar() trees share nested objects with the Config they came from.
    juce::DynamicObject::Ptr out(new juce::DynamicObject());
    for (const auto& property : objAfter->getProperties()) {
        const auto& name = property.name;
        const auto& old = objBefore->getProperty(name);
        if (isObject(property.value) && isObject(old))
            out->setProperty(name,
                             keepUneditedIn(property.value, old, base[name], edited[name], true));
        else if (wasEdited(name))
            out->setProperty(name, property.value);
        else if (objBefore->hasProperty(name))
            out->setProperty(name, old);
    }
    for (const auto& property : objBefore->getProperties())
        if (!objAfter->hasProperty(property.name) && !wasEdited(property.name))
            out->setProperty(property.name, property.value);
    return juce::var(out.get());
}
}  // namespace

SettingsSection::SettingsSection(SettingsSectionId id) : id_(id) {}

SettingsSection::~SettingsSection() = default;

void SettingsSection::captureBaseline() {
    if (appliesImmediately())
        return;
    snapshot_ = Config::getInstance().clone();
    auto written = snapshot_->clone();
    writeTo(*written);
    baseline_ = written->toVar();
}

int SettingsSection::countChanges() {
    if (snapshot_ == nullptr)
        return 0;
    auto written = snapshot_->clone();
    writeTo(*written);
    return countDifferences(baseline_, written->toVar());
}

void SettingsSection::writeEditsTo(Config& config) {
    if (snapshot_ == nullptr) {
        writeTo(config);
        return;
    }
    auto written = snapshot_->clone();
    writeTo(*written);
    const auto before = config.toVar();
    writeTo(config);
    const auto after = config.toVar();
    const auto kept = keepUnedited(after, before, baseline_, written->toVar());
    if (countDifferences(after, kept) > 0)
        config.fromVar(kept);
}

juce::var SettingsSection::keepUnedited(const juce::var& after, const juce::var& before,
                                        const juce::var& base, const juce::var& edited) {
    return keepUneditedIn(after, before, base, edited, false);
}

void SettingsSection::restoreDefaults() {
    if (appliesImmediately())
        return;
    // load() reads only this section's values, so a default Config resets just them.
    load(*Config::createDetached());
}

int SettingsSection::countDifferences(const juce::var& a, const juce::var& b) {
    auto* objA = a.getDynamicObject();
    auto* objB = b.getDynamicObject();
    if (a.isArray() || b.isArray())
        return sameValue(a, b) ? 0 : 1;
    if (objA == nullptr || objB == nullptr)
        return a == b ? 0 : 1;

    int count = 0;
    for (const auto& property : objA->getProperties())
        count += countDifferences(property.value, objB->getProperty(property.name));
    for (const auto& property : objB->getProperties())
        if (!objA->hasProperty(property.name))
            ++count;
    return count;
}

}  // namespace magda

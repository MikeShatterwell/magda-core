// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "core/AppPaths.hpp"
namespace magda::isolation {
inline juce::File preference(const juce::String& key) {
    return paths::dataDir()
        .getChildFile("IsolatedPlugins")
        .getChildFile(juce::String::toHexString(key.hashCode64()) + ".txt");
}
inline bool enabled(const juce::String& key) {
    return key.isNotEmpty() && preference(key).loadFileAsString() == key;
}
inline bool toggle(const juce::String& key) {
    auto file = preference(key);
    if (enabled(key))
        return file.deleteFile();
    return file.getParentDirectory().createDirectory().wasOk() && file.replaceWithText(key);
}
}  // namespace magda::isolation

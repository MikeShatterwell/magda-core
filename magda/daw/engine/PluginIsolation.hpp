// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "core/AppPaths.hpp"
namespace juce {
class AudioPluginInstance;
}
namespace magda::isolation {
// What a view shows for a device hosted in its own process; `running` for every other device.
struct Report {
    enum class State { running, behind, refused, stopped } state = State::running;
    unsigned lateBlocks = 0;
};
// Message thread. Reads flags only: it never calls into the worker or waits on a block.
Report report(juce::AudioPluginInstance& plugin);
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

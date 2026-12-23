#pragma once

#include <juce_core/juce_core.h>

#include <memory>

#include "../../core/TrackPropertyCommands.hpp"
#include "../../core/UndoManager.hpp"

namespace magda::ruin_master {

// Apply a master strip edit from the Rust desktop. Each property is one undo step.
inline void change(const juce::var& args) {
    auto& history = UndoManager::getInstance();
    if (args.hasProperty("volume"))
        history.executeCommand(std::make_unique<SetMasterVolumeCommand>(
            juce::jlimit(0.f, 2.f, static_cast<float>(args["volume"]))));
    if (args.hasProperty("pan"))
        history.executeCommand(std::make_unique<SetMasterPanCommand>(
            juce::jlimit(-1.f, 1.f, static_cast<float>(args["pan"]))));
    if (args.hasProperty("muted"))
        history.executeCommand(
            std::make_unique<SetMasterMuteCommand>(static_cast<bool>(args["muted"])));
}

}  // namespace magda::ruin_master

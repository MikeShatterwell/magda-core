// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <juce_core/juce_core.h>

#include <memory>
#include <thread>

namespace magda::ruin_child {
// Ends a helper that was already asked to leave. An idle one is gone within `waitMs`.
// A busy one finishes what it is writing off the caller's thread, and is ended after `graceMs`.
inline void leave(std::shared_ptr<juce::ChildProcess> process, int waitMs, int graceMs) {
    if (!process || process->waitForProcessToFinish(waitMs))
        return;
    std::thread([process = std::move(process), graceMs] {
        if (!process->waitForProcessToFinish(graceMs))
            process->kill();
    }).detach();
}
}  // namespace magda::ruin_child

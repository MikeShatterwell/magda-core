// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <juce_core/juce_core.h>

#include <cstdint>

namespace magda::daw::engine_host {
// Installed by the primary workspace on its message thread. Offline sessions
// and command-line hosts have no desktop observer and retain their own policy.
struct DesktopLoad {
    inline static thread_local DesktopLoad* current = nullptr;
    juce::String project, device;
    std::uint64_t ticket = 0;
    int total = 0, done = 0, failed = 0;
    double started = 0, finished = 0;
    bool reading = false;

    DesktopLoad() = default;
    DesktopLoad(const DesktopLoad&) = delete;
    DesktopLoad& operator=(const DesktopLoad&) = delete;
    ~DesktopLoad() {
        if (current == this)
            current = nullptr;
    }
    static std::uint64_t open(const juce::File& file) {
        if (!current)
            return 0;
        auto& s = *current;
        s.project = file.getFileNameWithoutExtension();
        s.reading = true;
        s.finished = 0;
        s.started = juce::Time::getMillisecondCounterHiRes();
        return ++s.ticket;
    }
    static void opened(std::uint64_t ticket) {
        if (current && current->ticket == ticket)
            current->reading = false;
    }
    void progress(int count, int settled, int errors, const juce::String& name) {
        const auto now = juce::Time::getMillisecondCounterHiRes();
        if (total == done && settled < count && !reading)
            started = now;
        if (settled == count && done != total)
            finished = now;
        total = count;
        done = settled;
        failed = errors;
        device = name;
    }
    bool visible(double now) const {
        return reading || done < total ||
               (total > 0 && finished > 0 && now - finished < (failed ? 4500. : 1200.));
    }
};
}  // namespace magda::daw::engine_host

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <juce_core/juce_core.h>

namespace magda {
// Optimistic disk guard for a project with concurrent external writers. A
// different destination chosen via Save As retains its own overwrite policy.
struct ProjectFileStamp {
    juce::Time modified;
    juce::int64 bytes = -1;
    static ProjectFileStamp read(const juce::File& file) {
        return file.existsAsFile()
                   ? ProjectFileStamp{file.getLastModificationTime(), file.getSize()}
                   : ProjectFileStamp{};
    }
    bool operator==(const ProjectFileStamp&) const = default;
    static constexpr auto conflict =
        "The open project changed on disk. Use Save As to keep both versions.";
};
}  // namespace magda

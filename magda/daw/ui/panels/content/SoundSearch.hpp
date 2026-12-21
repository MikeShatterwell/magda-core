// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>

namespace magda::daw::ui {

// Parse once per query. Every word must occur, in any order and across fields.
class SoundSearch {
  public:
    explicit SoundSearch(const juce::String& query)
        : words_(juce::StringArray::fromTokens(query.toLowerCase(), false)) {
        words_.removeEmptyStrings();
    }

    bool matches(const juce::String& text) const {
        const auto lower = text.toLowerCase();
        return std::ranges::all_of(words_, [&](const auto& word) { return lower.contains(word); });
    }

  private:
    juce::StringArray words_;
};
}  // namespace magda::daw::ui

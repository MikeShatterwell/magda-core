// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_llm/juce_llm.h>

#include <functional>

#include "core/ClipInfo.hpp"

/**
 * @file PianoRollAssist.hpp
 * @brief The piano roll's scale helpers and its hand-off of note requests to the AI console.
 */
namespace magda::daw::ui::piano_assist {

/** @brief Scale tools menu: snap, transpose by degree, harmonise, insert runs and chords. */
void showTheoryMenu(juce::Component& anchor, ClipId clipId, double gridBeats);

/** @brief AI menu: a fast model writes notes straight into @p clipId; the console is the fallback. */
void showAiMenu(juce::Component& anchor, ClipId clipId, double gridBeats);

/** @brief Called on the message thread when a note request starts and when it ends. */
void setAiBusyCallback(std::function<void(bool)> callback);

/**
 * @brief Asks @p client for notes on a worker thread; the call ends once @p cancelled says so.
 * Inline so a test reaches it: the rest of the assist builds into the app only.
 */
inline llm::Response askForNotes(const llm::LLMClient& client, llm::Request request,
                                 const std::function<bool()>& cancelled) {
    const llm::ScopedCancellation stopHttp(cancelled);
    auto response = client.sendRequest(request);
    if (!response.success && !cancelled()) {
        // A provider that refuses the schema still answers the prompt's own JSON shape.
        request.schema = juce::var();
        response = client.sendRequest(request);
    }
    return response;
}

}  // namespace magda::daw::ui::piano_assist

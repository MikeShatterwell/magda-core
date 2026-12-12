// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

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

}  // namespace magda::daw::ui::piano_assist

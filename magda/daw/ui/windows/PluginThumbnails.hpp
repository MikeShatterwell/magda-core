// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

/// Pictures of plugin editors, taken when one is opened and shown by the plugin gallery.
namespace magda::plugin_thumbs {

/// Where the picture of the plugin called @p pluginName is kept.
juce::File fileFor(const juce::String& pluginName);

/// The stored picture, or a null image when the plugin's editor was never opened.
juce::Image get(const juce::String& pluginName);

/// Photographs @p window's content once the editor has had time to draw. Windows only.
void captureLater(juce::Component& window, const juce::String& pluginName);

/// Sends a change message when a picture is taken.
juce::ChangeBroadcaster& changes();

}  // namespace magda::plugin_thumbs

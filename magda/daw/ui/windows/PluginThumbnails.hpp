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

/// Whether a picture of the plugin is stored.
bool has(const juce::String& pluginName);

/// Photographs @p window's content now; false when nothing usable was drawn yet.
bool captureNow(juce::Component& window, const juce::String& pluginName);

/// Stores @p image as the plugin's picture.
bool store(const juce::String& pluginName, juce::Image image);

/// A plugin editor window appeared: remembers it and, outside a batch, photographs it later.
void editorOpened(juce::Component& window);

/// The editor window that appeared most recently, if it is still open.
juce::Component* lastEditor();
void forgetLastEditor();

/// Progress of the run that photographs every plugin.
struct Progress {
    bool running = false;
    int done = 0, total = 0;
};
Progress& progress();

/// Sends a change message when a picture is taken or the batch progresses.
juce::ChangeBroadcaster& changes();

}  // namespace magda::plugin_thumbs

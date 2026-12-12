// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <juce_core/juce_core.h>

#include <functional>

namespace magda::ascend {

// The AI console's Ascend Code backend: a message becomes a turn of an Ascend Code thread
// (`ascend thread start|send --wait --json`), whose agent works on the project and can drive
// MAGDA through its remote API. The message travels on stdin, never on a command line.

struct Settings {
    juce::String cli;       ///< The `ascend` launcher; empty takes defaultCli().
    juce::String project;   ///< A path inside the Ascend Code project.
    juce::String provider;  ///< Provider instance id, e.g. "claudeAgent".
    juce::String model;     ///< Model slug.
    juce::String threadId;  ///< Empty starts a new thread.
    juce::String title = "MAGDA console";  ///< Name of a thread this starts.
};

struct Reply {
    bool ok = false;
    juce::String text;      ///< The agent's reply, or what went wrong.
    juce::String threadId;  ///< The thread that answered, to continue it.
};

/// Where the desktop app installs its launcher.
juce::String defaultCli();

/// Ids and slugs reach a shell command line, so only [A-Za-z0-9._:-] passes.
bool isSafeToken(const juce::String& value);
/// A path that can sit inside double quotes on a command line.
bool isSafePath(const juce::String& path);

/// Why the settings cannot be used, or empty.
juce::String validate(const Settings& settings);

/// The arguments after the launcher, reading the message from stdin.
juce::StringArray threadArguments(const Settings& settings);

/// Reads the CLI's JSON line out of its output; anything else is an error to show.
Reply parseReply(const juce::String& output, juce::uint32 exitCode);

/// Sends @p message and blocks until the agent's turn ends or @p shouldCancel says stop.
Reply send(const Settings& settings, const juce::String& message,
           const std::function<bool()>& shouldCancel);

}  // namespace magda::ascend

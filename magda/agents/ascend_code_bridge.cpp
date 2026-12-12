// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ascend_code_bridge.hpp"

namespace magda::ascend {

juce::String defaultCli() {
#if JUCE_WINDOWS
    return juce::File::getSpecialLocation(juce::File::userHomeDirectory)
        .getChildFile(".ascend-code/bin/ascend.cmd")
        .getFullPathName();
#else
    return "ascend";
#endif
}

bool isSafeToken(const juce::String& value) {
    return value.isNotEmpty() &&
           value.containsOnly(
               "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._:-");
}

bool isSafePath(const juce::String& path) {
    // cmd expands %VAR% and ! even inside quotes; sh would need the single quote escaped.
    return path.isNotEmpty() && !path.containsAnyOf("\"%!\r\n'`$");
}

juce::String validate(const Settings& settings) {
    if (!isSafePath(settings.cli.isEmpty() ? defaultCli() : settings.cli))
        return "The Ascend Code launcher path has characters that cannot be passed safely.";
    if (settings.threadId.isNotEmpty())
        return isSafeToken(settings.threadId) ? juce::String() : "The saved thread id is invalid.";
    if (!isSafePath(settings.project))
        return "No Ascend Code project is set. Use /ascend project <folder>.";
    if (!isSafePath(settings.title))
        return "The thread title has characters that cannot be passed safely.";
    if (!isSafeToken(settings.provider) || !isSafeToken(settings.model))
        return "No model is set. Use /ascend model <provider> <model>.";
    return {};
}

juce::StringArray threadArguments(const Settings& settings) {
    if (settings.threadId.isNotEmpty())
        return {"thread", "send", settings.threadId, "-", "--wait", "--json"};
    return {"thread",          "start",     settings.project, "-",      "--title",
            settings.title,    "--provider", settings.provider, "--model", settings.model,
            "--wait",          "--json"};
}

Reply parseReply(const juce::String& output, juce::uint32 exitCode) {
    Reply reply;
    // The JSON is the last line that opens an object; warnings may come before it.
    auto lines = juce::StringArray::fromLines(output);
    for (int i = lines.size(); --i >= 0;) {
        const auto line = lines[i].trim();
        if (!line.startsWithChar('{'))
            continue;
        const auto json = juce::JSON::parse(line);
        if (!json.isObject())
            continue;
        reply.threadId = json["threadId"].toString();
        const auto error = json["error"];
        const auto status = json["status"].toString();
        if (!error.isVoid() && error.toString().isNotEmpty()) {
            reply.text = error.toString();
        } else if (status == "completed") {
            reply.ok = true;
            reply.text = json["reply"].toString();
        } else {
            // Exit 2: the agent stopped to ask something; its question is the reply.
            reply.ok = exitCode == 2;
            reply.text = json["reply"].toString();
            if (reply.text.isEmpty())
                reply.text = "The agent's turn ended as '" + status + "'.";
        }
        return reply;
    }
    reply.text = output.trim().isNotEmpty()
                     ? output.trim()
                     : "Ascend Code gave no reply (exit " + juce::String(exitCode) +
                           "). Is the app running?";
    return reply;
}

Reply send(const Settings& settings, const juce::String& message,
           const std::function<bool()>& shouldCancel) {
    if (const auto problem = validate(settings); problem.isNotEmpty())
        return {false, problem, {}};

    const auto cli = settings.cli.isEmpty() ? defaultCli() : settings.cli;
#if JUCE_WINDOWS
    if (!juce::File(cli).existsAsFile())
        return {false, "Ascend Code's launcher was not found at " + cli, {}};
#endif

    juce::TemporaryFile messageFile(".txt");
    if (!messageFile.getFile().replaceWithText(message, false, false, "\n"))
        return {false, "Could not write the message to a temporary file.", {}};
    const auto messagePath = messageFile.getFile().getFullPathName();
    if (!isSafePath(messagePath))
        return {false, "The temporary folder's path cannot be passed safely.", {}};

    juce::String arguments;
    for (const auto& argument : threadArguments(settings))
        arguments << (argument == "-" || argument.startsWith("--") ? argument
                                                                   : argument.quoted())
                  << ' ';

    juce::ChildProcess process;
    bool started = false;
#if JUCE_WINDOWS
    // /s with an outer pair of quotes keeps the inner quoting intact.
    started = process.start("cmd.exe /d /s /c \"" + cli.quoted() + " " + arguments + "< " +
                            messagePath.quoted() + "\"");
#else
    started = process.start(juce::StringArray{
        "/bin/sh", "-c", cli.quoted() + " " + arguments + "< " + messagePath.quoted()});
#endif
    if (!started)
        return {false, "Could not start Ascend Code's launcher.", {}};

    // Drain as it runs, so a long reply cannot fill the pipe and stall the child.
    juce::MemoryOutputStream output;
    char buffer[4096];
    while (process.isRunning()) {
        if (shouldCancel && shouldCancel()) {
            process.kill();
            return {false, "Stopped waiting. The agent may still be working in Ascend Code.", {}};
        }
        const int read = process.readProcessOutput(buffer, sizeof(buffer));
        if (read > 0)
            output.write(buffer, static_cast<size_t>(read));
        else
            juce::Thread::sleep(50);
    }
    for (int read = 0; (read = process.readProcessOutput(buffer, sizeof(buffer))) > 0;)
        output.write(buffer, static_cast<size_t>(read));

    auto reply = parseReply(output.toUTF8(), process.getExitCode());
    if (reply.threadId.isEmpty())
        reply.threadId = settings.threadId;
    return reply;
}

}  // namespace magda::ascend

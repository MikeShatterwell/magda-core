// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ascend_code_bridge.hpp"

#if JUCE_WINDOWS
    #include <windows.h>

    #include <string>
#endif

namespace magda::ascend {

#if JUCE_WINDOWS
namespace {

/** A hidden child in its own job, so stopping it also ends whatever the launcher started. */
class JobProcess {
  public:
    ~JobProcess() {
        if (process_ != nullptr)
            CloseHandle(process_);
        if (job_ != nullptr)
            CloseHandle(job_);
    }

    bool start(const juce::String& commandLine) {
        STARTUPINFOW startup = {};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION info = {};
        std::wstring command(commandLine.toWideCharPointer());  // CreateProcessW may write to it.
        // Suspended until it is in the job, so no grandchild can start outside it.
        if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE,
                            CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &startup, &info))
            return false;
        job_ = CreateJobObjectW(nullptr, nullptr);
        if (job_ != nullptr && !AssignProcessToJobObject(job_, info.hProcess)) {
            CloseHandle(job_);
            job_ = nullptr;
        }
        ResumeThread(info.hThread);
        CloseHandle(info.hThread);
        process_ = info.hProcess;
        return true;
    }

    bool waitForExit(int milliseconds) const {
        return WaitForSingleObject(process_, static_cast<DWORD>(milliseconds)) != WAIT_TIMEOUT;
    }

    void kill() const {
        if (job_ != nullptr)
            TerminateJobObject(job_, 1);
        else
            TerminateProcess(process_, 1);
        WaitForSingleObject(process_, 2000);  // Its files stay locked until it is gone.
    }

    juce::uint32 exitCode() const {
        DWORD code = 0;
        GetExitCodeProcess(process_, &code);
        return code;
    }

  private:
    HANDLE process_ = nullptr;
    HANDLE job_ = nullptr;
};

}  // namespace
#endif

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
    // The reply lands in a file: a read from a pipe could not be interrupted to stop the wait.
    juce::TemporaryFile replyFile(".txt");
    const auto replyPath = replyFile.getFile().getFullPathName();
    if (!isSafePath(messagePath) || !isSafePath(replyPath))
        return {false, "The temporary folder's path cannot be passed safely.", {}};

    juce::String arguments;
    for (const auto& argument : threadArguments(settings))
        arguments << (argument == "-" || argument.startsWith("--") ? argument
                                                                   : argument.quoted())
                  << ' ';

    const auto command = cli.quoted() + " " + arguments + "< " + messagePath.quoted() + " > " +
                         replyPath.quoted() + " 2>&1";
    const Reply stopped{false, "Stopped waiting. The agent may still be working in Ascend Code.", {}};
    juce::uint32 exitCode = 0;
#if JUCE_WINDOWS
    JobProcess process;
    // /s with an outer pair of quotes keeps the inner quoting intact.
    if (!process.start("cmd.exe /d /s /c \"" + command + "\""))
        return {false, "Could not start Ascend Code's launcher.", {}};
    while (!process.waitForExit(50)) {
        if (shouldCancel && shouldCancel()) {
            process.kill();
            return stopped;
        }
    }
    exitCode = process.exitCode();
#else
    juce::ChildProcess process;
    // exec, so that kill() reaches the launcher itself and not only the shell around it.
    if (!process.start(juce::StringArray{"/bin/sh", "-c", "exec " + command}))
        return {false, "Could not start Ascend Code's launcher.", {}};
    while (process.isRunning()) {
        if (shouldCancel && shouldCancel()) {
            process.kill();
            return stopped;
        }
        juce::Thread::sleep(50);
    }
    exitCode = process.getExitCode();
#endif

    auto reply = parseReply(replyFile.getFile().loadFileAsString(), exitCode);
    if (reply.threadId.isEmpty())
        reply.threadId = settings.threadId;
    return reply;
}

}  // namespace magda::ascend

// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

// The AI console's Ascend Code backend: command building and reply parsing.

#include <catch2/catch_test_macros.hpp>

#include "magda/agents/ascend_code_bridge.hpp"

namespace ascend = magda::ascend;

namespace {

ascend::Settings newThread() {
    return {"C:/tools/ascend.cmd", "P:/Music", "claudeAgent", "claude-x", {}};
}

}  // namespace

TEST_CASE("Ascend: a new thread names project, provider and model", "[ascend]") {
    const auto arguments = ascend::threadArguments(newThread());
    CHECK(arguments[1] == "start");
    CHECK(arguments[2] == "P:/Music");
    CHECK(arguments[3] == "-");
    CHECK(arguments.contains("claudeAgent"));
    CHECK(arguments.contains("claude-x"));
    CHECK(arguments.contains("--wait"));
    CHECK(arguments.contains("--json"));
}

TEST_CASE("Ascend: a known thread is continued", "[ascend]") {
    auto settings = newThread();
    settings.threadId = "mcp:6ef1a549-3625";
    const auto arguments = ascend::threadArguments(settings);
    CHECK(arguments[1] == "send");
    CHECK(arguments[2] == "mcp:6ef1a549-3625");
    CHECK_FALSE(arguments.contains("--model"));
}

TEST_CASE("Ascend: nothing that could break out of the command line is accepted", "[ascend]") {
    CHECK(ascend::validate(newThread()).isEmpty());

    auto settings = newThread();
    settings.threadId = "abc & calc";
    CHECK(ascend::validate(settings).isNotEmpty());

    settings = newThread();
    settings.project = "P:/Music\" & calc \"";
    CHECK(ascend::validate(settings).isNotEmpty());

    settings = newThread();
    settings.project = "P:/%USERPROFILE%";
    CHECK(ascend::validate(settings).isNotEmpty());

    settings = newThread();
    settings.model = "claude x";
    CHECK(ascend::validate(settings).isNotEmpty());

    settings = newThread();
    settings.project = {};
    CHECK(ascend::validate(settings).contains("/ascend project"));
}

TEST_CASE("Ascend: a completed turn yields its reply and thread", "[ascend]") {
    const auto reply = ascend::parseReply(
        R"(some warning
{"threadId":"mcp:1","runId":"r","status":"completed","reply":"pong","error":null}
)",
        0);
    CHECK(reply.ok);
    CHECK(reply.text == "pong");
    CHECK(reply.threadId == "mcp:1");
}

TEST_CASE("Ascend: a failed turn reports its error", "[ascend]") {
    const auto reply = ascend::parseReply(
        R"({"threadId":"mcp:1","status":"failed","reply":null,"error":"rate limited"})", 1);
    CHECK_FALSE(reply.ok);
    CHECK(reply.text == "rate limited");
}

TEST_CASE("Ascend: a turn that stops to ask still shows the question", "[ascend]") {
    const auto reply = ascend::parseReply(
        R"({"threadId":"mcp:1","status":"waiting","reply":"Which track?","error":null})", 2);
    CHECK(reply.ok);
    CHECK(reply.text == "Which track?");
}

TEST_CASE("Ascend: output that is not JSON is shown as the error", "[ascend]") {
    const auto reply = ascend::parseReply("Pass modelSelection: no default model.", 1);
    CHECK_FALSE(reply.ok);
    CHECK(reply.text.contains("modelSelection"));
    CHECK(ascend::parseReply({}, 127).text.contains("Is the app running"));
}

// Hidden: talks to the real app. MAGDA_ASCEND_PROJECT names a folder of an Ascend Code project.
TEST_CASE("Ascend: live round trip", "[.ascend_live]") {
    const auto project = juce::SystemStats::getEnvironmentVariable("MAGDA_ASCEND_PROJECT", {});
    REQUIRE(project.isNotEmpty());
    ascend::Settings settings{{}, project, "claudeAgent", "claude-fable-5-2", {}};
    const auto first =
        ascend::send(settings, "Do not use any tools. Reply with exactly: pong", nullptr);
    INFO(first.text);
    REQUIRE(first.ok);
    CHECK(first.text.trim() == "pong");
    REQUIRE(first.threadId.isNotEmpty());

    settings.threadId = first.threadId;
    const auto second = ascend::send(
        settings, "Do not use any tools. Reply with exactly: pong \"two\" & 100%", nullptr);
    INFO(second.text);
    CHECK(second.ok);
    CHECK(second.text.contains("two"));
}

#if JUCE_WINDOWS

namespace {

/** A folder holding a stand-in launcher script, removed with the test. */
struct FakeLauncher {
    juce::File folder = juce::File::getSpecialLocation(juce::File::tempDirectory)
                            .getChildFile("magda_ascend_" +
                                          juce::String::toHexString(
                                              juce::Random::getSystemRandom().nextInt()));

    FakeLauncher() {
        folder.createDirectory();
    }
    ~FakeLauncher() {
        folder.deleteRecursively();
    }

    ascend::Settings settings(const juce::String& script) const {
        const auto launcher = folder.getChildFile("launcher.cmd");
        launcher.replaceWithText(script);
        return {launcher.getFullPathName(), folder.getFullPathName(), "claudeAgent", "claude-x",
                {}};
    }
};

}  // namespace

TEST_CASE("Ascend: the message goes in on stdin and the reply comes back", "[ascend]") {
    FakeLauncher fake;
    const auto settings = fake.settings(
        "@echo off\n"
        "set /p line=\n"
        "echo {\"status\":\"completed\",\"threadId\":\"t-1\",\"reply\":\"heard %line%\"}\n");
    const auto reply = ascend::send(settings, "ping", nullptr);
    INFO(reply.text);
    CHECK(reply.ok);
    CHECK(reply.text == "heard ping");
    CHECK(reply.threadId == "t-1");
}

TEST_CASE("Ascend: stopping the wait returns at once and ends what the launcher started",
          "[ascend]") {
    FakeLauncher fake;
    const auto marker = fake.folder.getChildFile("marker.txt");
    // A grandchild that would outlive a launcher killed on its own, and then leave its mark.
    fake.folder.getChildFile("inner.cmd")
        .replaceWithText("@echo off\n"
                         "ping -n 3 127.0.0.1 >nul\n"
                         "echo done>\"%~dp0marker.txt\"\n");
    const auto settings = fake.settings("@echo off\n"
                                        "cmd /c \"%~dp0inner.cmd\"\n");

    const auto started = juce::Time::getMillisecondCounter();
    const auto reply = ascend::send(settings, "ping", [started] {
        return juce::Time::getMillisecondCounter() - started > 300;
    });
    const auto waited = juce::Time::getMillisecondCounter() - started;

    CHECK_FALSE(reply.ok);
    CHECK(reply.text.startsWith("Stopped waiting"));
    CHECK(waited < 1500);
    juce::Thread::sleep(3000);
    CHECK_FALSE(marker.existsAsFile());
}

#endif  // JUCE_WINDOWS

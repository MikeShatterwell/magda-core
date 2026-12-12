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

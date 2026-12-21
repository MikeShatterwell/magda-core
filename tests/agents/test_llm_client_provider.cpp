// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_test_macros.hpp>

#include "magda/daw/core/LLMClientProvider.hpp"
#include "magda/daw/ui/utils/AssistantProviders.hpp"

using magda::Config;

namespace {

Config::AgentLLMConfig anthropic(const std::string& model) {
    Config::AgentLLMConfig config;
    config.provider = magda::provider::ANTHROPIC;
    config.model = model;
    config.apiKey = "test";
    return config;
}

}  // namespace

TEST_CASE("The tool loop asks a model that always thinks for its thinking summary",
          "[agents][llm-provider]") {
    CHECK(magda::toLLMProviderConfig(anthropic("claude-fable-5"), "tool-loop").thinkingDisplay ==
          "summarized");
    CHECK(magda::toLLMProviderConfig(anthropic("claude-opus-5-5"), "tool-loop").thinkingDisplay ==
          "summarized");
    CHECK(magda::toLLMProviderConfig(anthropic("claude-opus-4-8"), "tool-loop")
              .thinkingDisplay.isEmpty());
    CHECK(
        magda::toLLMProviderConfig(anthropic("claude-fable-5"), "chord").thinkingDisplay.isEmpty());
}

TEST_CASE("Explicit Haiku versions reach the direct API", "[agents][llm-provider]") {
    CHECK(magda::toLLMProviderConfig(anthropic("claude-haiku-5-5")).model == "claude-haiku-5-5");
    CHECK(magda::toLLMProviderConfig(anthropic("claude-haiku-4-5")).model == magda::model::CLAUDE_HAIKU);
}

TEST_CASE("Ascend model changes detach only the affected conversation", "[agents][llm-provider]") {
    namespace ai = magda::assistant;
    ai::Route saved;
    saved.project = "project";
    saved.threadId = "chat";
    saved.assistThreadId = "notes";
    auto next = saved;
    next.enabled = !saved.enabled;
    CHECK(ai::reconcile(saved, next).threadId == "chat");
    next.model = "new-chat";
    auto chat = ai::reconcile(saved, next);
    CHECK(chat.threadId.empty());
    CHECK(chat.assistThreadId == "notes");
    next = saved;
    next.assistModel = "new-notes";
    auto notes = ai::reconcile(saved, next);
    CHECK(notes.threadId == "chat");
    CHECK(notes.assistThreadId.empty());
    next = saved;
    next.project = "another";
    CHECK(ai::reconcile(saved, next).threadId.empty());
    CHECK(ai::reconcile(saved, next).assistThreadId.empty());
    const auto* codex = ai::find("codex");
    REQUIRE(codex != nullptr);
    next = saved;
    ai::choose(next, *codex, codex->models[0]);
    auto changed = ai::reconcile(saved, next);
    CHECK(changed.enabled);
    CHECK(changed.model == changed.assistModel);
    CHECK(changed.threadId.empty());
    CHECK(changed.assistThreadId.empty());
    CHECK(ai::name("custom-instance") == "custom-instance");
}

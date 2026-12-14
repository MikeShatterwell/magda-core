// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/Config.hpp"
#include "core/LLMClientProvider.hpp"

namespace magda::assistant {

using Route = Config::AscendCodeSettings;

struct Provider {
    juce::String id, name;
    juce::StringArray models;
};

// Suggestions for Ascend provider instances, independent of the direct API catalog.
// Custom instances and model slugs are valid even when absent from this list.
inline const std::vector<Provider>& providers() {
    static const std::vector<Provider> items{
        {"claudeAgent", "Claude", {"claude-fable-5-2", "claude-opus-5-5", "claude-sonnet-5-5"}},
        {"codex",
         "Codex",
         {"gpt-6.3-astra", "gpt-6.2-sol", "gpt-6.2-astra", "gpt-6.1-terra", "gpt-6.1-sol",
          "gpt-6-astra"}},
        {"antigravity",
         "Antigravity",
         {"gemini-4-neon", "gemini-4-carbon", "gemini-4-hydrogen", "gemini-pro-orchestrator-neon",
          "gemini-pro-orchestrator", "gemini-pro-orchestrator-argon", "claude-opus-5-5",
          "claude-sonnet-5-5"}},
        {"grok", "Grok", {"grok-build"}},
        {"cursor", "Cursor", {}},
        {"opencode", "OpenCode", {}},
        {"muse", "Muse Code", {}},
        {"kiro", "Kiro", {"default"}},
        {"pi", "Pi", {"default"}},
        {"fx", "fx", {"default"}}};
    return items;
}

inline const Provider* find(const juce::String& id) {
    for (const auto& item : providers())
        if (item.id == id)
            return &item;
    return nullptr;
}

inline juce::String name(const juce::String& id) {
    if (const auto* item = find(id))
        return item->name;
    return id;
}

inline juce::String modelName(juce::String slug) {
    if (slug.startsWith("claude-")) {
        const auto parts = juce::StringArray::fromTokens(slug.substring(7), "-", "");
        if (parts.size() == 3)
            return parts[0].substring(0, 1).toUpperCase() + parts[0].substring(1) + " " + parts[1] +
                   "." + parts[2];
    }
    return slug;
}

inline bool sameProject(const Route& a, const Route& b) {
    return a.project == b.project && a.cli == b.cli && a.provider == b.provider;
}

// Existing Ascend threads keep their original model. Preserve the other conversation
// when changing just one model, and preserve both when merely switching chat modes.
inline Route reconcile(const Route& previous, Route next) {
    if (!sameProject(previous, next) || previous.model != next.model)
        next.threadId.clear();
    if (!sameProject(previous, next) || previous.assistModel != next.assistModel)
        next.assistThreadId.clear();
    return next;
}

inline void choose(Route& route, const Provider& item, const juce::String& model) {
    if (route.provider != item.id.toStdString())
        route.assistModel = model.toStdString();
    route.provider = item.id.toStdString();
    route.model = model.toStdString();
    route.enabled = true;
}

struct ModelChoice {
    const char* label;
    const char* provider;
    const char* model;
};

inline const std::vector<ModelChoice>& noteChoices() {
    static const std::vector<ModelChoice> choices{
        {"Claude Haiku 5.5", provider::ANTHROPIC, "claude-haiku-5-5"},
        {"Claude Sonnet 5.5", provider::ANTHROPIC, "claude-sonnet-5-5"},
        {"Claude Opus 5.5", provider::ANTHROPIC, "claude-opus-5-5"},
        {"GPT-5.4 mini", provider::OPENAI_CHAT, model::GPT_5_4_MINI},
        {"GPT-5.5", provider::OPENAI_CHAT, model::GPT_5_5},
        {"Ascend Code agent", "ascend", ""}};
    return choices;
}

}  // namespace magda::assistant

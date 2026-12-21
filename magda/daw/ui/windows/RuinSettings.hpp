// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <set>

#include "../../audio/io/AudioIOControl.hpp"
#include "../../core/LLMClientProvider.hpp"
#include "../../project/ProjectInfo.hpp"
#include "../dialogs/ProjectFormatChoices.hpp"

namespace magda::ruin_settings {
using Value = juce::var;
using Object = juce::DynamicObject;
using String = juce::String;

inline Value object() {
    return Value(new Object());
}
inline void put(Value& data, const juce::Identifier& key, Value v) {
    data.getDynamicObject()->setProperty(key, v);
}

struct Provider {
    const char* id;
    const char* name;
};
inline constexpr Provider providers[] = {{provider::OPENAI_CHAT, "OpenAI"},
                                         {provider::ANTHROPIC, "Anthropic"},
                                         {provider::GEMINI, "Gemini"},
                                         {provider::DEEPSEEK, "DeepSeek"},
                                         {provider::OPENROUTER, "OpenRouter"}};
inline bool validKey(const String& text) {
    return text.length() >= 8 && text.length() <= 4096 && !text.containsAnyOf(" \t\r\n") &&
           text.containsOnly(
               "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.~+/=:");
}
template <typename HasKey> Value keyList(HasKey configured) {
    juce::Array<Value> entries;
    for (const auto& p : providers) {
        auto row = object();
        put(row, "provider", p.id);
        put(row, "name", p.name);
        put(row, "configured", bool(configured(p.id)));
        entries.add(row);
    }
    return entries;
}
// A single allowlist for both directions. Never expose the config file or credentials.
inline Value preferences(Config& c, const Value& edits = {}, bool apply = false) {
    auto values = object();
    bool valid = true;
    int seen = 0;
    auto bind = [&](const char* name, auto value, auto setter, auto allowed) {
        const juce::Identifier key(name);
        put(values, key, value);
        if (!edits.hasProperty(key))
            return;
        ++seen;
        const auto& edit = edits[key];
        if (!allowed(edit)) {
            valid = false;
            return;
        }
        if (apply)
            setter(edit);
    };
    auto flag = [](const Value& v) { return v.isBool(); };
    auto text = [](const Value& v) {
        return v.isString() && v.toString().length() <= 32768 &&
               !v.toString().containsAnyOf("\r\n");
    };
    auto number = [](int low, int high) {
        return [=](const Value& v) {
            return (v.isInt() || v.isInt64()) && static_cast<juce::int64>(v) >= low &&
                   static_cast<juce::int64>(v) <= high;
        };
    };
#define RUIN_PREF(Key, Test)                                                                       \
    bind(                                                                                          \
        #Key, c.get##Key(),                                                                        \
        [&](const Value& v) { c.set##Key(static_cast<decltype(c.get##Key())>(v)); }, Test)
    bind(
        "Theme", String(c.getTheme()),
        [&](const Value& v) { c.setTheme(v.toString().toStdString()); },
        [](const Value& v) {
            return v.isString() && v.toString().isNotEmpty() &&
                   !v.toString().containsAnyOf("/\\:") && v.toString().length() < 256;
        });
    juce::Array<Value> swatches;
    for (const auto& entry : c.getTrackColourPalette()) {
        auto hex =
            String::toHexString(int(entry.colour & 0xffffff)).paddedLeft('0', 6).toUpperCase();
        swatches.add(juce::Array<Value>{hex, String(entry.name)});
    }
    bind(
        "TrackPalette", swatches,
        [&](const Value& v) {
            std::vector<Config::TrackColourEntry> palette;
            for (const auto& row : *v.getArray()) {
                auto name = row[1].toString().trim();
                if (name.isEmpty())
                    name = "Colour " + String(int(palette.size()) + 1);
                palette.push_back({0xff000000u | uint32_t(row[0].toString().getHexValue32()),
                                   name.toStdString()});
            }
            c.setTrackColourPalette(palette);
        },
        [](const Value& v) {
            if (!v.isArray() || v.size() > 16)
                return false;
            for (const auto& row : *v.getArray())
                if (!row.isArray() || row.size() != 2 || !row[0].isString() ||
                    row[0].toString().length() != 6 ||
                    !row[0].toString().containsOnly("0123456789ABCDEFabcdef") ||
                    !row[1].isString() || row[1].toString().length() > 128 ||
                    row[1].toString().containsAnyOf("\r\n"))
                    return false;
            return true;
        });
    bind(
        "FullTrackColour", c.getTrackColourStyle() == "full",
        [&](const Value& v) { c.setTrackColourStyle(bool(v) ? "full" : "spine"); }, flag);
    bind(
        "CycleClipColour", c.getClipColourMode() == 1,
        [&](const Value& v) { c.setClipColourMode(bool(v) ? 1 : 0); }, flag);
    bind(
        "FontPercent", juce::roundToInt(c.getUIFontScale() * 100),
        [&](const Value& v) { c.setUIFontScale(double(v) * 0.01); }, number(80, 150));
    bind(
        "DensityPercent", juce::roundToInt(c.getUIDensityScale() * 100),
        [&](const Value& v) { c.setUIDensityScale(double(v) * 0.01); }, number(60, 140));
    RUIN_PREF(AutoSaveEnabled, flag);
    RUIN_PREF(AutoSaveIntervalSeconds, number(10, 300));
    RUIN_PREF(DefaultZoomViewBars, number(4, 128));
    RUIN_PREF(ZoomInSensitivity, number(5, 100));
    RUIN_PREF(ZoomOutSensitivity, number(5, 100));
    RUIN_PREF(StopUpdatesPlayhead, flag);
    RUIN_PREF(FollowPlayhead, flag);
    RUIN_PREF(CaptureEnabled, flag);
    RUIN_PREF(CaptureSeconds, number(10, Config::kMaxCaptureSeconds));
    RUIN_PREF(CaptureBars, number(1, 64));
    RUIN_PREF(RenderAheadMs, number(0, Config::kMaxRenderAheadMs));
    RUIN_PREF(UnloadPluginsOnFreeze, flag);
    RUIN_PREF(ConfirmTrackDelete, flag);
    RUIN_PREF(AutoMonitorSelectedTrack, flag);
    RUIN_PREF(DuplicateLoopGrows, flag);
    RUIN_PREF(ShowTooltips, flag);
    RUIN_PREF(ShowInfoLine, flag);
    RUIN_PREF(OpenPluginWindowOnDrop, flag);
    RUIN_PREF(ChordPreviewOnByDefault, flag);
    RUIN_PREF(SeparatorAfterChordTrack, flag);
    RUIN_PREF(AutoCrossfadeByDefault, flag);
    RUIN_PREF(AssumeProjectTempo, flag);
    RUIN_PREF(ClipOverlapPlaysBoth, flag);
    RUIN_PREF(PostFxPostFaderByDefault, flag);
    RUIN_PREF(ScanPluginsOnStartup, flag);
    RUIN_PREF(BrowserAutoPreview, flag);
    RUIN_PREF(BrowserTreeView, flag);
    RUIN_PREF(BrowserFilterAudio, flag);
    RUIN_PREF(BrowserFilterMidi, flag);
    RUIN_PREF(BrowserFilterPreset, flag);
    RUIN_PREF(AutoCheckUpdates, flag);
    RUIN_PREF(ShowLeftPanel, flag);
    RUIN_PREF(ShowRightPanel, flag);
    RUIN_PREF(ShowBottomPanel, flag);
    RUIN_PREF(FlStyleNoteEditing, flag);
    RUIN_PREF(MixerShowFxChain, flag);
    RUIN_PREF(ScrollbarOnLeft, flag);
    RUIN_PREF(MainViewScrollbarsAutoHide, flag);
    RUIN_PREF(DefaultTimelineLengthBars,
              [&](const Value& v) { return number(16, 4096)(v) && static_cast<int>(v) % 16 == 0; });
    auto depth = [](const Value& v) { return v == Value(16) || v == Value(24) || v == Value(32); };
    RUIN_PREF(RenderBitDepth, depth);
    RUIN_PREF(BounceBitDepth, depth);
    RUIN_PREF(RenderSampleRate, [](const Value& v) {
        for (auto rate : daw::ui::kProjectSampleRates)
            if (static_cast<double>(v) == rate)
                return true;
        return false;
    });
    RUIN_PREF(SkipFourOscConversionPrompt, flag);
    RUIN_PREF(AgentToolLoopEnabled, flag);
    RUIN_PREF(LoadModelOnStartup, flag);
    RUIN_PREF(LoadSampleTaggerOnStartup, flag);
    RUIN_PREF(LocalLlamaPort, number(1, 65535));
    RUIN_PREF(LocalLlamaContextSize, number(128, 1048576));
    RUIN_PREF(LocalLlamaGpuLayers, number(-1, 1000));
    RUIN_PREF(AbletonLinkEnabled, flag);
    RUIN_PREF(AbletonLinkStartStopSync, flag);
    RUIN_PREF(AbletonLinkLatencyOffsetMs, number(-500, 500));
    RUIN_PREF(OscEnabled, flag);
    RUIN_PREF(OscReceivePort, number(1, 65535));
    RUIN_PREF(OscFeedbackPort, number(1, 65535));
    RUIN_PREF(RemoteApiWebSocketEnabled, flag);
    RUIN_PREF(RemoteApiMcpEnabled, flag);
    RUIN_PREF(RemoteApiPort, number(0, 65535));
    RUIN_PREF(RemoteApiMcpPort, number(0, 65535));
    RUIN_PREF(PreviewOutputChannel,
              [&](const Value& v) { return number(0, 254)(v) && int(v) % 2 == 0; });
    RUIN_PREF(PersistMixerAnalysis, flag);
#undef RUIN_PREF
#define RUIN_TEXT(Key)                                                                             \
    bind(                                                                                          \
        #Key, String(c.get##Key()),                                                                \
        [&](const Value& v) { c.set##Key(v.toString().trim().toStdString()); }, text)
    RUIN_TEXT(RenderFolder);
    RUIN_TEXT(RenderFilePattern);
    RUIN_TEXT(BounceFilePattern);
    RUIN_TEXT(CaptureDir);
    RUIN_TEXT(ExternalAudioEditorPath);
    RUIN_TEXT(BrowserDefaultDirectory);
    RUIN_TEXT(SampleTaggerModelsDir);
    RUIN_TEXT(CommandModelModelsDir);
    RUIN_TEXT(SpeechModelDir);
    RUIN_TEXT(MediaDbDir);
    RUIN_TEXT(LocalModelPath);
    RUIN_TEXT(LocalServerModel);
    RUIN_TEXT(MidiClockInput);
#undef RUIN_TEXT
    // Only paths and device names cross the UI boundary. Neither server URLs
    // with embedded credentials nor API keys belong in workspace snapshots.
    auto list = [&](const char* name, const auto& source, auto setter, bool folders) {
        juce::StringArray entries;
        for (const auto& item : source)
            entries.add(String(item));
        auto split = [](const Value& v) {
            auto parts = juce::StringArray::fromTokens(v.toString(), "|", "");
            parts.trim();
            parts.removeEmptyStrings();
            parts.removeDuplicates(false);
            return parts;
        };
        bind(
            name, entries.joinIntoString(" | "),
            [&](const Value& v) {
                std::vector<std::string> values;
                for (const auto& part : split(v))
                    values.push_back(part.toStdString());
                setter(values);
            },
            [&](const Value& v) {
                if (!text(v))
                    return false;
                const auto parts = split(v);
                return parts.size() <= 256 &&
                       (!folders || std::ranges::all_of(parts, [](const String& item) {
                           return juce::File::isAbsolutePath(item);
                       }));
            });
    };
    list(
        "CustomPluginPaths", c.getCustomPluginPaths(),
        [&](const auto& paths) { c.setCustomPluginPaths(paths); }, true);
    list(
        "MidiClockOutputs", c.getMidiClockOutputs(),
        [&](const auto& names) { c.setMidiClockOutputs(names); }, false);
    auto credits = c.getProjectMetadataDefaults();
    for (const auto& field : kProjectMetadataFields) {
        if (!field.seededFromDefaults)
            continue;
        const auto found = credits.find(field.key);
        bind(
            field.key, found == credits.end() ? String() : String(found->second),
            [&](const Value& v) {
                const auto value = v.toString().trim();
                if (value.isEmpty())
                    credits.erase(field.key);
                else
                    credits[field.key] = value.toStdString();
            },
            text);
    }
    if (edits.isObject() && seen != edits.getDynamicObject()->getProperties().size())
        valid = false;
    if (apply)
        c.setProjectMetadataDefaults(std::move(credits));
    return valid ? values : Value();
}

inline bool update(Config& config, const Value& baseline, const Value& patch) {
    if (!patch.isObject() || !baseline.isObject())
        return false;
    auto current = preferences(config, patch);
    if (!current.isObject())
        return false;
    for (const auto& item : patch.getDynamicObject()->getProperties())
        if (!baseline.hasProperty(item.name) ||
            (item.name == juce::Identifier("TrackPalette")
                 ? juce::JSON::toString(baseline[item.name], true) !=
                       juce::JSON::toString(current[item.name], true)
                 : baseline[item.name] != current[item.name]))
            return false;
    auto proposed = [&](const char* name) {
        return patch.hasProperty(name) ? patch[name] : current[name];
    };
    auto stable = [&](const char* name) {
        return baseline.hasProperty(name) && baseline[name] == current[name];
    };
    if (patch.hasProperty("MidiClockInput") || patch.hasProperty("AbletonLinkEnabled")) {
        if (!stable("MidiClockInput") || !stable("AbletonLinkEnabled") ||
            (bool(proposed("AbletonLinkEnabled")) &&
             proposed("MidiClockInput").toString().trim().isNotEmpty()))
            return false;
    }
    if (patch.hasProperty("RemoteApiPort") || patch.hasProperty("RemoteApiMcpPort") ||
        patch.hasProperty("RemoteApiWebSocketEnabled") ||
        patch.hasProperty("RemoteApiMcpEnabled")) {
        if (bool(proposed("RemoteApiWebSocketEnabled")) && bool(proposed("RemoteApiMcpEnabled")) &&
            int(proposed("RemoteApiPort")) > 0 &&
            int(proposed("RemoteApiPort")) == int(proposed("RemoteApiMcpPort")))
            return false;
    }
    preferences(config, patch, true);
    return true;
}

inline Value hardware(AudioIOControl& io) {
    const auto chosen = io.chosen();
    auto state = object();
    auto choice = [&](const char* key, const String& selected, const juce::StringArray& options) {
        auto item = object();
        put(item, "value", selected);
        juce::Array<Value> entries;
        for (const auto& opt : options)
            entries.add(opt);
        put(item, "options", entries);
        put(state, key, item);
    };
    choice("backend", chosen.backend, io.backendNames());
    const bool single = io.isSingleInterfaceBackend(chosen.backend);
    choice("output", chosen.outputInterface, io.interfaceNames(chosen.backend, false));
    if (!single)
        choice("input", chosen.inputInterface, io.interfaceNames(chosen.backend, true));
    juce::StringArray rates, sizes;
    for (auto v : io.availableSampleRates())
        rates.add(String(v, 0));
    for (auto v : io.availableBufferSizes())
        sizes.add(String(v));
    const auto status = io.status();
    choice("rate", String(status.sampleRate, 0), rates);
    choice("buffer", String(status.bufferSize), sizes);
    put(state, "driverPanel", io.hasControlPanel());
    put(state, "online", status.deviceOpen);
    put(state, "xruns", status.xruns);
    auto channels = [&](bool inputs) {
        juce::Array<Value> result;
        const auto& enabled = inputs ? chosen.inputChannels : chosen.outputChannels;
        const auto names = io.channelNames(
            chosen.backend, inputs ? chosen.inputInterface : chosen.outputInterface, inputs);
        for (int i = 0; i < names.size(); ++i) {
            auto item = object();
            put(item, "name", names[i]);
            put(item, "id", String(i));
            put(item, "enabled", std::find(enabled.begin(), enabled.end(), i) != enabled.end());
            result.add(item);
        }
        put(state, inputs ? "ins" : "outs", result);
    };
    channels(true);
    channels(false);
    auto midi = [&](bool inputs) {
        juce::Array<Value> result;
        auto add = [&](String name, String identifier) {
            auto item = object();
            put(item, "name", name);
            put(item, "id", identifier);
            put(item, "enabled",
                inputs ? io.isMidiInputEnabled(identifier) : io.defaultMidiOutput() == identifier);
            result.add(item);
        };
        if (!inputs)
            add("No default output", {});
        for (const auto& d : inputs ? juce::MidiInput::getAvailableDevices()
                                    : juce::MidiOutput::getAvailableDevices())
            add(d.name, d.identifier);
        put(state, inputs ? "midiIn" : "midiOut", result);
    };
    midi(true);
    midi(false);
    return state;
}

inline String changeHardware(AudioIOControl& io, const Value& args,
                             const AudioIOSettings& original) {
    const auto current = hardware(io);
    const auto key = args["field"].toString(), value = args["value"].toString();
    const String stale = "Audio devices changed. Refresh and try again.";
    if (io.chosen() != original || key.isEmpty())
        return stale;
    if (key == "driverPanel" && io.hasControlPanel()) {
        io.showControlPanel();
        return {};
    }
    auto next = original;
    const auto& field = current[juce::Identifier(key)];
    if (auto* list = field.getArray()) {
        for (int i = 0; i < list->size(); ++i) {
            const auto& row = list->getReference(i);
            if (row["id"].toString() != value)
                continue;
            if (row["name"] != args["name"] || row["enabled"] != args["before"])
                return stale;
            const bool enable = !static_cast<bool>(row["enabled"]);
            if (key == "midiIn") {
                io.setMidiInputEnabled(value, enable);
                return {};
            }
            if (key == "midiOut") {
                io.setDefaultMidiOutput(value);
                return {};
            }
            auto& active = key == "ins" ? next.inputChannels : next.outputChannels;
            auto& mono = key == "ins" ? next.inputMonoChannels : next.outputMonoChannels;
            if (enable) {
                active.push_back(i);
                mono.push_back(i);
                std::sort(active.begin(), active.end());
            } else {
                std::erase(active, i);
                std::erase(mono, i);
            }
            return io.apply(next);
        }
        return stale;
    }
    const auto* choices = field["options"].getArray();
    if (!choices || !choices->contains(Value(value)) || field["value"] != args["before"])
        return stale;
    if (key == "rate")
        next.sampleRate = value.getDoubleValue();
    else if (key == "buffer")
        next.bufferSize = value.getIntValue();
    else if (key == "backend") {
        next = {};
        next.backend = value.toStdString();
        next.inputInterface = io.defaultInterface(value, true).toStdString();
        next.outputInterface = io.defaultInterface(value, false).toStdString();
    } else if (key == "input" || key == "output") {
        const bool single = io.isSingleInterfaceBackend(next.backend);
        if (single || key == "input")
            next.inputInterface = value.toStdString();
        if (single || key == "output")
            next.outputInterface = value.toStdString();
    } else
        return stale;
    if (key == "backend" || key == "input" || key == "output") {
        const auto keep = [&](auto& active, auto& mono, const auto& device, bool input) {
            const auto count = io.channelNames(next.backend, device, input).size();
            auto missing = [count](int i) { return i < 0 || i >= count; };
            std::erase_if(active, missing);
            std::erase_if(mono, missing);
            if (!input && active.empty() &&
                (key != "input" || io.isSingleInterfaceBackend(next.backend)))
                for (int i = 0; i < std::min(2, count); ++i)
                    active.push_back(i);
        };
        keep(next.inputChannels, next.inputMonoChannels, next.inputInterface, true);
        keep(next.outputChannels, next.outputMonoChannels, next.outputInterface, false);
    }
    return io.apply(next);
}
}  // namespace magda::ruin_settings

// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "plugins/compiled/MagdaTransientShaperCompiledPlugin.hpp"

#include "plugins/compiled/CompiledPluginRegistry.hpp"

namespace magda::daw::audio::compiled {

constexpr AliasSpec kAliases[] = {
    {"split_freq", 0, "Split Freq"},     {"low_attack", 1, "Low Attack"},
    {"low_sustain", 2, "Low Sustain"},   {"high_attack", 3, "High Attack"},
    {"high_sustain", 4, "High Sustain"}, {"speed", 5, "Speed"},
    {"soft_clip", 6, "Soft Clip"},       {"mix", 7, "Mix"},
    {"output", 8, "Output"},
};

constexpr const char* kLoadAliases[] = {"transient", "transient_shaper"};

const CompiledPluginSpec& getMagdaTransientShaperSpec() {
    static const CompiledPluginSpec kSpec{
        .pluginId = MagdaTransientShaperCompiledPlugin::xmlTypeName,
        .displayName = "Transient Shaper",
        .browserCategory = "Dynamics",
        .description =
            "Dual-band Linkwitz-Riley transient shaper with independent Low/High Attack and "
            "Sustain controls, adjustable detector Speed, and optional soft-clip protection.",
        .createDevice = [](const DevicePluginCreationContext&) -> std::unique_ptr<MagdaDevice> {
            return std::make_unique<MagdaTransientShaperCompiledPlugin>();
        },
        .aliases = kAliases,
        .aliasCount = static_cast<int>(sizeof(kAliases) / sizeof(kAliases[0])),
        .loadAliases = kLoadAliases,
        .loadAliasCount = static_cast<int>(sizeof(kLoadAliases) / sizeof(kLoadAliases[0])),
    };
    return kSpec;
}

}  // namespace magda::daw::audio::compiled

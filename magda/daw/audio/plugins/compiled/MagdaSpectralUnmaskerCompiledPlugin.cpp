// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "plugins/compiled/MagdaSpectralUnmaskerCompiledPlugin.hpp"

#include "plugins/compiled/CompiledPluginRegistry.hpp"

namespace magda::daw::audio::compiled {

constexpr AliasSpec kAliases[] = {
    {"amount", 0, "Amount"},     {"max_depth", 1, "Max Depth"},
    {"threshold", 2, "Threshold"}, {"low_cut", 3, "Low Cut"},
    {"high_cut", 4, "High Cut"}, {"attack", 5, "Attack"},
    {"release", 6, "Release"},   {"smooth", 7, "Smooth"},
    {"channel", 8, "Channel"},   {"output", 9, "Output"},
};

constexpr const char* kLoadAliases[] = {"unmask", "spectral_unmasker", "trackspacer"};

const CompiledPluginSpec& getMagdaSpectralUnmaskerSpec() {
    static const CompiledPluginSpec kSpec{
        .pluginId = MagdaSpectralUnmaskerCompiledPlugin::xmlTypeName,
        .displayName = "Spectral Unmasker",
        .browserCategory = "EQ",
        .description =
            "STFT sidechain spectral unmasker. Analyses an external sidechain key and dynamically "
            "carves only the colliding frequency bins within Low Cut..High Cut in Stereo, Mid, or "
            "Side mode, with time (Attack/Release) and frequency (Smooth) smoothing.",
        .createDevice = [](const DevicePluginCreationContext&) -> std::unique_ptr<MagdaDevice> {
            return std::make_unique<MagdaSpectralUnmaskerCompiledPlugin>();
        },
        .aliases = kAliases,
        .aliasCount = static_cast<int>(sizeof(kAliases) / sizeof(kAliases[0])),
        .loadAliases = kLoadAliases,
        .loadAliasCount = static_cast<int>(sizeof(kLoadAliases) / sizeof(kLoadAliases[0])),
    };
    return kSpec;
}

}  // namespace magda::daw::audio::compiled

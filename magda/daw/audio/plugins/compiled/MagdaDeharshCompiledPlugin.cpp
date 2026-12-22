// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "plugins/compiled/MagdaDeharshCompiledPlugin.hpp"

#include "plugins/compiled/CompiledPluginRegistry.hpp"

namespace magda::daw::audio::compiled {

constexpr AliasSpec kAliases[] = {
    {"depth", 0, "Depth"},         {"max_cut", 1, "Max Cut"},
    {"sharpness", 2, "Sharpness"}, {"low_cut", 3, "Low Cut"},
    {"high_cut", 4, "High Cut"},   {"attack", 5, "Attack"},
    {"release", 6, "Release"},     {"channel", 7, "Channel"},
    {"output", 8, "Output"},
};

constexpr const char* kLoadAliases[] = {"deharsh", "soothe", "resonance_suppressor"};

const CompiledPluginSpec& getMagdaDeharshSpec() {
    static const CompiledPluginSpec kSpec{
        .pluginId = MagdaDeharshCompiledPlugin::xmlTypeName,
        .displayName = "Resonance Suppressor",
        .browserCategory = "EQ",
        .description =
            "Self-adaptive STFT dynamic resonance suppressor. Automatically detects narrowband "
            "harsh spikes above the local spectral average within Low Cut..High Cut and notches "
            "them dynamically in Stereo, Mid, or Side mode without dulling broadband tone.",
        .createDevice = [](const DevicePluginCreationContext&) -> std::unique_ptr<MagdaDevice> {
            return std::make_unique<MagdaDeharshCompiledPlugin>();
        },
        .aliases = kAliases,
        .aliasCount = static_cast<int>(sizeof(kAliases) / sizeof(kAliases[0])),
        .loadAliases = kLoadAliases,
        .loadAliasCount = static_cast<int>(sizeof(kLoadAliases) / sizeof(kLoadAliases[0])),
    };
    return kSpec;
}

}  // namespace magda::daw::audio::compiled

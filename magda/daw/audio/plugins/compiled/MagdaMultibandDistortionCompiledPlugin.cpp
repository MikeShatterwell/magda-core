// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "plugins/compiled/MagdaMultibandDistortionCompiledPlugin.hpp"

#include "plugins/compiled/CompiledPluginRegistry.hpp"

namespace magda::daw::audio::compiled {

constexpr AliasSpec kAliases[] = {
    {"low_xover", 0, "Low Xover"},
    {"high_xover", 1, "High Xover"},
    {"low_mono", 2, "Low Mono"},
    {"disperser_amount", 3, "Disperser Amount"},
    {"disperser_freq", 4, "Disperser Freq"},
    {"disperser_pinch", 5, "Disperser Pinch"},
    {"low_mode", 6, "Low Mode"},
    {"low_drive", 7, "Low Drive"},
    {"low_mix", 8, "Low Mix"},
    {"low_level", 9, "Low Level"},
    {"mid_mode", 10, "Mid Mode"},
    {"mid_drive", 11, "Mid Drive"},
    {"mid_mix", 12, "Mid Mix"},
    {"mid_level", 13, "Mid Level"},
    {"high_mode", 14, "High Mode"},
    {"high_drive", 15, "High Drive"},
    {"high_mix", 16, "High Mix"},
    {"high_level", 17, "High Level"},
    {"mix", 18, "Mix"},
    {"output", 19, "Output"},
};

constexpr const char* kLoadAliases[] = {"mb_dist", "multiband_distortion", "disperser"};

const CompiledPluginSpec& getMagdaMultibandDistortionSpec() {
    static const CompiledPluginSpec kSpec{
        .pluginId = MagdaMultibandDistortionCompiledPlugin::xmlTypeName,
        .displayName = "Multiband Distortion",
        .browserCategory = "Distortion",
        .description =
            "3-band phase-coherent Linkwitz-Riley (24 dB/oct) multiband distortion with a "
            "16-stage all-pass disperser and Low Mono sub anchor. Per-band modes select "
            "<b>Clean</b>, <b>Tube</b>, <b>Diode</b>, <b>HardClip</b>, <b>Wavefold</b>, or "
            "<b>Bitcrush</b> with independent Drive, parallel Mix, and Level.",
        .createDevice = [](const DevicePluginCreationContext&) -> std::unique_ptr<MagdaDevice> {
            return std::make_unique<MagdaMultibandDistortionCompiledPlugin>();
        },
        .aliases = kAliases,
        .aliasCount = static_cast<int>(sizeof(kAliases) / sizeof(kAliases[0])),
        .loadAliases = kLoadAliases,
        .loadAliasCount = static_cast<int>(sizeof(kLoadAliases) / sizeof(kLoadAliases[0])),
    };
    return kSpec;
}

}  // namespace magda::daw::audio::compiled

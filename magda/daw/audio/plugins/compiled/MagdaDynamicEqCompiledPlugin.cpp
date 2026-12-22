// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "plugins/compiled/MagdaDynamicEqCompiledPlugin.hpp"

#include "plugins/compiled/CompiledPluginRegistry.hpp"

namespace magda::daw::audio::compiled {

constexpr AliasSpec kAliases[] = {
    {"band1_enabled", 0, "Band 1 Enabled"},     {"band1_type", 1, "Band 1 Type"},
    {"band1_channel", 2, "Band 1 Channel"},     {"band1_freq", 3, "Band 1 Freq"},
    {"band1_gain", 4, "Band 1 Gain"},           {"band1_q", 5, "Band 1 Q"},
    {"band1_range", 6, "Band 1 Range"},         {"band1_threshold", 7, "Band 1 Threshold"},
    {"band1_attack", 8, "Band 1 Attack"},       {"band1_release", 9, "Band 1 Release"},
    {"band1_source", 10, "Band 1 Source"},

    {"band2_enabled", 11, "Band 2 Enabled"},    {"band2_type", 12, "Band 2 Type"},
    {"band2_channel", 13, "Band 2 Channel"},    {"band2_freq", 14, "Band 2 Freq"},
    {"band2_gain", 15, "Band 2 Gain"},          {"band2_q", 16, "Band 2 Q"},
    {"band2_range", 17, "Band 2 Range"},        {"band2_threshold", 18, "Band 2 Threshold"},
    {"band2_attack", 19, "Band 2 Attack"},      {"band2_release", 20, "Band 2 Release"},
    {"band2_source", 21, "Band 2 Source"},

    {"band3_enabled", 22, "Band 3 Enabled"},    {"band3_type", 23, "Band 3 Type"},
    {"band3_channel", 24, "Band 3 Channel"},    {"band3_freq", 25, "Band 3 Freq"},
    {"band3_gain", 26, "Band 3 Gain"},          {"band3_q", 27, "Band 3 Q"},
    {"band3_range", 28, "Band 3 Range"},        {"band3_threshold", 29, "Band 3 Threshold"},
    {"band3_attack", 30, "Band 3 Attack"},      {"band3_release", 31, "Band 3 Release"},
    {"band3_source", 32, "Band 3 Source"},

    {"band4_enabled", 33, "Band 4 Enabled"},    {"band4_type", 34, "Band 4 Type"},
    {"band4_channel", 35, "Band 4 Channel"},    {"band4_freq", 36, "Band 4 Freq"},
    {"band4_gain", 37, "Band 4 Gain"},          {"band4_q", 38, "Band 4 Q"},
    {"band4_range", 39, "Band 4 Range"},        {"band4_threshold", 40, "Band 4 Threshold"},
    {"band4_attack", 41, "Band 4 Attack"},      {"band4_release", 42, "Band 4 Release"},
    {"band4_source", 43, "Band 4 Source"},

    {"band5_enabled", 44, "Band 5 Enabled"},    {"band5_type", 45, "Band 5 Type"},
    {"band5_channel", 46, "Band 5 Channel"},    {"band5_freq", 47, "Band 5 Freq"},
    {"band5_gain", 48, "Band 5 Gain"},          {"band5_q", 49, "Band 5 Q"},
    {"band5_range", 50, "Band 5 Range"},        {"band5_threshold", 51, "Band 5 Threshold"},
    {"band5_attack", 52, "Band 5 Attack"},      {"band5_release", 53, "Band 5 Release"},
    {"band5_source", 54, "Band 5 Source"},

    {"band6_enabled", 55, "Band 6 Enabled"},    {"band6_type", 56, "Band 6 Type"},
    {"band6_channel", 57, "Band 6 Channel"},    {"band6_freq", 58, "Band 6 Freq"},
    {"band6_gain", 59, "Band 6 Gain"},          {"band6_q", 60, "Band 6 Q"},
    {"band6_range", 61, "Band 6 Range"},        {"band6_threshold", 62, "Band 6 Threshold"},
    {"band6_attack", 63, "Band 6 Attack"},      {"band6_release", 64, "Band 6 Release"},
    {"band6_source", 65, "Band 6 Source"},

    {"knee", 66, "Knee"},                       {"ratio", 67, "Ratio"},
    {"detector", 68, "Detector"},               {"output", 69, "Output"},
};

constexpr const char* kLoadAliases[] = {"dyneq", "dynamic_eq", "dynamiceq"};

const CompiledPluginSpec& getMagdaDynamicEqSpec() {
    static const CompiledPluginSpec kSpec{
        .pluginId = MagdaDynamicEqCompiledPlugin::xmlTypeName,
        .displayName = "Dynamic EQ",
        .browserCategory = "EQ",
        .description =
            "Built-in 6-band dynamic equaliser with per-band Mid/Side processing and external "
            "sidechain ducking. Uses Cytomic TPT state-variable filters modulated by per-band "
            "bandpass RMS/Peak envelope followers. Set Range negative to duck on peaks or "
            "sidechain activity, positive to boost dynamically, or 0 dB for static EQ.",
        .createDevice = [](const DevicePluginCreationContext&) -> std::unique_ptr<MagdaDevice> {
            return std::make_unique<MagdaDynamicEqCompiledPlugin>();
        },
        .aliases = kAliases,
        .aliasCount = static_cast<int>(sizeof(kAliases) / sizeof(kAliases[0])),
        .loadAliases = kLoadAliases,
        .loadAliasCount = static_cast<int>(sizeof(kLoadAliases) / sizeof(kLoadAliases[0])),
    };
    return kSpec;
}

}  // namespace magda::daw::audio::compiled

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>

#include "../../project/ProjectInfo.hpp"
#include "../dialogs/ExportAudioDialog.hpp"
#include "../dialogs/ExportFormats.hpp"
#include "../dialogs/ExportMidiDialog.hpp"
#include "../dialogs/ProjectFormatChoices.hpp"

namespace magda::ruin_project {
// Convert the desktop wire format without opening windows or touching a live project.
inline juce::var settings(const ProjectInfo& info) {
    juce::var result(new juce::DynamicObject());
    auto& obj = *result.getDynamicObject();
    obj.setProperty("bars", info.timelineLengthBars);
    obj.setProperty("rate", info.sampleRate);
    obj.setProperty("depth", info.renderBitDepth);
    obj.setProperty("bounce", info.bounceBitDepth);
    juce::Array<juce::var> fields;
    for (const auto& field : kProjectMetadataFields) {
        juce::var item(new juce::DynamicObject());
        item.getDynamicObject()->setProperty("key", field.key);
        item.getDynamicObject()->setProperty("label", field.element);
        item.getDynamicObject()->setProperty("text", info.metadata.*field.member);
        fields.add(item);
    }
    obj.setProperty("fields", fields);
    return result;
}

template <typename T, size_t N> inline bool contains(const T (&allowed)[N], int value) {
    return std::find(std::begin(allowed), std::end(allowed), value) != std::end(allowed);
}

inline bool applySettings(const juce::var& data, ProjectInfo& info) {
    using namespace daw::ui;
    const int bars = data["bars"], rate = data["rate"], depth = data["depth"],
              bounce = data["bounce"];
    const auto* fields = data["fields"].getArray();
    if (!fields || fields->size() != static_cast<int>(kProjectMetadataFields.size()) ||
        (bars != info.timelineLengthBars && (bars < 16 || bars > 4096 || bars % 16 != 0)) ||
        (rate != info.sampleRate && !contains(kProjectSampleRates, rate)) ||
        (depth != info.renderBitDepth && !contains(kProjectBitDepths, depth)) ||
        (bounce != info.bounceBitDepth && !contains(kProjectBitDepths, bounce)))
        return false;
    auto metadata = info.metadata;
    int i = 0;
    for (const auto& field : kProjectMetadataFields) {
        const auto& item = fields->getReference(i++);
        if (item["key"].toString() != field.key || !item["text"].isString())
            return false;
        metadata.*field.member = item["text"].toString().trim();
    }
    info.metadata = std::move(metadata);
    info.timelineLengthBars = bars;
    info.sampleRate = rate;
    info.renderBitDepth = depth;
    info.bounceBitDepth = bounce;
    return true;
}

template <typename Range>
inline std::optional<Range> range(const juce::var& data, BeatRange selection, bool looping) {
    const auto name = data["range"].toString();
    if (name == "song")
        return Range::EntireSong;
    if (name == "loop" && looping)
        return Range::LoopRegion;
    if (name == "selection" && selection.isValid() &&
        std::abs(selection.start.value - static_cast<double>(data["start"])) < 1.0e-8 &&
        std::abs(selection.end.value - static_cast<double>(data["end"])) < 1.0e-8)
        return Range::TimeSelection;
    return {};
}

inline std::optional<ExportAudioDialog::Settings> audio(const juce::var& data, BeatRange selection,
                                                        bool looping,
                                                        const std::vector<TrackId>& tracks) {
    const auto region = range<ExportAudioDialog::ExportRange>(data, selection, looping);
    ExportAudioDialog::Settings out;
    out.format = data["format"].toString();
    const int rate = data["rate"], lead = data["lead"];
    if (!region || out.format != normaliseExportFormat(out.format) || lead < 0 || lead > 20 ||
        (rate != 44100 && rate != 48000 && rate != 96000 && rate != 192000) ||
        (out.format == "MP3" && rate > 48000))
        return {};
    out.exportRange = *region;
    out.sampleRate = rate;
    out.leadInSilence = lead / 10.0;
    out.dither = OfflineRenderDither::None;
    if (out.format == "MP3") {
        const int item = data["mp3"];
        const auto q = mp3QualityForItemId(item);
        if (q.vbrQuality ? !contains(kMp3VbrLevels, *q.vbrQuality)
                         : !contains(kMp3CbrBitratesKbps, q.bitrateKbps))
            return {};
        out.vbrQuality = q.vbrQuality;
        out.bitrateKbps = q.bitrateKbps;
    } else if (out.format == "OPUS") {
        out.bitrateKbps = data["opus"];
        if (!contains(kExportBitratesKbps, out.bitrateKbps))
            return {};
    } else {
        out.bitDepth = data["depth"];
        const auto depths = exportBitDepthsFor(out.format);
        if (std::find(depths.begin(), depths.end(), out.bitDepth) == depths.end())
            return {};
        const int dither = data["dither"];
        if (dither < 0 || dither > 2)
            return {};
        if (out.bitDepth < 32 && dither)
            out.dither = dither == 1 ? OfflineRenderDither::Tpdf : OfflineRenderDither::Shaped;
    }
    out.normalize = data["normalize"];
    out.realTimeRender = data["realtime"];
    out.stems = data["stems"];
    out.stemTrackEffects = data["fx"];
    if (out.stems && static_cast<bool>(data["selected"])) {
        const auto* ids = data["tracks"].getArray();
        if (tracks.empty() || !ids || ids->size() != static_cast<int>(tracks.size()))
            return {};
        int i = 0;
        for (const auto track : tracks)
            if (static_cast<int>(ids->getReference(i++)) != track)
                return {};
        out.stemTrackIds = tracks;
    }
    return out;
}
}  // namespace magda::ruin_project

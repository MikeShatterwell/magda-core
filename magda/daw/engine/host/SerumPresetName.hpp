// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace magda::daw::engine_host {

// Serum 2 keeps the patch name in the controller's uncompressed XferJson header.
// Never substitute the processor's hash or the path of a host preset.
inline juce::String serumPresetName(const juce::MemoryBlock& state) {
    if (state.isEmpty() || state.getSize() > 0x7fffffff)
        return {};
    const auto xml = juce::AudioProcessor::getXmlFromBinary(state.getData(),
                                                           static_cast<int>(state.getSize()));
    const auto* controller = xml ? xml->getChildByName("IEditController") : nullptr;
    juce::MemoryBlock bytes;
    if (!controller || !bytes.fromBase64Encoding(controller->getAllSubText()) ||
        bytes.getSize() < 17 || std::memcmp(bytes.getData(), "XferJson", 9) != 0)
        return {};
    const auto* data = static_cast<const char*>(bytes.getData());
    const auto length = juce::ByteOrder::littleEndianInt64(data + 9);
    if (length == 0 || length > bytes.getSize() - 17 || length > 1024 * 1024)
        return {};
    auto header = juce::JSON::parse(juce::String::fromUTF8(data + 17, static_cast<int>(length)));
    if (header["product"].toString() != "Serum2" || !header["presetName"].isString())
        return {};
    return header["presetName"].toString().trim();
}

inline juce::String followSerumName(const juce::String& track, const juce::String& previous,
                                   const juce::String& current) {
    if (previous.isEmpty() || current.isEmpty() || current == previous)
        return track;
    if (track == previous || track.endsWith(" / " + previous) || track.endsWith(" | " + previous))
        return track.dropLastCharacters(previous.length()) + current;
    return track;
}

}  // namespace magda::daw::engine_host

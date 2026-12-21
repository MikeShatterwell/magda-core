// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include "../components/common/PreviewOutputCallback.hpp"
#include "RuinSettings.hpp"

namespace magda::ruin_media {
using File = juce::File;
inline bool isAudio(const File& file) {
    return file.hasFileExtension("wav;aif;aiff;flac;ogg;mp3");
}

// Plain transport service, with the studio's configured preview stereo pair.
struct Preview {
    juce::AudioFormatManager formats;
    juce::TimeSliceThread readerThread{"MAGDA sample preview"};
    juce::AudioTransportSource transport;
    juce::AudioSourcePlayer player;
    PreviewOutputCallback output;
    std::unique_ptr<juce::AudioFormatReaderSource> source;
    juce::AudioBuffer<float> recent;
    std::unique_ptr<juce::MemoryAudioSource> memory;
    AudioIOControl& io;
    explicit Preview(AudioIOControl& device) : io(device) {
        formats.registerBasicFormats();
        readerThread.startThread();
        player.setSource(&transport);
        output.setSource(&player);
        io.addCallback(&output);
    }
    ~Preview() {
        io.removeCallback(&output);
        player.setSource(nullptr);
        transport.setSource(nullptr);
    }
    double play(const File& file, float gain) {
        transport.stop();
        transport.setSource(nullptr);
        source.reset();
        if (!file.existsAsFile() || !isAudio(file))
            return 0;
        auto* reader = formats.createReaderFor(file);
        if (!reader)
            return 0;
        source = std::make_unique<juce::AudioFormatReaderSource>(reader, true);
        transport.setSource(source.get(), 32768, &readerThread, reader->sampleRate);
        transport.setGain(juce::jlimit(0.f, 1.f, gain));
        transport.start();
        return transport.getLengthInSeconds();
    }
};

// Enumerate off the UI thread. An old request can never replace a newer list.
inline juce::var list(const File& dir, const std::atomic<int>& generation, int request) {
    juce::var result(new juce::DynamicObject());
    auto& o = *result.getDynamicObject();
    o.setProperty("kind", "library");
    o.setProperty("path", dir.getFullPathName());
    o.setProperty("parent", dir.getParentDirectory().getFullPathName());
    if (!dir.isDirectory()) {
        o.setProperty("error", "Folder unavailable. Choose another location.");
        return result;
    }
    juce::Array<juce::var> entries;
    for (const auto& item : juce::RangedDirectoryIterator(
             dir, false, "*", File::findFilesAndDirectories | File::ignoreHiddenFiles)) {
        if (generation != request)
            return {};
        const auto file = item.getFile();
        if (!item.isDirectory() && !isAudio(file))
            continue;
        juce::var entry(new juce::DynamicObject());
        auto& row = *entry.getDynamicObject();
        row.setProperty("name", file.getFileName());
        row.setProperty("dir", item.isDirectory());
        row.setProperty("path", file.getFullPathName());
        if (!item.isDirectory())
            row.setProperty("size", File::descriptionOfSizeInBytes(item.getFileSize()));
        entries.add(entry);
    }
    o.setProperty("entries", std::move(entries));
    return result;
}
inline void locations(juce::var& result) {
    auto& cfg = Config::getInstance();
    juce::StringArray roots;
    roots.addIfNotAlreadyThere(
        File::getSpecialLocation(File::userMusicDirectory).getFullPathName());
    roots.addIfNotAlreadyThere(File::getSpecialLocation(File::userHomeDirectory).getFullPathName());
    for (auto& path : cfg.getBrowserFavorites())
        roots.addIfNotAlreadyThere(juce::String(path));
    juce::Array<File> drives;
    File::findFileSystemRoots(drives);
    for (const auto& drive : drives)
        roots.addIfNotAlreadyThere(drive.getFullPathName());
    juce::Array<juce::var> values;
    for (const auto& path : roots)
        values.add(path);
    result.getDynamicObject()->setProperty("roots", values);
    result.getDynamicObject()->setProperty("auto", cfg.getBrowserAutoPreview());
}
}  // namespace magda::ruin_media

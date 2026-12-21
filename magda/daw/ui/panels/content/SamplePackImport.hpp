// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <filesystem>

#include "../../utils/AudioFileTypes.hpp"

namespace magda::daw::ui::samplepacks {

struct Pack {
    juce::File folder;
    juce::String error;
    bool audio = false;
    bool midi = false;
};

inline juce::File library() {
    return juce::File::getSpecialLocation(juce::File::userMusicDirectory)
        .getChildFile("MAGDA")
        .getChildFile("Sample Packs");
}

inline bool pin(std::vector<std::string>& folders, const juce::File& root) {
    for (const auto& path : folders)
        if (juce::File(path) == root)
            return false;
    folders.push_back(root.getFullPathName().toStdString());
    return true;
}

inline bool validPath(const juce::String& path) {
    if (path.isEmpty() || path.startsWithChar('/') || path.containsAnyOf(":\\"))
        return false;
    for (const auto& part : juce::StringArray::fromTokens(path, "/", ""))
        if (part.isEmpty() || part.endsWithChar('.') || part.endsWithChar(' ') ||
            juce::File::createLegalFileName(part) != part)
            return false;
    return true;
}

// Run on the import worker. Existing folders are linked in place. Never merge an
// archive into a user's directory, even if the archive has the same name.
inline Pack importPack(const juce::File& source, const juce::File& destination,
                       const std::atomic<bool>& cancelled,
                       const std::function<void(int)>& progress = {}) {
    const auto fail = [](const juce::String& reason) { return Pack{{}, reason}; };
    if (cancelled)
        return {};
    if (source.isDirectory()) {
        for (const auto& entry : juce::RangedDirectoryIterator(
                 source, true, "*", juce::File::findFiles | juce::File::ignoreHiddenFiles,
                 juce::File::FollowSymlinks::no)) {
            if (cancelled)
                return {};
            auto file = entry.getFile();
            if (isAudioFile(file) || isMidiFile(file))
                return {source, {}, isAudioFile(file), isMidiFile(file)};
        }
        return fail("No supported audio or MIDI files found.");
    }
    if (!source.existsAsFile() || !source.hasFileExtension("zip"))
        return fail("Choose a folder or ZIP file.");

    juce::ZipFile zip(source);
    if (zip.getNumEntries() == 0)
        return fail("Empty or unreadable ZIP. Try extracting it first.");
    Pack result;
    std::vector<int> entries;
    juce::int64 bytes = 0;
    for (int i = 0; i < zip.getNumEntries(); ++i) {
        if (cancelled)
            return {};
        const auto& entry = *zip.getEntry(i);
        const auto path = entry.filename.replaceCharacter('\\', '/');
        if (path.startsWith("__MACOSX/") ||
            path.fromLastOccurrenceOf("/", false, false).startsWith("._"))
            continue;
        if (!isAudioFile(path) && !isMidiFile(path))
            continue;
        if (entry.isSymbolicLink || !validPath(path) || entry.uncompressedSize < 0)
            return fail("The ZIP contains an unsafe path or link.");
        result.audio |= isAudioFile(path);
        result.midi |= isMidiFile(path);
        entries.push_back(i);
        bytes += entry.uncompressedSize;
    }
    if (entries.empty())
        return fail("No supported audio or MIDI files in this ZIP.");
    if (auto status = destination.createDirectory(); status.failed())
        return fail(status.getErrorMessage());
    const auto freeSpace = destination.getBytesFreeOnVolume();
    if (freeSpace > 0 && bytes > freeSpace)
        return fail("Not enough free space for " + juce::File::descriptionOfSizeInBytes(bytes) +
                    ".");
    auto name = juce::File::createLegalFileName(source.getFileNameWithoutExtension()).trim();
    if (!validPath(name))
        name = "Sample Pack";
    const auto target = destination.getChildFile(name);
    if (target.exists())
        return fail("Already exists. Open the folder or rename the ZIP.\n" +
                    target.getFullPathName());

    const auto stage = destination.getChildFile(".import-" + juce::Uuid().toString());
    const auto native = [](const juce::File& file) {
        return std::filesystem::u8path(file.getFullPathName().toStdString());
    };
    std::error_code ec;
    if (!std::filesystem::create_directory(native(stage), ec))
        return fail("Cannot create a folder in " + destination.getFullPathName());
    struct Cleanup {
        juce::File folder;
        ~Cleanup() {
            if (folder != juce::File{})
                folder.deleteRecursively(false);
        }
    } cleanup{stage};
    int completed = 0;
    for (int index : entries) {
        if (cancelled)
            return {};
        const auto& entry = *zip.getEntry(index);
        const auto output = stage.getChildFile(entry.filename.replaceCharacter('\\', '/'));
        if (!output.isAChildOf(stage) || output.exists())
            return fail("Invalid or duplicate file name: " + entry.filename);
        auto status = zip.uncompressEntry(index, stage, juce::ZipFile::OverwriteFiles::no,
                                          juce::ZipFile::FollowSymlinks::no);
        if (status.failed() || !output.existsAsFile() || output.getSize() != entry.uncompressedSize)
            return fail("Could not unpack " + entry.filename + ". " + status.getErrorMessage());
        ++completed;
        if (progress)
            progress(static_cast<int>(100.0 * completed / entries.size()));
    }
    if (cancelled)
        return {};
    std::filesystem::rename(native(stage), native(target), ec);
    if (ec)
        return fail("Could not finish importing " + target.getFullPathName());
    cleanup.folder = juce::File{};
    result.folder = target;
    return result;
}
}  // namespace magda::daw::ui::samplepacks

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include "../../media_db/MediaDatabase.hpp"
#include "../../media_db/MediaDbContext.hpp"
#include "../../media_db/MediaDbMetadata.hpp"
#include "../../media_db/MediaDbQuery.hpp"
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
    void stop() {
        transport.stop();
        transport.setSource(nullptr);
        source.reset();
    }
    double play(const File& file, float gain) {
        stop();
        if (!file.existsAsFile() || !isAudio(file))
            return 0;
        return play(std::unique_ptr<juce::AudioFormatReader>(formats.createReaderFor(file)), gain);
    }
    double play(std::unique_ptr<juce::AudioFormatReader> reader, float gain) {
        stop();
        if (!reader || reader->lengthInSamples <= 0 || reader->sampleRate <= 0)
            return 0;
        const auto rate = reader->sampleRate;
        source = std::make_unique<juce::AudioFormatReaderSource>(reader.release(), true);
        transport.setSource(source.get(), 32768, &readerThread, rate);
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
        if (!item.isDirectory()) {
            row.setProperty("size", File::descriptionOfSizeInBytes(item.getFileSize()));
            row.setProperty("bytes", item.getFileSize());
        }
        entries.add(entry);
    }
    o.setProperty("entries", std::move(entries));
    return result;
}
template <typename Row> inline juce::var metadata(const Row& row) {
    using namespace ruin_settings;
    auto result = object();
    put(result, "family", String(row.family));
    put(result, "shape", String(row.shape));
    put(result, "bpm",
        row.bpm ? String(*row.bpm, 6).trimCharactersAtEnd("0").trimCharactersAtEnd(".") : String{});
    put(result, "root", String(row.keyRoot.value_or("")));
    put(result, "scale", String(row.keyScale.value_or("")));
    juce::StringArray tags;
    for (const auto& tag : row.tags)
        tags.addIfNotAlreadyThere(String(tag).trim());
    tags.sort(false);
    put(result, "tags", tags.joinIntoString(", "));
    return result;
}
inline bool editMetadata(media::MediaDatabase& db, const juce::var& edit) {
    auto row = media::getEditableMediaRow(db, static_cast<juce::int64>(edit["id"]));
    if (!row || juce::String(row->path.wstring().c_str()) != edit["path"].toString())
        return false;
    const auto current = metadata(*row);
    media::BulkEditableMediaUpdate patch;
    bool changed = false;
    for (auto field : {"family", "shape", "bpm", "root", "scale", "tags"}) {
        if (current[field] != edit["before"][field] || !edit["after"][field].isString())
            return false;
        const auto text = edit["after"][field].toString().trim();
        if (text == current[field].toString())
            continue;
        changed = true;
        const juce::String key(field);
        if (key == "tags") {
            auto tags = juce::StringArray::fromTokens(text, ",", "");
            tags.trim();
            tags.removeEmptyStrings();
            tags.removeDuplicates(true);
            if (tags.size() > 64)
                return false;
            patch.tags.emplace();
            for (const auto& tag : tags) {
                if (tag.length() > 64)
                    return false;
                patch.tags->push_back(tag.toStdString());
            }
        } else {
            if (text.isEmpty() || text.length() > 80 || text.containsAnyOf("\r\n"))
                return false;
            if (key == "bpm") {
                const double bpm = text.getDoubleValue();
                if (!text.containsOnly("0123456789.") ||
                    text.indexOfChar('.') != text.lastIndexOfChar('.') || !(bpm >= 1 && bpm <= 999))
                    return false;
                patch.bpm = bpm;
            } else if (key == "root")
                patch.keyRoot = text.toStdString();
            else if (key == "scale")
                patch.keyScale = text.toStdString();
            else if (key == "shape")
                patch.shape = text.toStdString();
            else if (key == "family")
                patch.family = text.toStdString();
        }
    }
    return !changed || media::updateEditableMediaRows(db, {row->fileId}, patch, &*row) == 1;
}
inline juce::var database(const juce::var& args, const std::atomic<int>& generation, int request,
                          const std::filesystem::path& dbPath) {
    using namespace ruin_settings;
    auto result = object();
    put(result, "kind", "library");
    put(result, "indexed", true);
    put(result, "path", args["path"]);
    try {
        if (!std::filesystem::exists(dbPath)) {
            put(result, "error", "No media index yet. Browse folders to find samples.");
            return result;
        }
        media::MediaDatabase db(dbPath);
        if (generation != request)
            return {};
        if (args["edit"].isObject()) {
            const bool saved = editMetadata(db, args["edit"]);
            put(result, "saved", saved);
            if (!saved)
                put(result, "error", "No changes saved. Check the latest values and try again.");
        }
        media::QueryFilters filters;
        filters.kind = "audio";
        const auto shape = args["shape"].toString();
        if (shape.isNotEmpty())
            filters.shape = shape.toStdString();
        auto text = args["query"].toString().trim();
        std::optional<std::string> phrase;
        if (text.isNotEmpty()) {
            if (args["tags"])
                filters.tags = text.toStdString();
            else
                phrase = text.toStdString();
        }
        const int offset = juce::jlimit(0, 10000000, static_cast<int>(args["offset"]));
        media::MediaDbQuery query(db, nullptr, nullptr);
        const auto seed = static_cast<juce::int64>(args["seed"]);
        auto hits = seed > 0 ? query.similarTo(seed, filters, 65, offset)
                             : query.search(phrase, filters, 65, offset);
        if (generation != request)
            return {};
        put(result, "more", hits.size() > 64);
        juce::Array<Value> items;
        for (const auto& hit : hits) {
            if (items.size() == 64)
                break;
            auto v = object();
            const auto path = juce::String(hit.path.wstring().c_str());
            if (!File::isAbsolutePath(path))
                continue;
            const File file(path);
            put(v, "id", static_cast<juce::int64>(hit.fileId));
            put(v, "path", path);
            put(v, "name",
                hit.displayName && !hit.displayName->empty() ? juce::String(*hit.displayName)
                                                             : file.getFileName());
            put(v, "size",
                hit.bpm ? juce::String(*hit.bpm, 1) + " BPM"
                        : File::descriptionOfSizeInBytes(hit.sizeBytes));
            juce::StringArray fields;
            for (auto& part :
                 {hit.family, hit.shape, hit.keyRoot.value_or(""), hit.keyScale.value_or("")})
                if (!part.empty())
                    fields.add(juce::String(part));
            for (const auto& tag : hit.tags)
                fields.addIfNotAlreadyThere(juce::String(tag));
            put(v, "bytes", static_cast<juce::int64>(hit.sizeBytes));
            put(v, "detail", fields.joinIntoString("  /  "));
            put(v, "metadata", metadata(hit));
            items.add(v);
        }
        put(result, "entries", items);
        if (items.isEmpty() && seed > 0)
            put(result, "error", "No similar indexed samples. Similarity needs analyzed audio.");
    } catch (const std::exception&) {
        put(result, "error", "Unable to search this index. Check the query and media database.");
    }
    return result;
}
inline void locations(juce::var& result) {
    auto& cfg = Config::getInstance();
    juce::StringArray roots;
    roots.addIfNotAlreadyThere(
        File::getSpecialLocation(File::userMusicDirectory).getFullPathName());
    roots.addIfNotAlreadyThere(File::getSpecialLocation(File::userHomeDirectory).getFullPathName());
    const auto favorites = cfg.getBrowserFavorites();
    const auto current = result["path"].toString().toStdString();
    result.getDynamicObject()->setProperty("favorite", std::ranges::find(favorites, current) !=
                                                           favorites.end());
    for (auto& path : favorites)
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

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <juce_audio_formats/juce_audio_formats.h>

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>

#include "../../audio/analysis/FundamentalPitch.hpp"
#include "../../media_db/PathRules.hpp"
#include "RuinSettings.hpp"

namespace magda::ruin_samples {
struct Details {
    /// The file's modification time, or 0 when it is gone.
    juce::int64 stamp = 0, checked = 0;
    double seconds = 0, rate = 0;
    int channels = 0;
    std::optional<fundamental::Pitch> pitch;
    /// The key the file's own name states, such as "F#" or "A minor".
    juce::String named;
    juce::var peaks;
};

/// Reads a file's length, waveform and pitch. Slow, so never on the message thread.
inline Details analyse(const juce::File& file) {
    static constexpr int kBins = 240;
    Details out;
    out.checked = juce::Time::currentTimeMillis();
    if (!file.existsAsFile())
        return out;
    out.stamp = file.getLastModificationTime().toMilliseconds();
    try {
        const std::filesystem::path path(file.getFullPathName().toWideCharPointer());
        if (const auto key = media::parseKeyFromPath(path))
            out.named = juce::String(key->root) +
                        (key->scale ? " " + juce::String(*key->scale) : juce::String());
    } catch (const std::exception&) {
        // A name outside the system code page has no key to read.
    }
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (!reader || reader->lengthInSamples <= 0 || reader->sampleRate <= 0 ||
        reader->numChannels == 0)
        return out;
    out.rate = reader->sampleRate;
    out.channels = static_cast<int>(reader->numChannels);
    const auto length = reader->lengthInSamples;
    out.seconds = static_cast<double>(length) / out.rate;

    const bool whole = out.seconds <= 12;
    const auto count = static_cast<int>(whole ? length : static_cast<juce::int64>(out.rate * 4));
    juce::AudioBuffer<float> audio(juce::jmin(2, out.channels), count);
    if (!reader->read(&audio, 0, count, 0, true, true))
        return out;
    juce::Array<juce::var> peaks;
    peaks.ensureStorageAllocated(kBins);
    for (int i = 0; i < kBins; ++i) {
        const auto from = length * i / kBins, to = juce::jmax(from + 1, length * (i + 1) / kBins);
        float peak = 0;
        if (whole) {
            for (int c = 0; c < audio.getNumChannels(); ++c)
                peak = juce::jmax(peak, audio.getMagnitude(c, static_cast<int>(from),
                                                           static_cast<int>(to - from)));
        } else {
            juce::Range<float> levels[2];
            reader->readMaxLevels(from, juce::jmin<juce::int64>(2048, to - from), levels,
                                  audio.getNumChannels());
            for (const auto& level : levels)
                peak = juce::jmax(peak, std::abs(level.getStart()), std::abs(level.getEnd()));
        }
        peaks.add(juce::roundToInt(juce::jlimit(0.f, 1.f, peak) * 255));
    }
    out.peaks = peaks;
    if (audio.getNumChannels() == 2) {
        audio.addFrom(0, 0, audio, 1, 0, count);
        audio.applyGain(0, 0, count, 0.5f);
    }
    out.pitch =
        fundamental::detect({audio.getReadPointer(0), static_cast<size_t>(count)}, out.rate);
    return out;
}

inline void describe(juce::var& row, const Details& d, int bins = 240) {
    using ruin_settings::put;
    put(row, "missing", d.stamp == 0);
    put(row, "seconds", d.seconds);
    put(row, "rate", d.rate);
    put(row, "channels", d.channels);
    put(row, "named", d.named);
    if (d.pitch) {
        put(row, "note", d.pitch->note);
        put(row, "agreement", d.pitch->agreement);
    }
    const auto* all = d.peaks.getArray();
    if (!all || bins >= all->size())
        return put(row, "peaks", d.peaks);
    juce::Array<juce::var> fewer;
    for (int i = 0; i < bins; ++i) {
        int peak = 0;
        for (int k = i * all->size() / bins; k < (i + 1) * all->size() / bins; ++k)
            peak = juce::jmax(peak, static_cast<int>((*all)[k]));
        fewer.add(peak);
    }
    put(row, "peaks", fewer);
}

/// What is known about sample files, shared by every window.
class Cache {
  public:
    using Ptr = std::shared_ptr<const Details>;

    ~Cache() {
        closing = true;
        single.removeAllJobs(true, 10000);
        folders.removeAllJobs(true, 10000);
    }
    Ptr find(const juce::String& path) const {
        const std::scoped_lock lock(mutex);
        const auto found = known.find(path);
        return found == known.end() ? nullptr : found->second;
    }
    /// The file's details, read now unless they are still right. Call from a worker.
    Ptr read(const juce::File& file) {
        const auto path = file.getFullPathName();
        const auto old = find(path);
        const auto stamp =
            file.existsAsFile() ? file.getLastModificationTime().toMilliseconds() : 0;
        auto next = old && old->stamp == stamp ? *old : analyse(file);
        next.checked = juce::Time::currentTimeMillis();
        const auto kept = std::make_shared<const Details>(std::move(next));
        const std::scoped_lock lock(mutex);
        if (known.size() > 20000)
            known.clear();
        known[path] = kept;
        if (!old || old->stamp != stamp)
            ++changes;
        return kept;
    }
    /// Look at a file in the background when it is new or was last checked a while ago.
    void want(const juce::File& file) {
        const auto path = file.getFullPathName();
        const auto old = find(path);
        if (old && juce::Time::currentTimeMillis() - old->checked < 2000)
            return;
        {
            const std::scoped_lock lock(mutex);
            if (!asked.insert(path).second)
                return;
        }
        single.addJob([this, file, path] {
            if (!closing)
                read(file);
            const std::scoped_lock lock(mutex);
            asked.erase(path);
        });
    }
    /// Describes a listing's files a few at a time, until @p wanted says no.
    void list(const juce::StringArray& paths, std::function<bool()> wanted,
              std::function<void(juce::var)> ready) {
        const auto next = std::make_shared<std::atomic<int>>(0);
        for (int worker = 0; worker < folders.getNumThreads(); ++worker)
            folders.addJob([this, paths, wanted, ready, next] {
                for (;;) {
                    juce::Array<juce::var> items;
                    const auto start = juce::Time::getMillisecondCounter();
                    // Send often enough that the list fills in as one watches.
                    while (juce::Time::getMillisecondCounter() - start < 120 && items.size() < 64) {
                        if (closing || !wanted())
                            return;
                        const int i = (*next)++;
                        if (i >= paths.size())
                            break;
                        const auto details = read(juce::File(paths[i]));
                        auto row = ruin_settings::object();
                        ruin_settings::put(row, "path", paths[i]);
                        describe(row, *details, 120);
                        items.add(row);
                    }
                    if (items.isEmpty())
                        return;
                    ready(items);
                }
            });
    }
    /// Counts up whenever something new is known.
    int version() const {
        return changes;
    }

  private:
    mutable std::mutex mutex;
    std::map<juce::String, Ptr> known;
    std::set<juce::String> asked;
    std::atomic<int> changes{0};
    std::atomic<bool> closing{false};
    juce::ThreadPool single{1}, folders{2};
};
}  // namespace magda::ruin_samples

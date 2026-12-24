// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <tuple>
#include <vector>

#include "../../api/remote_changes.hpp"
#include "RuinClips.hpp"

namespace magda::ruin_projection {
// What the change source reported, and the newest revision it has reported up to.
class Topics {
    std::array<std::uint64_t, remote::TOPIC_COUNT> seen{};
    std::array<remote::Revision, remote::TOPIC_COUNT> marked{};
    std::uint64_t serial = 0, resets = 0;
    std::optional<remote::Revision> reported;

  public:
    struct Stamp {
        std::uint64_t serial = 0;
        remote::Revision revision = 0;
        bool valid = false;
    };
    void note(const std::vector<remote::ChangeSource::Change>& changes, remote::Revision current) {
        ++serial;
        for (const auto& change : changes) {
            const auto i = static_cast<std::size_t>(change.topic);
            if (i >= seen.size())
                continue;
            seen[i] = serial;
            marked[i] = std::max(marked[i], change.revision);
            if (change.reset)
                resets = serial;
        }
        reported = current;
    }
    Stamp stamp(remote::Revision revision) const {
        return {serial, revision, true};
    }
    // A handler marks its topics one revision ahead, before it commits. Count those too.
    bool moved(std::initializer_list<remote::Topic> topics, const Stamp& since) const {
        if (!since.valid || resets > since.serial)
            return true;
        for (const auto topic : topics) {
            const auto i = static_cast<std::size_t>(topic);
            if (seen[i] > since.serial || marked[i] > since.revision)
                return true;
        }
        return false;
    }
    // True once every bump up to this revision has had its topics reported.
    bool settled(remote::Revision revision) const {
        return reported == revision;
    }
};

// Peaks of one source range, kept until the thumbnail behind them is replaced.
class Peaks {
    struct Entry {
        const void* thumb = nullptr;
        juce::int64 hash = 0;
        double total = 0;
        juce::var bins;
        bool used = false;
    };
    std::map<std::tuple<juce::String, double, double>, Entry> entries;

  public:
    static constexpr int bins = 256;
    template <typename Thumb>
    juce::var read(const juce::String& path, double start, double length, const Thumb& thumb) {
        auto& entry = entries[std::make_tuple(path, start, length)];
        entry.used = true;
        if (entry.bins.isArray() && entry.thumb == &thumb && entry.hash == thumb.getHashCode() &&
            entry.total == thumb.getTotalLength())
            return entry.bins;
        juce::Array<juce::var> values;
        values.ensureStorageAllocated(bins);
        for (int i = 0; i < bins; ++i) {
            float peak = 0;
            for (int c = 0; c < juce::jmin(2, thumb.getNumChannels()); ++c) {
                float low = 0, high = 0;
                thumb.getApproximateMinMax(start + i * length / bins,
                                           start + (i + 1) * length / bins, c, low, high);
                peak = juce::jmax(peak, std::abs(low), std::abs(high));
            }
            values.add(juce::roundToInt(juce::jlimit(0.f, 1.f, peak) * 255));
        }
        entry.thumb = &thumb;
        entry.hash = thumb.getHashCode();
        entry.total = thumb.getTotalLength();
        entry.bins = values;
        return entry.bins;
    }
    void forget(const juce::String& path, double start, double length) {
        entries.erase(std::make_tuple(path, start, length));
    }
    // Call after each build: ranges no clip asked for are dropped.
    void sweep() {
        std::erase_if(entries, [](auto& item) { return !std::exchange(item.second.used, false); });
    }
    int size() const {
        return static_cast<int>(entries.size());
    }
};

// The project as the workspace shows it, built once per revision for every view.
// Sections are shared with each view's surface worker: replace them, never edit them.
struct Shared {
    Topics topics;
    RuinClips clips;
    Peaks peaks;
    juce::NamedValueSet base;
    juce::var graph, lanes, automationClips;
    Topics::Stamp clipsAt, devicesAt, automationAt;
    std::map<juce::String, juce::String> pictures;
    bool pendingPeaks = false, pendingPads = false, clipsDue = false, devicesDue = false;
    double peaksAt = 0, padsAt = 0;
    std::uint64_t build = 0, devicesBuild = 0;
    // Set when the model changed with no revision or topic to show for it.
    bool stale = true;
    remote::Revision revision = 0;
    int view = -1, focus = -1;

    ~Shared() {
        if (source)
            source->removeListener(token);
    }
    template <typename Current>
    static std::shared_ptr<Shared> watch(remote::ChangeSource& changes, Current current) {
        auto shared = std::make_shared<Shared>();
        shared->source = &changes;
        shared->token = changes.addListener(
            [weak = std::weak_ptr<Shared>(shared), current](const auto& list) {
                if (auto self = weak.lock())
                    self->topics.note(list, current());
            });
        return shared;
    }
    bool keyed(remote::Revision rev, int viewRevision, int songFocus) const {
        return build != 0 && !stale && view == viewRevision && focus == songFocus &&
               revision == rev;
    }
    bool current(remote::Revision rev, int viewRevision, int songFocus) const {
        return keyed(rev, viewRevision, songFocus) && !clipsDue && !devicesDue;
    }
    // Sections can be kept only when the bumps since the last build have been reported.
    bool needsAll(remote::Revision rev, int viewRevision, int songFocus) const {
        return build == 0 || stale || view != viewRevision || focus != songFocus ||
               (revision != rev && !topics.settled(rev));
    }
    void commit(remote::Revision rev, int viewRevision, int songFocus) {
        revision = rev;
        view = viewRevision;
        focus = songFocus;
        stale = clipsDue = devicesDue = false;
        ++build;
    }
    // A waveform still loading is tried again once a second.
    bool retryPeaks(double now) {
        if (!pendingPeaks || clipsDue || now - peaksAt < 1000.0)
            return false;
        peaksAt = now;
        clipsDue = true;
        return true;
    }
    // Pad files a time-boxed pass left unread are read on a later one.
    bool retryPads(double now) {
        if (!pendingPads || devicesDue || now - padsAt < 1000.0)
            return false;
        padsAt = now;
        devicesDue = true;
        return true;
    }

  private:
    remote::ChangeSource* source = nullptr;
    int token = 0;
};
}  // namespace magda::ruin_projection

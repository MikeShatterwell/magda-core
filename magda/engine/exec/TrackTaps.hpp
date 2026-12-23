// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <span>

namespace magda::engine {
// Passive recent output of every watched track, for display only. Each meter op
// writes its own slot, so parallel tracks never share one. Nothing waits.
struct TrackTaps {
    static constexpr int frames = 4096, ring = 2 * frames, capacity = 64;
    static constexpr int none = INT32_MIN;

    void watch(std::span<const int> ids) noexcept {
        const int n = std::min(static_cast<int>(ids.size()), capacity);
        for (int i = 0; i < n; ++i) {
            auto& slot = slots[static_cast<size_t>(i)];
            if (slot.id.load() == ids[static_cast<size_t>(i)])
                continue;
            slot.id.store(none);
            slot.written.store(0);
            slot.id.store(ids[static_cast<size_t>(i)]);
        }
        for (int i = n; i < count.load(); ++i)
            slots[static_cast<size_t>(i)].id.store(none);
        count.store(n);
    }
    template <class Audio> void write(int id, double sampleRate, const Audio& audio) noexcept {
        const int n = count.load(std::memory_order_relaxed);
        for (int i = 0; i < n; ++i) {
            auto& slot = slots[static_cast<size_t>(i)];
            if (slot.id.load(std::memory_order_relaxed) != id)
                continue;
            rate.store(sampleRate, std::memory_order_relaxed);
            const auto width = audio.getNumChannels();
            const auto length = static_cast<uint32_t>(audio.getNumSamples());
            const auto at = slot.written.load(std::memory_order_relaxed);
            for (size_t c = 0; c < 2; ++c) {
                const float* from = width ? audio.getChannelPointer(std::min(c, width - 1)) : nullptr;
                for (uint32_t j = 0; j < length; ++j)
                    slot.data[2 * ((at + j) % ring) + c].store(from ? from[j] : 0.f,
                                                               std::memory_order_relaxed);
            }
            slot.written.store(at + length, std::memory_order_release);
            return;
        }
    }
    /// Copies the newest interleaved window. Returns its end position, or 0 if short.
    uint32_t read(int index, int& id, std::array<float, 2 * frames>& out) const noexcept {
        const auto& slot = slots[static_cast<size_t>(index)];
        id = slot.id.load();
        const auto end = slot.written.load(std::memory_order_acquire);
        if (id == none || end < frames)
            return 0;
        for (uint32_t j = 0; j < frames; ++j)
            for (uint32_t c = 0; c < 2; ++c)
                out[2 * j + c] = slot.data[2 * ((end - frames + j) % ring) + c].load(
                    std::memory_order_relaxed);
        return end;
    }

    std::atomic<int> count{0};
    std::atomic<double> rate{0};

  private:
    struct Slot {
        std::atomic<int> id{none};
        std::atomic<uint32_t> written{0};
        std::array<std::atomic<float>, 2 * ring> data{};
    };
    std::array<Slot, capacity> slots;
};
inline TrackTaps trackTaps;
}  // namespace magda::engine

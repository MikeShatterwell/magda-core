// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>

namespace magda::engine {
// Passive, process-local probe for one live device. Never retain a plugin or
// audio pointer. A busy reader costs the display a block, never the renderer.
struct SignalTap {
    static constexpr int frames = 4096;
    struct Window {
        std::array<std::array<float, frames>, 4> channels{};
        double rate = 0;
        uint64_t key = 0;
        int count = 0, note = -1, velocity = 0;
    };
    static constexpr uint64_t address(int track, int device, bool post) noexcept {
        return (uint64_t(uint32_t(track)) << 32) | (uint64_t(uint32_t(device)) << 1) |
               uint64_t(post);
    }
    static constexpr uint64_t off = UINT64_MAX;
    static_assert(std::atomic<uint64_t>::is_always_lock_free);
    std::atomic<uint64_t> target{off};
    std::atomic<unsigned> epoch{0};
    void select(uint64_t key) noexcept {
        target.store(off);
        epoch.fetch_add(1);
        target.store(key);
    }
    template <class Audio, class Midi>
    int begin(uint64_t key, double rate, const Audio& audio, size_t width,
              const Midi& midi) noexcept {
        if (target.load(std::memory_order_relaxed) != key ||
            busy.test_and_set(std::memory_order_acquire))
            return 0;
        const auto version = epoch.load();
        if (version != observed || data.key != key || data.rate != rate) {
            observed = version;
            data.key = key;
            data.rate = rate;
            data.count = 0;
            note = -1;
        }
        for (auto event : midi) {
            if (event.numBytes == 3 && (event.data[0] & 0xf0) == 0x90 && event.data[2]) {
                note = event.data[1];
                velocity = event.data[2];
            }
        }
        const int n = std::min(frames - data.count, int(audio.getNumSamples()));
        if (!n) {
            busy.clear(std::memory_order_release);
            return 0;
        }
        data.note = note;
        data.velocity = velocity;
        copy(audio, width, 0, n);
        return n;
    }
    template <class Audio> void finish(const Audio& audio, size_t width, int n) noexcept {
        copy(audio, width, 2, n);
        data.count += n;
        busy.clear(std::memory_order_release);
    }
    bool take(Window& out) noexcept {
        if (busy.test_and_set(std::memory_order_acquire))
            return false;
        const bool ready =
            data.count == frames && observed == epoch.load() && data.key == target.load();
        if (ready) {
            out = data;
            data.count = 0;
        }
        busy.clear(std::memory_order_release);
        return ready;
    }

  private:
    std::atomic_flag busy = ATOMIC_FLAG_INIT;
    Window data;
    unsigned observed = 0;
    int note = -1, velocity = 0;
    template <class Audio> void copy(const Audio& audio, size_t width, int base, int n) noexcept {
        for (size_t c = 0; c < 2; ++c) {
            auto* dest = data.channels[base + c].data() + data.count;
            if (width)
                std::copy_n(audio.getChannelPointer(std::min(c, width - 1)), n, dest);
            else
                std::fill_n(dest, n, 0.f);
        }
    }
};
inline SignalTap signalTap;
}  // namespace magda::engine

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#if JUCE_WINDOWS
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>

    #include <array>
    #include <atomic>
    #include <memory>
namespace magda::isolation {
constexpr int maxFrames = 32768, maxChannels = 32, maxParams = 16384, maxMidi = 262144,
              maxState = 32 * 1024 * 1024;
enum class Command : int {
    start,
    prepare,
    release,
    reset,
    process,
    save,
    restore,
    open,
    close,
    quit
};
struct Parameter {
    char name[96], label[40], id[96];
    float initial;
    int steps;
    std::atomic<float> value, requested;
    std::atomic<bool> edited;
};
static_assert(std::atomic<float>::is_always_lock_free && std::atomic<bool>::is_always_lock_free);
struct Shared {
    int version = 1;
    DWORD parent = 0;
    Command command = Command::start;
    char xml[65536]{}, error[512]{};
    double rate = 44100, tail = 0, bpm = 120, beat = 0, seconds = 0;
    int block = 512, frames = 0, inputs = 0, outputs = 0, latency = 0, params = 0, midiSize = 0,
        stateSize = 0, numerator = 4, denominator = 4;
    bool offline = false, playing = false, recording = false, accepts = false, produces = false;
    std::atomic<bool> editorOpen{false};
    Parameter param[maxParams];
    float audio[maxChannels][maxFrames];
    unsigned char midi[maxMidi], state[maxState];
};
struct Link {
    HANDLE mapping = nullptr, request = nullptr, done = nullptr;
    Shared* data = nullptr;
    Link() = default;
    Link(const Link&) = delete;
    ~Link() {
        if (data)
            UnmapViewOfFile(data);
        for (auto h : {mapping, request, done})
            if (h)
                CloseHandle(h);
    }
    bool connect(juce::String token, bool create) {
        if (token.length() != 32 || !token.containsOnly("0123456789abcdefABCDEF"))
            return false;
        auto name = "Local\\MAGDA-" + token;
        mapping = create ? CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                              sizeof(Shared), name.toWideCharPointer())
                         : OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name.toWideCharPointer());
        if (!mapping || (create && GetLastError() == ERROR_ALREADY_EXISTS))
            return false;
        data =
            static_cast<Shared*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared)));
        if (!data)
            return false;
        if (create) {
            new (data) Shared;
            data->parent = GetCurrentProcessId();
        }
        if (data->version != 1)
            return false;
        request = CreateEventW(nullptr, FALSE, FALSE, (name + "-request").toWideCharPointer());
        done = CreateEventW(nullptr, FALSE, FALSE, (name + "-done").toWideCharPointer());
        return request && done;
    }
};
inline bool packMidi(Shared& s, const juce::MidiBuffer& buffer) {
    s.midiSize = 0;
    for (auto meta : buffer) {
        int n = meta.numBytes;
        if (n < 0 || n > maxMidi - s.midiSize - 8)
            return false;
        auto* p = s.midi + s.midiSize;
        memcpy(p, &meta.samplePosition, 4);
        memcpy(p + 4, &n, 4);
        memcpy(p + 8, meta.data, n);
        s.midiSize += 8 + n;
    }
    return true;
}
inline void unpackMidi(const Shared& s, juce::MidiBuffer& buffer) {
    buffer.clear();
    for (int i = 0; i + 8 <= s.midiSize && s.midiSize <= maxMidi;) {
        int time, n;
        memcpy(&time, s.midi + i, 4);
        memcpy(&n, s.midi + i + 4, 4);
        if (n <= 0 || n > s.midiSize - i - 8)
            break;
        buffer.addEvent(s.midi + i + 8, n, time);
        i += 8 + n;
    }
}
}  // namespace magda::isolation
#endif

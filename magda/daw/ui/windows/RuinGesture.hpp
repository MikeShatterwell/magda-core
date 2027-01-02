#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "../../api/device_api.hpp"
#include "../../api/remote_service.hpp"
#include "../../core/ParameterUtils.hpp"
#include "../../core/TrackCommands.hpp"
#include "../../core/TrackManager.hpp"
#include "../../core/UndoManager.hpp"
#include "../../project/ProjectManager.hpp"

namespace magda::ruin_gesture {

inline std::optional<float> read(TrackId track, bool pan) {
    auto& tracks = TrackManager::getInstance();
    if (track == MASTER_TRACK_ID)
        return pan ? tracks.getMasterChannel().pan : tracks.getMasterChannel().volume;
    if (const auto* info = std::as_const(tracks).getTrack(track))
        return pan ? info->pan : info->volume;
    return {};
}

inline void write(TrackId track, bool pan, float value) {
    auto& tracks = TrackManager::getInstance();
    if (pan)
        tracks.setTrackPan(track, juce::jlimit(-1.f, 1.f, value));
    else
        tracks.setTrackVolume(track, juce::jlimit(0.f, 2.f, value));
}

// The whole drag as one step: undo returns to the value from before the first move.
class Step final : public UndoableCommand {
  public:
    Step(TrackId track, bool pan, float from, float to)
        : track_(track), pan_(pan), from_(from), to_(to) {}
    void execute() override {
        write(track_, pan_, to_);
    }
    void undo() override {
        write(track_, pan_, from_);
    }
    juce::String getDescription() const override {
        const juce::String owner = track_ == MASTER_TRACK_ID ? "Master" : "Track";
        return "Set " + owner + (pan_ ? " Pan" : " Volume");
    }

  private:
    TrackId track_;
    bool pan_;
    float from_, to_;
};

// A level or pan the Rust desktop is dragging. Moves are heard at once and leave history
// and the revision alone; the release commits one step and anything else puts it back.
struct Held {
    TrackId track = INVALID_TRACK_ID;
    bool pan = false, open = false;
    float from = 0, last = 0;
    std::uint64_t project = 0;

    static TrackId target(const juce::var& args) {
        return args.hasProperty("trackId") ? static_cast<TrackId>(static_cast<int>(args["trackId"]))
                                           : MASTER_TRACK_ID;
    }
    static std::optional<float> value(const juce::var& args, bool pan) {
        const auto& field = args[pan ? "pan" : "volume"];
        if (!field.isInt() && !field.isInt64() && !field.isDouble())
            return {};
        const auto number = static_cast<float>(static_cast<double>(field));
        return std::isfinite(number) ? std::optional(number) : std::nullopt;
    }
    static std::uint64_t generation() {
        return ProjectManager::getInstance().getProjectGeneration();
    }

    void move(remote::RemoteApiService& service, const juce::var& args) {
        if (args["cancel"])
            return cancel(service);
        const bool wantsPan = args.hasProperty("pan");
        const auto to = value(args, wantsPan);
        if (!to)
            return;
        const auto id = target(args);
        if (open && (id != track || wantsPan != pan || generation() != project))
            cancel(service);
        if (!open) {
            const auto now = read(id, wantsPan);
            if (!now)
                return;
            track = id;
            pan = wantsPan;
            from = *now;
            project = generation();
            open = true;
        }
        const remote::RemoteApiService::ScopedPreview quiet(service);
        write(track, pan, *to);
        last = read(track, pan).value_or(*to);
    }

    void cancel(remote::RemoteApiService& service) {
        if (!std::exchange(open, false))
            return;
        // Whoever wrote the value since the last move owns it now.
        if (generation() != project || read(track, pan) != std::optional(last))
            return;
        const remote::RemoteApiService::ScopedPreview quiet(service);
        write(track, pan, from);
    }

    // True when this operation is the release of the held drag.
    bool commits(const juce::String& op, const juce::var& args) const {
        if (!open || !args.isObject() || !value(args, pan))
            return false;
        const auto fields = args.getDynamicObject()->getProperties().size();
        if (op == "workspace.mix")
            return track == MASTER_TRACK_ID && fields == 1;
        return op == "tracks.update" && track != MASTER_TRACK_ID && target(args) == track &&
               fields == 2;
    }

    // False leaves the operation to its ordinary path, with the drag still open.
    bool commit(remote::RemoteApiService& service, const juce::String& op, const juce::var& args) {
        if (!commits(op, args) || generation() != project || !read(track, pan))
            return false;
        open = false;
        const auto to = *value(args, pan);
        if (juce::jlimit(pan ? -1.f : 0.f, pan ? 1.f : 2.f, to) == from) {
            const remote::RemoteApiService::ScopedPreview quiet(service);
            write(track, pan, from);
            return true;
        }
        UndoManager::getInstance().executeCommand(std::make_unique<Step>(track, pan, from, to));
        return true;
    }
};

// A device parameter the Rust desktop is dragging, under the rules Held gives a level.
struct Knob {
    std::optional<HeldParameter> held;
    std::optional<float> last;
    std::uint64_t project = 0;

    // A parameter this desktop put into history, with the value its panel last showed.
    struct Shown {
        juce::var devicePath;
        ChainNodePath path;
        int index = -1;
        bool live = false;
        float value = 0;
    };
    std::vector<Shown> shown;
    std::uint64_t history = 0;

    static std::optional<ChainNodePath> target(const juce::var& args) {
        return remote::toChainNodePath(remote::devicePathFromJson(args["devicePath"]));
    }
    static std::optional<float> value(const juce::var& args) {
        const auto& field = args["value"];
        if (!field.isInt() && !field.isInt64() && !field.isDouble())
            return {};
        const auto number = static_cast<float>(static_cast<double>(field));
        return std::isfinite(number) ? std::optional(number) : std::nullopt;
    }
    static const DeviceInfo* device(const ChainNodePath& path) {
        return std::as_const(TrackManager::getInstance()).getDeviceInChainByPath(path);
    }
    // The document's value. Empty for a hosted control the plug-in alone holds.
    static std::optional<float> stored(const ChainNodePath& path, int index) {
        const auto* owner = device(path);
        const auto* slot = owner ? owner->findParameterByIndex(index) : nullptr;
        return slot ? std::optional(slot->currentValue) : std::nullopt;
    }
    static void write(const HeldParameter& to, float model) {
        TrackManager::getInstance().setDeviceParameterValue(to.devicePath, to.described,
                                                            ParameterModelValue{model});
    }
    bool holds(const juce::var& args) const {
        return held && target(args) == std::optional(held->devicePath) &&
               static_cast<int>(args["parameterIndex"]) == held->described.paramIndex;
    }

    void move(remote::RemoteApiService& service, DeviceApi& devices, const juce::var& args) {
        const auto to = value(args);
        const auto path = target(args);
        if (!to || !path)
            return;
        if (held && (!holds(args) || Held::generation() != project))
            cancel(service);
        if (!held) {
            const bool guarded = args.hasProperty("expectedName");
            auto opened = devices.holdDeviceParameter(
                *path, static_cast<int>(args["parameterIndex"]), guarded);
            // A slot can change meaning while a plug-in loads: the name is the guard.
            if (!opened || (guarded && opened->described.name != args["expectedName"].toString()))
                return;
            held = std::move(opened);
            last.reset();
            project = Held::generation();
        }
        const remote::RemoteApiService::ScopedPreview quiet(service);
        if (devices.setHeldParameter(*held, *to))
            last = stored(held->devicePath, held->described.paramIndex);
    }

    void cancel(remote::RemoteApiService& service) {
        const auto was = std::exchange(held, std::nullopt);
        if (!was || Held::generation() != project || device(was->devicePath) == nullptr)
            return;
        // Whoever wrote the value since the last move owns it now.
        if (last != stored(was->devicePath, was->described.paramIndex))
            return;
        const remote::RemoteApiService::ScopedPreview quiet(service);
        write(*was, was->from);
    }

    // True when this operation is the release of the held drag.
    bool commits(const juce::String& op, const juce::var& args) const {
        return op == "devices.setParameter" && args.isObject() && value(args) && holds(args);
    }

    // False leaves the operation to its ordinary path, with the drag still open.
    bool commit(remote::RemoteApiService& service, const juce::String& op, const juce::var& args) {
        if (!commits(op, args) || Held::generation() != project ||
            device(held->devicePath) == nullptr)
            return false;
        const auto real = *value(args);
        if (real < held->described.minValue || real > held->described.maxValue)
            return false;
        const auto done = *std::exchange(held, std::nullopt);
        const auto to = ParameterUtils::realToModelValue(real, done.described).value;
        if (to == done.from) {
            const remote::RemoteApiService::ScopedPreview quiet(service);
            write(done, done.from);
            return true;
        }
        UndoManager::getInstance().executeCommand(std::make_unique<SetDeviceParameterCommand>(
            done.devicePath, done.described, done.from, to));
        // A parameter write is activity to the model bridge; the committed one is a revision.
        service.noteModelChanged(remote::Topic::Devices);
        remember(done, args);
        return true;
    }

    void remember(const HeldParameter& done, const juce::var& args) {
        const auto index = done.described.paramIndex;
        std::erase_if(shown, [&](const Shown& entry) {
            return entry.path == done.devicePath && entry.index == index;
        });
        if (shown.size() >= 32)
            shown.erase(shown.begin());
        shown.push_back(written(args, done.devicePath));
        history = UndoManager::getInstance().currentState();
    }
    // The parameter a write in @p args addressed, at the value the document holds now.
    static Shown written(const juce::var& args, const ChainNodePath& path) {
        const auto index = static_cast<int>(args["parameterIndex"]);
        return {args["devicePath"], path, index, args.hasProperty("expectedName"),
                stored(path, index).value_or(0.f)};
    }

    // Calls @p send for each remembered parameter that undo or redo has moved since it was shown.
    template <typename Send> void follow(Send&& send) {
        const auto state = UndoManager::getInstance().currentState();
        if (std::exchange(history, state) == state)
            return;
        for (auto& entry : shown)
            if (const auto now = stored(entry.path, entry.index); now && *now != entry.value) {
                entry.value = *now;
                send(std::as_const(entry));
            }
    }
};

// What devices.setParameter answers, for a parameter the host wrote outside that call.
inline juce::var answer(DeviceApi& devices, const Knob::Shown& moved) {
    auto* out = new juce::DynamicObject();
    out->setProperty("kind", "reply");
    out->setProperty("op", "devices.setParameter");
    // Unasked, it names its device so a panel showing another one ignores it.
    if (!moved.devicePath.isVoid())
        out->setProperty("devicePath", moved.devicePath);
    if (const auto* device = devices.getDevice(moved.path))
        for (const auto& parameter :
             remote::makeDeviceParameterDtos(*device, moved.path, false, moved.live))
            if (parameter.index == moved.index)
                out->setProperty("value", remote::toJson(parameter));
    return juce::var(out);
}

// Parameters of one device dragged together, as a dot of an equalizer moves two.
struct Knobs {
    std::array<Knob, 8> knobs;

    // Gives each entry the knob that already holds it, or a free one.
    template <typename Use> void each(const juce::var& args, Use&& use) {
        const auto* list = args["knobs"].getArray();
        if (!list)
            return;
        std::array<bool, 8> used{};
        for (const auto& entry : *list) {
            size_t at = knobs.size();
            for (size_t i = 0; i < knobs.size(); ++i)
                if (!used[i] && (knobs[i].holds(entry) || (at == knobs.size() && !knobs[i].held)))
                    at = i;
            if (at < knobs.size()) {
                used[at] = true;
                use(knobs[at], entry);
            }
        }
    }
    void move(remote::RemoteApiService& service, DeviceApi& devices, const juce::var& args) {
        each(args, [&](Knob& knob, const juce::var& entry) { knob.move(service, devices, entry); });
    }
    void cancel(remote::RemoteApiService& service) {
        for (auto& knob : knobs)
            knob.cancel(service);
    }
    // One undo step. Also writes parameters that no drag has touched.
    std::vector<Knob::Shown> commit(remote::RemoteApiService& service, DeviceApi& devices,
                                    const juce::var& args) {
        std::vector<Knob::Shown> written;
        const CompoundOperationScope scope("Edit EQ");
        move(service, devices, args);
        each(args, [&](Knob& knob, const juce::var& entry) {
            const auto path = Knob::target(entry);
            if (path && knob.commit(service, "devices.setParameter", entry))
                written.push_back(Knob::written(entry, *path));
        });
        cancel(service);
        return written;
    }
};

// Whatever the Rust desktop holds: one control at a time, a level or a device parameter.
struct Drag {
    Held level;
    Knob knob;
    Knobs knobs;

    void move(remote::RemoteApiService& service, DeviceApi& devices, const juce::var& args) {
        if (args["cancel"])
            return cancel(service);
        if (args.hasProperty("knobs")) {
            level.cancel(service);
            knob.cancel(service);
            return knobs.move(service, devices, args);
        }
        knobs.cancel(service);
        if (args.hasProperty("devicePath")) {
            level.cancel(service);
            knob.move(service, devices, args);
        } else {
            knob.cancel(service);
            level.move(service, args);
        }
    }
    void cancel(remote::RemoteApiService& service) {
        level.cancel(service);
        knob.cancel(service);
        knobs.cancel(service);
    }
    bool commits(const juce::String& op, const juce::var& args) const {
        return level.commits(op, args) || knob.commits(op, args) ||
               (op == "workspace.knobs" &&
                std::ranges::any_of(knobs.knobs, [](const Knob& k) { return k.held.has_value(); }));
    }
    template <typename Send> void follow(Send&& send) {
        knob.follow(send);
        for (auto& each : knobs.knobs)
            each.follow(send);
    }
    bool commit(remote::RemoteApiService& service, const juce::String& op, const juce::var& args) {
        return level.commits(op, args) ? level.commit(service, op, args)
                                       : knob.commit(service, op, args);
    }
};

}  // namespace magda::ruin_gesture

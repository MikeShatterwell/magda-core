// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_events/juce_events.h>
#include <juce_graphics/juce_graphics.h>

#include <condition_variable>
#include <deque>
#include <thread>

namespace magda {
// One serial owner of a Ruin document. The worker receives immutable messages
// and publishes complete images. It never calls the project model, the audio
// engine, a JUCE Component or a client callback directly.
class RuinSurface {
  public:
    using Create = void* (*)(int);
    using Destroy = void (*)(void*);
    using Send = const char* (*)(void*, const char*);
    using Pixels = const uint8_t* (*)(void*, int, int);
    using Receive = std::function<void(juce::var, juce::Image, bool)>;
    RuinSurface(Create create, Destroy destroy, Send send, Pixels pixels, Receive receive) {
        mailbox->receive = std::move(receive);
        worker = std::thread([this, create, destroy, send, pixels] {
            std::unique_ptr<void, Destroy> state(create(2), destroy);
            if (!state) {
                publish({}, {}, false);
                return;
            }
            int w = 0, h = 0;
            double lastWheelFrame = 0;
            for (;;) {
                Packet packet;
                bool moreWheel = false;
                {
                    std::unique_lock lock(mutex);
                    wake.wait(lock, [this] { return stopping || !input.empty(); });
                    if (stopping)
                        return;
                    packet = std::move(input.front());
                    input.pop_front();
                    moreWheel =
                        packet.kind == "wheel" && !input.empty() && input.front().kind == "wheel";
                }
                if (packet.kind == "size") {
                    w = packet.width;
                    h = packet.height;
                }
                bool deferWheel = false;
                if (packet.kind == "wheel") {
                    // Only coalesce painting, never deltas or modifier changes.
                    // The last wheel before any other event always flushes.
                    deferWheel =
                        moreWheel &&
                        juce::Time::getMillisecondCounterHiRes() - lastWheelFrame < 1000.0 / 60.0;
                    if (deferWheel)
                        packet.model.getDynamicObject()->setProperty("deferPaint", true);
                }
                auto encoded = packet.text.isNotEmpty()
                                   ? packet.text
                                   : juce::JSON::toString(packet.model, true, 14);
                auto* result = send(state.get(), encoded.toRawUTF8());
                if (!result) {
                    publish({}, {}, false);
                    return;
                }
                auto action =
                    *result ? juce::JSON::parse(juce::String::fromUTF8(result)) : juce::var{};
                if (*result && !action.isObject()) {
                    publish({}, {}, false);
                    return;
                }
                juce::Image frame;
                if (action["paint"] && w > 0 && h > 0) {
                    const auto* src = pixels(state.get(), w, h);
                    if (!src) {
                        publish({}, {}, false);
                        return;
                    }
                    frame = juce::Image(juce::Image::ARGB, w, h, false, juce::SoftwareImageType{});
                    juce::Image::BitmapData data(frame, juce::Image::BitmapData::writeOnly);
                    for (int y = 0; y < h; ++y)
                        std::memcpy(data.getLinePointer(y), src + size_t(y) * w * 4, size_t(w) * 4);
                }
                if (packet.kind == "wheel" && !deferWheel)
                    lastWheelFrame = juce::Time::getMillisecondCounterHiRes();
                publish(std::move(action), std::move(frame), true);
            }
        });
    }
    ~RuinSurface() {
        mailbox->receive = nullptr;
        {
            std::scoped_lock lock(mutex);
            stopping = true;
        }
        wake.notify_one();
        worker.join();
    }
    // Bound telemetry at the producer. Never discard a model delta, input
    // boundary, modal decision, command or reply once accepted.
    bool canSample() const {
        return mailbox->pending.load(std::memory_order_relaxed) < 2;
    }
    void post(const juce::var& data) {
        Packet packet;
        packet.kind = data["kind"].toString();
        if (packet.kind == "size") {
            packet.width = data["width"];
            packet.height = data["height"];
        }
        // Snapshots and telemetry are newly projected values with no aliases
        // into mutable engine state. Freeze other events before leaving JUCE.
        if (packet.kind == "snapshot" || packet.kind == "tick" || packet.kind == "analysis" ||
            packet.kind == "flow" ||
            packet.kind == "parameterDraft" || packet.kind == "parameterDetection" ||
            packet.kind == "pluginReport" || packet.kind == "plugins" || packet.kind == "gains" ||
            packet.kind == "indexProgress")
            packet.model = data;
        else if (packet.kind == "wheel")
            packet.model = data.clone();
        else
            packet.text = juce::JSON::toString(data, true, 14);
        {
            std::scoped_lock lock(mutex);
            if (!input.empty() && input.back().kind == packet.kind &&
                (packet.kind == "move" || packet.kind == "drag" || packet.kind == "size")) {
                input.back() = std::move(packet);
                return;
            }
            input.push_back(std::move(packet));
            ++mailbox->pending;
        }
        wake.notify_one();
    }

  private:
    struct Packet {
        juce::String kind, text;
        juce::var model;
        int width = 0, height = 0;
    };
    struct Mailbox {
        Receive receive;  // Only used on the message thread.
        std::atomic<int> pending{0};
    };
    std::shared_ptr<Mailbox> mailbox = std::make_shared<Mailbox>();
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<Packet> input;
    bool stopping = false;
    std::thread worker;
    void publish(juce::var action, juce::Image image, bool ok) {
        juce::MessageManager::callAsync(
            [output = mailbox, action = std::move(action), image = std::move(image), ok]() mutable {
                --output->pending;
                // A completion may close the window and destroy its surface.
                if (auto receive = output->receive)
                    receive(std::move(action), std::move(image), ok);
            });
    }
};
}  // namespace magda

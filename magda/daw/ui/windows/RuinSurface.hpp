// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_events/juce_events.h>
#include <juce_graphics/juce_graphics.h>

#include <condition_variable>
#include <cstring>
#include <deque>
#include <map>
#include <thread>
#include <vector>

namespace magda {
// The tiles of a frame that changed since the one before it.
struct RuinFrame {
    static constexpr int tileWidth = 256, tileHeight = 128;
    int width = 0, height = 0;
    // Frame pixels per point, from the answer to a size message. An older interface
    // names none and draws one.
    double scale = 1;
    static double scaleIn(const juce::var& reply) {
        const double named = reply["scale"];
        return named >= 1 && named <= 4 ? named : 1;
    }
    double milliseconds = 0;
    std::vector<std::pair<juce::Point<int>, juce::Image>> tiles;
};

// Holds the last frame as tiles. Replacing one uploads only that part again,
// where a single image would be uploaded whole for every moving playhead.
class RuinCanvas {
    std::map<std::pair<int, int>, juce::Image> tiles;
    juce::Image whole;
    juce::Rectangle<int> size;
    double scale = 1;

  public:
    // In points, the unit the owner is laid out in.
    juce::Rectangle<int> bounds() const {
        return (size.toDouble() / scale).toNearestInt();
    }
    void apply(RuinFrame& frame, juce::Component& owner) {
        if (frame.width != size.getWidth() || frame.height != size.getHeight() ||
            frame.scale != scale) {
            tiles.clear();
            whole = {};
            size = {frame.width, frame.height};
            scale = frame.scale;
        }
        for (auto& [at, image] : frame.tiles) {
            const auto area = image.getBounds() + at;
            if (whole.isValid())
                copy(image, at);
            tiles[{at.y, at.x}] = std::move(image);
            owner.repaint((area.toDouble() / scale).getSmallestIntegerContainer());
        }
    }
    void draw(juce::Graphics& g) {
        const juce::Graphics::ScopedSaveState state(g);
        if (scale != 1)
            g.addTransform(juce::AffineTransform::scale(static_cast<float>(1 / scale)));
        // Tile edges would show under fractional display scaling.
        const auto scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        if (std::abs(scale - std::round(scale)) > 0.001f) {
            if (!whole.isValid() && !size.isEmpty()) {
                whole = juce::Image(juce::Image::ARGB, size.getWidth(), size.getHeight(), true,
                                    juce::SoftwareImageType{});
                for (const auto& [at, image] : tiles)
                    copy(image, {at.second, at.first});
            }
            if (whole.isValid())
                g.drawImageAt(whole, 0, 0);
            return;
        }
        for (const auto& [at, image] : tiles)
            if (g.clipRegionIntersects(image.getBounds() + juce::Point<int>(at.second, at.first)))
                g.drawImageAt(image, at.second, at.first);
    }

  private:
    void copy(const juce::Image& tile, juce::Point<int> at) {
        const juce::Image::BitmapData from(tile, juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData to(whole, at.x, at.y, tile.getWidth(), tile.getHeight(),
                                   juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < tile.getHeight(); ++y)
            std::memcpy(to.getLinePointer(y), from.getLinePointer(y), size_t(tile.getWidth()) * 4);
    }
};

// One serial owner of a Ruin document. The worker receives immutable messages
// and publishes complete images. It never calls the project model, the audio
// engine, a JUCE Component or a client callback directly.
class RuinSurface {
  public:
    using Create = void* (*)(int);
    using Destroy = void (*)(void*);
    using Send = const char* (*)(void*, const char*);
    using Pixels = const uint8_t* (*)(void*, int, int);
    using Receive = std::function<void(juce::var, RuinFrame, bool)>;
    RuinSurface(Create create, Destroy destroy, Send send, Pixels pixels, Receive receive) {
        mailbox->receive = std::move(receive);
        worker = std::thread([this, create, destroy, send, pixels] {
            std::unique_ptr<void, Destroy> state(create(2), destroy);
            if (!state) {
                publish({}, {}, false);
                return;
            }
            int w = 0, h = 0;
            double scale = 1;
            std::vector<uint8_t> shown;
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
                    shown.clear();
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
                const auto began = juce::Time::getMillisecondCounterHiRes();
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
                if (packet.kind == "size")
                    scale = RuinFrame::scaleIn(action);
                RuinFrame frame;
                if (action["paint"] && w > 0 && h > 0) {
                    const int pw = juce::roundToInt(w * scale), ph = juce::roundToInt(h * scale);
                    const auto* src = pixels(state.get(), pw, ph);
                    if (!src) {
                        publish({}, {}, false);
                        return;
                    }
                    frame = changed(src, pw, ph, shown);
                    frame.scale = scale;
                }
                if (packet.kind == "wheel" && !deferWheel)
                    lastWheelFrame = juce::Time::getMillisecondCounterHiRes();
                frame.milliseconds = juce::Time::getMillisecondCounterHiRes() - began;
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
        if (packet.kind == "snapshot" || packet.kind == "tick" || packet.kind == "flow" ||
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
                (packet.kind == "move" || packet.kind == "drag" || packet.kind == "dragover" ||
                 packet.kind == "size")) {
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
    // Compares with the last published pixels and keeps `shown` up to date.
    static RuinFrame changed(const uint8_t* src, int w, int h, std::vector<uint8_t>& shown) {
        RuinFrame frame;
        frame.width = w;
        frame.height = h;
        const auto bytes = size_t(w) * h * 4;
        const bool all = shown.size() != bytes;
        if (all)
            shown.resize(bytes);
        for (int top = 0; top < h; top += RuinFrame::tileHeight)
            for (int left = 0; left < w; left += RuinFrame::tileWidth) {
                const int tw = juce::jmin(RuinFrame::tileWidth, w - left);
                const int th = juce::jmin(RuinFrame::tileHeight, h - top);
                const auto at = [&](int y) { return (size_t(top + y) * w + left) * 4; };
                const auto row = size_t(tw) * 4;
                int y = 0;
                if (!all)
                    while (y < th && !std::memcmp(src + at(y), shown.data() + at(y), row))
                        ++y;
                if (y == th)
                    continue;
                juce::Image tile(juce::Image::ARGB, tw, th, false, juce::SoftwareImageType{});
                juce::Image::BitmapData data(tile, juce::Image::BitmapData::writeOnly);
                for (int i = 0; i < th; ++i) {
                    std::memcpy(data.getLinePointer(i), src + at(i), row);
                    std::memcpy(shown.data() + at(i), src + at(i), row);
                }
                frame.tiles.emplace_back(juce::Point<int>(left, top), std::move(tile));
            }
        return frame;
    }
    void publish(juce::var action, RuinFrame image, bool ok) {
        juce::MessageManager::callAsync(
            [output = mailbox, action = std::move(action), image = std::move(image), ok]() mutable {
                --output->pending;
                // A completion may close the window and destroy its surface.
                if (auto receive = output->receive)
                    receive(std::move(action), std::move(image), ok);
            });
    }
};
// One bad event may be chance. A surface that keeps failing stays off until restart.
struct RuinRestarts {
    static constexpr int limit = 3;
    static constexpr double windowMs = 120000.0;
    std::deque<double> failures;
    bool allow(double now) {
        failures.push_back(now);
        while (now - failures.front() > windowMs)
            failures.pop_front();
        return static_cast<int>(failures.size()) < limit;
    }
};
}  // namespace magda

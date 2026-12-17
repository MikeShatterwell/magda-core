// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PluginThumbnailBatch.hpp"

#include "PluginThumbnails.hpp"
#include "core/SelectionManager.hpp"
#include "core/TrackManager.hpp"
#include "engine/AudioEngine.hpp"
#include "ui/components/chain/DeviceSlotComponent.hpp"

namespace magda::plugin_thumbs {

namespace {

constexpr int kTickMs = 500;
constexpr int kEditorTimeoutTicks = 120;  // slow samplers take most of a minute to load
constexpr int kSlotTimeoutTicks = 16;

juce::File listFile(const char* name) {
    return fileFor("x").getSiblingFile(name);
}

daw::ui::DeviceSlotComponent* findSlot(juce::Component& parent, DeviceId device) {
    if (auto* slot = dynamic_cast<daw::ui::DeviceSlotComponent*>(&parent);
        slot != nullptr && slot->getDeviceId() == device)
        return slot;
    for (auto* child : parent.getChildren())
        if (auto* found = findSlot(*child, device))
            return found;
    return nullptr;
}

daw::ui::DeviceSlotComponent* findSlot(DeviceId device) {
    auto& desktop = juce::Desktop::getInstance();
    for (int i = 0; i < desktop.getNumComponents(); ++i)
        if (auto* found = findSlot(*desktop.getComponent(i), device))
            return found;
    return nullptr;
}

class Batch : private juce::Timer {
  public:
    void start(std::vector<BatchJob> jobs, std::function<void()> showChain) {
        if (progress().running)
            return;
        // A plugin that took the app down last time is left out from now on.
        const auto pending = listFile("pending.txt");
        if (pending.existsAsFile()) {
            listFile("skip.txt").appendText(pending.loadFileAsString().trim() + "\n");
            pending.deleteFile();
        }
        const auto skip = juce::StringArray::fromLines(listFile("skip.txt").loadFileAsString());
        jobs_.clear();
        for (auto& job : jobs)
            if (!has(job.name) && !skip.contains(job.name))
                jobs_.push_back(std::move(job));
        if (jobs_.empty())
            return;

        auto& tracks = TrackManager::getInstance();
        previousTrack_ = tracks.getSelectedTrack();
        track_ = tracks.createTrack("Plugin screenshots");
        if (track_ == INVALID_TRACK_ID)
            return;
        SelectionManager::getInstance().selectTrack(track_);
        if (showChain)
            showChain();
        progress() = {true, 0, static_cast<int>(jobs_.size())};
        next_ = 0;
        device_ = INVALID_DEVICE_ID;
        changes().sendChangeMessage();
        startTimer(kTickMs);
    }

    void stop() {
        if (!progress().running)
            return;
        stopTimer();
        unload();
        auto& tracks = TrackManager::getInstance();
        tracks.deleteTrack(track_);
        if (tracks.getTrack(previousTrack_) != nullptr)
            SelectionManager::getInstance().selectTrack(previousTrack_);
        progress().running = false;
        changes().sendChangeMessage();
    }

  private:
    void timerCallback() override {
        if (device_ == INVALID_DEVICE_ID) {
            if (next_ >= jobs_.size())
                return stop();
            load();
            return;
        }
        ++ticks_;
        const auto& job = jobs_[next_];
        const bool finished = job.external ? stepEditor(job) : stepSlot(job);
        if (!finished)
            return;
        if (!has(job.name))
            juce::Logger::writeToLog("[PluginThumbs] no picture for " + job.name);
        unload();
        ++next_;
        progress().done = static_cast<int>(next_);
        changes().sendChangeMessage();
    }

    void load() {
        const auto& job = jobs_[next_];
        listFile("pending.txt").replaceWithText(job.name);
        forgetLastEditor();
        ticks_ = shownAt_ = 0;
        device_ = TrackManager::getInstance().addDeviceToTrack(track_, job.device);
        if (device_ == INVALID_DEVICE_ID) {
            ++next_;
            progress().done = static_cast<int>(next_);
        }
    }

    void unload() {
        if (device_ == INVALID_DEVICE_ID)
            return;
        auto& tracks = TrackManager::getInstance();
        if (auto* engine = tracks.getAudioEngine())
            engine->hideDeviceEditor(tracks.findDevicePath(device_));
        tracks.removeDeviceFromTrack(track_, device_);
        device_ = INVALID_DEVICE_ID;
        listFile("pending.txt").deleteFile();
    }

    bool stepEditor(const BatchJob& job) {
        auto* window = lastEditor();
        if (window == nullptr) {
            auto& tracks = TrackManager::getInstance();
            if (auto* engine = tracks.getAudioEngine(); engine != nullptr && ticks_ % 4 == 2)
                engine->showDeviceEditor(tracks.findDevicePath(device_));
            return ticks_ > kEditorTimeoutTicks;
        }
        if (shownAt_ == 0)
            shownAt_ = ticks_;
        const int waited = ticks_ - shownAt_;
        // Editors that draw late get three tries, two seconds apart.
        if (waited < 5 || (waited - 5) % 4 != 0)
            return false;
        return captureNow(*window, job.name) || waited >= 13;
    }

    bool stepSlot(const BatchJob& job) {
        if (ticks_ < 3)
            return false;
        if (auto* slot = findSlot(device_); slot != nullptr && slot->isShowing())
            return store(job.name, slot->createComponentSnapshot(slot->getLocalBounds(), true, 2.0f)) ||
                   ticks_ > kSlotTimeoutTicks;
        return ticks_ > kSlotTimeoutTicks;
    }

    std::vector<BatchJob> jobs_;
    size_t next_ = 0;
    TrackId track_ = INVALID_TRACK_ID, previousTrack_ = INVALID_TRACK_ID;
    DeviceId device_ = INVALID_DEVICE_ID;
    int ticks_ = 0, shownAt_ = 0;
};

Batch& batch() {
    static Batch instance;
    return instance;
}

}  // namespace

void startBatch(std::vector<BatchJob> jobs, std::function<void()> showChain) {
    batch().start(std::move(jobs), std::move(showChain));
}

void stopBatch() {
    batch().stop();
}

}  // namespace magda::plugin_thumbs

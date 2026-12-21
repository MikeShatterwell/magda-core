// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../../agents/command_model_downloader.hpp"
#include "../../../agents/llama_model_manager.hpp"
#include "../../../agents/model_downloader.hpp"
#include "../../media_db/MediaDbContext.hpp"
#include "../../media_db/MediaModelDownloader.hpp"
#include "../../stem_separation/StemModelDownloader.hpp"
#include "../panels/content/SpeechModel.hpp"
#include "RuinSettings.hpp"

namespace magda::ruin_models {
using namespace ruin_settings;
using Media = media::MediaModelDownloader;
using Stem = stems::StemModelDownloader;
using Model = stems::StemModel;
using Bundle = Media::Bundle;
using Command = CommandModelDownloader;
using Speech = daw::ui::SpeechModel;
using Download = ModelDownloadManager;
using Llama = LlamaModelManager;

// One service shared by all panels. Completion messages may arrive after the
// originating panel closes. A weak reference keeps them out of destroyed UI.
class Store : public std::enable_shared_from_this<Store> {
    Media tagger{Bundle::SampleTagger}, beats{Bundle::BeatTracker};
    Stem demucs{Model::Htdemucs}, spleeter{Model::Spleeter2s};
    Command command;
    std::unique_ptr<juce::FileChooser> chooser;
    std::array<double, 7> progress{};
    std::array<String, 7> messages{};
    juce::ThreadPool worker{1};
    bool loading = false;
    template <typename T> void transfer(T& task, int i) {
        messages[i].clear();
        progress[i] = 0;
        task.start([weak = weak_from_this(), i](const typename T::Progress& p) {
            auto self = weak.lock();
            if (!self)
                return;
            using Phase = typename T::Phase;
            if constexpr (std::is_same_v<T, Media>)
                self->progress[i] = double(p.bytesDoneAll) / std::max(1.0, double(p.totalBytesAll));
            else
                self->progress[i] = double(p.bytesDone) / std::max(1.0, double(p.bytesTotal));
            self->messages[i] = p.phase == Phase::Failed      ? p.errorMessage
                                : p.phase == Phase::Verifying ? "Verifying files"
                                : p.phase == Phase::Cancelled ? "Cancelled"
                                                              : "";
        });
    }
    template <typename T, typename Remove>
    void change(T& task, int i, const String& action, Remove remove) {
        if (action == "cancel")
            task.cancel();
        else if (action == "remove")
            messages[i] = remove() ? "" : "Could not remove all model files.";
        else if (action == "download")
            transfer(task, i);
    }
    void local(const String& action) {
        auto& dl = Download::getInstance();
        auto& llama = Llama::getInstance();
        if (action == "cancel")
            dl.cancel();
        else if (action == "resume")
            dl.resume();
        else if (action == "discard")
            dl.discard();
        else if (action == "download") {
            auto dir = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
            chooser = std::make_unique<juce::FileChooser>(
                "Save local model", dir.getChildFile(Download::fileName()), "*.gguf");
            chooser->launchAsync(
                juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles |
                    juce::FileBrowserComponent::warnAboutOverwriting,
                [weak = weak_from_this()](const juce::FileChooser& fc) {
                    if (auto self = weak.lock()) {
                        const auto file = fc.getResult();
                        if (file == juce::File())
                            return;
                        const auto target = file.withFileExtension("gguf");
                        auto& manager = Download::getInstance();
                        if (target.exists() || manager.status().running() ||
                            manager.status().resumable) {
                            self->messages[6] = "Choose a new file or resume the current download.";
                            return;
                        }
                        self->messages[6].clear();
                        manager.start(target);
                    }
                });
        } else if (action == "unload" && llama.isLoaded())
            llama.unloadModel();
        else if (action == "load" && !llama.isLoaded() && !llama.isLoading() && !loading) {
            auto& cfg = Config::getInstance();
            Llama::Config model{cfg.getLocalModelPath(), cfg.getLocalLlamaContextSize(),
                                cfg.getLocalLlamaGpuLayers()};
            loading = true;
            messages[6].clear();
            worker.addJob([model, weak = weak_from_this()] {
                std::string error;
                const auto ok = Llama::getInstance().loadModel(model, &error);
                juce::MessageManager::callAsync([weak, ok, error] {
                    if (auto self = weak.lock()) {
                        self->loading = false;
                        if (!ok)
                            self->messages[6] =
                                error.empty() ? "Unable to load the model." : String(error);
                    }
                });
            });
        }
    }

  public:
    Value list() {
        auto data = object();
        put(data, "kind", "models");
        juce::Array<Value> items;
        auto add = [&](String name, bool installed, bool running, juce::int64 bytes, String source,
                       String primary = {}, String secondary = {}) {
            const int i = items.size();
            auto row = object();
            put(row, "name", name);
            put(row, "installed", installed);
            put(row, "running", running);
            put(row, "size", bytes > 0 ? juce::File::descriptionOfSizeInBytes(bytes) : String());
            put(row, "source", source);
            const auto location = i < 2
                                      ? String(media::MediaDbContext::modelsDir().wstring().c_str())
                                  : i < 4  ? Stem::modelsDir().getFullPathName()
                                  : i == 4 ? Command::modelsDir().getFullPathName()
                                  : i == 5 ? String(Config::getInstance().getSpeechModelDir())
                                           : String(Config::getInstance().getLocalModelPath());
            put(row, "location", location);
            put(row, "progress", juce::jlimit(0., 1., progress[i]));
            put(row, "message", messages[i]);
            put(row, "action",
                primary.isEmpty() ? (running     ? "cancel"
                                     : installed ? "remove"
                                                 : "download")
                                  : primary);
            put(row, "secondary", secondary);
            items.add(row);
        };
        auto media = [&](Media& task, Bundle b) {
            add(Media::displayName(b), Media::isInstalled(b), task.isRunning(),
                Media::expectedTotalBytes(b), Media::sourceUrl(b));
        };
        media(tagger, Bundle::SampleTagger);
        media(beats, Bundle::BeatTracker);
        auto stem = [&](Stem& task, Model m) {
            add(Stem::displayName(m), Stem::isInstalled(m), task.isRunning(),
                Stem::expectedTotalBytes(m), Stem::sourceUrl(m));
        };
        stem(demucs, Model::Htdemucs);
        stem(spleeter, Model::Spleeter2s);
        add(Command::displayName(), Command::isInstalled(), command.isRunning(),
            Command::expectedTotalBytes(), Command::sourceUrl());
        auto& speech = Speech::getInstance();
        progress[5] = speech.downloadProgress();
        messages[5] = speech.lastError();
        add("Speech recognition", speech.isDownloaded(), speech.isDownloading() || speech.isBusy(),
            0, "Voice transcription",
            speech.isBusy()          ? "wait"
            : speech.isDownloading() ? "cancel"
            : speech.isDownloaded()  ? (speech.isLoaded() ? "unload" : "load")
                                     : "download",
            speech.isDownloaded() && !speech.isBusy() && !speech.isDownloading() ? "remove" : "");
        auto status = Download::getInstance().status();
        auto& llama = Llama::getInstance();
        const auto model = String(Config::getInstance().getLocalModelPath());
        const bool exists = juce::File::isAbsolutePath(model) && juce::File(model).existsAsFile();
        const bool busy = loading || llama.isLoading();
        progress[6] = double(status.phase == Download::Phase::Verifying ? status.bytesChecked
                                                                        : status.bytesDone) /
                      std::max(1.0, double(status.bytesTotal));
        if (status.phase == Download::Phase::Failed)
            messages[6] = "Download failed. Check the destination and connection.";
        else if (status.running())
            messages[6].clear();
        add("Local assistant", exists, status.running() || busy, status.bytesTotal,
            status.running() || status.resumable ? status.target.getFullPathName() : model,
            busy                    ? "wait"
            : status.transferring() ? "cancel"
            : status.running()      ? "wait"
            : status.resumable      ? "resume"
            : llama.isLoaded()      ? "unload"
            : exists                ? "load"
                                    : "download",
            busy || status.running() ? ""
            : status.resumable       ? "discard"
            : exists                 ? "download"
                                     : "");
        put(data, "entries", items);
        return data;
    }
    void apply(const Value& args) {
        const int i = args["index"];
        if (!args["index"].isInt() || i < 0 || i >= 7)
            return;
        auto row = list()["entries"][i];
        const auto action = args["action"].toString();
        if (action.isEmpty() || action == "wait" ||
            (action != row["action"].toString() && action != row["secondary"].toString()) ||
            args["source"] != row["source"] || args["name"] != row["name"] ||
            args["location"] != row["location"])
            return;
        if (i < 2) {
            auto b = i == 0 ? Bundle::SampleTagger : Bundle::BeatTracker;
            change(i == 0 ? tagger : beats, i, action, [b] { return Media::remove(b); });
        } else if (i < 4) {
            auto m = i == 2 ? Model::Htdemucs : Model::Spleeter2s;
            change(i == 2 ? demucs : spleeter, i, action, [m] { return Stem::remove(m); });
        } else if (i == 4)
            change(command, i, action, [] { return Command::remove(); });
        else if (i == 5) {
            auto& model = Speech::getInstance();
            if (action == "download")
                model.download();
            else if (action == "cancel")
                model.cancelDownload();
            else if (action == "load")
                model.load();
            else if (action == "unload")
                model.unload();
            else if (action == "remove")
                model.remove();
        } else
            local(action);
    }
};
}  // namespace magda::ruin_models

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../media_db/MediaDbIndexer.hpp"
#include "RuinMedia.hpp"

namespace magda::ruin_media {
// One scanner across all Ruin windows. A separate connection and bounded
// worker count keep browsing and preview available during an index build.
struct IndexRun {
    std::atomic<bool> cancelled{false}, running{true};
    std::atomic<int> count{0}, total{0}, phase{0};
    juce::String folder, result;
    bool valid(const juce::var& args) const {
        auto path = args["folder"].toString();
        return args["confirm"].isBool() && bool(args["confirm"]) && File::isAbsolutePath(path) &&
               File(path).getParentDirectory() != File(path) && args["policy"].isInt() &&
               int(args["policy"]) >= 0 && int(args["policy"]) <= 2 &&
               args["tags"].toString().length() <= 512;
    }
    void run(const juce::var& args, const std::filesystem::path& dbFile) {
        using Indexer = media::MediaDbIndexer;
        try {
            if (!valid(args) || !File(folder).isDirectory() ||
                File(folder) != File(args["folder"].toString())) {
                result = "Choose an available sample folder below the drive root.";
                running = false;
                return;
            }
            const std::filesystem::path root(folder.toWideCharPointer());
            media::MediaDatabase db(dbFile);
            const bool classify = args["classify"];
            auto encoder = classify ? media::MediaDbContext::getInstance().audioEncoder() : nullptr;
            auto text = [held = std::shared_ptr<media::ClapTextEncoder>{}]() mutable {
                held = media::MediaDbContext::getInstance().textEncoder();
                return held.get();
            };
            auto tokenizer = [held = std::shared_ptr<media::RobertaTokenizer>{}]() mutable {
                held = media::MediaDbContext::getInstance().tokenizer();
                return held.get();
            };
            Indexer index(db, encoder.get(), std::move(text), std::move(tokenizer));
            Indexer::ScanTagOptions tags;
            tags.root = root;
            tags.includeRootFolderName = args["rootName"];
            tags.includePathNodes = args["folders"];
            for (const auto& tag : juce::StringArray::fromTokens(args["tags"].toString(), ",", ""))
                if (tag.trim().isNotEmpty())
                    tags.customTags.push_back(tag.trim().toStdString());
            index.setScanTagOptions(std::move(tags));
            index.setShouldCancel([this] { return cancelled.load(); });
            index.setProgress([this](int done, int size, const auto&) {
                count = done;
                total = size;
            });
            constexpr Indexer::Mode modes[] = {Indexer::Mode::Incremental, Indexer::Mode::OnlyNew,
                                               Indexer::Mode::ForceAll};
            phase = 1;
            const auto stats = index.indexDirectory(root, 2, modes[int(args["policy"])]);
            result = juce::String(stats.inserted) + " new    /    " + juce::String(stats.updated) +
                     " updated    /    " + juce::String(stats.skipped) + " unchanged    /    " +
                     juce::String(stats.failed) + " failed";
            if (!cancelled && args["tempo"]) {
                count = total = 0;
                phase = 2;
                const auto t = index.measureMissingTempo(root);
                result += "    /    " + juce::String(t.measured) + " tempos";
                if (t.skipped)
                    result += " (some unavailable)";
            }
            if (!cancelled && encoder) {
                count = total = 0;
                phase = 3;
                const auto e = index.embedMissingAudio(root);
                result += "    /    " + juce::String(e.embedded) + " embeddings";
            } else if (classify && !cancelled)
                result += "    /    Sample Tagger unavailable";
            if (cancelled)
                result = "Stopped. " + result;
        } catch (const std::exception& e) {
            result = "Indexing failed: " + juce::String(e.what());
        }
        running = false;
    }
    juce::var status() const {
        using namespace ruin_settings;
        auto v = object();
        put(v, "kind", "indexProgress");
        put(v, "folder", folder);
        const bool active = running.load();
        put(v, "running", active);
        put(v, "cancelled", cancelled.load());
        put(v, "done", count.load());
        put(v, "total", total.load());
        put(v, "phase", phase.load());
        if (!active)
            put(v, "result", result);
        return v;
    }
};
struct Scanner {
    std::shared_ptr<IndexRun> current;
    std::unique_ptr<juce::ThreadPool> pool;
    ~Scanner() {
        if (current)
            current->cancelled = true;
    }
    void request(const juce::var& args) {
        if (args["mode"].toString() == "cancel") {
            if (current && current->running && current->folder == args["folder"].toString())
                current->cancelled = true;
            return;
        }
        if (args["mode"].toString() != "start" || (current && current->running))
            return;
        auto job = std::make_shared<IndexRun>();
        if (!job->valid(args)) {
            job->result = "Check the folder, tags and scan options before confirming.";
            job->running = false;
            current = job;
            return;
        }
        job->folder = args["folder"].toString();
        current = job;
        if (!pool)
            pool = std::make_unique<juce::ThreadPool>(1);
        pool->addJob([job, args] { job->run(args, media::MediaDbContext::dbPath()); });
    }
};
}  // namespace magda::ruin_media

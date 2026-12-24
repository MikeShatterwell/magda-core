// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ProjectManager.hpp"
#include "AutosaveActivity.hpp"
#include "../ui/windows/RuinPrompts.hpp"

#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <unordered_set>

#include "../audio/AudioThumbnailManager.hpp"
#include "../audio/FourOscMigration.hpp"
#include "../audio/sampling/SamplerMedia.hpp"
#include "../core/AppPaths.hpp"
#include "../core/AutomationManager.hpp"
#include "../core/ClipManager.hpp"
#include "../core/Config.hpp"
#include "../core/TempoUtils.hpp"
#include "../core/TrackManager.hpp"
#include "../core/UndoManager.hpp"
#include "../engine/AudioEngine.hpp"
#include "ProjectVersionMigration.hpp"
#include "serialization/ProjectSerializer.hpp"
#include "version.hpp"

namespace magda {

// The media directory has three roots, each with a distinct meaning to the
// user: what they recorded, what MAGDA computed from the timeline, and what
// they brought in from outside. kMediaSubdirs is the single source of truth —
// creation and migration both read it, and every accessor below derives from
// it (#2170).
static const char* const kRecordingsDir = "recordings";
static const char* const kRendersDir = "renders";
static const char* const kImportedDir = "imported";
static const char* const kMediaSubdirs[] = {kRecordingsDir, kRendersDir, kImportedDir};

// Roots retired by #2170, and the surviving root each one folds into.
struct LegacyMediaSubdir {
    const char* from;
    const char* to;
};
static const LegacyMediaSubdir kLegacyMediaSubdirs[] = {
    {"bounces", kRendersDir},
    {"external-edits", kImportedDir},
    {"stems", kRendersDir},
};
// Written into the media root when a fold actually moves something, so a later
// load can tell where a file went instead of guessing from its name (#2170).
static const char* const kMediaMovesFile = ".magda-media-moves.json";
// Left in a temp media folder some files could not be moved out of, naming the media folder
// of the project that still plays them, so the stale sweep spares it.
static const char* const kMediaKeptForFile = ".magda-kept-for";
static const char* const kTempRootDir = "MAGDA";
static const char* const kTempPrefix = "UnsavedProject_";
static constexpr int kStaleTempDays = 7;
static constexpr int kRecoveryRetentionDays = 30;
static constexpr int kDefaultAutoSaveIntervalMs = 60000;
static const char* const kProjectChangedWhileLoading =
    "The current project changed while the new project was loading. "
    "Open the file again to avoid losing those changes.";

namespace {

/** @brief Log why @p file failed to load and return what the user is told. Loading thread. */
juce::String reportLoadFailure(const juce::File& file) {
    juce::Logger::writeToLog("Failed to load project " + file.getFullPathName() + ": " +
                             ProjectSerializer::getLastError());
    if (ProjectSerializer::getLastLoadFailure() == ProjectLoadFailure::NewerSchema)
        return "This project was saved with a newer version of MAGDA. Update MAGDA to open it.";
    return "The project file could not be opened. It may be corrupted or from an "
           "incompatible version.";
}

juce::File getWritableTempRoot() {
    auto envTmp = juce::SystemStats::getEnvironmentVariable("TMPDIR", {});
    if (envTmp.isNotEmpty()) {
        auto envRoot = juce::File(envTmp);
        if (envRoot.createDirectory())
            return envRoot;
    }

    auto systemRoot = juce::File::getSpecialLocation(juce::File::tempDirectory);
    if (systemRoot.createDirectory())
        return systemRoot;

    auto privateTmp = juce::File("/private/tmp");
    if (privateTmp.createDirectory())
        return privateTmp;

    return systemRoot;
}

std::vector<juce::File> getTempRoots() {
    std::vector<juce::File> roots;
    const auto addUnique = [&roots](const juce::File& root) {
        if (root != juce::File() && std::find(roots.begin(), roots.end(), root) == roots.end())
            roots.push_back(root);
    };

    addUnique(getWritableTempRoot());
    addUnique(juce::File::getSpecialLocation(juce::File::tempDirectory));
    addUnique(juce::File("/tmp"));
    addUnique(juce::File("/private/tmp"));
    return roots;
}

bool isManagedTempMediaDirectory(const juce::File& directory) {
    if (!directory.isDirectory() || !directory.getFileName().startsWith(kTempPrefix))
        return false;

    for (const auto& root : getTempRoots()) {
        if (directory.isAChildOf(root.getChildFile(kTempRootDir)))
            return true;
    }
    return false;
}

juce::File createTempMediaDirectoryOnDisk() {
    auto tempRoot = getWritableTempRoot().getChildFile(kTempRootDir);
    tempRoot.createDirectory();

    if (!tempRoot.isDirectory()) {
        tempRoot = juce::File("/tmp").getChildFile(kTempRootDir);
        tempRoot.createDirectory();
    }

    const auto timestamp = juce::Time::getCurrentTime().formatted("%Y%m%d_%H%M%S");
    auto directory = tempRoot.getNonexistentChildFile(kTempPrefix + timestamp, {});
    directory.createDirectory();

    if (!directory.isDirectory()) {
        auto fallbackRoot = juce::File("/tmp").getChildFile(kTempRootDir);
        fallbackRoot.createDirectory();
        directory = fallbackRoot.getNonexistentChildFile(kTempPrefix + timestamp, {});
        directory.createDirectory();
    }
    return directory;
}

void resetTransportForProjectBoundary() {
    auto* audioEngine = TrackManager::getInstance().getAudioEngine();
    if (!audioEngine)
        return;

    audioEngine->stop();
    audioEngine->deactivateAllSessionClips();
    audioEngine->setLooping(false);
    audioEngine->locate(0.0);
}

// Paths are recorded relative to the media root, with '/' separators, so the
// record survives the project folder being moved, renamed, or opened on another
// platform. Returns an empty string for a path outside the tree.
juce::String mediaRelativePath(const juce::File& mediaRoot, const juce::File& file) {
    if (!file.isAChildOf(mediaRoot))
        return {};
    return file.getRelativePathFrom(mediaRoot).replaceCharacter('\\', '/');
}

std::map<juce::String, juce::String> readMediaMoves(const juce::File& mediaRoot) {
    std::map<juce::String, juce::String> record;
    const auto file = mediaRoot.getChildFile(kMediaMovesFile);
    if (!file.existsAsFile())
        return record;

    const auto parsed = juce::JSON::parse(file.loadFileAsString());
    if (auto* object = parsed.getDynamicObject())
        for (const auto& entry : object->getProperties())
            record[entry.name.toString()] = entry.value.toString();
    return record;
}

void writeMediaMoves(const juce::File& mediaRoot,
                     const std::map<juce::String, juce::String>& record) {
    auto object = std::make_unique<juce::DynamicObject>();
    for (const auto& [from, to] : record)
        object->setProperty(from, to);
    mediaRoot.getChildFile(kMediaMovesFile)
        .replaceWithText(juce::JSON::toString(juce::var(object.release())));
}

// What to do with a file whose destination name is already taken. Never
// overwrite either way: clobbering would destroy a file some other clip still
// points at.
enum class OnCollision {
    // Land beside it under a unique name. For a move that writes its new paths
    // out in the same operation, so nothing may be left behind.
    Uniquify,
    // Leave the file where it is. For the legacy fold, whose new paths only
    // reach the .mgd when the user next saves — a file that stays put keeps the
    // path already in the .mgd valid, and keeps every file that did move
    // resolvable by name alone.
    Skip,
};

// Move or copy every file under srcDir into dstDir, nested structure intact,
// recording where each one landed so the references to it can follow.
void moveMediaTree(const juce::File& srcDir, const juce::File& dstDir,
                   std::map<juce::String, juce::String>& moves, OnCollision onCollision,
                   ProjectManager::MediaTransfer transfer) {
    if (!srcDir.isDirectory() || srcDir == dstDir)
        return;

    dstDir.createDirectory();

    // Snapshot the listing before moving anything — iterating a directory while
    // emptying it is not something every platform defines.
    for (const auto& srcFile : srcDir.findChildFiles(juce::File::findFiles, true)) {
        auto dstFile = dstDir.getChildFile(srcFile.getRelativePathFrom(srcDir));
        dstFile.getParentDirectory().createDirectory();
        if (dstFile.exists()) {
            if (onCollision == OnCollision::Skip)
                continue;
            dstFile = dstFile.getNonexistentSibling();
        }
        const auto landed = transfer == ProjectManager::MediaTransfer::Copy
                                ? srcFile.copyFileTo(dstFile)
                                : srcFile.moveFileTo(dstFile);
        if (landed)
            moves[srcFile.getFullPathName()] = dstFile.getFullPathName();
    }

    if (transfer == ProjectManager::MediaTransfer::Copy)
        return;

    // Only the empty skeleton is left once every file has moved out. A skipped
    // collision keeps the directory alive, and the next load tries it again.
    if (srcDir.findChildFiles(juce::File::findFiles, true).isEmpty())
        srcDir.deleteRecursively();
}

// Re-point everything that can name a media file — pooled clip sources, take
// paths, and sampler/drum-pad samples — through `resolve`, which returns the
// new path for a file that moved or an empty string for one that did not.
// Returns the distinct old paths that were actually re-pointed.
std::set<juce::String> relinkMediaPaths(
    const std::function<juce::String(const juce::String&)>& resolve) {
    auto& clipManager = ClipManager::getInstance();
    auto& pool = SourcePool::getInstance();
    auto& thumbs = AudioThumbnailManager::getInstance();

    std::vector<ClipId> updatedClipIds;
    std::unordered_set<SourceId> relinkedSources;
    std::set<juce::String> relinkedPaths;

    for (const auto& clipInfo : clipManager.getClips()) {
        if (!clipInfo.isAudio())
            continue;

        bool touched = false;

        // Sources are pooled per file, so a moved file is relinked once however
        // many clips reference it; the clip loop only decides which clips need
        // re-notifying.
        for (const auto& event : clipInfo.audio().events) {
            const auto oldPath = event.sourceFilePath();
            const auto newPath = resolve(oldPath);
            if (newPath.isEmpty())
                continue;

            if (event.sourceId == INVALID_SOURCE_ID)
                continue;

            if (!relinkedSources.insert(event.sourceId).second) {
                touched = true;
                relinkedPaths.insert(oldPath);
                continue;
            }

            const auto owner = pool.relink(event.sourceId, newPath);
            if (owner == INVALID_SOURCE_ID)
                continue;
            if (owner != INVALID_SOURCE_ID && owner != event.sourceId) {
                // The destination was already pooled under another source: move
                // the events across rather than leaving two entries claiming
                // one file.
                clipManager.repointEventsToSource(event.sourceId, owner);
            }
            thumbs.invalidateFile(oldPath);
            thumbs.invalidateFile(newPath);
            touched = true;
            relinkedPaths.insert(oldPath);
        }

        if (auto* clip = clipManager.getClip(clipInfo.id)) {
            for (auto& take : clip->audio().takes) {
                const auto oldPath = take.filePath;
                const auto newPath = resolve(oldPath);
                if (newPath.isEmpty())
                    continue;
                thumbs.invalidateFile(oldPath);
                thumbs.invalidateFile(newPath);
                take.filePath = newPath;
                touched = true;
                relinkedPaths.insert(oldPath);
            }
        }

        if (touched)
            updatedClipIds.push_back(clipInfo.id);
    }

    if (!updatedClipIds.empty())
        clipManager.forceNotifyMultipleClipPropertiesChanged(updatedClipIds);

    // Collected samples live in imported/, so a media tree that moves takes the
    // samplers and drum pads pointing into it along too.
    for (auto& reference : magda::SamplerMedia::getInstance().references()) {
        const auto oldPath = reference.source.getFullPathName();
        const auto newPath = resolve(oldPath);
        if (newPath.isNotEmpty()) {
            reference.replace(juce::File(newPath));
            relinkedPaths.insert(oldPath);
        }
    }

    return relinkedPaths;
}

juce::StringArray pathComponents(juce::String path) {
    path = path.replaceCharacter('\\', '/');
    juce::StringArray components;
    components.addTokens(path, "/", {});
    components.removeEmptyStrings();
    return components;
}

int commonPathSuffixLength(const juce::String& first, const juce::String& second) {
    const auto firstParts = pathComponents(first);
    const auto secondParts = pathComponents(second);
    int score = 0;
    for (int firstIndex = firstParts.size() - 1, secondIndex = secondParts.size() - 1;
         firstIndex >= 0 && secondIndex >= 0 &&
         firstParts[firstIndex].equalsIgnoreCase(secondParts[secondIndex]);
         --firstIndex, --secondIndex) {
        ++score;
    }
    return score;
}

}  // namespace

ProjectCreationSettings ProjectManager::captureCreationSettingsFromConfig() {
    const auto& config = Config::getInstance();
    ProjectCreationSettings settings;
    settings.timelineLengthBars = config.getDefaultTimelineLengthBars();
    settings.defaults.zoomViewBars = config.getDefaultZoomViewBars();
    settings.defaults.autoCrossfade = config.getAutoCrossfadeByDefault();
    settings.defaults.overlapPlaysBoth = config.getClipOverlapPlaysBoth();
    settings.defaults.chordPreview = config.getChordPreviewOnByDefault();
    settings.defaults.postFxPostFader = config.getPostFxPostFaderByDefault();
    settings.defaults.clipColourMode = config.getClipColourMode();

    const auto customPalette = config.getTrackColourPalette();
    settings.defaults.colourPalette.reserve(settings.defaults.colourPalette.size() +
                                            customPalette.size());
    for (const auto& entry : customPalette)
        settings.defaults.colourPalette.push_back({entry.colour, juce::String(entry.name)});

    return settings;
}

void ProjectManager::seedProjectFromConfig(ProjectInfo& project) {
    const auto& config = Config::getInstance();
    auto settings = captureCreationSettingsFromConfig();
    project.timelineLengthBars = settings.timelineLengthBars;
    project.defaults = std::move(settings.defaults);

    project.sampleRate = config.getRenderSampleRate();
    project.renderBitDepth = config.getRenderBitDepth();
    project.bounceBitDepth = config.getBounceBitDepth();

    // Credits describing the person rather than the work. Only the fields
    // flagged for it are seeded - a stored default for the title or the year
    // would be wrong in every project after the first.
    const auto& metadataDefaults = config.getProjectMetadataDefaults();
    for (const auto& field : kProjectMetadataFields) {
        if (!field.seededFromDefaults)
            continue;
        const auto entry = metadataDefaults.find(field.key);
        if (entry != metadataDefaults.end())
            project.metadata.*field.member = juce::String(entry->second);
    }
}

void ProjectManager::applyConfigPaletteToCurrentProject() {
    if (!isProjectOpen_)
        return;

    auto palette = captureCreationSettingsFromConfig().defaults.colourPalette;
    if (currentProject_.defaults.colourPalette == palette)
        return;
    currentProject_.defaults.colourPalette = std::move(palette);
    markDirty();
}

ProjectManager& ProjectManager::getInstance() {
    static ProjectManager instance;
    return instance;
}

ProjectManager::ProjectManager() {
    // Initialize with default project info
    currentProject_.name = "Untitled";
    currentProject_.version = MAGDA_VERSION;

    // Create temp media directory so recordings/renders have a home even before
    // the user explicitly creates or saves a project.
    createTempMediaDirectory();
    ensureMediaSubdirectories(mediaDirectory_);

    startAutoSaveTimer(kDefaultAutoSaveIntervalMs);
}

/**
 * @brief Start autosaving, if there is a message thread to autosave on.
 *
 * A headless host reaches this singleton too, and has no message loop: the
 * test binary does, through the timeline's tempo sync. Making a timer there
 * costs the process its exit, because JUCE tears its timer thread down after
 * the message manager, waiting on it without a deadline.
 */
void ProjectManager::startAutoSaveTimer(int intervalMs) {
    if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
        return;

    if (autoSaveTimer_ == nullptr)
        autoSaveTimer_ = std::make_unique<juce::TimedCallback>([this] { autoSaveTick(); });

    autoSaveIntervalMs_ = intervalMs;
    autoSaveTimer_->startTimer(intervalMs);
}

ProjectManager::~ProjectManager() {
    autoSaveTimer_.reset();
    autosaveCapture_.reset();
    finishPendingSave();
    joinBackgroundThread();
    joinAutosaveThread();
}

void ProjectManager::joinAutosaveThread() {
    if (autosaveThread_.joinable())
        autosaveThread_.join();
}

void ProjectManager::joinBackgroundThread() {
    if (loadThread_.joinable())
        loadThread_.join();
}

// ============================================================================
// Project Lifecycle
// ============================================================================

bool ProjectManager::newProject(UnsavedChangesPolicy policy) {
    finishPendingSave();
    if (isDirty_ && (policy == UnsavedChangesPolicy::Refuse ||
                     (policy == UnsavedChangesPolicy::AskUser && !showUnsavedChangesDialog()))) {
        return false;
    }

    beginProjectTeardown();

    // The user either saved or explicitly abandoned the previous project.
    deleteAutosaveFile();

    // Clear all project content from singleton managers. Source ids are
    // project-scoped like clip ids, so the pool empties here rather than in
    // clearAllClips, which the project LOAD path also calls after staging.
    TrackManager::getInstance().clearAllTracks();
    ClipManager::getInstance().clearAllClips();
    SourcePool::getInstance().clear();
    AutomationManager::getInstance().clearAll();

    // Reset project state
    currentProject_ = ProjectInfo();
    currentProject_.name = "Untitled";
    currentProject_.version = MAGDA_VERSION;
    seedProjectFromConfig(currentProject_);
    currentFile_ = juce::File();
    isProjectOpen_ = true;
    interactiveRecoveryAllowedForCurrentOpen_ = true;

    // Create temp media directory for unsaved project
    createTempMediaDirectory();
    ensureMediaSubdirectories(mediaDirectory_);

    // The old project's commands reference ids that no longer exist.
    UndoManager::getInstance().clearHistory();
    clearDirty();
    notifyProjectOpened();

    return true;
}

void ProjectManager::seedCurrentProjectFromConfig() {
    if (!isProjectOpen_) {
        auto settings = captureCreationSettingsFromConfig();
        currentProject_.timelineLengthBars = settings.timelineLengthBars;
        currentProject_.defaults = std::move(settings.defaults);
    }
}

bool ProjectManager::requiresV1ProjectCopy() const {
    return currentFile_ != juce::File{} &&
           project_version::needsV1Copy(currentProject_.version, MAGDA_VERSION);
}

bool ProjectManager::saveProject() {
    if (requiresV1ProjectCopy()) {
        lastError_ = "Save this v0 project as a new v1 project using Save As.";
        return false;
    }
    if (currentFile_.getFullPathName().isEmpty() ||
        !currentFile_.getParentDirectory().isDirectory()) {
        lastError_ = "No file path set. Use Save As.";
        return false;
    }

    return saveProjectAs(currentFile_);
}

bool ProjectManager::saveProjectAs(const juce::File& file, MediaTransfer transfer) {
    finishPendingSave();
    // Ensure the .mgd file lives inside a wrapper folder named after the project.
    // If the user picked /path/to/MyProject.mgd, wrap it as /path/to/MyProject/MyProject.mgd.
    // If it's already inside a matching folder, use it as-is.
    auto actualFile = saveTargetFor(file);
    const bool resave = currentFile_ != juce::File{} && actualFile == currentFile_;
    auto expected = diskStamp_;
    if (resave && !actualFile.existsAsFile())
        expected = {};
    if (resave && expected != ProjectFileStamp::read(actualFile)) {
        lastError_ = ProjectFileStamp::conflict;
        return false;
    }
    if (requiresV1ProjectCopy()) {
        if (!project_version::isSeparateProject(currentFile_, actualFile)) {
            // A name is a folder (saveTargetFor), so the original's name anywhere is the original.
            lastError_ = actualFile == currentFile_
                             ? "A project with this name is the v0 original, which v1 does not "
                               "overwrite. Give the v1 project a different name."
                             : "Save this v0 project as a new v1 project in a separate folder. "
                               "The original project must remain available to v0.";
            return false;
        }
        transfer = MediaTransfer::Copy;
    }
    auto projectName = file.getFileNameWithoutExtension();
    if (!actualFile.getParentDirectory().createDirectory()) {
        lastError_ = "Failed to create project directory: " +
                     actualFile.getParentDirectory().getFullPathName();
        return false;
    }

    // Set up the target media directory before serializing so any clips that
    // point at the unsaved project's temp media folder are rewritten to the
    // durable project media folder in the saved .mgd.
    auto oldMediaDir = mediaDirectory_;
    juce::String mediaDirName = actualFile.getFileNameWithoutExtension() + "_Media";
    auto targetMediaDir = actualFile.getParentDirectory().getChildFile(mediaDirName);
    ensureMediaSubdirectories(targetMediaDir);

    // Files an earlier save of this project could not move are tried again first.
    if (unmovedMediaGeneration_ == projectGeneration_ && unmovedMediaDir_ != targetMediaDir &&
        unmovedMediaDir_.isDirectory() &&
        migrateMediaFiles(unmovedMediaDir_, targetMediaDir, MediaTransfer::Move) == 0)
        unmovedMediaDir_ = juce::File();

    if (oldMediaDir != juce::File() && oldMediaDir != targetMediaDir && oldMediaDir.isDirectory() &&
        migrateMediaFiles(oldMediaDir, targetMediaDir, transfer) > 0) {
        unmovedMediaDir_ = oldMediaDir;
        unmovedMediaGeneration_ = projectGeneration_;
    }

    if (requiresV1ProjectCopy() &&
        daw::audio::convertFourOscDevices(TrackManager::getInstance()) > 0)
        markDirty();

    // Capture live plugin state before serializing. Runs after the migration
    // above, not before it: the migration re-points samplers and drum pads at
    // the files it just moved, and a state captured before that would freeze
    // the pre-move paths into the .mgd, leaving their samples missing when the
    // saved project is reopened.
    if (onBeforeSave)
        onBeforeSave();

    // Prepare updated project info without mutating currentProject_ yet
    ProjectInfo newProject = currentProject_;
    newProject.filePath = actualFile.getFullPathName();
    newProject.name = projectName;
    newProject.autosaveMediaDirectory.clear();

    // Which engine wrote it, so opening it under the other one knows whether
    // this project has been through that engine's migration (#2437).
    newProject.savedWithEngine = "magda";
    newProject.version = MAGDA_VERSION;

    // Save to file
    if (!ProjectSerializer::saveToFile(actualFile, newProject, resave ? &expected : nullptr)) {
        DBG("Failed to save project: " + ProjectSerializer::getLastError());
        if (ProjectSerializer::getLastError() == ProjectFileStamp::conflict) {
            lastError_ = ProjectFileStamp::conflict;
            return false;
        }
        lastError_ =
            "The project could not be saved. Please check disk space and file permissions.";
        return false;
    }

    // Commit updated state only after successful save
    const bool wasOpen = isProjectOpen_;
    currentProject_ = std::move(newProject);
    currentFile_ = std::move(actualFile);
    diskStamp_ = ProjectFileStamp::read(currentFile_);
    isProjectOpen_ = true;
    if (!wasOpen)
        interactiveRecoveryAllowedForCurrentOpen_ = true;
    mediaDirectory_ = std::move(targetMediaDir);

    clearDirty();
    deleteAutosaveFile();

    if (!wasOpen) {
        notifyProjectOpened();
    } else {
        notifyProjectSaved();
    }

    return true;
}

struct ProjectManager::BackgroundSave {
    ProjectFileStamp expected, writtenStamp;
    juce::var snapshot;
    std::shared_ptr<BackgroundSave> queued;
    static void start(ProjectManager& pm, const std::shared_ptr<BackgroundSave>& save);
    std::vector<std::function<void(bool, const juce::String&)>> followups;
    juce::File file;
    ProjectInfo info;
    std::uint64_t revision = 0;
    std::uint64_t generation = 0;
    std::uint64_t undoState = 0;
    std::function<void(bool, const juce::String&)> onDone;
    bool written = false;
    juce::String error;
    double captureMs = 0, writeMs = 0;
};

void ProjectManager::saveProjectInBackground(
    std::function<void(bool saved, const juce::String& error)> onDone) {
    if (pendingSave_) {
        const auto& latest = pendingSave_->queued ? pendingSave_->queued : pendingSave_;
        if (latest->revision == mutationRevision_) {
            pendingSave_->followups.push_back(std::move(onDone));
            return;
        }
    }
    const auto file = currentFile_;
    const auto mediaDir =
        file.getParentDirectory().getChildFile(file.getFileNameWithoutExtension() + "_Media");
    // Only a plain re-save is moved off the thread: media migration and v1 copies stay synchronous.
    if (!isProjectOpen_ || requiresV1ProjectCopy() || file.getFullPathName().isEmpty() ||
        !file.getParentDirectory().isDirectory() || saveTargetFor(file) != file ||
        mediaDirectory_ != mediaDir ||
        (unmovedMediaGeneration_ == projectGeneration_ && unmovedMediaDir_ != juce::File())) {
        const bool saved = saveProject();
        if (onDone)
            onDone(saved, saved ? juce::String() : lastError_);
        return;
    }

    const auto started = juce::Time::getMillisecondCounterHiRes();
    ensureMediaSubdirectories(mediaDir);
    if (onBeforeSave)
        onBeforeSave();

    auto save = std::make_shared<BackgroundSave>();
    save->file = file;
    save->info = currentProject_;
    save->info.filePath = file.getFullPathName();
    save->info.name = file.getFileNameWithoutExtension();
    save->info.autosaveMediaDirectory.clear();
    save->info.savedWithEngine = "magda";  // #2437, as in saveProjectAs
    save->info.version = MAGDA_VERSION;
    save->revision = mutationRevision_;
    save->generation = projectGeneration_;
    save->undoState = UndoManager::getInstance().currentState();
    save->onDone = std::move(onDone);
    // Deep copy, as for autosave: the tree can hold vars the live project owns.
    save->snapshot = ProjectSerializer::serializeProject(save->info, file).clone();
    save->captureMs = juce::Time::getMillisecondCounterHiRes() - started;
    if (pendingSave_) {
        // Keep only the latest requested checkpoint. Never recapture newer,
        // unsaved changes when the preceding disk write finishes.
        pendingSave_->followups.push_back(std::move(save->onDone));
        pendingSave_->queued = std::move(save);
        return;
    }
    BackgroundSave::start(*this, save);
}

void ProjectManager::BackgroundSave::start(ProjectManager& pm,
                                            const std::shared_ptr<BackgroundSave>& save) {
    save->expected = pm.diskStamp_;
    pm.pendingSave_ = save;
    pm.saveThread_ = std::thread([save, json = std::move(save->snapshot)]() mutable {
        const auto writeStarted = juce::Time::getMillisecondCounterHiRes();
        save->written = ProjectSerializer::writeProjectJson(save->file, json, 1, save->error,
                                                            &save->expected);
        if (save->written)
            save->writtenStamp = ProjectFileStamp::read(save->file);
        json = juce::var();
        save->writeMs = juce::Time::getMillisecondCounterHiRes() - writeStarted;
        juce::MessageManager::callAsync([save] {
            auto& pm = getInstance();
            if (pm.pendingSave_ == save)
                pm.applyBackgroundSave(save);
        });
    });
}

void ProjectManager::finishPendingSave() {
    while (auto save = pendingSave_)
        applyBackgroundSave(save);
}

void ProjectManager::applyBackgroundSave(const std::shared_ptr<BackgroundSave>& save) {
    if (saveThread_.joinable())
        saveThread_.join();
    pendingSave_.reset();

    if (!save->written) {
        lastError_ = "The project could not be saved. Please check disk space and file permissions.";
        if (save->error == ProjectFileStamp::conflict)
            lastError_ = save->error;
        juce::Logger::writeToLog("[save] failed: " + save->error);
        for (auto& callback : save->followups)
            if (callback)
                callback(false, lastError_);
        if (save->onDone)
            save->onDone(false, lastError_);
        return;
    }
    juce::Logger::writeToLog("[save] " + juce::String(save->captureMs, 0) +
                             " ms on the message thread, " + juce::String(save->writeMs, 0) +
                             " ms writing in the background");

    if (projectGeneration_ == save->generation && currentFile_ == save->file) {
        diskStamp_ = save->writtenStamp;
        currentProject_.filePath = save->info.filePath;
        currentProject_.name = save->info.name;
        currentProject_.autosaveMediaDirectory.clear();
        currentProject_.savedWithEngine = save->info.savedWithEngine;
        currentProject_.version = save->info.version;
        if (mutationRevision_ == save->revision) {
            clearDirty();
            deleteAutosaveFile();
        } else {
            // Edited during the write: the file holds the captured state, not the current one.
            UndoManager::getInstance().markStateSaved(save->undoState);
            refreshDirtyState();
        }
        notifyProjectSaved();
    }
    if (!save->followups.empty()) {
        auto complete = [callbacks = std::move(save->followups)](bool ok, const juce::String& error) {
            for (const auto& callback : callbacks)
                if (callback)
                    callback(ok, error);
        };
        if (projectGeneration_ != save->generation || currentFile_ != save->file)
            complete(false, "Project changed before the pending save.");
        else if (!save->queued)
            complete(true, {});
        else if (pendingSave_)
            complete(false, "Another save has already started.");
        else {
            save->queued->onDone = std::move(complete);
            BackgroundSave::start(*this, save->queued);
        }
    }
    if (save->onDone)
        save->onDone(true, {});
}

juce::File ProjectManager::saveTargetFor(const juce::File& file) {
    const auto projectName = file.getFileNameWithoutExtension();
    const auto parent = file.getParentDirectory();
    if (parent.getFileName() == projectName)
        return file;
    return parent.getChildFile(projectName).getChildFile(file.getFileName());
}

bool ProjectManager::loadProject(const juce::File& file,
                                 const std::function<void(const ProjectInfo&)>& onBeforeCommit) {
    // Check for unsaved changes in current project
    finishPendingSave();
    if (isDirty_ && !showUnsavedChangesDialog()) {
        return false;
    }

    // Check file exists
    if (!file.existsAsFile()) {
        lastError_ = "File does not exist: " + file.getFullPathName();
        return false;
    }

    auto fileToLoad = file;
    const auto recovery = recoverySession().projectCandidate(file);
    if (recovery.snapshot.existsAsFile()) {
        const auto choice = promptRecovery(recovery);
        // An offer nobody saw stays open, so the next load makes it again.
        if (!ruin_prompts::asked) {
            lastError_.clear();
            return false;
        }
        markRecoveryOffered(recovery);
        switch (choice) {
            case RecoveryChoice::Recover:
                fileToLoad = recovery.snapshot;
                break;
            case RecoveryChoice::Discard:
                discardRecovery(recovery);
                break;
            case RecoveryChoice::Cancel:
                lastError_.clear();
                return false;
        }
    }

    // Stage first (file I/O + parse + validate)
    StagedProjectData staged;
    if (!ProjectSerializer::loadAndStage(fileToLoad, staged)) {
        lastError_ = reportLoadFailure(fileToLoad);
        return false;
    }

    if (fileToLoad != file)
        return commitRecovery(recovery, staged, onBeforeCommit);
    commitStagedProject(staged, file, false, onBeforeCommit);

    return true;
}

void ProjectManager::commitStagedProject(
    StagedProjectData& staged, const juce::File& file, bool recoveredFromAutosave,
    const std::function<void(const ProjectInfo&)>& onBeforeCommit, bool allowInteractiveRecovery) {
    beginProjectTeardown();
    if (!recoveredFromAutosave)
        deleteAutosaveFile();

    // Set tempo/time sig/loop on the audio engine BEFORE committing tracks & clips,
    // so that audio engine clip sync uses the correct BPM.
    if (onBeforeCommit)
        onBeforeCommit(staged.info);

    ProjectSerializer::commitStaged(staged);

    // Always the original file as the canonical project file, even when recovered from autosave.
    currentProject_ = staged.info;
    currentProject_.filePath = file.getFullPathName();
    currentFile_ = file;
    diskStamp_ = ProjectFileStamp::read(currentFile_);
    isProjectOpen_ = true;
    interactiveRecoveryAllowedForCurrentOpen_ = allowInteractiveRecovery;

    juce::String mediaDirName = file.getFileNameWithoutExtension() + "_Media";
    mediaDirectory_ = file.getParentDirectory().getChildFile(mediaDirName);
    ensureMediaSubdirectories(mediaDirectory_);

    // The previous project's undo stack references track and clip ids that are gone.
    UndoManager::getInstance().clearHistory();
    clearDirty();

    // Projects saved before #2170 still have the retired media roots on disk.
    // Runs after clearDirty() so the dirty flag it raises survives.
    foldLegacyMediaDirectories(mediaDirectory_);

    if (recoveredFromAutosave) {
        markDirty();
        currentProject_.lastModified = staged.info.lastModified;
    }

    notifyProjectOpened();

    if (onAfterLoad)
        onAfterLoad(currentProject_);
}

bool ProjectManager::exportDawProject(const juce::File& file) {
    if (onBeforeSave)
        onBeforeSave();

    ProjectInfo exportInfo = currentProject_;
    if (exportInfo.name.isEmpty())
        exportInfo.name = file.getFileNameWithoutExtension();
    exportInfo.touch();

    if (!ProjectSerializer::exportToDawProject(file, exportInfo)) {
        DBG("Failed to export DAWproject: " + ProjectSerializer::getLastError());
        lastError_ = ProjectSerializer::getLastError();
        return false;
    }

    return true;
}

void ProjectManager::importDawProjectAsync(
    const juce::File& file, const std::function<void(const ProjectInfo&)>& onBeforeCommit,
    const std::function<void(bool, const juce::String&)>& onComplete) {
    // Pre-flight checks on the message thread.
    finishPendingSave();
    if (isDirty_ && !showUnsavedChangesDialog()) {
        if (onComplete)
            onComplete(false, {});  // empty error = user cancelled
        return;
    }

    if (!file.existsAsFile()) {
        if (onComplete)
            onComplete(false, "File does not exist: " + file.getFullPathName());
        return;
    }

    // Stage embedded media in a new directory without replacing the current
    // project's media root. The new root becomes active only after the import
    // has fully staged and its revision check succeeds.
    const auto importMediaDirectory = createTempMediaDirectoryOnDisk();
    ensureMediaSubdirectories(importMediaDirectory);
    const auto importedDir = importMediaDirectory.getChildFile(kImportedDir);

    // Join any previous background load before starting a new one.
    joinBackgroundThread();

    // Config is mutable on the message thread. Never read it from the loader.
    const auto creationSettings = captureCreationSettingsFromConfig();

    const auto startingRevision = mutationRevision_;
    const auto& fileCopy = file;
    loadThread_ = std::thread([fileCopy, importedDir, importMediaDirectory, startingRevision,
                               creationSettings, onBeforeCommit, onComplete, this]() {
        auto staged = std::make_shared<StagedProjectData>();
        const bool ok = ProjectSerializer::loadDawProjectAndStage(fileCopy, *staged, importedDir,
                                                                  creationSettings);
        juce::String error;
        if (!ok) {
            DBG("Failed to import DAWproject: " + ProjectSerializer::getLastError());
            error = ProjectSerializer::getLastError();
        }

        // Bounce back to the message thread for commit + notification.
        juce::MessageManager::callAsync([this, staged, ok, error, importMediaDirectory,
                                         startingRevision, onBeforeCommit, onComplete]() {
            if (ok) {
                if (mutationRevision_ != startingRevision) {
                    importMediaDirectory.deleteRecursively();
                    if (onComplete)
                        onComplete(false, kProjectChangedWhileLoading);
                    return;
                }

                beginProjectTeardown();
                deleteAutosaveFile();

                if (onBeforeCommit)
                    onBeforeCommit(staged->info);

                ProjectSerializer::commitStaged(*staged);

                currentProject_ = staged->info;
                currentProject_.filePath = {};
                currentFile_ = juce::File();
                mediaDirectory_ = importMediaDirectory;
                isProjectOpen_ = true;
                interactiveRecoveryAllowedForCurrentOpen_ = true;

                // An import has never been saved as a .mgd, so it starts dirty
                // — but the previous project's undo stack still has to go.
                UndoManager::getInstance().clearHistory();
                clearDirty();
                markDirty();
                notifyProjectOpened();

                if (onAfterLoad)
                    onAfterLoad(currentProject_);
            } else {
                importMediaDirectory.deleteRecursively();
            }

            if (onComplete)
                onComplete(ok, error);
        });
    });
}

void ProjectManager::loadProjectAsync(
    const juce::File& file, const std::function<void(const ProjectInfo&)>& onBeforeCommit,
    const std::function<void(bool, const juce::String&)>& onComplete) {
    // Pre-flight checks on the message thread
    finishPendingSave();
    if (isDirty_ && !showUnsavedChangesDialog()) {
        if (onComplete)
            onComplete(false, {});  // empty error = user cancelled, not a failure
        return;
    }

    if (!file.existsAsFile()) {
        if (onComplete)
            onComplete(false, "File does not exist: " + file.getFullPathName());
        return;
    }

    auto fileToLoad = file;
    const auto recovery = recoverySession().projectCandidate(file);
    bool recoveredFromAutosave = false;
    if (recovery.snapshot.existsAsFile()) {
        const auto choice = promptRecovery(recovery);
        // An offer nobody saw stays open, so the next load makes it again.
        if (!ruin_prompts::asked) {
            if (onComplete)
                onComplete(false, {});
            return;
        }
        markRecoveryOffered(recovery);
        switch (choice) {
            case RecoveryChoice::Recover:
                fileToLoad = recovery.snapshot;
                recoveredFromAutosave = true;
                break;
            case RecoveryChoice::Discard:
                discardRecovery(recovery);
                break;
            case RecoveryChoice::Cancel:
                if (onComplete)
                    onComplete(false, {});
                return;
        }
    }

    // Capture file path for the background thread
    auto fileCopy = fileToLoad;

    // Join any previous background load before starting a new one
    joinBackgroundThread();

    // Snapshot mutable Preferences before launching the background loader.
    const auto creationSettings = captureCreationSettingsFromConfig();

    const auto startingRevision = mutationRevision_;
    const auto& originalFile = file;

    // Launch background thread for I/O + parse + staging
    loadThread_ =
        std::thread([fileCopy, originalFile, recoveredFromAutosave, recovery, creationSettings,
                     onBeforeCommit, onComplete, startingRevision, this]() {
            auto staged = std::make_shared<StagedProjectData>();
            bool ok = ProjectSerializer::loadAndStage(fileCopy, *staged, creationSettings);
            juce::String error;
            if (!ok)
                error = reportLoadFailure(fileCopy);

            // Bounce back to the message thread for commit + notification
            juce::MessageManager::callAsync([this, staged, ok, error, originalFile,
                                             recoveredFromAutosave, recovery, startingRevision,
                                             onBeforeCommit, onComplete]() {
                if (ok) {
                    if (mutationRevision_ != startingRevision) {
                        if (onComplete)
                            onComplete(false, kProjectChangedWhileLoading);
                        return;
                    }

                    if (recoveredFromAutosave) {
                        const bool recovered = commitRecovery(recovery, *staged, onBeforeCommit);
                        if (onComplete)
                            onComplete(recovered, recovered ? juce::String() : lastError_);
                        return;
                    }
                    commitStagedProject(*staged, originalFile, false, onBeforeCommit);
                }

                if (onComplete)
                    onComplete(ok, error);
            });
        });
}

void ProjectManager::loadProjectAsyncControlled(
    const juce::File& file, ControlledLoadOptions options,
    const std::function<void(const ProjectInfo&)>& onBeforeCommit,
    const std::function<void(ControlledLoadResult)>& onComplete) {
    const auto finish = [onComplete](ControlledLoadResult result) {
        if (onComplete)
            onComplete(std::move(result));
    };
    if (options.shouldCancel && options.shouldCancel()) {
        finish({ControlledLoadStatus::Cancelled, false, {}});
        return;
    }
    finishPendingSave();
    if (isDirty_ && options.unsavedChanges != UnsavedChangesPolicy::Discard) {
        finish({ControlledLoadStatus::Conflict, false, {}, LoadRefusal::UnsavedChanges});
        return;
    }
    if (!file.hasFileExtension(".mgd")) {
        finish({ControlledLoadStatus::InvalidFormat, false, {}});
        return;
    }
    if (!file.existsAsFile()) {
        finish({ControlledLoadStatus::NotFound, false, {}});
        return;
    }

    auto fileToLoad = file;
    auto recovery = recoverySession().projectCandidate(file, true);
    if (!recovery.snapshot.existsAsFile())
        recovery = inspectLegacyRecovery(file.getSiblingFile(file.getFileName() + ".autosave"));
    const auto autosaveFile = recovery.snapshot;
    bool recoveredFromAutosave = false;
    if (autosaveFile.existsAsFile()) {
        if (options.autosaveRecovery == AutosaveRecoveryPolicy::Fail) {
            finish({ControlledLoadStatus::Conflict, false, {}, LoadRefusal::Autosave});
            return;
        }
        if (options.autosaveRecovery == AutosaveRecoveryPolicy::Recover) {
            fileToLoad = autosaveFile;
            recoveredFromAutosave = true;
        }
    }

    joinBackgroundThread();
    const auto creationSettings = captureCreationSettingsFromConfig();
    const auto startingRevision = mutationRevision_;
    loadThread_ = std::thread([this, fileToLoad, file, recoveredFromAutosave, recovery,
                               creationSettings, options = std::move(options), onBeforeCommit,
                               finish, startingRevision]() mutable {
        auto staged = std::make_shared<StagedProjectData>();
        if (!ProjectSerializer::loadAndStage(fileToLoad, *staged, creationSettings)) {
            reportLoadFailure(fileToLoad);
            juce::MessageManager::callAsync([finish] {
                finish({ControlledLoadStatus::Failed, false, {}});
            });
            return;
        }
        if (options.shouldCancel && options.shouldCancel()) {
            juce::MessageManager::callAsync([finish] {
                finish({ControlledLoadStatus::Cancelled, false, {}});
            });
            return;
        }

        const auto inspection = options.inspect ? options.inspect(*staged) : LoadInspection{};
        if ((!options.allowMissingMedia && inspection.missingMediaCount > 0) ||
            (!options.allowUnavailableDevices && inspection.unavailableDeviceCount > 0)) {
            juce::MessageManager::callAsync([finish, inspection] {
                finish({ControlledLoadStatus::Conflict, false, inspection,
                        LoadRefusal::LoadProblems});
            });
            return;
        }

        juce::MessageManager::callAsync([this, staged, file, recoveredFromAutosave, recovery,
                                         startingRevision, shouldCancel = options.shouldCancel,
                                         inspection, onBeforeCommit, finish]() mutable {
            if (shouldCancel && shouldCancel()) {
                finish({ControlledLoadStatus::Cancelled, false, inspection});
                return;
            }
            if (mutationRevision_ != startingRevision) {
                finish({ControlledLoadStatus::Conflict, false, inspection,
                        LoadRefusal::EditedWhileLoading});
                return;
            }
            if (recoveredFromAutosave) {
                if (!commitRecovery(recovery, *staged, onBeforeCommit, false)) {
                    finish({ControlledLoadStatus::Failed, false, inspection});
                    return;
                }
            } else {
                commitStagedProject(*staged, file, false, onBeforeCommit, false);
            }
            finish({ControlledLoadStatus::Succeeded, recoveredFromAutosave, inspection});
        });
    });
}

bool ProjectManager::closeProject(UnsavedChangesPolicy policy) {
    finishPendingSave();
    if (isDirty_ && (policy == UnsavedChangesPolicy::Refuse ||
                     (policy == UnsavedChangesPolicy::AskUser && !showUnsavedChangesDialog()))) {
        return false;
    }

    beginProjectTeardown();
    deleteAutosaveFile();

    // Clear all project content from singleton managers. Source ids are
    // project-scoped like clip ids, so the pool empties here rather than in
    // clearAllClips, which the project LOAD path also calls after staging.
    TrackManager::getInstance().clearAllTracks();
    ClipManager::getInstance().clearAllClips();
    SourcePool::getInstance().clear();
    AutomationManager::getInstance().clearAll();

    // Reset state
    currentProject_ = ProjectInfo();
    isProjectOpen_ = false;
    interactiveRecoveryAllowedForCurrentOpen_ = true;
    seedCurrentProjectFromConfig();
    currentFile_ = juce::File();
    mediaDirectory_ = juce::File();
    UndoManager::getInstance().clearHistory();
    clearDirty();
    notifyProjectClosed();

    return true;
}

// ============================================================================
// Project State
// ============================================================================

juce::String ProjectManager::getProjectName() const {
    if (currentFile_.existsAsFile()) {
        return currentFile_.getFileNameWithoutExtension();
    }
    return currentProject_.name;
}

void ProjectManager::setTempo(double tempo) {
    const double clampedTempo = clampBpm(tempo);
    if (currentProject_.tempo != clampedTempo) {
        currentProject_.tempo = clampedTempo;
        markDirty();
        for (auto* listener : listeners_)
            listener->projectPropertiesChanged();
    }
}

void ProjectManager::setTimeSignature(int numerator, int denominator) {
    const int clampedNumerator = clampTimeSignatureValue(numerator);
    const int clampedDenominator = clampTimeSignatureValue(denominator);
    if (currentProject_.timeSignatureNumerator != clampedNumerator ||
        currentProject_.timeSignatureDenominator != clampedDenominator) {
        currentProject_.timeSignatureNumerator = clampedNumerator;
        currentProject_.timeSignatureDenominator = clampedDenominator;
        markDirty();
        for (auto* listener : listeners_)
            listener->projectPropertiesChanged();
    }
}

void ProjectManager::setKey(int root, int quality) {
    root = juce::jlimit(-1, 11, root);
    quality = juce::jlimit(0, 1, quality);
    // A new quality replaces a scale chosen for the old one. A new root keeps it.
    const bool keep = root >= 0 && quality == currentProject_.keyQuality;
    setKeyScale(root, quality, keep ? currentProject_.keyScale : juce::String(),
                root >= 0 && currentProject_.keyLock);
}

void ProjectManager::setKeyScale(int root, int quality, const juce::String& scale, bool lock) {
    root = juce::jlimit(-1, 11, root);
    quality = juce::jlimit(0, 1, quality);
    if (currentProject_.keyRoot != root || currentProject_.keyQuality != quality ||
        currentProject_.keyScale != scale || currentProject_.keyLock != lock) {
        currentProject_.keyRoot = root;
        currentProject_.keyQuality = quality;
        currentProject_.keyScale = scale;
        currentProject_.keyLock = lock;
        markDirty();
        for (auto* listener : listeners_)
            listener->projectPropertiesChanged();
    }
}

void ProjectManager::setLoopSettings(bool enabled, double startBeats, double endBeats) {
    if (currentProject_.loopEnabled != enabled || currentProject_.loopStartBeats != startBeats ||
        currentProject_.loopEndBeats != endBeats) {
        currentProject_.loopEnabled = enabled;
        currentProject_.loopStartBeats = startBeats;
        currentProject_.loopEndBeats = endBeats;
        markDirty();
        for (auto* listener : listeners_)
            listener->projectPropertiesChanged();
    }
}

SceneId ProjectManager::appendSessionScene() {
    const auto index = static_cast<int>(currentProject_.scenes.size());
    const auto id = currentProject_.nextSceneId++;
    currentProject_.scenes.push_back(makeDefaultProjectScene(id, index));
    markDirty();
    for (auto* listener : listeners_)
        listener->projectPropertiesChanged();
    return id;
}

bool ProjectManager::removeLastSessionScene() {
    if (currentProject_.scenes.size() <= 1)
        return false;
    currentProject_.scenes.pop_back();
    markDirty();
    for (auto* listener : listeners_)
        listener->projectPropertiesChanged();
    return true;
}

void ProjectManager::replaceSessionScenes(std::vector<ProjectScene> scenes, SceneId nextSceneId) {
    if (currentProject_.scenes == scenes && currentProject_.nextSceneId == nextSceneId)
        return;
    currentProject_.scenes = std::move(scenes);
    currentProject_.nextSceneId = nextSceneId;
    markDirty();
    for (auto* listener : listeners_)
        listener->projectPropertiesChanged();
}

void ProjectManager::markDirty() {
    ++mutationRevision_;
    currentProject_.touch();
    if (undoableMutationDepth_ == 0)
        externalDirty_ = true;
    refreshDirtyState();
}

void ProjectManager::clearDirty() {
    ++autosaveEpoch_;
    autosaveDeferral_ = {};
    externalDirty_ = false;
    UndoManager::getInstance().markCurrentStateSaved();
    refreshDirtyState();
}

void ProjectManager::beginUndoableMutation() {
    ++undoableMutationDepth_;
}

void ProjectManager::endUndoableMutation() {
    jassert(undoableMutationDepth_ > 0);
    if (undoableMutationDepth_ > 0)
        --undoableMutationDepth_;

    // A command just changed project state. Most commands never call
    // markDirty() themselves, so the revision has to move here or an in-flight
    // background load would not notice edits made while it was parsing.
    ++mutationRevision_;
    currentProject_.touch();
}

void ProjectManager::setUndoHistoryDirty(bool dirty) {
    // Deliberately no revision bump. This runs from the dirty-state
    // bookkeeping, which clearDirty() drives on every save, so counting it as a
    // mutation would make saving during a background load abandon that load
    // and report that the project changed underneath it.
    if (dirty)
        currentProject_.touch();
    undoHistoryDirty_ = dirty;
    refreshDirtyState();
}

ProjectManager::UndoableMutationScope::UndoableMutationScope() {
    ProjectManager::getInstance().beginUndoableMutation();
}

ProjectManager::UndoableMutationScope::~UndoableMutationScope() {
    ProjectManager::getInstance().endUndoableMutation();
}

void ProjectManager::refreshDirtyState() {
    const bool shouldBeDirty = externalDirty_ || undoHistoryDirty_;
    if (isDirty_ != shouldBeDirty) {
        isDirty_ = shouldBeDirty;
        notifyDirtyStateChanged();
    }
}

// ============================================================================
// Listeners
// ============================================================================

void ProjectManager::addListener(ProjectManagerListener* listener) {
    if (listener != nullptr) {
        // Avoid adding the same listener multiple times
        auto it = std::ranges::find(listeners_, listener);
        if (it == listeners_.end()) {
            listeners_.push_back(listener);
        }
    }
}

void ProjectManager::removeListener(ProjectManagerListener* listener) {
    listeners_.erase(std::remove(listeners_.begin(), listeners_.end(), listener), listeners_.end());
}

void ProjectManager::beginProjectTeardown() {
    ++projectGeneration_;
    // The transport first: a listener about to drop what it built for this
    // project should not be dropping it out from under a running render.
    resetTransportForProjectBoundary();

    for (auto* listener : listeners_) {
        listener->projectTeardown();
    }
}

void ProjectManager::notifyProjectOpened() {
    for (auto* listener : listeners_) {
        listener->projectOpened(currentProject_);
    }
}

void ProjectManager::notifyProjectSaved() {
    for (auto* listener : listeners_) {
        listener->projectSaved(currentProject_);
    }
}

void ProjectManager::notifyProjectClosed() {
    for (auto* listener : listeners_) {
        listener->projectClosed();
    }
}

void ProjectManager::notifyDirtyStateChanged() {
    for (auto* listener : listeners_) {
        listener->projectDirtyStateChanged(isDirty_);
    }
}

// ============================================================================
// Media Directories
// ============================================================================

juce::File ProjectManager::getRecordingsDirectory() const {
    if (mediaDirectory_ == juce::File())
        return {};
    return mediaDirectory_.getChildFile(kRecordingsDir);
}

juce::File ProjectManager::getRendersDirectory() const {
    if (mediaDirectory_ == juce::File())
        return {};
    return mediaDirectory_.getChildFile(kRendersDir);
}

juce::File ProjectManager::getImportedDirectory() const {
    if (mediaDirectory_ == juce::File())
        return {};
    return mediaDirectory_.getChildFile(kImportedDir);
}

std::vector<ProjectManager::MissingMediaFile> ProjectManager::getReferencedMediaFiles() const {
    std::vector<MissingMediaFile> referenced;
    std::map<juce::String, size_t> indexByPath;

    const auto add = [&referenced, &indexByPath](const juce::String& path) {
        if (path.isEmpty())
            return;

        const auto found = indexByPath.find(path);
        if (found != indexByPath.end()) {
            ++referenced[found->second].referenceCount;
            return;
        }

        indexByPath[path] = referenced.size();
        referenced.push_back({path, 1});
    };

    for (const auto& clip : ClipManager::getInstance().getClips()) {
        if (!clip.isAudio())
            continue;
        for (const auto& event : clip.audio().events)
            add(event.sourceFilePath());
        for (const auto& take : clip.audio().takes)
            add(take.filePath);
    }

    for (const auto& reference : magda::SamplerMedia::getInstance().references())
        add(reference.source.getFullPathName());

    std::ranges::sort(referenced, {}, [](const MissingMediaFile& file) { return file.path; });
    return referenced;
}

std::vector<ProjectManager::MissingMediaFile> ProjectManager::findMissingMediaFiles(
    const std::vector<MissingMediaFile>& referenced, const std::function<bool()>& shouldStop) {
    std::vector<MissingMediaFile> missing;
    for (const auto& file : referenced) {
        if (shouldStop && shouldStop())
            return {};
        const auto localFile = localFileForStoredMediaPath(file.path);
        if (localFile == juce::File{} || !localFile.existsAsFile())
            missing.push_back(file);
    }
    return missing;
}

std::vector<ProjectManager::MissingMediaFile> ProjectManager::getMissingMediaFiles() const {
    return findMissingMediaFiles(getReferencedMediaFiles());
}

juce::String ProjectManager::missingMediaFileName(juce::String path) {
    path = path.replaceCharacter('\\', '/');
    return path.fromLastOccurrenceOf("/", false, false);
}

juce::File ProjectManager::localFileForStoredMediaPath(juce::String path) {
    if (path.isEmpty())
        return {};

    const auto normalized = path.replaceCharacter('\\', '/');
    const bool hasDrive = normalized.length() >= 3 &&
                          juce::CharacterFunctions::isLetter(normalized[0]) &&
                          normalized[1] == ':' && normalized[2] == '/';
    const bool isUnc = normalized.startsWith("//");

#if JUCE_WINDOWS
    if (!hasDrive && !isUnc)
        return {};
    return juce::File(normalized.replaceCharacter('/', '\\'));
#else
    if (hasDrive || isUnc || !normalized.startsWithChar('/'))
        return {};
    return juce::File(normalized);
#endif
}

std::vector<ProjectManager::MissingMediaReplacement> ProjectManager::searchForMissingMedia(
    const std::vector<MissingMediaFile>& missing, const juce::File& directory,
    const std::function<bool()>& shouldStop) {
    if (!directory.isDirectory() || missing.empty())
        return {};

    std::map<juce::String, int> missingCountByName;
    for (const auto& file : missing)
        ++missingCountByName[missingMediaFileName(file.path).toLowerCase()];

    std::map<juce::String, std::vector<juce::File>> candidatesByName;
    for (const auto& entry :
         juce::RangedDirectoryIterator(directory, true, "*", juce::File::findFiles)) {
        if (shouldStop && shouldStop())
            return {};
        const auto file = entry.getFile();
        const auto name = file.getFileName().toLowerCase();
        if (missingCountByName.contains(name))
            candidatesByName[name].push_back(file);
    }

    // Build proposals first, then reject any replacement selected for two old
    // paths. A single kick.wav must never silently replace two different kicks.
    std::vector<MissingMediaReplacement> proposals;
    for (const auto& file : missing) {
        if (shouldStop && shouldStop())
            return {};

        const auto nameKey = missingMediaFileName(file.path).toLowerCase();
        const auto candidatesIt = candidatesByName.find(nameKey);
        if (candidatesIt == candidatesByName.end())
            continue;
        const auto& candidates = candidatesIt->second;

        if (candidates.size() == 1 && missingCountByName[nameKey] == 1) {
            proposals.push_back({file.path, candidates.front()});
            continue;
        }

        int bestScore = 0;
        int bestCount = 0;
        juce::File best;
        for (const auto& candidate : candidates) {
            const int score = commonPathSuffixLength(file.path, candidate.getFullPathName());
            if (score > bestScore) {
                bestScore = score;
                bestCount = 1;
                best = candidate;
            } else if (score == bestScore) {
                ++bestCount;
            }
        }
        // A score of one is the filename itself. Require at least one unique
        // trailing directory component before resolving duplicate names.
        if (bestScore > 1 && bestCount == 1)
            proposals.push_back({file.path, best});
    }

    std::map<juce::String, int> proposalCountByReplacement;
    for (const auto& proposal : proposals)
        ++proposalCountByReplacement[proposal.replacement.getFullPathName()];

    std::vector<MissingMediaReplacement> matches;
    for (auto& proposal : proposals)
        if (proposalCountByReplacement[proposal.replacement.getFullPathName()] == 1)
            matches.push_back(std::move(proposal));
    return matches;
}

int ProjectManager::relinkMissingMediaFiles(
    const std::vector<MissingMediaReplacement>& replacements) {
    if (replacements.empty())
        return 0;

    std::map<juce::String, juce::String> paths;
    for (const auto& replacement : replacements) {
        if (replacement.missingPath.isNotEmpty() && replacement.replacement.existsAsFile()) {
            paths[replacement.missingPath] = replacement.replacement.getFullPathName();
        }
    }
    if (paths.empty())
        return 0;

    const auto changedPaths = relinkMediaPaths([&paths](const juce::String& path) {
        const auto found = paths.find(path);
        return found == paths.end() ? juce::String{} : found->second;
    });
    if (changedPaths.empty())
        return 0;

    markDirty();
    return static_cast<int>(changedPaths.size());
}

bool ProjectManager::relinkMissingMediaFile(const juce::String& missingPath,
                                            const juce::File& replacement) {
    return relinkMissingMediaFiles({{missingPath, replacement}}) == 1;
}

void ProjectManager::createTempMediaDirectory() {
    mediaDirectory_ = createTempMediaDirectoryOnDisk();
}

void ProjectManager::ensureMediaSubdirectories(const juce::File& mediaRoot) {
    if (mediaRoot == juce::File())
        return;
    for (const auto* subdir : kMediaSubdirs) {
        mediaRoot.getChildFile(subdir).createDirectory();
    }
}

int ProjectManager::migrateMediaFiles(const juce::File& oldDir, const juce::File& newDir,
                                      MediaTransfer transfer) {
    if (!oldDir.isDirectory() || oldDir == newDir)
        return 0;

    // Uniquify rather than skip: the .mgd is written from the relinked model at
    // the end of this same save, so a file that lands under a new name is
    // recorded correctly, and nothing may be stranded in the directory being
    // left behind.
    std::map<juce::String, juce::String> moves;
    for (const auto* subdir : kMediaSubdirs)
        moveMediaTree(oldDir.getChildFile(subdir), newDir.getChildFile(subdir), moves,
                      OnCollision::Uniquify, transfer);

    // A Save-As from a project opened before #2170 can still be carrying the
    // retired roots, so fold them on the way across rather than stranding them.
    for (const auto& legacy : kLegacyMediaSubdirs)
        moveMediaTree(oldDir.getChildFile(legacy.from), newDir.getChildFile(legacy.to), moves,
                      OnCollision::Uniquify, transfer);

    relinkMediaPaths([&moves](const juce::String& path) -> juce::String {
        const auto it = moves.find(path);
        return it == moves.end() ? juce::String() : it->second;
    });

    // A copy leaves everything it read where it was.
    if (transfer != MediaTransfer::Move || !isManagedTempMediaDirectory(oldDir))
        return 0;

    // A file that failed to move is still the one the project plays: it and its folder stay.
    const auto marker = oldDir.getChildFile(kMediaKeptForFile);
    int left = 0;
    for (const auto* subdir : kMediaSubdirs)
        left += oldDir.getChildFile(subdir).findChildFiles(juce::File::findFiles, true).size();
    for (const auto& legacy : kLegacyMediaSubdirs)
        left += oldDir.getChildFile(legacy.from).findChildFiles(juce::File::findFiles, true).size();
    if (left == 0) {
        oldDir.deleteRecursively();
        return 0;
    }
    marker.replaceWithText(newDir.getFullPathName());
    juce::Logger::writeToLog("[save] " + juce::String(left) +
                             " media file(s) could not be moved to " + newDir.getFullPathName() +
                             " and stay in " + oldDir.getFullPathName());
    return left;
}

void ProjectManager::foldLegacyMediaDirectories(const juce::File& mediaRoot) {
    if (mediaRoot == juce::File() || !mediaRoot.isDirectory())
        return;

    auto record = readMediaMoves(mediaRoot);

    std::map<juce::String, juce::String> moves;
    for (const auto& legacy : kLegacyMediaSubdirs)
        moveMediaTree(mediaRoot.getChildFile(legacy.from), mediaRoot.getChildFile(legacy.to), moves,
                      OnCollision::Skip, MediaTransfer::Move);

    // Record what moved before relinking. The new paths only reach the .mgd
    // when the user next saves, so without this the next load would have
    // nothing but a filename to go on.
    if (!moves.empty()) {
        for (const auto& [from, to] : moves) {
            const auto fromRel = mediaRelativePath(mediaRoot, juce::File(from));
            const auto toRel = mediaRelativePath(mediaRoot, juce::File(to));
            if (fromRel.isNotEmpty() && toRel.isNotEmpty())
                record[fromRel] = toRel;
        }
        writeMediaMoves(mediaRoot, record);
    }

    const auto resolve = [&moves, &record, &mediaRoot](const juce::String& path) -> juce::String {
        const auto it = moves.find(path);
        if (it != moves.end())
            return it->second;

        // A project folded on an earlier load but never saved still names the
        // old location in its .mgd. Only the record of what a fold actually
        // moved can say where the file went: a destination that merely shares
        // the name may be an unrelated file, and the .mgd may name something
        // that was already missing before any fold ran.
        const auto relative = mediaRelativePath(mediaRoot, juce::File(path));
        if (relative.isEmpty())
            return {};

        const auto recorded = record.find(relative);
        if (recorded == record.end())
            return {};

        const auto moved = mediaRoot.getChildFile(recorded->second);
        return moved.existsAsFile() ? moved.getFullPathName() : juce::String();
    };

    // The paths in the .mgd on disk still name folders that just went away, so
    // the project genuinely differs from its file until it is saved again.
    if (!relinkMediaPaths(resolve).empty())
        markDirty();
}

void ProjectManager::cleanupStaleTempDirectories(const juce::File& protectedDirectory,
                                                 const juce::File& tempRootOverride) {
    auto cutoff = juce::Time::getCurrentTime() - juce::RelativeTime::days(kStaleTempDays);
    auto& manager = getInstance();
    std::set<juce::String> retainedMedia;
    for (const auto& entry : manager.recoverySession().entries(true))
        retainedMedia.insert(entry.mediaDirectory);
    for (const auto& entry : manager.getRecoveryEntries())
        retainedMedia.insert(entry.mediaDirectory);

    const auto roots = tempRootOverride == juce::File() ? getTempRoots()
                                                        : std::vector<juce::File>{tempRootOverride};
    for (const auto& root : roots) {
        const auto tempRoot = root.getChildFile(kTempRootDir);
        if (!tempRoot.isDirectory())
            continue;

        for (const auto& entry :
             juce::RangedDirectoryIterator(tempRoot, false, "*", juce::File::findDirectories)) {
            const auto dir = entry.getFile();
            if (!dir.getFileName().startsWith(kTempPrefix))
                continue;
            if (protectedDirectory != juce::File() && dir == protectedDirectory)
                continue;
            if (retainedMedia.contains(dir.getFullPathName()))
                continue;
            // Files a save could not move out, while the project they belong to still exists.
            if (const auto keptFor = dir.getChildFile(kMediaKeptForFile).loadFileAsString().trim();
                juce::File::isAbsolutePath(keptFor) && juce::File(keptFor).isDirectory())
                continue;
            if (dir.getLastModificationTime() < cutoff)
                dir.deleteRecursively();
        }
    }
}

// ============================================================================
// Auto-Save
// ============================================================================

void ProjectManager::setAutoSaveEnabled(bool enabled, int intervalSeconds) {
    autoSaveEnabled_ = enabled;
    if (enabled) {
        startAutoSaveTimer(intervalSeconds * 1000);
    } else {
        autoSaveTimer_.reset();
        autosaveCapture_.reset();
    }
}

// The timer's autosave waits for an edit to settle so it does not land mid-gesture, but
// never past kAutosaveMaxDeferMs. While the transport runs it reads no plugin (a read
// suspends the plugin), so playback never holds it back.
static constexpr int kAutosaveRetryMs = 2000;

bool ProjectManager::shouldDeferAutosave(juce::int64 nowMs, juce::int64 lastEditMs,
                                         juce::int64 deferredSinceMs) {
    if (deferredSinceMs > 0 && nowMs - deferredSinceMs >= kAutosaveMaxDeferMs)
        return false;
    return nowMs - lastEditMs < kAutosaveSettleMs;
}

ProjectManager::AutosaveStep ProjectManager::stepAutosave(AutosaveDeferral& deferral,
                                                          bool unsnapshottedEdit, juce::int64 nowMs,
                                                          juce::int64 lastEditMs,
                                                          bool transportRunning) {
    // The deferral window ends here, so the next dirty period starts its own.
    if (!unsnapshottedEdit) {
        deferral = {};
        return AutosaveStep::Skip;
    }
    if (deferral.sinceMs <= 0)
        deferral.sinceMs = nowMs;
    if (shouldDeferAutosave(nowMs, lastEditMs, deferral.sinceMs))
        return AutosaveStep::Defer;
    deferral = {};
    return transportRunning ? AutosaveStep::SaveModel : AutosaveStep::Save;
}

void ProjectManager::autoSaveTick() {
    if (autosaveWriting_ || autosaveCapture_ || pendingSave_ || !autoSaveEnabled_ ||
        autoSaveTimer_ == nullptr)
        return;
    // A project stays dirty until it is saved, so an edit counts only if not yet snapshotted.
    const bool unsnapshottedEdit = isDirty_ && (autosavedGeneration_ != projectGeneration_ ||
                                                autosavedRevision_ != mutationRevision_);
    const bool transportRunning = isTransportRunning && isTransportRunning();
    const auto now = juce::Time::currentTimeMillis();
    const auto deferred = autosaveDeferral_.sinceMs > 0 ? now - autosaveDeferral_.sinceMs : 0;
    const auto step =
        stepAutosave(autosaveDeferral_, unsnapshottedEdit, now,
                     currentProject_.lastModified.toMilliseconds(), transportRunning);
    if (step == AutosaveStep::Skip)
        return;
    if (step == AutosaveStep::Defer) {
        autoSaveTimer_->startTimer(kAutosaveRetryMs);
        return;
    }
    autoSaveTimer_->startTimer(autoSaveIntervalMs_);
    if (step == AutosaveStep::SaveModel && onBeforeAutosave)
        startBackgroundAutosave(false);
    else if (onBeforeAutosave && pluginStateCaptures) {
        autosaveActivity.beginCapture(now, kAutosaveMaxDeferMs - deferred);
        startSteppedAutosave();
    } else
        startBackgroundAutosave(true);
}

void ProjectManager::startSteppedAutosave() {
    auto capture = std::make_unique<AutosaveCapture>();
    capture->steps = pluginStateCaptures();
    capture->epoch = ++autosaveEpoch_;
    capture->generation = projectGeneration_;
    autosaveCapture_ = std::move(capture);
    runAutosaveCaptureStep();
}

/**
 * @brief Read one plugin, then come back on the next message-loop turn for the next.
 *
 * The UI runs between reads, so the cost the user feels is the slowest plugin rather
 * than every plugin together (4.6-5 s on a 47-track project with ~25 Kontakt/Serum
 * instances). A save, a closed project or a disabled autosave abandons the capture; a
 * transport started midway stops the reads and the snapshot keeps the states the model
 * already holds for the rest.
 */
void ProjectManager::runAutosaveCaptureStep() {
    auto* capture = autosaveCapture_.get();
    if (capture == nullptr)
        return;
    if (!autoSaveEnabled_ || pendingSave_ || !isDirty_ || autosaveEpoch_ != capture->epoch ||
        projectGeneration_ != capture->generation) {
        autosaveCapture_.reset();
        return;
    }

    const bool transportRunning = isTransportRunning && isTransportRunning();
    // A chain of posted messages can starve native input and painting.
    // Yield to the OS between reads, then check for gestures again. Never
    // let a delayed callback advance a replacement capture.
    const auto epoch = capture->epoch;
    const auto resume = [epoch](int delay) {
        juce::Timer::callAfterDelay(delay, [epoch] {
            auto& project = getInstance();
            if (project.autosaveCapture_ && project.autosaveCapture_->epoch == epoch)
                project.runAutosaveCaptureStep();
        });
    };
    if (!transportRunning) {
        const auto wait = autosaveActivity.waitMs(juce::Time::currentTimeMillis());
        if (wait > 0) {
            resume(wait);
            return;
        }
    }
    if (!transportRunning && capture->next < capture->steps.size()) {
        const auto started = juce::Time::getMillisecondCounterHiRes();
        // Moved out first: the step may run the message loop's queued control work.
        auto step = std::move(capture->steps[capture->next++]);
        step();
        const auto ms = juce::Time::getMillisecondCounterHiRes() - started;
        capture = autosaveCapture_.get();
        if (capture == nullptr || capture->epoch != epoch)
            return;
        capture->totalMs += ms;
        capture->longestMs = juce::jmax(capture->longestMs, ms);
        // Yield after the final read as well, before serialising the model.
        resume(autosaveActivity.gapMs(juce::Time::currentTimeMillis()));
        return;
    }

    const auto read = capture->next;
    const auto total = capture->steps.size();
    const auto totalMs = capture->totalMs;
    const auto longestMs = capture->longestMs;
    autosaveCapture_.reset();
    juce::Logger::writeToLog("[autosave] read " + juce::String(static_cast<int>(read)) + " of " +
                             juce::String(static_cast<int>(total)) + " plugins in " +
                             juce::String(totalMs, 0) + " ms, the slowest " +
                             juce::String(longestMs, 0) + " ms");
    startBackgroundAutosave(false, totalMs);
}

ProjectInfo ProjectManager::prepareAutosave(RecoveryEntry& entry, bool readPlugins) {
    if (readPlugins || !onBeforeAutosave) {
        if (onBeforeSave)
            onBeforeSave();
    } else {
        onBeforeAutosave();
    }

    ProjectInfo info = currentProject_;
    info.version = MAGDA_VERSION;
    info.autosaveMediaDirectory =
        currentFile_ == juce::File() ? mediaDirectory_.getFullPathName() : juce::String();
    entry.name = info.name;
    entry.version = MAGDA_VERSION;
    entry.originalFile = currentFile_.getFullPathName();
    entry.mediaDirectory = info.autosaveMediaDirectory;
    entry.created = info.createdAt;
    entry.edited = info.lastModified;
    entry.saved = juce::Time::getCurrentTime();
    entry.tracks = static_cast<int>(TrackManager::getInstance().getTracks().size());
    entry.clips = static_cast<int>(ClipManager::getInstance().getClips().size());
    return info;
}

/**
 * @brief Autosave with only the capture on the message thread.
 *
 * Measured on a 34-track project with six Kontakt/Serum states (81 MB of JSON): the
 * synchronous autosave blocked the UI for 11.5 s, 8 s of it encoding, compressing and
 * writing. That part now runs on autosaveThread_; the snapshot is committed back here.
 */
void ProjectManager::startBackgroundAutosave(bool readPlugins, double pluginCaptureMs) {
    auto& session = recoverySession();
    if (!session.directory().isDirectory())
        return;

    const auto started = juce::Time::getMillisecondCounterHiRes();
    RecoveryEntry entry;
    const auto info = prepareAutosave(entry, readPlugins);
    // Beside the final snapshot, so media paths resolve relative to the same directory.
    const auto staged =
        session.directory().getChildFile(juce::Uuid().toString() + ".autosave.part");
    // A deep copy: the tree can hold vars the live project owns. Strings are shared,
    // and their reference counts are atomic.
    auto json = ProjectSerializer::serializeProject(info, staged).clone();
    const auto captureMs = juce::Time::getMillisecondCounterHiRes() - started;
    // Read into the model between message-loop turns, or not at all while playing.
    const auto pluginNote =
        readPlugins ? juce::String()
                    : (pluginCaptureMs > 0.0
                           ? " after " + juce::String(pluginCaptureMs, 0) + " ms of plugin reads"
                           : juce::String(", plugin states as last read"));

    const auto revision = mutationRevision_;
    const auto generation = projectGeneration_;
    const auto epoch = ++autosaveEpoch_;
    joinAutosaveThread();
    autosaveWriting_ = true;
    autosaveThread_ = std::thread([json = std::move(json), staged, entry, revision, generation,
                                   epoch, captureMs, pluginNote]() mutable {
        const auto writeStarted = juce::Time::getMillisecondCounterHiRes();
        juce::String error;
        // Level 1: plugin states are base64 of compressed data, which level 9 shrinks no
        // further (55.7 vs 55.9 MB measured) at 1.6x the time.
        const bool written = ProjectSerializer::writeProjectJson(staged, json, 1, error);
        json = juce::var();
        const auto writeMs = juce::Time::getMillisecondCounterHiRes() - writeStarted;

        juce::MessageManager::callAsync([=] {
            auto& pm = getInstance();
            pm.autosaveWriting_ = false;
            pm.joinAutosaveThread();
            const bool current = written && pm.autoSaveEnabled_ && pm.recoverySession_ &&
                                 pm.isDirty_ && pm.projectGeneration_ == generation &&
                                 pm.autosaveEpoch_ == epoch;
            if (!current || !pm.recoverySession_->write(entry, [&](const juce::File& file) {
                    return staged.moveFileTo(file);
                })) {
                staged.deleteFile();
                if (!written)
                    juce::Logger::writeToLog("[autosave] failed: " + error);
                return;
            }
            pm.autosavedRevision_ = revision;
            pm.autosavedGeneration_ = generation;
            juce::Logger::writeToLog("[autosave] " + juce::String(captureMs, 0) +
                                     " ms on the message thread" + pluginNote + ", " +
                                     juce::String(writeMs, 0) + " ms writing in the background");
        });
    });
}

RecoverySession& ProjectManager::recoverySession() {
    const auto root = paths::dataDir().getChildFile("autosave").getChildFile("sessions");
    if (!recoverySession_ || recoverySession_->root() != root) {
        const auto executable = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
        const auto build = executable.getFullPathName() + " | " + MAGDA_VERSION +
#if JUCE_DEBUG
                           " | Debug";
#else
                           " | Release";
#endif
        recoverySession_ = std::make_unique<RecoverySession>(root, build);
    }
    return *recoverySession_;
}

void ProjectManager::startRecoverySession() {
    recoverySession();
    cleanupRecovery();
}

juce::File ProjectManager::getAutosaveFile() {
    return recoverySession().snapshot();
}

bool ProjectManager::performAutosave() {
    finishPendingSave();
    if (!autoSaveEnabled_ || !isDirty_)
        return false;
    // Supersedes any background snapshot still being written.
    ++autosaveEpoch_;
    RecoveryEntry entry;
    const auto info = prepareAutosave(entry, true);
    const auto revision = mutationRevision_;
    if (!recoverySession().write(entry, [&](const juce::File& file) {
            return ProjectSerializer::saveToFile(file, info);
        }))
        return false;
    autosavedRevision_ = revision;
    autosavedGeneration_ = projectGeneration_;
    return true;
}

void ProjectManager::deleteAutosaveFile() {
    if (recoverySession_) {
        recoverySession_->clear();
        if (recoverySession_->snapshot().existsAsFile())
            return;
    }
    if (currentFile_ == juce::File() && isManagedTempMediaDirectory(mediaDirectory_))
        mediaDirectory_.deleteRecursively();
}

RecoveryEntry ProjectManager::inspectLegacyRecovery(const juce::File& file) {
    RecoveryEntry entry;
    if (!file.existsAsFile() || !file.hasFileExtension("autosave"))
        return entry;
    if (file.getParentDirectory().getChildFile("session.json").existsAsFile()) {
        for (const auto& candidate : getInstance().recoverySession().entries())
            if (candidate.snapshot == file)
                return candidate;
        return entry;
    }
    entry.snapshot = file;
    entry.saved = file.getLastModificationTime();
    entry.name = file.getFileNameWithoutExtension();
    if (file.getFileName().endsWithIgnoreCase(".mgd.autosave"))
        entry.originalFile =
            file.getSiblingFile(file.getFileNameWithoutExtension()).getFullPathName();
    StagedProjectData staged;
    if (ProjectSerializer::loadAndStage(file, staged)) {
        entry.name = staged.info.name;
        entry.version = staged.info.version;
        entry.created = staged.info.createdAt;
        entry.edited = staged.info.lastModified;
        entry.mediaDirectory = staged.info.autosaveMediaDirectory;
        entry.tracks = static_cast<int>(staged.tracks.size());
        entry.clips = static_cast<int>(staged.clips.size());
    }
    return entry;
}

std::vector<RecoveryEntry> ProjectManager::getRecoveryEntries() {
    auto entries = recoverySession().entries();
    const auto legacy = inspectLegacyRecovery(
        paths::dataDir().getChildFile("autosave").getChildFile("Untitled.autosave"));
    if (legacy.snapshot.existsAsFile())
        entries.push_back(legacy);
    return entries;
}

RecoveryEntry ProjectManager::getStartupRecovery() {
    return recoverySession().startupCandidate();
}

bool ProjectManager::markRecoveryOffered(const RecoveryEntry& entry) {
    return recoverySession().markOffered(entry);
}

bool ProjectManager::discardRecovery(const RecoveryEntry& entry) {
    const bool legacy =
        entry.directory == juce::File() && entry.snapshot.hasFileExtension("autosave");
    const bool removed = legacy ? entry.snapshot.deleteFile() : recoverySession().discard(entry);
    if (!removed)
        return false;
    const juce::File media(entry.mediaDirectory);
    bool referenced = media == mediaDirectory_;
    for (const auto& retained : recoverySession().entries(true))
        referenced |= retained.mediaDirectory == entry.mediaDirectory;
    if (!referenced && isManagedTempMediaDirectory(media))
        media.deleteRecursively();
    return true;
}

void ProjectManager::cleanupRecovery() {
    // Empty sessions first, so the listing below reads only sessions with snapshots.
    recoverySession().pruneEmptySessions();
    const auto cutoff =
        juce::Time::getCurrentTime() - juce::RelativeTime::days(kRecoveryRetentionDays);
    for (const auto& entry : getRecoveryEntries())
        if (entry.saved < cutoff)
            discardRecovery(entry);
}

void ProjectManager::prepareForCleanShutdown(const juce::File& copiedDataDirectory) {
    finishPendingSave();
    autoSaveEnabled_ = false;
    autoSaveTimer_.reset();
    joinAutosaveThread();
    bool retainedSnapshot = false;
    if (recoverySession_) {
        recoverySession_->finish(
            copiedDataDirectory == juce::File()
                ? juce::File()
                : copiedDataDirectory.getChildFile("autosave").getChildFile("sessions"));
        retainedSnapshot = recoverySession_->snapshot().existsAsFile();
        recoverySession_.reset();
    }
    if (!retainedSnapshot && currentFile_ == juce::File() &&
        isManagedTempMediaDirectory(mediaDirectory_))
        mediaDirectory_.deleteRecursively();
}

juce::String ProjectManager::describeRecovery(const RecoveryEntry& entry) {
    const auto date = [](juce::Time time) {
        return time.toMilliseconds() == 0 ? juce::String("Unknown") : time.toString(true, true);
    };
    return "Project: " + entry.name + "\nCreated: " + date(entry.created) +
           "\nLast edited: " + date(entry.edited) + "\nAutosaved: " + date(entry.saved) +
           "\nTracks: " + juce::String(entry.tracks) + "   Clips: " + juce::String(entry.clips) +
           "\nMAGDA version: " + (entry.version.isEmpty() ? "Unknown" : entry.version) +
           (entry.originalFile.isEmpty() ? juce::String() : "\nFile: " + entry.originalFile) +
           (entry.build.isEmpty() ? juce::String() : "\nBuild: " + entry.build);
}

ProjectManager::RecoveryChoice ProjectManager::promptRecovery(const RecoveryEntry& entry,
                                                              bool atStartup) {
    const auto message =
        describeRecovery(entry) +
        (atStartup ? "\n\nThe previous session did not close cleanly. You can recover this project "
                     "now, or find it later under File > Recover Unsaved Project."
                   : "\n\nWould you like to recover this project?");
    const int result = ruin_prompts::question(
        "Recover Unsaved Project", message, "Recover", "Discard",
        atStartup ? "Later" : "Cancel");
    return result == 1   ? RecoveryChoice::Recover
           : result == 2 ? RecoveryChoice::Discard
                         : RecoveryChoice::Cancel;
}

bool ProjectManager::recoverProject(const RecoveryEntry& entry,
                                    const std::function<void(const ProjectInfo&)>& onBeforeCommit,
                                    UnsavedChangesPolicy policy) {
    StagedProjectData staged;
    if (!ProjectSerializer::loadAndStage(entry.snapshot, staged)) {
        reportLoadFailure(entry.snapshot);
        lastError_ = "The autosave could not be recovered. It has been kept so you can try again.";
        return false;
    }
    finishPendingSave();
    if (isDirty_ && (policy == UnsavedChangesPolicy::Refuse ||
                     (policy == UnsavedChangesPolicy::AskUser && !showUnsavedChangesDialog())))
        return false;
    return commitRecovery(entry, staged, onBeforeCommit);
}

bool ProjectManager::commitRecovery(const RecoveryEntry& entry, StagedProjectData& staged,
                                    const std::function<void(const ProjectInfo&)>& onBeforeCommit,
                                    bool allowInteractiveRecovery) {
    // Publish an owned copy before consuming the source, including when autosave
    // is disabled. A second crash must still have a recoverable snapshot.
    const auto previousMedia = mediaDirectory_;
    const bool legacy =
        entry.directory == juce::File() && entry.snapshot.hasFileExtension("autosave");
    const bool adopted =
        legacy ? recoverySession().write(
                     entry, [&](const juce::File& file) { return entry.snapshot.copyFileTo(file); })
               : recoverySession().adopt(entry);
    if (!adopted) {
        lastError_ = "Could not claim the autosave. The original recovery file has been kept.";
        return false;
    }
    if (legacy)
        entry.snapshot.deleteFile();

    if (entry.originalFile.isNotEmpty()) {
        commitStagedProject(staged, juce::File(entry.originalFile), true, onBeforeCommit,
                            allowInteractiveRecovery);
    } else {
        beginProjectTeardown();
        if (onBeforeCommit)
            onBeforeCommit(staged.info);
        ProjectSerializer::commitStaged(staged);
        currentProject_ = staged.info;
        currentProject_.filePath.clear();
        currentProject_.autosaveMediaDirectory.clear();
        currentFile_ = juce::File();
        isProjectOpen_ = true;
        interactiveRecoveryAllowedForCurrentOpen_ = allowInteractiveRecovery;
        const juce::File recoveredMedia(entry.mediaDirectory);
        if (isManagedTempMediaDirectory(recoveredMedia))
            mediaDirectory_ = recoveredMedia;
        else
            createTempMediaDirectory();
        ensureMediaSubdirectories(mediaDirectory_);
        UndoManager::getInstance().clearHistory();
        clearDirty();
        markDirty();
        currentProject_.lastModified = staged.info.lastModified;
        notifyProjectOpened();
        if (onAfterLoad)
            onAfterLoad(currentProject_);
    }
    if (previousMedia != mediaDirectory_ && isManagedTempMediaDirectory(previousMedia))
        previousMedia.deleteRecursively();
    return true;
}

bool ProjectManager::showUnsavedChangesDialog() {
    finishPendingSave();
    if (!isDirty_)
        return true;
    // Modal dialog: returns 1 for "Save", 2 for "Don't Save", 0 for "Cancel"
    const auto title = juce::String(juce::CharPointer_UTF8("Save changes to \xe2\x80\x9c")) +
                       getProjectName() + juce::String(juce::CharPointer_UTF8("\xe2\x80\x9d?"));
    int result = ruin_prompts::question(
        title, "Your changes will be lost if you don't save them.",
        "Save", "Don't Save", "Cancel");

    if (result == 0) {
        // Cancel — abort the operation. Empty lastError_ so callers can
        // distinguish "user cancelled" from "save actually failed" and
        // suppress the spurious error dialog they would otherwise show.
        lastError_.clear();
        return false;
    }

    if (result == 1) {
        // Save — attempt to save, abort if save fails
        if (!currentFile_.getFullPathName().isEmpty() && !requiresV1ProjectCopy()) {
            if (!saveProject()) {
                ruin_prompts::alert(juce::AlertWindow::WarningIcon,
                                                       "Save Failed",
                                                       "Could not save project: " + lastError_);
                return false;
            }
        } else {
            // Untitled project: run the Save-As file picker inline rather than
            // dead-ending with a "use Save As first" prompt and aborting the
            // outer New/Open/Close flow. JUCE_MODAL_LOOPS_PERMITTED is on for
            // this build, so a modal FileChooser is fine here.
            juce::FileChooser chooser(
                "Save Project As",
                juce::File::getSpecialLocation(juce::File::userDocumentsDirectory), "*.mgd", true);
            if (!chooser.browseForFileToSave(true)) {
                // User cancelled the chooser — treat as overall cancel.
                lastError_.clear();
                return false;
            }
            auto file = chooser.getResult();
            if (!file.getFileExtension().equalsIgnoreCase(".mgd"))
                file = file.withFileExtension("mgd");
            if (!saveProjectAs(file)) {
                ruin_prompts::alert(juce::AlertWindow::WarningIcon,
                                                       "Save Failed",
                                                       "Could not save project: " + lastError_);
                return false;
            }
        }
    }

    // result == 2: Don't Save — proceed without saving
    return true;
}

}  // namespace magda

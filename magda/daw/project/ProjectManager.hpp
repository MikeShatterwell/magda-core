// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <thread>
#include <vector>

#include "ProjectInfo.hpp"
#include "ProjectFileStamp.hpp"
#include "RecoverySession.hpp"

namespace magda {

struct StagedProjectData;

/**
 * @brief Listener interface for project lifecycle events
 */
class ProjectManagerListener {
  public:
    virtual ~ProjectManagerListener() = default;

    /**
     * @brief Called when the current project's runtime is over
     *
     * Fired by every path that replaces the project - load, import, new,
     * close - after the transport has stopped and before the model is
     * cleared. A listener that has to drop what it built for the outgoing
     * project does it here rather than inferring the gap from an empty model
     * (#2576).
     */
    virtual void projectTeardown() {}

    /**
     * @brief Called when a project is opened or created
     */
    virtual void projectOpened(const ProjectInfo& info) {
        juce::ignoreUnused(info);
    }

    /**
     * @brief Called when a project is saved
     */
    virtual void projectSaved(const ProjectInfo& info) {
        juce::ignoreUnused(info);
    }

    /**
     * @brief Called when a project is closed
     */
    virtual void projectClosed() {}

    /**
     * @brief Called when the project dirty state changes
     * @param isDirty True if there are unsaved changes
     */
    virtual void projectDirtyStateChanged(bool isDirty) {
        juce::ignoreUnused(isDirty);
    }

    /// Tempo, time signature, loop settings, or another persisted project
    /// property changed without replacing the project.
    virtual void projectPropertiesChanged() {}
};

/**
 * @brief Singleton manager for project lifecycle and dirty state tracking
 *
 * Handles new/open/save/close operations and tracks unsaved changes.
 */
class ProjectManager {
  public:
    static ProjectManager& getInstance();

    // Prevent copying
    ProjectManager(const ProjectManager&) = delete;
    ProjectManager& operator=(const ProjectManager&) = delete;

    // ========================================================================
    // Project Lifecycle
    // ========================================================================

    /**
     * @brief Create a new empty project
     * @return true on success
     */
    enum class UnsavedChangesPolicy { AskUser, Refuse, Discard };
    enum class AutosaveRecoveryPolicy { Fail, Recover, Ignore };

    struct LoadInspection {
        int missingMediaCount = 0;
        int unavailableDeviceCount = 0;
    };

    struct ControlledLoadOptions {
        UnsavedChangesPolicy unsavedChanges = UnsavedChangesPolicy::Refuse;
        AutosaveRecoveryPolicy autosaveRecovery = AutosaveRecoveryPolicy::Fail;
        bool allowMissingMedia = false;
        bool allowUnavailableDevices = false;
        std::function<bool()> shouldCancel;
        std::function<LoadInspection(const StagedProjectData&)> inspect;
    };

    enum class ControlledLoadStatus {
        Succeeded,
        Cancelled,
        Conflict,
        NotFound,
        InvalidFormat,
        Failed,
    };

    /// Why a load ended in Conflict, so the caller can say which policy would let it through.
    enum class LoadRefusal { None, UnsavedChanges, Autosave, LoadProblems, EditedWhileLoading };

    struct ControlledLoadResult {
        ControlledLoadStatus status = ControlledLoadStatus::Failed;
        bool recoveredAutosave = false;
        LoadInspection inspection;
        LoadRefusal refusal = LoadRefusal::None;
    };

    bool newProject(UnsavedChangesPolicy policy = UnsavedChangesPolicy::AskUser);

    /** Copy Config's new-project preferences into a ProjectInfo snapshot. */
    static void seedProjectFromConfig(ProjectInfo& project);

    /** Capture only the creation settings used by legacy loads and imports. Call on the UI thread.
     */
    static ProjectCreationSettings captureCreationSettingsFromConfig();

    /** Explicitly replace the open project's palette with the current Preferences palette. */
    void applyConfigPaletteToCurrentProject();

    /**
     * Seed the initial or closed-project placeholder after Config has been loaded.
     * This does not notify listeners or mark the project dirty.
     */
    void seedCurrentProjectFromConfig();

    /**
     * @brief Save project to current file
     * @return true on success, false if no current file or save failed
     */
    bool saveProject();

    /**
     * Save to the current file, writing it on a background thread so the UI keeps running.
     * Falls back to saveProject() when the save also moves media. onDone runs on the
     * message thread with the outcome; edits made during the write stay unsaved.
     */
    void saveProjectInBackground(std::function<void(bool saved, const juce::String& error)> onDone);

    /// Wait for a background save and apply its result. Lifecycle calls do this themselves.
    void finishPendingSave();

    /// A v0 project must be saved into a separate v1 project folder.
    bool requiresV1ProjectCopy() const;

    std::uint64_t getProjectGeneration() const {
        return projectGeneration_;
    }

    /// What a Save As does with the media the project is carrying.
    enum class MediaTransfer {
        /// The project is moving, so its recordings, renders and imports go
        /// with it and the old media folder is left empty.
        Move,
        /// Both projects stay playable: the new one gets copies and the one
        /// being saved from keeps the files its .mgd still names (#2437).
        Copy,
    };

    /**
     * @brief Save project to a new file
     * @param file Target file path
     * @param transfer What happens to the media folder
     * @return true on success
     */
    bool saveProjectAs(const juce::File& file, MediaTransfer transfer = MediaTransfer::Move);

    /** Resolve the on-disk .mgd written by Save As, including its wrapper folder. */
    static juce::File saveTargetFor(const juce::File& file);

    /**
     * @brief Load project from file (synchronous)
     * @param file Source file path
     * @param onBeforeCommit Optional callback invoked after staging but before committing data.
     *                       Use this to set tempo/time sig on the audio engine so that clip sync
     *                       uses the correct BPM. Receives the loaded ProjectInfo.
     * @return true on success
     */
    bool loadProject(const juce::File& file,
                     const std::function<void(const ProjectInfo&)>& onBeforeCommit = nullptr);

    /**
     * @brief Make staged data the open project, as both load paths do after staging.
     *
     * @p file is where the project is saved, and decides its media directory.
     * @p recoveredFromAutosave leaves the project dirty so the user saves it properly.
     */
    void commitStagedProject(StagedProjectData& staged, const juce::File& file,
                             bool recoveredFromAutosave,
                             const std::function<void(const ProjectInfo&)>& onBeforeCommit,
                             bool allowInteractiveRecovery = true);

    bool interactiveRecoveryAllowedForCurrentOpen() const {
        return interactiveRecoveryAllowedForCurrentOpen_;
    }

    /**
     * @brief Export the current project to a .dawproject interchange archive.
     */
    bool exportDawProject(const juce::File& file);

    /**
     * @brief Import a .dawproject archive as a new unsaved Magda project.
     *
     * Heavy I/O (zip extraction, embedded-audio unpacking, XML parse) runs on a
     * background thread; commit + notifications happen on the message thread.
     * Mirrors loadProjectAsync so a large import does not freeze the UI.
     * @param onComplete (success, errorMessage); empty error on user cancel.
     */
    void importDawProjectAsync(const juce::File& file,
                               const std::function<void(const ProjectInfo&)>& onBeforeCommit,
                               const std::function<void(bool, const juce::String&)>& onComplete);

    /**
     * @brief Load project asynchronously (heavy I/O on background thread, commit on message thread)
     * @param file Source file path
     * @param onBeforeCommit Callback invoked on message thread before committing staged data.
     *                       Use this to set tempo/time sig on the audio engine so that clip sync
     *                       uses the correct BPM. Receives the loaded ProjectInfo.
     * @param onComplete Callback invoked on message thread after commit: (success, errorMessage)
     */
    void loadProjectAsync(const juce::File& file,
                          const std::function<void(const ProjectInfo&)>& onBeforeCommit,
                          const std::function<void(bool, const juce::String&)>& onComplete);

    void loadProjectAsyncControlled(const juce::File& file, ControlledLoadOptions options,
                                    const std::function<void(const ProjectInfo&)>& onBeforeCommit,
                                    const std::function<void(ControlledLoadResult)>& onComplete);

    /**
     * @brief Close current project
     * @return true on success, false if user cancels due to unsaved changes
     */
    bool closeProject(UnsavedChangesPolicy policy = UnsavedChangesPolicy::AskUser);

    // ========================================================================
    // Project State
    // ========================================================================

    /**
     * @brief Check if there are unsaved changes
     */
    bool hasUnsavedChanges() const {
        return isDirty_;
    }

    /**
     * @brief Get current project file path
     */
    juce::File getCurrentProjectFile() const {
        return currentFile_;
    }

    /**
     * @brief Get current project info
     */
    const ProjectInfo& getCurrentProjectInfo() const {
        return currentProject_;
    }

    /**
     * @brief Get mutable project info (for capturing live state before save)
     */
    ProjectInfo& getMutableProjectInfo() {
        return currentProject_;
    }

    /**
     * @brief Check if a project is currently open
     */
    bool hasOpenProject() const {
        return isProjectOpen_;
    }

    /**
     * @brief Get the project name (filename without extension)
     */
    juce::String getProjectName() const;

    /**
     * @brief Set project tempo
     */
    void setTempo(double tempo);

    /**
     * @brief Set project time signature
     */
    void setTimeSignature(int numerator, int denominator);

    /**
     * @brief Set the project key; root -1 clears it
     */
    void setKey(int root, int quality);

    /**
     * @brief Set the key with a scale beyond major and minor, and whether edits stay in it
     */
    void setKeyScale(int root, int quality, const juce::String& scale, bool lock);

    /**
     * @brief Set project loop settings
     */
    void setLoopSettings(bool enabled, double startBeats, double endBeats);

    /** Append one durable Session scene and return its stable identity. */
    SceneId appendSessionScene();

    /** Remove the final Session scene metadata. Callers own occupied-slot policy. */
    bool removeLastSessionScene();

    /** Atomically replace ordered scene metadata for lifecycle commands/undo. */
    void replaceSessionScenes(std::vector<ProjectScene> scenes, SceneId nextSceneId);

    /**
     * @brief Check if the project has unsaved changes
     */
    bool isDirty() const {
        return isDirty_;
    }

    /**
     * @brief Show unsaved changes dialog and ask whether to proceed
     * @return true if the user chooses to proceed, false if cancelled
     */
    bool showUnsavedChangesDialog();

    /**
     * @brief Mark project as dirty (unsaved changes)
     * Called by managers when data changes
     */
    void markDirty();

    // ========================================================================
    // Listeners
    // ========================================================================

    void addListener(ProjectManagerListener* listener);
    void removeListener(ProjectManagerListener* listener);

    /**
     * @brief Callback invoked before saving to capture live state (e.g., plugin native state)
     * Set by AudioBridge or the audio engine at initialization.
     */
    std::function<void()> onBeforeSave;

    /**
     * @brief What the timer's autosave captures instead of onBeforeSave: the same state
     * without reading any plugin. Unset, the autosave falls back to onBeforeSave.
     */
    std::function<void()> onBeforeAutosave;

    /**
     * @brief One step per hosted plugin, each reading that plugin's state into the model.
     *
     * The timer's autosave runs one step per message-loop turn, so a project with dozens
     * of Kontakt instances no longer freezes the UI for seconds while they are all read.
     */
    std::function<std::vector<std::function<void()>>()> pluginStateCaptures;

    /// True while the transport plays or records; the timer's autosave then reads no plugin.
    std::function<bool()> isTransportRunning;

    /**
     * @brief Callback invoked after loading a project to restore UI state (zoom, view mode)
     */
    std::function<void(const ProjectInfo&)> onAfterLoad;

    /**
     * @brief Get last error message from failed operation
     */
    const juce::String& getLastError() const {
        return lastError_;
    }

    // ========================================================================
    // Auto-Save
    // ========================================================================

    /**
     * @brief Enable or disable auto-save
     * @param enabled Whether auto-save is active
     * @param intervalSeconds Interval between auto-save checks (default 60s)
     */
    void setAutoSaveEnabled(bool enabled, int intervalSeconds = 60);

    bool isAutoSaveEnabled() const {
        return autoSaveEnabled_;
    }

    static constexpr int kAutosaveSettleMs = 4000;
    static constexpr int kAutosaveMaxDeferMs = 60 * 1000;

    /**
     * @brief Whether the timer's autosave should wait for an edit to settle: it is younger
     * than kAutosaveSettleMs and the deferral (0 = starting now) younger than
     * kAutosaveMaxDeferMs. A running transport never defers it (2026-12-19: an autosave
     * held "until the transport stops" lost seven minutes of edits to a crash).
     */
    static bool shouldDeferAutosave(juce::int64 nowMs, juce::int64 lastEditMs,
                                    juce::int64 deferredSinceMs);

    /// An open autosave deferral: its start (0 = none).
    struct AutosaveDeferral {
        juce::int64 sinceMs = 0;
    };
    /// SaveModel snapshots the model with the plugin states it already holds: reading a
    /// plugin suspends it, which would be heard while the transport runs.
    enum class AutosaveStep { Skip, Defer, Save, SaveModel };

    /**
     * @brief One autosave tick: with no edit since the last snapshot the deferral closes and
     * the tick skips; otherwise the deferral opens if needed and shouldDeferAutosave() decides.
     * A snapshot taken while the transport runs is SaveModel.
     */
    static AutosaveStep stepAutosave(AutosaveDeferral& deferral, bool unsnapshottedEdit,
                                     juce::int64 nowMs, juce::int64 lastEditMs,
                                     bool transportRunning);

    /** Run the same dirty/enabled check and save used by the autosave timer. */
    bool performAutosave();

    void startRecoverySession();
    juce::File getAutosaveFile();
    RecoveryEntry getStartupRecovery();
    std::vector<RecoveryEntry> getRecoveryEntries();
    static RecoveryEntry inspectLegacyRecovery(const juce::File& file);
    bool discardRecovery(const RecoveryEntry& entry);
    void cleanupRecovery();

    enum class RecoveryChoice { Recover, Discard, Cancel };
    static RecoveryChoice promptRecovery(const RecoveryEntry& entry, bool atStartup = false);
    static juce::String describeRecovery(const RecoveryEntry& entry);
    bool markRecoveryOffered(const RecoveryEntry& entry);
    bool recoverProject(const RecoveryEntry& entry,
                        const std::function<void(const ProjectInfo&)>& onBeforeCommit = nullptr,
                        UnsavedChangesPolicy policy = UnsavedChangesPolicy::AskUser);

    /** Remove this session's recovery state after the user approves a clean quit. */
    void prepareForCleanShutdown(const juce::File& copiedDataDirectory = {});

    // ========================================================================
    // Media Directories
    // ========================================================================

    /**
     * @brief Get the project media directory root
     */
    juce::File getMediaDirectory() const {
        return mediaDirectory_;
    }

    /**
     * @brief Get the recordings subdirectory
     */
    juce::File getRecordingsDirectory() const;

    /**
     * @brief Get the renders subdirectory.
     *
     * Everything MAGDA computed from the timeline: clip and track renders,
     * comp renders, bounces, and one sub-folder per stem split (#1288).
     */
    juce::File getRendersDirectory() const;

    /**
     * @brief Get the imported media subdirectory.
     *
     * Everything that arrived from outside the timeline: audio copied in by
     * "Collect files" (clip sources, sampler and drum-pad samples, #1407) and
     * the copy-on-edit files handed to an external audio editor.
     */
    juce::File getImportedDirectory() const;

    /** One distinct project media path which cannot currently be opened. */
    struct MissingMediaFile {
        juce::String path;
        int referenceCount = 0;

        bool operator==(const MissingMediaFile&) const = default;
    };

    /** A user- or search-selected replacement for one missing path. */
    struct MissingMediaReplacement {
        juce::String missingPath;
        juce::File replacement;

        bool operator==(const MissingMediaReplacement&) const = default;
    };

    /** Return every distinct referenced clip, take, sampler and drum-pad path. */
    std::vector<MissingMediaFile> getReferencedMediaFiles() const;

    /**
     * Filter a reference snapshot down to paths which do not exist locally.
     * This performs filesystem I/O and is safe to run away from the message
     * thread once getReferencedMediaFiles() has captured the model state.
     */
    static std::vector<MissingMediaFile> findMissingMediaFiles(
        const std::vector<MissingMediaFile>& referenced,
        const std::function<bool()>& shouldStop = {});

    /** Synchronous convenience wrapper, primarily for non-UI callers and tests. */
    std::vector<MissingMediaFile> getMissingMediaFiles() const;

    /** Filename display which accepts paths authored on any supported platform. */
    static juce::String missingMediaFileName(juce::String path);

    /**
     * Convert a stored path to a local file only when its syntax belongs to
     * the current platform. Foreign absolute paths return an empty File.
     */
    static juce::File localFileForStoredMediaPath(juce::String path);

    /**
     * Search a directory tree for conservative, unambiguous filename matches.
     * Duplicate filenames are resolved only when their trailing directory
     * components identify one candidate uniquely. This method performs only
     * filesystem I/O and is safe to run away from the message thread.
     */
    static std::vector<MissingMediaReplacement> searchForMissingMedia(
        const std::vector<MissingMediaFile>& missing, const juce::File& directory,
        const std::function<bool()>& shouldStop = {});

    /**
     * Repoint all project references named by replacements. Invalid targets and
     * paths which are no longer referenced are ignored. Returns the number of
     * distinct paths actually repaired and marks the project dirty when nonzero.
     */
    int relinkMissingMediaFiles(const std::vector<MissingMediaReplacement>& replacements);

    bool relinkMissingMediaFile(const juce::String& missingPath, const juce::File& replacement);

    /**
     * @brief Delete temp media directories older than 7 days.
     * Call once at app launch.
     */
    static void cleanupStaleTempDirectories(const juce::File& protectedDirectory = {},
                                            const juce::File& tempRoot = {});

    /**
     * @brief Brackets an undoable command while it runs.
     *
     * markDirty() calls made from inside a command are redundant: the undo
     * history already tracks that mutation, and routing them to externalDirty_
     * would make the dirty flag unclearable by undo. This scope suppresses
     * them, and unwinds on exceptions so a throwing command cannot leave the
     * suppression permanently latched.
     */
    class UndoableMutationScope {
      public:
        UndoableMutationScope();
        ~UndoableMutationScope();

        UndoableMutationScope(const UndoableMutationScope&) = delete;
        UndoableMutationScope& operator=(const UndoableMutationScope&) = delete;
    };

  private:
    friend class UndoManager;

    ProjectManager();
    ~ProjectManager();

    void joinBackgroundThread();
    void startAutoSaveTimer(int intervalMs);
    void autoSaveTick();
    void deleteAutosaveFile();
    RecoverySession& recoverySession();
    bool commitRecovery(const RecoveryEntry& entry, StagedProjectData& staged,
                        const std::function<void(const ProjectInfo&)>& onBeforeCommit,
                        bool allowInteractiveRecovery = true);
    std::unique_ptr<RecoverySession> recoverySession_;

    ProjectInfo currentProject_;
    juce::File currentFile_;
    ProjectFileStamp diskStamp_;
    juce::File mediaDirectory_;
    bool isDirty_ = false;
    bool externalDirty_ = false;
    bool undoHistoryDirty_ = false;
    bool isProjectOpen_ = false;
    bool autoSaveEnabled_ = true;
    int undoableMutationDepth_ = 0;
    std::uint64_t mutationRevision_ = 0;
    std::uint64_t projectGeneration_ = 0;
    /// A temp media folder a save could not empty, and the project it belongs to: the next
    /// save of that project tries the move again.
    juce::File unmovedMediaDir_;
    std::uint64_t unmovedMediaGeneration_ = 0;
    bool interactiveRecoveryAllowedForCurrentOpen_ = true;

    /// Held rather than inherited, and made only when autosave starts: a
    /// juce::Timer that lives as long as this singleton outlives the message
    /// system it needs, and JUCE tears the two down in that order.
    std::unique_ptr<juce::TimedCallback> autoSaveTimer_;
    int autoSaveIntervalMs_ = 60000;

    // The timer's autosave writes its snapshot on this thread; see autoSaveTick().
    std::thread autosaveThread_;
    bool autosaveWriting_ = false;
    std::uint64_t autosavedRevision_ = 0;
    std::uint64_t autosavedGeneration_ = 0;
    std::uint64_t autosaveEpoch_ = 0;  // bumped by saves; a stale background snapshot is dropped
    AutosaveDeferral autosaveDeferral_;
    ProjectInfo prepareAutosave(RecoveryEntry& entry, bool readPlugins);
    void startBackgroundAutosave(bool readPlugins, double pluginCaptureMs = 0.0);
    void joinAutosaveThread();

    // The timer's autosave reading its plugins one message-loop turn at a time.
    struct AutosaveCapture {
        std::vector<std::function<void()>> steps;
        std::size_t next = 0;
        std::uint64_t epoch = 0;
        std::uint64_t generation = 0;
        double totalMs = 0.0;
        double longestMs = 0.0;
    };
    std::unique_ptr<AutosaveCapture> autosaveCapture_;
    void startSteppedAutosave();
    void runAutosaveCaptureStep();

    // Interactive Save writes on this thread; see saveProjectInBackground().
    struct BackgroundSave;
    std::shared_ptr<BackgroundSave> pendingSave_;
    std::thread saveThread_;
    void applyBackgroundSave(const std::shared_ptr<BackgroundSave>& save);

    std::vector<ProjectManagerListener*> listeners_;
    juce::String lastError_;
    std::thread loadThread_;

    void clearDirty();
    void beginUndoableMutation();
    void endUndoableMutation();
    void setUndoHistoryDirty(bool dirty);
    void refreshDirtyState();

    /// Stop the transport and declare the current project's runtime over.
    /// Every path that replaces the project goes through here, before it
    /// clears the model.
    void beginProjectTeardown();

    void notifyProjectOpened();
    void notifyProjectSaved();
    void notifyProjectClosed();
    void notifyDirtyStateChanged();

    /**
     * @brief Create a temp media directory for unsaved projects
     */
    void createTempMediaDirectory();

    /**
     * @brief Ensure project media subdirectories exist
     */
    static void ensureMediaSubdirectories(const juce::File& mediaRoot);

    /**
     * @brief Migrate media files from old directory to new, updating clip paths
     * @return How many files of a temp media folder could not be moved and stay in it.
     */
    static int migrateMediaFiles(const juce::File& oldDir, const juce::File& newDir,
                                 MediaTransfer transfer);

    /**
     * @brief Fold the media roots retired by #2170 into the surviving three.
     *
     * A project saved before the collapse still has bounces/, external-edits/
     * and stems/ on disk. Their contents move into renders/ and imported/ and
     * every clip, take and sampler reference follows. Marks the project dirty
     * when anything moved: the .mgd on disk still names folders that just
     * went away.
     */
    void foldLegacyMediaDirectories(const juce::File& mediaRoot);
};

}  // namespace magda

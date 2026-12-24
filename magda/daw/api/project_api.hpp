// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

#include "../project/ProjectInfo.hpp"

namespace magda {

class TempoMap;

enum class ProjectOpenAutosavePolicy { Fail, Recover, Ignore };
enum class ProjectFileOperationStatus {
    Succeeded,
    Cancelled,
    Conflict,
    NotFound,
    InvalidFormat,
    Failed
};
/// Which rule refused an open that ended in Conflict. None when the loader did not say.
enum class ProjectOpenRefusal { None, UnsavedChanges, Autosave, LoadProblems, EditedWhileLoading };

struct ProjectOpenOptions {
    bool discardUnsavedChanges = false;
    ProjectOpenAutosavePolicy autosavePolicy = ProjectOpenAutosavePolicy::Fail;
    bool allowMissingMedia = false;
    bool allowUnavailableDevices = false;
    std::vector<juce::String> availableDeviceCatalogIds;
    std::shared_ptr<std::atomic_bool> cancelled;
};

struct ProjectSaveAsOptions {
    bool overwrite = false;
    bool copyMedia = true;
    std::shared_ptr<std::atomic_bool> cancelled;
};

struct ProjectFileOperationResult {
    ProjectFileOperationStatus status = ProjectFileOperationStatus::Failed;
    bool recoveredAutosave = false;
    int missingMediaCount = 0;
    int unavailableDeviceCount = 0;
    ProjectInfo project;
    bool projectOpen = false;
    bool projectDirty = false;
    bool hasSaveTarget = false;
    juce::String path;
    ProjectOpenRefusal refusal = ProjectOpenRefusal::None;
};

using ProjectFileOperationCallback = std::function<void(ProjectFileOperationResult)>;

/// Abstract view onto ProjectManager.
class ProjectApi {
  public:
    virtual ~ProjectApi() = default;

    virtual const ProjectInfo& getCurrentProjectInfo() const = 0;
    virtual bool hasOpenProject() const = 0;
    virtual bool isDirty() const = 0;
    /** Whether Save can write without asking the user to choose a path. */
    virtual bool hasSaveTarget() const = 0;
    /** Absolute path of the current project file, or empty for an untitled project. */
    virtual juce::String getCurrentProjectPath() const = 0;
    /** Resolve the wrapper-folder file that Save As will actually write. */
    virtual juce::File saveTargetFor(const juce::File& requested) const = 0;
    /** Save to the existing target. Never opens a file chooser. */
    virtual bool saveProject() = 0;
    /** Why the last save failed, in the app's own words; empty when it is not known. */
    virtual juce::String lastSaveError() const {
        return {};
    }
    // Invoked by live client dispatch on the message thread. The live adapter
    // captures the current edit and releases the dispatcher during file I/O.
    virtual void saveProjectInBackground(std::function<void(bool, const juce::String&)> done) {
        const bool saved = saveProject();
        done(saved, saved ? juce::String{} : juce::String("Project save failed"));
    }
    /** Never opens a dialog; dirty projects require explicit discard. */
    virtual bool newProject(bool discardUnsavedChanges) = 0;
    /** Never opens a dialog; dirty projects require explicit discard. */
    virtual bool closeProject(bool discardUnsavedChanges) = 0;
    /** Load the supplied absolute path; never opens a dialog. */
    virtual void openProjectAsync(const juce::File& source, ProjectOpenOptions options,
                                  ProjectFileOperationCallback onComplete) = 0;
    /** Save to the supplied absolute path; never opens a dialog. */
    virtual void saveProjectAsAsync(const juce::File& destination, ProjectSaveAsOptions options,
                                    ProjectFileOperationCallback onComplete) = 0;
    virtual void setTempo(double bpm) = 0;
    virtual void setTimeSignature(int numerator, int denominator) = 0;
    virtual void setLoopRange(double startBeats, double endBeats) = 0;

    /// The project's tempo map; null until an engine is wired.
    virtual const TempoMap* tempoMap() const = 0;
};

}  // namespace magda

// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "FourOscConversionPrompt.hpp"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

#include "audio/FourOscMigration.hpp"
#include "core/Config.hpp"
#include "core/TrackManager.hpp"
#include "project/ProjectManager.hpp"
#include "ui/components/common/MagdaAlertWindow.hpp"
#include "ui/windows/RuinPrompts.hpp"

namespace magda::daw::ui {

namespace {

namespace audio = magda::daw::audio;

/// The alert and the tickbox it carries. AlertWindow does not own a custom
/// component, so the two are held together and read in the callback.
struct Prompt {
    MagdaAlertWindow alert;

    // Nameless on purpose. AlertWindow paints a custom component's name as a
    // label above it (juce_AlertWindow.cpp), and a ToggleButton built from a
    // string takes that string as its name as well as its text, so the words
    // appeared twice.
    juce::ToggleButton dontAskAgain;

    Prompt(const juce::String& title, const juce::String& message)
        : alert(title, message, juce::MessageBoxIconType::QuestionIcon) {
        dontAskAgain.setButtonText("Don't ask again");
    }
};

/// Convert, then save as a project of its own. The one that was opened is
/// never written to, so a 4OSC project stays openable on the Tracktion
/// engine.
void convertAndSave() {
    auto& projects = ProjectManager::getInstance();
    const auto destination = audio::convertedProjectFileFor(projects.getCurrentProjectFile(),
                                                            projects.requiresV1ProjectCopy());

    audio::convertFourOscDevices(TrackManager::getInstance());

    // The conversion writes the model directly. Without this a failed save
    // below leaves it in the session with nothing to say it is unsaved, and
    // the window closes without asking.
    projects.markDirty();

    // An unsaved project has nowhere to sit beside, so it keeps whatever the
    // conversion did and the user names it at their next save.
    if (destination == juce::File{})
        return;

    // Copies rather than moves the media: the project being converted stays
    // where it is and its .mgd still names the files it always did.
    if (!projects.saveProjectAs(destination, ProjectManager::MediaTransfer::Copy))
        ruin_prompts::alert(
            juce::MessageBoxIconType::WarningIcon, "Could not save the converted project",
            projects.getLastError() +
                "\n\nThe conversion is still in this session. Save it somewhere with Save As.");
}

}  // namespace

void offerFourOscConversion() {
    auto& projects = ProjectManager::getInstance();
    const auto v1Copy = projects.requiresV1ProjectCopy();
    if (!v1Copy && Config::getInstance().getSkipFourOscConversionPrompt())
        return;

    // Already through this engine's migration, so there is nothing to offer.
    // An empty word is a project saved before the field existed, which is a
    // Tracktion project.
    if (!v1Copy && projects.getCurrentProjectInfo().savedWithEngine == "magda")
        return;

    if (projects.getCurrentProjectFile() == juce::File{})
        return;

    auto& tracks = TrackManager::getInstance();
    const auto* master = tracks.getTrack(MASTER_TRACK_ID);
    if (master == nullptr)
        return;

    const auto candidates = audio::findFourOscDevices(tracks.getTracks(), *master);

    const auto title = v1Copy ? "Save as a new v1 project?" : "Open as a MAGDA Engine project?";
    const auto description = audio::describeMigration(candidates, v1Copy);
    const auto source = projects.getCurrentProjectFile();
    const auto generation = projects.getProjectGeneration();
    const auto finish = [source, generation](int result) {
        if (result != 1)
            return;

        // Off the modal callback, so the alert is gone before a save dialog or
        // an error of its own can appear behind it.
        juce::MessageManager::callAsync([source, generation] {
            auto& projects = ProjectManager::getInstance();
            if (projects.getProjectGeneration() != generation ||
                projects.getCurrentProjectFile() != source)
                return;
            convertAndSave();
        });
    };

    if (ruin_prompts::enabled) {
        auto notice = ruin_prompts::post(title, description, v1Copy ? "Save v1 copy" : "Create it",
                                         {}, "Not now", finish);
        if (!v1Copy) {
            notice->option = "Don't ask again";
            notice->onChecked = [] { Config::getInstance().setSkipFourOscConversionPrompt(true); };
        }
        return;
    }
    auto prompt = std::make_shared<Prompt>(title, description);
    if (!v1Copy) {
        prompt->dontAskAgain.setSize(200, 24);
        prompt->alert.addCustomComponent(&prompt->dontAskAgain);
    }
    prompt->alert.addButton(v1Copy ? "Save v1 copy" : "Create it", 1,
                            juce::KeyPress(juce::KeyPress::returnKey));
    prompt->alert.addButton("Not now", 0, juce::KeyPress(juce::KeyPress::escapeKey));

    const auto onDismissed = [prompt, finish](int result) {
        if (prompt->dontAskAgain.getToggleState())
            Config::getInstance().setSkipFourOscConversionPrompt(true);
        finish(result);
    };
    prompt->alert.enterModalState(true, juce::ModalCallbackFunction::create(onDismissed), false);
}

}  // namespace magda::daw::ui

// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <stdexcept>

#include "magda/daw/core/UndoManager.hpp"
#include "magda/daw/project/ProjectManager.hpp"

namespace {

// A command with no side effects beyond the undo stack itself, so these tests
// exercise the dirty/history plumbing rather than any manager's state.
class NoOpCommand : public magda::UndoableCommand {
  public:
    void execute() override {}
    void undo() override {}

    juce::String getDescription() const override {
        return "No-op";
    }
};

class MergeableValueCommand : public magda::UndoableCommand {
  public:
    MergeableValueCommand(int& value, int newValue)
        : value_(value), oldValue_(value), newValue_(newValue) {}

    void execute() override {
        value_ = newValue_;
    }

    void undo() override {
        value_ = oldValue_;
    }

    juce::String getDescription() const override {
        return "Set value";
    }

    bool canMergeWith(const magda::UndoableCommand* other) const override {
        const auto* otherValue = dynamic_cast<const MergeableValueCommand*>(other);
        return otherValue != nullptr && &otherValue->value_ == &value_;
    }

    void mergeWith(const magda::UndoableCommand* other) override {
        const auto* otherValue = dynamic_cast<const MergeableValueCommand*>(other);
        REQUIRE(otherValue != nullptr);
        newValue_ = otherValue->newValue_;
    }

  private:
    int& value_;
    int oldValue_;
    int newValue_;
};

// Throws out of execute() so the mutation scope has to unwind. If it does not,
// markDirty() stays suppressed for the rest of the process and the project
// silently never reports unsaved changes again.
class ThrowingCommand : public magda::UndoableCommand {
  public:
    void execute() override {
        throw std::runtime_error("command failed");
    }

    void undo() override {}

    juce::String getDescription() const override {
        return "Throwing";
    }
};

class TempProject {
  public:
    TempProject()
        : directory_(juce::File::getSpecialLocation(juce::File::tempDirectory)
                         .getNonexistentChildFile("magda_dirty_tracking", {})),
          file_(directory_.getChildFile("DirtyTracking.mgd")) {
        const auto result = directory_.createDirectory();
        INFO("Temporary project directory: " << directory_.getFullPathName());
        INFO("Directory creation error: " << result.getErrorMessage());
        REQUIRE(result.wasOk());
    }

    ~TempProject() {
        directory_.deleteRecursively();
    }

    const juce::File& file() const {
        return file_;
    }

  private:
    juce::File directory_;
    juce::File file_;
};

// Calls back into the manager from execute(), the way a render command's modal
// progress window can when it pumps the message loop and the user presses Ctrl+Z.
class ReentrantCommand : public magda::UndoableCommand {
  public:
    ReentrantCommand(bool& undoRan, bool& redoRan) : undoRan_(undoRan), redoRan_(redoRan) {}

    void execute() override {
        undoRan_ = magda::UndoManager::getInstance().undo();
        redoRan_ = magda::UndoManager::getInstance().redo();
    }

    void undo() override {}

    juce::String getDescription() const override {
        return "Reentrant";
    }

  private:
    bool& undoRan_;
    bool& redoRan_;
};

// Tests establish a known-clean checkpoint through the same save path used by
// the application. This also hands the shared singleton back clean so later
// project-boundary tests cannot raise a modal unsaved-changes prompt.
juce::File saveToCleanState(const juce::File& file) {
    auto& projectManager = magda::ProjectManager::getInstance();
    REQUIRE(projectManager.saveProjectAs(file));
    REQUIRE_FALSE(projectManager.isDirty());
    return projectManager.getCurrentProjectFile();
}

}  // namespace

TEST_CASE("Undoable commands mark the project dirty", "[project][undo]") {
    auto& projectManager = magda::ProjectManager::getInstance();
    auto& undoManager = magda::UndoManager::getInstance();
    TempProject tempProject;

    saveToCleanState(tempProject.file());
    undoManager.clearHistory();

    SECTION("executing a command") {
        undoManager.executeCommand(std::make_unique<NoOpCommand>());
        CHECK(projectManager.isDirty());
    }

    SECTION("undoing back to the saved checkpoint restores clean state") {
        undoManager.executeCommand(std::make_unique<NoOpCommand>());
        REQUIRE(projectManager.isDirty());

        REQUIRE(undoManager.undo());
        CHECK_FALSE(projectManager.isDirty());
    }

    SECTION("undoing away from the saved checkpoint marks dirty") {
        undoManager.executeCommand(std::make_unique<NoOpCommand>());
        saveToCleanState(tempProject.file());

        REQUIRE(undoManager.undo());
        CHECK(projectManager.isDirty());
    }

    SECTION("redoing back to the saved checkpoint restores clean state") {
        undoManager.executeCommand(std::make_unique<NoOpCommand>());
        saveToCleanState(tempProject.file());
        REQUIRE(undoManager.undo());
        REQUIRE(projectManager.isDirty());

        REQUIRE(undoManager.redo());
        CHECK_FALSE(projectManager.isDirty());
    }

    SECTION("branching from before the saved checkpoint remains dirty") {
        undoManager.executeCommand(std::make_unique<NoOpCommand>());
        saveToCleanState(tempProject.file());
        REQUIRE(undoManager.undo());

        undoManager.executeCommand(std::make_unique<NoOpCommand>());
        CHECK(projectManager.isDirty());
    }

    SECTION("command merging does not make the saved checkpoint unreachable") {
        int value = 0;
        undoManager.executeCommand(std::make_unique<MergeableValueCommand>(value, 1));
        saveToCleanState(tempProject.file());

        undoManager.executeCommand(std::make_unique<MergeableValueCommand>(value, 2));
        REQUIRE(value == 2);
        REQUIRE(undoManager.undo());

        CHECK(value == 1);
        CHECK_FALSE(projectManager.isDirty());
    }

    SECTION("external changes remain dirty when undo returns to the saved checkpoint") {
        projectManager.markDirty();
        undoManager.executeCommand(std::make_unique<NoOpCommand>());

        REQUIRE(undoManager.undo());
        CHECK(projectManager.isDirty());
    }

    SECTION("a throwing command leaves later external edits still detectable") {
        REQUIRE_THROWS(undoManager.executeCommand(std::make_unique<ThrowingCommand>()));

        projectManager.markDirty();
        CHECK(projectManager.isDirty());
    }

    SECTION("a command inside a compound operation still marks dirty") {
        undoManager.beginCompoundOperation("Compound");
        undoManager.executeCommand(std::make_unique<NoOpCommand>());
        CHECK(projectManager.isDirty());
        undoManager.endCompoundOperation();
    }

    saveToCleanState(tempProject.file());
    undoManager.clearHistory();
}

TEST_CASE("Opening a project drops the previous project's undo history", "[project][undo]") {
    auto& projectManager = magda::ProjectManager::getInstance();
    auto& undoManager = magda::UndoManager::getInstance();
    TempProject tempProject;

    auto file = saveToCleanState(tempProject.file());
    undoManager.clearHistory();

    // Save after the edit so the load below starts from a clean project and
    // does not raise the unsaved-changes prompt — the history must survive the
    // save and be dropped only by the project boundary.
    undoManager.executeCommand(std::make_unique<NoOpCommand>());
    saveToCleanState(tempProject.file());
    REQUIRE(undoManager.canUndo());

    REQUIRE(projectManager.loadProject(file));

    CHECK_FALSE(undoManager.canUndo());
    CHECK_FALSE(undoManager.canRedo());
    CHECK_FALSE(projectManager.isDirty());

    saveToCleanState(tempProject.file());
    undoManager.clearHistory();
}

TEST_CASE("Repeated saves coalesce and protect a newer disk version", "[project][undo]") {
    auto& pm = magda::ProjectManager::getInstance();
    auto& undo = magda::UndoManager::getInstance();
    TempProject original;
    TempProject copy;
    const auto file = saveToCleanState(original.file());
    undo.clearHistory();
    undo.executeCommand(std::make_unique<NoOpCommand>());
    int calls = 0;
    auto done = [&](bool ok, const juce::String&) {
        CHECK(ok);
        ++calls;
    };
    pm.saveProjectInBackground(done);
    undo.executeCommand(std::make_unique<NoOpCommand>());
    pm.saveProjectInBackground(done);
    pm.saveProjectInBackground(done);
    CHECK(calls == 0);
    undo.executeCommand(std::make_unique<NoOpCommand>());
    pm.finishPendingSave();
    CHECK(calls == 3);
    CHECK(pm.isDirty());
    REQUIRE(undo.undo());
    CHECK_FALSE(pm.isDirty());

    undo.executeCommand(std::make_unique<NoOpCommand>());
    REQUIRE(file.replaceWithText("independent editor"));
    pm.saveProjectInBackground([&](bool ok, const juce::String& error) {
        CHECK_FALSE(ok);
        CHECK(error.contains("Save As"));
        ++calls;
    });
    pm.finishPendingSave();
    CHECK(calls == 4);
    CHECK_FALSE(pm.saveProject());
    CHECK(pm.isDirty());
    CHECK(file.loadFileAsString() == "independent editor");
    saveToCleanState(copy.file());
    CHECK(file.loadFileAsString() == "independent editor");
    undo.clearHistory();
}

TEST_CASE("A background save keeps edits made during the write unsaved", "[project][undo]") {
    auto& projectManager = magda::ProjectManager::getInstance();
    auto& undoManager = magda::UndoManager::getInstance();
    TempProject tempProject;

    const auto file = saveToCleanState(tempProject.file());
    undoManager.clearHistory();
    undoManager.executeCommand(std::make_unique<NoOpCommand>());
    REQUIRE(projectManager.isDirty());
    const auto before = file.getLastModificationTime();

    int calls = 0;
    bool saved = false;
    projectManager.saveProjectInBackground([&](bool ok, const juce::String&) {
        ++calls;
        saved = ok;
    });
    CHECK(calls == 0);  // a plain re-save is written off the message thread

    SECTION("no edits during the write leaves the project clean") {
        projectManager.finishPendingSave();
        CHECK(calls == 1);
        CHECK(saved);
        CHECK_FALSE(projectManager.isDirty());
        CHECK(file.getLastModificationTime() >= before);
    }

    SECTION("an edit during the write stays dirty, and undoing it returns to the saved state") {
        undoManager.executeCommand(std::make_unique<NoOpCommand>());
        projectManager.finishPendingSave();
        CHECK(calls == 1);
        CHECK(saved);
        CHECK(projectManager.isDirty());
        REQUIRE(undoManager.undo());
        CHECK_FALSE(projectManager.isDirty());
    }

    saveToCleanState(file);
}

TEST_CASE("Edits of one value merge only within one gesture", "[project][undo]") {
    auto& undoManager = magda::UndoManager::getInstance();
    TempProject tempProject;
    saveToCleanState(tempProject.file());
    undoManager.clearHistory();

    std::uint32_t nowMs = 1000;
    undoManager.setMergeClockForTests([&nowMs] { return nowMs; });
    const juce::ScopeGuard restoreClock{[&undoManager] { undoManager.setMergeClockForTests({}); }};
    const auto window = magda::UndoManager::kMergeWindowMs;

    int value = 0;
    const auto setValue = [&undoManager, &value](int newValue) {
        undoManager.executeCommand(std::make_unique<MergeableValueCommand>(value, newValue));
    };

    SECTION("a continuous drag is one undo step, however long it lasts") {
        setValue(1);
        for (int step = 2; step <= 5; ++step) {
            nowMs += window;
            setValue(step);
        }
        REQUIRE(value == 5);

        REQUIRE(undoManager.undo());
        CHECK(value == 0);
        CHECK_FALSE(undoManager.canUndo());
    }

    SECTION("a second drag after a pause is its own undo step") {
        setValue(1);
        nowMs += 100;
        setValue(2);
        nowMs += window + 1;
        setValue(3);
        nowMs += 100;
        setValue(4);

        REQUIRE(undoManager.undo());
        CHECK(value == 2);
        REQUIRE(undoManager.undo());
        CHECK(value == 0);
        CHECK_FALSE(undoManager.canUndo());
    }

    SECTION("the millisecond counter wrapping does not split a drag") {
        nowMs = 0xFFFFFFF0u;
        setValue(1);
        nowMs += 0x20u;
        setValue(2);

        REQUIRE(undoManager.undo());
        CHECK(value == 0);
        CHECK_FALSE(undoManager.canUndo());
    }

    saveToCleanState(tempProject.file());
    undoManager.clearHistory();
}

TEST_CASE("Undo and redo wait for the command in progress", "[project][undo]") {
    auto& undoManager = magda::UndoManager::getInstance();
    TempProject tempProject;
    saveToCleanState(tempProject.file());
    undoManager.clearHistory();

    // One step to undo and one to redo, so either call would have something to do.
    int first = 0;
    int second = 0;
    undoManager.executeCommand(std::make_unique<MergeableValueCommand>(first, 1));
    undoManager.executeCommand(std::make_unique<MergeableValueCommand>(second, 1));
    REQUIRE(undoManager.undo());
    REQUIRE(first == 1);
    REQUIRE(second == 0);
    REQUIRE(undoManager.canUndo());
    REQUIRE(undoManager.canRedo());

    SECTION("from inside a command's execute") {
        bool undoRan = true;
        bool redoRan = true;
        undoManager.executeCommand(std::make_unique<ReentrantCommand>(undoRan, redoRan));
        CHECK_FALSE(undoRan);
        CHECK_FALSE(redoRan);
        CHECK(first == 1);
        CHECK(second == 0);
    }

    SECTION("while a compound operation is open") {
        undoManager.beginCompoundOperation("Compound");
        undoManager.executeCommand(std::make_unique<NoOpCommand>());
        CHECK_FALSE(undoManager.undo());
        CHECK_FALSE(undoManager.redo());
        CHECK(first == 1);
        CHECK(second == 0);
        undoManager.endCompoundOperation();

        // The compound is the newest step; the one before it is still there.
        REQUIRE(undoManager.undo());
        REQUIRE(undoManager.undo());
        CHECK(first == 0);
    }

    SECTION("and work again after a command throws") {
        REQUIRE_THROWS(undoManager.executeCommand(std::make_unique<ThrowingCommand>()));
        REQUIRE(undoManager.undo());
        CHECK(first == 0);
    }

    saveToCleanState(tempProject.file());
    undoManager.clearHistory();
}

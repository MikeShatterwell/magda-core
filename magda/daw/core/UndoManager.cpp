// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "UndoManager.hpp"

#include <ranges>
#include <utility>

#include "../project/ProjectManager.hpp"

namespace magda {
namespace {

struct ScopedInFlight {
    explicit ScopedInFlight(int& count) : count_(count) {
        ++count_;
    }
    ~ScopedInFlight() {
        --count_;
    }
    ScopedInFlight(const ScopedInFlight&) = delete;
    ScopedInFlight& operator=(const ScopedInFlight&) = delete;

  private:
    int& count_;
};

}  // namespace

// ============================================================================
// UndoManager Implementation
// ============================================================================

UndoManager& UndoManager::getInstance() {
    static UndoManager instance;
    return instance;
}

UndoManager::UndoManager() = default;

bool UndoManager::executeCommand(std::unique_ptr<UndoableCommand> command) {
    if (!command) {
        DBG("UNDO: executeCommand called with null command!");
        return false;
    }

    const auto beforeStateId = currentStateId_;
    {
        ProjectManager::UndoableMutationScope mutationScope;
        const ScopedInFlight inFlight(commandsInFlight_);
        command->execute();
    }
    if (!command->didMutate())
        return false;
    currentStateId_ = nextStateId_++;

    // If in compound operation, collect commands instead of pushing to stack
    if (compoundDepth_ > 0) {
        compoundCommands_.push_back(std::move(command));
        updateProjectDirtyState();
        return true;
    }

    // A pause longer than the window ends the gesture, so two separate drags
    // of one control stay two undo steps. Unsigned subtraction survives wrap.
    const std::uint32_t now =
        mergeClock_ ? mergeClock_() : juce::Time::getMillisecondCounter();

    // Check if we can merge with the previous command
    // Do not merge across the saved checkpoint: doing so would make the exact
    // on-disk state unreachable by undo.
    if (!undoStack_.empty() && now - undoStack_.back().editedMs <= kMergeWindowMs &&
        beforeStateId != savedStateId_ && !checkpoints_.contains(beforeStateId) &&
        undoStack_.back().command->canMergeWith(command.get())) {
        undoStack_.back().command->mergeWith(command.get());
        undoStack_.back().afterStateId = currentStateId_;
        undoStack_.back().editedMs = now;
    } else {
        // Add to undo stack
        undoStack_.push_back({std::move(command), beforeStateId, currentStateId_, now});
        trimUndoStack();
    }

    // Clear redo stack (new action invalidates redo history)
    redoStack_.clear();

    updateProjectDirtyState();
    notifyListeners();
    return true;
}

std::vector<UndoManager::Step> UndoManager::history() const {
    std::vector<Step> steps;
    if (compoundDepth_ > 0)
        return steps;
    auto add = [&](std::uint64_t id, juce::String text) {
        const auto named = checkpoints_.find(id);
        steps.push_back({id, std::move(text), named == checkpoints_.end() ? juce::String{} : named->second,
                         id == currentStateId_, id == savedStateId_});
    };
    add(undoStack_.empty() ? currentStateId_ : undoStack_.front().beforeStateId, "Start of history");
    for (const auto& entry : undoStack_)
        add(entry.afterStateId, entry.command->getDescription());
    for (auto i = redoStack_.rbegin(); i != redoStack_.rend(); ++i)
        add(i->afterStateId, i->command->getDescription());
    return steps;
}

bool UndoManager::goToState(std::uint64_t id) {
    const auto states = history();
    auto target = std::find_if(states.begin(), states.end(), [id](const auto& s) { return s.id == id; });
    auto cursor = std::find_if(states.begin(), states.end(), [](const auto& s) { return s.current; });
    if (target == states.end() || cursor == states.end())
        return false;
    while (cursor != target) {
        if (cursor < target) {
            if (!redo()) return false;
            ++cursor;
        } else {
            if (!undo()) return false;
            --cursor;
        }
        if (cursor->id != currentStateId_) return false;
    }
    return true;
}

void UndoManager::nameCheckpoint(juce::String name) {
    if (compoundDepth_ != 0) return;
    if (name.trim().isEmpty()) checkpoints_.erase(currentStateId_);
    else checkpoints_[currentStateId_] = name.trim().substring(0, 80);
    notifyListeners();
}

bool UndoManager::undo() {
    // Mid-command or mid-compound the stack top is not the newest change, so
    // undoing it would take an older step out from under the open one.
    if (undoStack_.empty() || compoundDepth_ > 0 || commandsInFlight_ > 0) {
        return false;
    }

    // Pop from undo stack
    auto entry = std::move(undoStack_.back());
    undoStack_.pop_back();

    DBG("UNDO: Undoing '" << entry.command->getDescription() << "'");

    {
        ProjectManager::UndoableMutationScope mutationScope;
        const ScopedInFlight inFlight(commandsInFlight_);
        entry.command->undo();
    }
    currentStateId_ = entry.beforeStateId;

    // Push to redo stack
    redoStack_.push_back(std::move(entry));

    updateProjectDirtyState();
    notifyListeners();

    return true;
}

bool UndoManager::redo() {
    if (redoStack_.empty() || compoundDepth_ > 0 || commandsInFlight_ > 0) {
        return false;
    }

    // Pop from redo stack
    auto entry = std::move(redoStack_.back());
    redoStack_.pop_back();

    DBG("UNDO: Redoing '" << entry.command->getDescription() << "'");

    {
        ProjectManager::UndoableMutationScope mutationScope;
        const ScopedInFlight inFlight(commandsInFlight_);
        entry.command->execute();
    }
    currentStateId_ = entry.afterStateId;

    // Push to undo stack
    undoStack_.push_back(std::move(entry));

    updateProjectDirtyState();
    notifyListeners();

    return true;
}

juce::String UndoManager::getUndoDescription() const {
    if (undoStack_.empty()) {
        return {};
    }
    return undoStack_.back().command->getDescription();
}

juce::String UndoManager::getRedoDescription() const {
    if (redoStack_.empty()) {
        return {};
    }
    return redoStack_.back().command->getDescription();
}

void UndoManager::clearHistory() {
    // The state ids deliberately survive this. Dropping the stacks removes the
    // route back to the saved state but not the fact that current state differs
    // from it, so undoHistoryDirty_ stays correct and a later save still clears
    // it through markCurrentStateSaved().
    checkpoints_.clear();
    undoStack_.clear();
    redoStack_.clear();
    compoundCommands_.clear();
    compoundDepth_ = 0;
    notifyListeners();
}

void UndoManager::markCurrentStateSaved() {
    markStateSaved(currentStateId_);
}

void UndoManager::markStateSaved(std::uint64_t id) {
    savedStateId_ = id;
    updateProjectDirtyState();
}

void UndoManager::beginCompoundOperation(const juce::String& description) {
    if (compoundDepth_ == 0) {
        compoundDescription_ = description;
        compoundCommands_.clear();
        compoundBeforeStateId_ = currentStateId_;
    }
    compoundDepth_++;
}

void UndoManager::endCompoundOperation() {
    if (compoundDepth_ <= 0) {
        return;
    }

    compoundDepth_--;

    if (compoundDepth_ == 0 && !compoundCommands_.empty()) {
        // Create compound command and add to undo stack
        auto compound =
            std::make_unique<CompoundCommand>(compoundDescription_, std::move(compoundCommands_));
        undoStack_.push_back({std::move(compound), compoundBeforeStateId_, currentStateId_});
        trimUndoStack();

        // Clear redo stack
        redoStack_.clear();

        compoundCommands_.clear();
        notifyListeners();

        DBG("UNDO: Completed compound operation '" << compoundDescription_ << "'");
    }
}

void UndoManager::rollbackCompoundOperation() {
    if (compoundDepth_ <= 0)
        return;
    {
        ProjectManager::UndoableMutationScope mutationScope;
        const ScopedInFlight inFlight(commandsInFlight_);
        for (auto& command : std::views::reverse(compoundCommands_))
            command->undo();
    }
    compoundCommands_.clear();
    currentStateId_ = compoundBeforeStateId_;
    updateProjectDirtyState();
    notifyListeners();
}

void UndoManager::addListener(UndoManagerListener* listener) {
    if (listener && std::find(listeners_.begin(), listeners_.end(), listener) == listeners_.end()) {
        listeners_.push_back(listener);
    }
}

void UndoManager::removeListener(UndoManagerListener* listener) {
    listeners_.erase(std::remove(listeners_.begin(), listeners_.end(), listener), listeners_.end());
}

void UndoManager::notifyListeners() {
    for (auto* listener : listeners_) {
        listener->undoStateChanged();
    }
}

void UndoManager::trimUndoStack() {
    while (undoStack_.size() > maxUndoSteps_) {
        undoStack_.pop_front();
    }
}

void UndoManager::updateProjectDirtyState() {
    ProjectManager::getInstance().setUndoHistoryDirty(currentStateId_ != savedStateId_);
}

// ============================================================================
// CompoundCommand Implementation
// ============================================================================

CompoundCommand::CompoundCommand(juce::String description,
                                 std::vector<std::unique_ptr<UndoableCommand>> commands)
    : description_(std::move(description)), commands_(std::move(commands)) {}

void CompoundCommand::execute() {
    // Execute all commands in order
    for (auto& cmd : commands_) {
        cmd->execute();
    }
}

void CompoundCommand::undo() {
    // Undo all commands in reverse order
    for (auto& command : std::views::reverse(commands_)) {
        command->undo();
    }
}

// ============================================================================
// CompoundOperationScope Implementation
// ============================================================================

CompoundOperationScope::CompoundOperationScope(const juce::String& description) {
    UndoManager::getInstance().beginCompoundOperation(description);
}

CompoundOperationScope::~CompoundOperationScope() {
    try {
        UndoManager::getInstance().endCompoundOperation();
    } catch (const std::exception& e) {
        juce::Logger::writeToLog(juce::String("[CompoundOperationScope] ") + e.what());
    } catch (...) {
        juce::Logger::writeToLog("[CompoundOperationScope] unknown exception");
    }
}

}  // namespace magda

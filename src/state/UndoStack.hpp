#pragma once

#include <cstddef>
#include <deque>
#include <memory>
#include <string>

namespace melovio::state {

class ICommand {
public:
    virtual ~ICommand() = default;
    /// Executes the command. Returns false if it was a no-op (not recorded on undo stack).
    virtual bool execute() = 0;
    virtual void undo() = 0;
    virtual std::string label() const = 0;
};

class UndoStack {
public:
    static constexpr std::size_t kMaxHistory = 256u;

    bool pushAndExecute(std::unique_ptr<ICommand> cmd) {
        if (!cmd) return false;
        if (!cmd->execute()) return false;
        undo_stack_.push_back(std::move(cmd));
        if (undo_stack_.size() > kMaxHistory) {
            undo_stack_.pop_front();
        }
        redo_stack_.clear();
        return true;
    }

    bool canUndo() const noexcept { return !undo_stack_.empty(); }
    bool canRedo() const noexcept { return !redo_stack_.empty(); }

    bool undo() {
        if (undo_stack_.empty()) return false;
        auto cmd = std::move(undo_stack_.back());
        undo_stack_.pop_back();
        try {
            cmd->undo();
        } catch (...) {
            undo_stack_.push_back(std::move(cmd));
            throw;
        }
        redo_stack_.push_back(std::move(cmd));
        return true;
    }

    bool redo() {
        if (redo_stack_.empty()) return false;
        auto cmd = std::move(redo_stack_.back());
        redo_stack_.pop_back();
        try {
            cmd->execute();
        } catch (...) {
            redo_stack_.push_back(std::move(cmd));
            throw;
        }
        undo_stack_.push_back(std::move(cmd));
        return true;
    }

    std::string undoLabel() const {
        return undo_stack_.empty() ? std::string{} : undo_stack_.back()->label();
    }

    std::string redoLabel() const {
        return redo_stack_.empty() ? std::string{} : redo_stack_.back()->label();
    }

    void clear() {
        undo_stack_.clear();
        redo_stack_.clear();
    }

private:
    std::deque<std::unique_ptr<ICommand>> undo_stack_;
    std::deque<std::unique_ptr<ICommand>> redo_stack_;
};

} // namespace melovio::state

#pragma once

#include <cstdint>
#include <deque>
#include <string>
#include <unordered_map>
#include <utility>

namespace melovio::ui {

/// Undo for documents that many places edit: whoever changes a document needn't say so. Once per frame each document is
/// compared with what it was, and a finished change becomes one step. All documents share one line of steps, so undo takes
/// back what was done last, wherever that was.
class EditHistory {
public:
    struct Step {
        std::uint64_t doc = 0u;
        std::string before, after;
    };

    /// Call every frame. `busy` while a drag or typing goes on: the change is then taken as one step once it ends.
    void watch(std::uint64_t doc, const std::string& now, bool busy) {
        auto [it, is_new] = known_.try_emplace(doc, now);
        if (is_new || busy || it->second == now) return;
        undo_.push_back({doc, std::move(it->second), now});
        bytes_ += undo_.back().before.size() + undo_.back().after.size();
        it->second = now;
        drop(redo_);
        while (undo_.size() > 1u && (undo_.size() > kSteps || bytes_ > kBytes)) {
            bytes_ -= undo_.front().before.size() + undo_.front().after.size();
            undo_.pop_front();
        }
    }

    /// The document was replaced from outside, for example by opening a file: that is no step.
    void forget(std::uint64_t doc) {
        known_.erase(doc);
        const auto of_doc = [&](const Step& s) { return s.doc == doc; };
        std::erase_if(undo_, of_doc);
        std::erase_if(redo_, of_doc);
        recount();
    }
    void clear() { known_.clear(); undo_.clear(); redo_.clear(); bytes_ = 0u; }

    bool canUndo() const noexcept { return !undo_.empty(); }
    bool canRedo() const noexcept { return !redo_.empty(); }

    /// `set(doc, text)` puts the text back.
    template <typename Set> bool undo(Set&& set) { return move(undo_, redo_, true, set); }
    template <typename Set> bool redo(Set&& set) { return move(redo_, undo_, false, set); }

private:
    static constexpr std::size_t kSteps = 400u;
    static constexpr std::size_t kBytes = 64u * 1024u * 1024u;

    template <typename Set>
    bool move(std::deque<Step>& from, std::deque<Step>& to, bool back, Set&& set) {
        if (from.empty()) return false;
        Step s = std::move(from.back());
        from.pop_back();
        const std::string& text = back ? s.before : s.after;
        known_[s.doc] = text;
        set(s.doc, text);
        to.push_back(std::move(s));
        return true;
    }
    void drop(std::deque<Step>& steps) { steps.clear(); recount(); }
    void recount() {
        bytes_ = 0u;
        for (const auto* steps : {&undo_, &redo_})
            for (const auto& s : *steps) bytes_ += s.before.size() + s.after.size();
    }

    std::unordered_map<std::uint64_t, std::string> known_;
    std::deque<Step> undo_, redo_;
    std::size_t bytes_ = 0u;
};

} // namespace melovio::ui

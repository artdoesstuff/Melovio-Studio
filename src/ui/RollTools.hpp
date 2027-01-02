#pragma once

// What the timeline and the two piano rolls have in common: the grid, the loop, zooming, and working with several notes.

#include "../app/Studio.hpp"
#include "Widgets.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace melovio::ui {

/// What the keys do in the window that is in front.
enum class Act { SelectAll, SelectNone, Copy, Cut, Paste, Duplicate, Delete, Up, Down, OctaveUp, OctaveDown, Earlier, Later };

// ---------------------------------------------------------------- The grid

struct SnapStep { const char* name; double quarters; };    ///< 0 = off, -1 = a bar
inline constexpr std::array<SnapStep, 8> kSnapSteps = {{
    {"Bar", -1.0}, {"1/4", 1.0}, {"1/8", 0.5}, {"1/8 triplet", 1.0 / 3.0}, {"1/16", 0.25}, {"1/16 triplet", 1.0 / 6.0}, {"1/32", 0.125}, {"Off", 0.0}}};

inline void snapCombo(int& step) {
    ImGui::SetNextItemWidth(ImGui::CalcTextSize("1/16 triplet").x + ImGui::GetFrameHeight() + 14.0f);
    ImGui::Combo("Snap", &step, [](void*, int i) { return kSnapSteps[static_cast<std::size_t>(i)].name; }, nullptr, static_cast<int>(kSnapSteps.size()));
}

struct Grid {
    double beat = 0.5;      ///< Seconds
    int beats = 4;          ///< In a bar
    double unit = 0.0;      ///< Seconds; 0 = free

    Grid(double bpm, int sig_num, int sig_den, int step) : beat(60.0 / std::clamp(bpm, 20.0, 999.0) * 4.0 / std::max(1, sig_den)), beats(std::max(1, sig_num)) {
        const double q = kSnapSteps[static_cast<std::size_t>(std::clamp(step, 0, static_cast<int>(kSnapSteps.size()) - 1))].quarters;
        unit = q < 0.0 ? beat * beats : q * 60.0 / std::clamp(bpm, 20.0, 999.0);
    }
    double floor(double s) const { return unit > 0.0 ? std::max(0.0, std::floor(s / unit + 1e-6) * unit) : std::max(0.0, s); }
    double round(double s) const { return unit > 0.0 ? std::max(0.0, std::round(s / unit) * unit) : std::max(0.0, s); }
    /// A distance, which can go to the left.
    double distance(double s) const { return unit > 0.0 ? std::round(s / unit) * unit : s; }
    /// Lines between two beats.
    int parts() const { return unit <= 0.0 ? 2 : std::max(1, static_cast<int>(std::lround(beat / unit))); }
};

// ---------------------------------------------------------------- Zoom

/// Buttons to zoom out and in around `middle`, and to show everything. True when everything is wanted.
inline bool zoomButtons(double& per_sec, double& scroll_sec, double width_px, double lo, double hi) {
    const auto by = [&](double f) {
        const double middle = scroll_sec + 0.5 * width_px / per_sec;
        per_sec = std::clamp(per_sec * f, lo, hi);
        scroll_sec = std::max(0.0, middle - 0.5 * width_px / per_sec);
    };
    const float side = ImGui::GetFrameHeight();
    if (ImGui::Button("-##zoom", {side, 0.0f})) by(1.0 / 1.4);
    hint("Zoom out (Ctrl and the mouse wheel)");
    ImGui::SameLine(0.0f, 2.0f);
    if (ImGui::Button("+##zoom", {side, 0.0f})) by(1.4);
    hint("Zoom in (Ctrl and the mouse wheel)");
    ImGui::SameLine(0.0f, 2.0f);
    const bool all = ImGui::Button("Fit");
    hint("Show everything");
    return all;
}

inline void showRange(double& per_sec, double& scroll_sec, double width_px, double from, double to, double lo, double hi) {
    const double length = std::max(0.5, to - from) * 1.06;
    per_sec = std::clamp(width_px / length, lo, hi);
    scroll_sec = std::max(0.0, from - 0.02 * length);
}

inline constexpr float kScrollBarH = 12.0f;

/// The bar below a timeline or a piano roll: a drag goes to another time, and so does a click beside the grip.
inline void timeScrollBar(const char* id, double per_sec, double& scroll_sec, double song_end_sec, float x0, float x1, float y) {
    const double seen = static_cast<double>(x1 - x0) / per_sec, all = std::max(song_end_sec * 1.1, scroll_sec + seen);
    if (x1 - x0 < 40.0f) return;
    const ImVec2 back = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos({x0, y});
    ImGui::InvisibleButton(id, {x1 - x0, kScrollBarH});
    const float w = x1 - x0, grip = std::clamp(static_cast<float>(seen / all) * w, 24.0f, w);
    const double over = std::max(0.0, all - seen);
    float at = over > 0.0 ? static_cast<float>(scroll_sec / over) * (w - grip) : 0.0f;
    if (ImGui::IsItemActivated()) {
        const float m = ImGui::GetIO().MousePos.x - x0;
        if (m < at || m > at + grip) scroll_sec = std::clamp(static_cast<double>((m - grip * 0.5f) / std::max(1.0f, w - grip)), 0.0, 1.0) * over;
    } else if (ImGui::IsItemActive() && w > grip) {
        scroll_sec = std::clamp(scroll_sec + static_cast<double>(ImGui::GetIO().MouseDelta.x / (w - grip)) * over, 0.0, over);
    }
    at = over > 0.0 ? static_cast<float>(scroll_sec / over) * (w - grip) : 0.0f;
    auto* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled({x0, y + 2.0f}, {x1, y + kScrollBarH}, skin32(19, 21, 27, 255), 4.0f);
    dl->AddRectFilled({x0 + at, y + 3.0f}, {x0 + at + grip, y + kScrollBarH - 1.0f}, ImGui::GetColorU32(ImGui::IsItemActive() ? ImGuiCol_ScrollbarGrabActive : ImGui::IsItemHovered() ? ImGuiCol_ScrollbarGrabHovered : ImGuiCol_ScrollbarGrab), 4.0f);
    ImGui::SetCursorScreenPos(back);
}

// ---------------------------------------------------------------- The loop

/// The strip along the top of a ruler: a drag there sets the part that loops, a double-click goes back to the whole song.
/// Draws the loop, and returns true while the mouse belongs to it.
class LoopStrip {
public:
    static constexpr float kHeight = 9.0f;

    template <typename ToX, typename ToSec>
    bool update(melovio::app::Studio& s, bool hovered, float x0, float x1, float y, float ruler_h, const Grid& grid, ToX&& toX, ToSec&& toSec) {
        auto& p = s.project;
        const ImVec2 m = ImGui::GetIO().MousePos;
        const bool over = hovered && m.x >= x0 && m.x <= x1 && m.y >= y && m.y < y + kHeight;
        if (over && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            setLoop(s, 0.0, 0.0);
            dragging_ = false;
        } else if (over && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            dragging_ = true;
            from_ = grid.round(toSec(m.x));
        }
        double a = p.loop_start_sec, b = p.loop_end_sec;
        if (dragging_) {
            const double at = grid.round(toSec(m.x));
            a = std::min(from_, at);
            b = std::max(from_, at);
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                dragging_ = false;
                if (b > a + 0.05) setLoop(s, a, b);
            }
        }
        auto* dl = ImGui::GetWindowDrawList();
        const bool on = s.engine.telemetry().loop_enabled.load(std::memory_order_relaxed);
        if (b <= a && on) {
            const auto& tel = s.engine.telemetry();
            b = static_cast<double>(tel.loop_end_samples.load(std::memory_order_relaxed)) / std::max(1, s.sampleRate());
            a = 0.0;
        }
        if (over) {
            dl->AddRectFilled({x0, y}, {x1, y + kHeight}, skin32(72, 188, 245, 36));
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            if (!dragging_) ImGui::SetItemTooltip("Drag here to choose the part that loops.\nDouble-click to loop the whole song again.");
        }
        const float l = std::max(x0, toX(a)), r = std::min(x1, toX(b));
        if (b > a && r > l) {
            dl->AddRectFilled({l, y}, {r, y + 4.0f}, on || dragging_ ? skin32(72, 188, 245, 220) : skin32(112, 124, 146, 200));
            dl->AddRectFilled({l, y + 4.0f}, {r, y + ruler_h}, on || dragging_ ? skin32(72, 188, 245, 28) : skin32(112, 124, 146, 20));
        }
        return over || dragging_;
    }

    static void setLoop(melovio::app::Studio& s, double from, double to) {
        melovio::state::SongEdit edit(s.project);
        s.project.loop_start_sec = from;
        s.project.loop_end_sec = to;
        edit.commit(s.undo, to > from ? "Set Loop" : "Loop the Whole Song");
        if (to > from) s.engine.setLoopEnabled(true);
    }

private:
    bool dragging_ = false;
    double from_ = 0.0;
};

// ---------------------------------------------------------------- Several notes

/// The chosen notes of a piano roll, and dragging, copying and pasting them. `Note` is a MIDI or a sung note.
template <typename Note>
class NoteHand {
public:
    enum class Drag { None, Move, Resize, Box };
    using Notes = std::vector<Note>;

    bool has(std::uint64_t id) const { return std::find(ids_.begin(), ids_.end(), id) != ids_.end(); }
    /// The note whose settings are shown: the one clicked last.
    std::uint64_t main() const { return ids_.empty() ? 0u : ids_.back(); }
    std::size_t count() const { return ids_.size(); }
    void only(std::uint64_t id) { ids_.clear(); if (id) ids_.push_back(id); }
    void clear() { ids_.clear(); }
    void all(const Notes& notes) { ids_.clear(); for (const auto& n : notes) ids_.push_back(n.id); }
    /// Forgets notes that are gone, such as after undo or on another track.
    void tidy(const Notes& notes) {
        std::erase_if(ids_, [&](std::uint64_t id) { return std::none_of(notes.begin(), notes.end(), [&](const Note& n) { return n.id == id; }); });
    }

    Drag drag() const { return drag_; }
    std::uint64_t grabbed() const { return grabbed_; }
    const Notes& before() const { return before_; }

    void grab(const Notes& notes, const Note& n, bool edge, double sec, int midi, bool add_to_selection) {
        if (add_to_selection && has(n.id)) { std::erase(ids_, n.id); return; }
        if (!has(n.id) && !add_to_selection) ids_.clear();
        std::erase(ids_, n.id);
        ids_.push_back(n.id);
        before_ = notes;
        begin(edge ? Drag::Resize : Drag::Move, n.id, sec, midi);
    }
    /// A new note: how far the mouse goes on is its length.
    void grabNew(Notes before, const Note& n, double sec, int midi) {
        before_ = std::move(before);
        only(n.id);
        begin(Drag::Resize, n.id, sec, midi);
        is_new_ = true;
    }
    void box(double sec, int midi, bool add_to_selection) {
        if (!add_to_selection) ids_.clear();
        kept_ = ids_;
        begin(Drag::Box, 0u, sec, midi);
    }

    /// Follows the mouse; true when the pitch changed.
    bool follow(Notes& notes, double sec, int midi, const Grid& grid, int lo, int hi) {
        if (drag_ == Drag::Box) {
            const double a = std::min(from_sec_, sec), b = std::max(from_sec_, sec);
            const int c = std::min(from_midi_, midi), d = std::max(from_midi_, midi);
            ids_ = kept_;
            for (const auto& n : notes)
                if (!has(n.id) && n.start_sec < b && n.start_sec + n.duration_sec > a && n.midi_note >= c && n.midi_note <= d) ids_.push_back(n.id);
            return false;
        }
        const Note* g = find(is_new_ ? notes : before_, grabbed_);
        if (!g) { drag_ = Drag::None; return false; }
        if (!moved_ && std::fabs(ImGui::GetIO().MousePos.x - from_x_) < 3.0f && midi == from_midi_) return false;
        moved_ = true;
        if (is_new_) {
            for (auto& n : notes)
                if (n.id == grabbed_) n.duration_sec = std::max(grid.unit > 0.0 ? grid.unit : 0.05, grid.round(sec + grid.unit * 0.5) - n.start_sec);
            return false;
        }
        if (drag_ == Drag::Resize) {
            const double end = g->start_sec + g->duration_sec;
            const double by = grid.round(end + sec - from_sec_) - end;
            for (auto& n : notes)
                if (const Note* b = has(n.id) ? find(before_, n.id) : nullptr) n.duration_sec = std::max(0.05, b->duration_sec + by);
            return false;
        }
        double by = grid.round(g->start_sec + sec - from_sec_) - g->start_sec;
        int up = midi - from_midi_;
        for (const auto& b : before_)
            if (has(b.id)) { by = std::max(by, -b.start_sec); up = std::clamp(up, lo - b.midi_note, hi - b.midi_note); }
        for (auto& n : notes)
            if (const Note* b = has(n.id) ? find(before_, n.id) : nullptr) { n.start_sec = b->start_sec + by; n.midi_note = b->midi_note + up; }
        const bool pitch = up != last_up_;
        last_up_ = up;
        return pitch;
    }
    /// The mouse button is up. Returns what to call the change, or nullptr when nothing changed.
    const char* letGo(const Notes& notes) {
        const Drag was = drag_;
        const bool added = is_new_;
        drag_ = Drag::None;
        is_new_ = false;
        if (was == Drag::Box) return nullptr;
        if (!moved_ && !added && ids_.size() > 1u) only(grabbed_);      // a click on one of several chooses it alone
        if (added) return "Draw Note";
        return before_ == notes ? nullptr : was == Drag::Move ? "Move Notes" : "Change Note Length";
    }
    void drawBox(float x0, float x1, float y0, float y1) const {
        auto* dl = ImGui::GetWindowDrawList();
        const ImVec2 a(std::min(x0, x1), std::min(y0, y1)), b(std::max(x0, x1), std::max(y0, y1));
        dl->AddRectFilled(a, b, skin32(72, 188, 245, 36));
        dl->AddRect(a, b, skin32(72, 188, 245, 220));
    }
    double boxSec() const { return from_sec_; }
    int boxMidi() const { return from_midi_; }

    /// What a key does to the notes. Returns the name of the undo step, or nullptr when nothing changed.
    const char* act(Act a, Notes& notes, melovio::state::Project& p, const Grid& grid, double playhead_sec, int lo, int hi) {
        const auto each = [&](auto&& f) { bool any = false; for (auto& n : notes) if (has(n.id)) { f(n); any = true; } return any; };
        const auto transpose = [&](int by) {
            each([&](Note& n) { by = std::clamp(by, lo - n.midi_note, hi - n.midi_note); });
            return by != 0 && each([&](Note& n) { n.midi_note += by; }) ? "Transpose Notes" : nullptr;
        };
        const auto shift = [&](double by) {
            each([&](Note& n) { by = std::max(by, -n.start_sec); });
            return by != 0.0 && each([&](Note& n) { n.start_sec += by; }) ? "Move Notes" : nullptr;
        };
        const double step = grid.unit > 0.0 ? grid.unit : 0.01;
        switch (a) {
            case Act::SelectAll: all(notes); return nullptr;
            case Act::SelectNone: clear(); return nullptr;
            case Act::Copy: case Act::Cut: {
                Notes taken;
                each([&](Note& n) { taken.push_back(n); });
                if (taken.empty()) return nullptr;
                copied_ = std::move(taken);
                return a == Act::Cut ? erase(notes, "Cut Notes") : nullptr;
            }
            case Act::Paste: return put(notes, p, copied_, playhead_sec - grid.floor(first(copied_)));
            case Act::Duplicate: {
                Notes taken;
                double end = 0.0;
                each([&](Note& n) { taken.push_back(n); end = std::max(end, n.start_sec + n.duration_sec); });
                const double from = grid.floor(first(taken)), length = end - from;
                return put(notes, p, taken, std::max(1.0, std::ceil(length / grid.beat - 1e-3)) * grid.beat);
            }
            case Act::Delete: return erase(notes, "Delete Notes");
            case Act::Up: return transpose(1);
            case Act::Down: return transpose(-1);
            case Act::OctaveUp: return transpose(12);
            case Act::OctaveDown: return transpose(-12);
            case Act::Earlier: return shift(-step);
            case Act::Later: return shift(step);
        }
        return nullptr;
    }
    bool canPaste() const { return !copied_.empty(); }

private:
    static const Note* find(const Notes& notes, std::uint64_t id) {
        for (const auto& n : notes) if (n.id == id) return &n;
        return nullptr;
    }
    static double first(const Notes& notes) {
        double s = notes.empty() ? 0.0 : notes.front().start_sec;
        for (const auto& n : notes) s = std::min(s, n.start_sec);
        return s;
    }
    void begin(Drag d, std::uint64_t id, double sec, int midi) {
        drag_ = d;
        grabbed_ = id;
        from_sec_ = sec;
        from_midi_ = midi;
        from_x_ = ImGui::GetIO().MousePos.x;
        moved_ = is_new_ = false;
        last_up_ = 0;
    }
    const char* erase(Notes& notes, const char* what) {
        const bool any = std::erase_if(notes, [&](const Note& n) { return has(n.id); }) > 0u;
        ids_.clear();
        return any ? what : nullptr;
    }
    const char* put(Notes& notes, melovio::state::Project& p, const Notes& from, double shift) {
        if (from.empty()) return nullptr;
        ids_.clear();
        for (auto n : from) {
            n.id = p.allocateId();
            n.start_sec = std::max(0.0, n.start_sec + shift);
            ids_.push_back(n.id);
            notes.push_back(std::move(n));
        }
        return "Paste Notes";
    }

    std::vector<std::uint64_t> ids_, kept_;
    Notes before_, copied_;
    Drag drag_ = Drag::None;
    std::uint64_t grabbed_ = 0u;
    double from_sec_ = 0.0;
    int from_midi_ = 0, last_up_ = 0;
    float from_x_ = 0.0f;
    bool moved_ = false, is_new_ = false;
};

} // namespace melovio::ui

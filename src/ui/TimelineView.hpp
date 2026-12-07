#pragma once

#include "../dsp/PeakCacheWorker.hpp"
#include "../engine/EngineBridge.hpp"
#include "../state/ProjectState.hpp"
#include "../state/UndoStack.hpp"

#include <cstdint>
#include <string>

namespace melovio::ui {

enum class SnapMode {
    Bar = 0,       // 1/1
    Quarter,       // 1/4
    Eighth,        // 1/8
    Sixteenth,     // 1/16
    Off
};

struct TimelineActions {
    bool request_import_audio = false;
    bool request_import_midi = false;
    std::uint64_t open_vocal_track_id = 0;
    std::uint64_t open_midi_track_id = 0;
    std::string dropped_sfx_id;
    double dropped_sfx_sec = 0.0;
};

class TimelineView {
public:
    TimelineView(melovio::state::Project& project,
                 melovio::state::UndoStack& undo_stack,
                 melovio::engine::EngineBridge& engine,
                 melovio::dsp::PeakCacheWorker& peak_worker);

    TimelineActions render();

    /// Imports an audio file onto the selected audio track (or creates one) at the current playhead.
    bool importAudioPath(const std::string& path);

    // ---- Clip keyboard shortcut actions ----
    void splitSelectedClipAtPlayhead();
    void duplicateSelectedClip();
    void deleteSelectedClip();

    const std::string& statusMessage() const noexcept { return status_msg_; }

private:
    enum class DragKind { None = 0, Move, TrimLeft, TrimRight, FadeIn, FadeOut };

    double snapTime(double sec, double bpm, int sig_num, int sig_den) const noexcept;
    double secondsPerBeat(double bpm, int sig_den) const noexcept;

    melovio::state::Project& project_;
    melovio::state::UndoStack& undo_stack_;
    melovio::engine::EngineBridge& engine_;
    melovio::dsp::PeakCacheWorker& peak_worker_;

    double pixels_per_sec_ = 120.0;
    double scroll_sec_ = 0.0;
    float scroll_y_ = 0.0f;
    bool sync_header_scroll_y_ = false;
    float track_height_ = 74.0f;
    SnapMode snap_mode_ = SnapMode::Quarter;

    // Active drag state
    DragKind drag_kind_ = DragKind::None;
    std::uint64_t drag_orig_track_id_ = 0;
    std::uint64_t drag_cur_track_id_ = 0;
    std::uint64_t drag_clip_id_ = 0;
    melovio::state::Clip drag_before_{};
    float drag_start_mouse_x_ = 0.0f;

    // Inline track rename popup state
    std::uint64_t editing_track_id_ = 0;
    char rename_buf_[128] = {};
    float color_buf_[4] = {0.26f, 0.58f, 0.78f, 1.0f};

    std::string status_msg_;
};

} // namespace melovio::ui

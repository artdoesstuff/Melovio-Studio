#pragma once

#include "RollTools.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace melovio::ui {

struct TimelineActions {
    bool request_import_audio = false;
    bool request_import_midi = false;
    std::uint64_t open_vocal_track_id = 0;
    std::uint64_t open_midi_track_id = 0;
    bool open_audio = false;                ///< The selected clip, in the audio editor
    std::string dropped_sfx_id;
    double dropped_sfx_sec = 0.0;
};

class TimelineView {
public:
    explicit TimelineView(melovio::app::Studio& studio);

    TimelineActions render();

    /// Imports an audio file onto the selected audio track (or creates one) at the current playhead.
    bool importAudioPath(const std::string& path);

    // ---- Clip keyboard shortcut actions ----
    void splitAtPlayhead();
    void act(Act a);

    const std::string& statusMessage() const noexcept { return status_msg_; }

private:
    enum class DragKind { None = 0, Move, TrimLeft, TrimRight, FadeIn, FadeOut, Box };

    Grid grid(int step) const;
    /// The clips that commands work on, as ids.
    std::vector<std::uint64_t> chosen() const { return melovio::state::selectedClips(project_); }
    void paste(double at_sec, std::uint64_t track_id = 0u);
    void duplicateTrack(const melovio::state::Track& t);
    void clipMenu(TimelineActions& actions, double sec);
    void showAll(double width_px);

    melovio::app::Studio& studio_;
    melovio::state::Project& project_;
    melovio::state::UndoStack& undo_stack_;
    melovio::engine::EngineBridge& engine_;
    melovio::dsp::PeakCacheWorker& peak_worker_;

    double pixels_per_sec_ = 120.0;
    double scroll_sec_ = 0.0;
    std::uint64_t seen_selected_ = 0;
    std::size_t seen_tracks_ = 0;
    float scroll_y_ = 0.0f;
    bool sync_header_scroll_y_ = false;
    float track_height_ = 74.0f;
    int snap_ = 1;
    LoopStrip loop_;
    melovio::state::ClipCargo copied_;

    // Active drag state
    DragKind drag_kind_ = DragKind::None;
    std::optional<melovio::state::SongEdit> drag_edit_;     ///< From before the drag
    melovio::state::ClipCargo drag_cargo_;
    std::uint64_t drag_clip_id_ = 0;
    melovio::state::Clip drag_before_{};
    ImVec2 drag_from_{};
    double drag_from_sec_ = 0.0;
    double drag_shift_ = 0.0;
    int drag_lanes_ = 0;
    int drag_from_lane_ = 0;
    bool drag_moved_ = false;
    std::vector<std::uint64_t> box_kept_;
    std::uint64_t menu_track_id_ = 0;
    double menu_sec_ = 0.0;

    std::uint64_t row_drag_ = 0;            ///< The track whose row is being dragged
    float row_drag_y_ = 0.0f;

    // Inline track rename popup state
    std::uint64_t editing_track_id_ = 0;
    char rename_buf_[128] = {};
    float color_buf_[4] = {0.26f, 0.58f, 0.78f, 1.0f};

    std::string status_msg_;
};

} // namespace melovio::ui

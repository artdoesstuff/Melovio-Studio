#pragma once

#include "../engine/EngineBridge.hpp"
#include "../engine/MidiRenderWorker.hpp"
#include "../state/ProjectState.hpp"
#include "../state/UndoStack.hpp"

#include <cstdint>
#include <string>

namespace melovio::ui {

struct MidiEditorActions {
    bool request_import_midi = false;
    bool request_export_midi = false;
    std::string dropped_sfx_id;
    double dropped_sfx_sec = 0.0;
};

class MidiEditorView {
public:
    MidiEditorView(melovio::state::Project& project,
                   melovio::state::UndoStack& undo_stack,
                   melovio::engine::EngineBridge& engine,
                   melovio::engine::MidiRenderWorker& midi_worker);

    MidiEditorActions render();
    void deleteSelectedNote();
    void setActiveTrack(std::uint64_t track_id) noexcept { active_track_id_ = track_id; }

private:
    melovio::state::Track* resolveActiveMidiTrack();

    melovio::state::Project& project_;
    melovio::state::UndoStack& undo_stack_;
    melovio::engine::EngineBridge& engine_;
    melovio::engine::MidiRenderWorker& midi_worker_;

    std::uint64_t active_track_id_ = 0;
    std::uint64_t selected_note_id_ = 0;
    int snap_idx_ = 1; // 0=1/4, 1=1/8, 2=1/16, 3=Off
    double pixels_per_sec_ = 180.0;
    double scroll_sec_ = 0.0;
    float row_height_ = 18.0f;
    int top_midi_ = 84;
    int bottom_midi_ = 36;

    enum class Drag { None = 0, Move, Resize };
    Drag drag_ = Drag::None;
    melovio::state::MidiTrackData drag_before_{};
    std::uint64_t drag_note_id_ = 0;
    double drag_start_sec_ = 0.0;
    double drag_orig_start_ = 0.0;
    double drag_orig_dur_ = 0.5;
    int drag_orig_midi_ = 60;
    float drag_start_y_ = 0.0f;
};

} // namespace melovio::ui

#pragma once

#include "../engine/EngineBridge.hpp"
#include "../engine/VocalRenderWorker.hpp"
#include "../state/ProjectState.hpp"
#include "../state/UndoStack.hpp"

#include <cstdint>
#include <string>

namespace melovio::ui {

struct VocalEditorActions {
    bool request_load_voicebank = false;
    bool request_import_vocal_midi = false;
    bool request_import_lyrics_file = false;
};

class VocalEditorView {
public:
    VocalEditorView(melovio::state::Project& project,
                    melovio::state::UndoStack& undo_stack,
                    melovio::engine::EngineBridge& engine,
                    melovio::engine::VocalRenderWorker& vocal_worker);

    VocalEditorActions render();

    /// Assigns an external .wvb, .mvc, or .wvc voicebank path to the currently active VocalSynth track.
    void assignExternalVoicebank(const std::string& path);

    /// Loads a .txt / .lrc lyric file into the Bulk Lyric Assigner modal.
    void loadLyricsFromFile(const std::string& path);

    void deleteSelectedNote();
    void setActiveTrack(std::uint64_t id) noexcept { active_track_id_ = id; }
    std::uint64_t activeVocalTrackId() const noexcept { return active_track_id_; }

private:
    melovio::state::Track* resolveActiveVocalTrack();
    void renderPianoRollPanel(melovio::state::Track& track, VocalEditorActions& actions);
    void renderBulkLyricModal(melovio::state::Track& track, VocalEditorActions& actions);
    void renderExpressionLanesPanel(melovio::state::Track& track);
    void renderInspectorPanel(melovio::state::Track& track, VocalEditorActions& actions);

    melovio::state::Project& project_;
    melovio::state::UndoStack& undo_stack_;
    melovio::engine::EngineBridge& engine_;
    melovio::engine::VocalRenderWorker& vocal_worker_;

    std::uint64_t active_track_id_ = 0;
    std::uint64_t selected_note_id_ = 0;

    enum class Tool { SelectDraw = 0, PitchPencil, PitchEraser };
    Tool tool_ = Tool::SelectDraw;
    int snap_idx_ = 1; // 0=1/4, 1=1/8, 2=1/16, 3=Off
    int active_expr_channel_ = 0; // 0..12 (Yune V3 Ch)

    double pixels_per_sec_ = 180.0;
    double scroll_sec_ = 0.0;
    float row_height_ = 18.0f;
    int top_midi_ = 84;    // C6
    int bottom_midi_ = 48; // C3

    // Inline lyric edit buffer
    char lyric_buf_[128] = {};
    std::uint64_t lyric_edit_note_id_ = 0;
    bool open_inline_lyric_popup_ = false;

    // Bulk lyric assigner modal state
    char bulk_lyrics_buf_[16384] = {};
    int bulk_split_mode_ = 0; // 0=Kana/Mora, 1=Words
    bool bulk_from_selected_ = false;
    bool open_bulk_lyric_modal_ = false;
    std::string bulk_lyric_source_label_;

    // Drag state for notes
    enum class NoteDrag { None = 0, Move, Resize };
    NoteDrag note_drag_ = NoteDrag::None;
    melovio::state::VocalTrackData drag_before_{};
    std::uint64_t drag_note_id_ = 0;
    double drag_start_sec_ = 0.0;
    double drag_orig_note_start_ = 0.0;
    double drag_orig_note_dur_ = 0.5;
    int drag_orig_midi_ = 69;
    float drag_start_mouse_y_ = 0.0f;

    // Voicebank EULA modal state
    bool open_eula_modal_ = false;
    std::string cached_eula_text_;
};

} // namespace melovio::ui

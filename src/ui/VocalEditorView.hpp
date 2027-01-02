#pragma once

#include "RollTools.hpp"
#include "../engine/VocalRenderWorker.hpp"

#include <imgui.h>

#include <array>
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
    VocalEditorView(melovio::app::Studio& studio, melovio::engine::VocalRenderWorker& vocal_worker);

    /// Without `settings`, the settings of the track and its lanes stay away, and leave their room to what is in front.
    VocalEditorActions render(bool settings = true);

    /// Assigns an external .wvb, .mvc, or .wvc voicebank path to the currently active VocalSynth track.
    void assignExternalVoicebank(const std::string& path);

    /// Loads a .txt / .lrc lyric file into the Bulk Lyric Assigner modal.
    void loadLyricsFromFile(const std::string& path);

    void act(Act a);
    /// Shows this track, with its notes in view.
    void setActiveTrack(std::uint64_t id) noexcept { active_track_id_ = id; fit_ = true; }
    std::uint64_t activeVocalTrackId() const noexcept { return active_track_id_; }

private:
    using VocalData = melovio::state::VocalTrackData;
    melovio::state::Track* resolveActiveVocalTrack();
    /// The notes were changed in place: one undo step.
    void notesChanged(melovio::state::Track& t, std::vector<melovio::state::VocalNoteData> before, const char* what);
    void hear(const melovio::state::Track& t, melovio::state::VocalNoteData n);
    void renderPianoRollPanel(melovio::state::Track& track, VocalEditorActions& actions);
    void renderBulkLyricModal(melovio::state::Track& track, VocalEditorActions& actions);
    void renderExpressionLanesPanel(melovio::state::Track& track);
    void renderInspectorPanel(melovio::state::Track& track, VocalEditorActions& actions);
    void voiceChoice(melovio::state::Track& t, VocalEditorActions& actions);
    void personaSettings(melovio::state::Track& t);
    void voiceControls(melovio::state::Track& t);
    void retuneSettings(melovio::state::Track& t);
    void soundSettings(melovio::state::Track& t);
    void ensembleSettings(melovio::state::Track& t);
    void noteSettings(melovio::state::Track& t);
    void styleFields(melovio::state::Track& t, std::vector<std::pair<std::string, float>>& fields, const char* id);
    std::vector<std::string> personas(const VocalData& v) const;
    struct Nothing { template <typename T> void operator()(const T&) const {} };
    /// A control for one value of the track: live while it is held, one undo step when it is let go. `also` takes the value elsewhere.
    template <typename T, typename Draw, typename Also = Nothing>
    void knob(melovio::state::Track& t, const char* what, T& value, Draw&& draw, Also&& also = {});
    void slider(melovio::state::Track& t, const char* label, float& value, float lo = 0.0f, float hi = 1.0f, const char* format = "%.2f");
    void check(melovio::state::Track& t, const char* label, bool VocalData::*field);

    void startDrawing(const melovio::state::Track& t);
    void finishDrawing(melovio::state::Track& t, const char* what);

    bool drawing_ = false;
    VocalData held_;                   ///< the track before the control that is being held
    melovio::app::Studio& studio_;
    melovio::state::Project& project_;
    melovio::state::UndoStack& undo_stack_;
    melovio::engine::EngineBridge& engine_;
    melovio::engine::VocalRenderWorker& vocal_worker_;

    std::uint64_t active_track_id_ = 0, seen_selected_ = 0;
    NoteHand<melovio::state::VocalNoteData> hand_;
    LoopStrip loop_;
    bool fit_ = false;
    std::array<double, 3> fitted_{};          // zoom, time and pitch after the last fit
    ImVec2 fitted_size_{};
    int key_down_ = -1;

    enum class Tool { SelectDraw = 0, PitchPencil, PitchEraser };
    Tool tool_ = Tool::SelectDraw;
    int snap_ = 2;
    int active_expr_channel_ = 0; // index into kExprLaneNames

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
    bool bulk_add_notes_ = true;
    bool open_bulk_lyric_modal_ = false;
    std::string bulk_lyric_source_label_;

    // Voicebank EULA modal state
    bool open_eula_modal_ = false;
    std::string cached_eula_text_;
};

} // namespace melovio::ui

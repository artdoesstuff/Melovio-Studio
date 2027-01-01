#pragma once

#include "../app/Studio.hpp"
#include "../engine/InstrumentFactory.hpp"
#include "../engine/MidiRenderWorker.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace melovio::ui {

struct MidiEditorActions {
    bool request_import_midi = false;
    bool request_export_midi = false;
    std::string dropped_sfx_id;
    double dropped_sfx_sec = 0.0;
};

/// The Notes tab: the piano roll, and next to it the sound of the track and the settings of the chosen note.
class MidiEditorView {
public:
    MidiEditorView(melovio::app::Studio& studio, melovio::engine::MidiRenderWorker& midi_worker);

    MidiEditorActions render();
    void renderInspector();
    void deleteSelectedNote();
    void setActiveTrack(std::uint64_t track_id) noexcept { active_track_id_ = track_id; }

private:
    using MidiData = melovio::state::MidiTrackData;
    melovio::state::Track* resolveActiveMidiTrack();
    void soundSettings(melovio::state::Track& t);
    void samplerSettings(melovio::state::Track& t);
    void genreSettings(melovio::state::Track& t);
    void noteSettings(melovio::state::Track& t);
    /// A control for one value of the track: live while it is held, one undo step when it is let go.
    template <typename T, typename Draw>
    void knob(melovio::state::Track& t, const char* what, T& value, Draw&& draw);

    melovio::app::Studio& studio_;
    melovio::state::Project& project_;
    melovio::state::UndoStack& undo_stack_;
    melovio::engine::EngineBridge& engine_;
    melovio::engine::MidiRenderWorker& midi_worker_;

    MidiData held_;                                              ///< the track before the control that is being held
    std::string sf2_listed_;
    std::vector<melovio::engine::SoundFontPreset> sf2_presets_;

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

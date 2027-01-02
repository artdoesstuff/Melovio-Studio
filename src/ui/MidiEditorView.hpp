#pragma once

#include "RollTools.hpp"
#include "../engine/InstrumentFactory.hpp"
#include "../engine/MidiRenderWorker.hpp"

#include <imgui.h>

#include <array>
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
    void act(Act a);
    /// Shows this track, with its notes in view.
    void setActiveTrack(std::uint64_t track_id) noexcept { active_track_id_ = track_id; fit_ = true; }

private:
    using MidiData = melovio::state::MidiTrackData;
    melovio::state::Track* resolveActiveMidiTrack();
    /// The notes were changed in place: one undo step.
    void notesChanged(melovio::state::Track& t, std::vector<melovio::state::MidiNoteData> before, const char* what);
    void hear(const melovio::state::Track& t, melovio::state::MidiNoteData n);
    void soundSettings(melovio::state::Track& t);
    void samplerSettings(melovio::state::Track& t);
    void genreSettings(melovio::state::Track& t);
    void noteSettings(melovio::state::Track& t);
    struct Nothing { template <typename T> void operator()(const T&) const {} };
    /// A control for one value of the track: live while it is held, one undo step when it is let go. `also` takes the value elsewhere.
    template <typename T, typename Draw, typename Also = Nothing>
    void knob(melovio::state::Track& t, const char* what, T& value, Draw&& draw, Also&& also = {});

    melovio::app::Studio& studio_;
    melovio::state::Project& project_;
    melovio::state::UndoStack& undo_stack_;
    melovio::engine::EngineBridge& engine_;
    melovio::engine::MidiRenderWorker& midi_worker_;

    MidiData held_;                                              ///< the track before the control that is being held
    std::string sf2_listed_;
    std::vector<melovio::engine::SoundFontPreset> sf2_presets_;

    std::uint64_t active_track_id_ = 0, seen_selected_ = 0;
    NoteHand<melovio::state::MidiNoteData> hand_;
    LoopStrip loop_;
    bool fit_ = false;
    std::array<double, 3> fitted_{};          // zoom, time and pitch after the last fit
    ImVec2 fitted_size_{};
    int key_down_ = -1;
    int snap_ = 2;
    double pixels_per_sec_ = 180.0;
    double scroll_sec_ = 0.0;
    float row_height_ = 18.0f;
    int top_midi_ = 84;
    int bottom_midi_ = 36;
};

} // namespace melovio::ui

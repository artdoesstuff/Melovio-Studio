#pragma once

#include "../dsp/PeakCacheWorker.hpp"
#include "../engine/EngineBridge.hpp"
#include "../state/ProjectState.hpp"
#include "../state/UndoStack.hpp"

#include <wauvio/sf2.hpp>

#include <memory>
#include <string>
#include <unordered_map>

namespace melovio::ui {

struct SoundDesignActions {
    bool request_load_sf2 = false;
    std::uint64_t created_midi_track_id = 0;
};

class SoundDesignViews {
public:
    SoundDesignViews(melovio::state::Project& project,
                     melovio::state::UndoStack& undo_stack,
                     melovio::engine::EngineBridge& engine,
                     melovio::dsp::PeakCacheWorker& peak_worker);

    void renderSfxDesigner();
    void renderComposerStudio();
    SoundDesignActions renderInstrumentBrowser();

    bool loadSoundFont(const std::string& path);

    /// Renders an SFX preset by ID and places it onto an Audio/SFX track at start_sec.
    bool dropSfxToTimeline(const std::string& sfx_id, double start_sec);

private:
    void bounceStereoToTimeline(const std::string& name,
                                std::vector<float> left,
                                std::vector<float> right,
                                std::uint32_t sr,
                                double start_sec = -1.0);

    melovio::state::Project& project_;
    melovio::state::UndoStack& undo_stack_;
    melovio::engine::EngineBridge& engine_;
    melovio::dsp::PeakCacheWorker& peak_worker_;

    // SFX Designer state
    int sfx_cat_idx_ = 0;
    char sfx_search_[64] = {};
    std::string selected_sfx_id_;
    std::unordered_map<std::string, float> sfx_param_vals_;
    int sfx_seed_ = 1;
    std::string sfx_status_;

    // Sidebar SFX Browser state
    int sb_sfx_cat_idx_ = 0;
    char sb_sfx_search_[64] = {};

    // Procedural Composer state
    int comp_root_ = 0;
    int comp_scale_ = 0;
    int comp_mood_ = 0;
    int comp_bars_ = 8;
    int comp_genre_idx_ = 0;
    std::string comp_status_;

    // Instrument & SF2 Browser state
    char inst_search_[64] = {};
    int inst_family_idx_ = 0;
    std::shared_ptr<wauvio::sf2::SoundFont> loaded_sf2_;
    std::string sf2_path_;
    std::string inst_status_;
};

} // namespace melovio::ui

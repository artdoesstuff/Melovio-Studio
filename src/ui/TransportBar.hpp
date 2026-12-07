#pragma once

#include "../engine/EngineBridge.hpp"
#include "../state/ProjectState.hpp"

namespace melovio::ui {

class TransportBar {
public:
    TransportBar(melovio::state::Project& project, melovio::engine::EngineBridge& engine);

    void render(bool& open_audio_settings);

private:
    melovio::state::Project& project_;
    melovio::engine::EngineBridge& engine_;
    float bpm_ = 120.0f;
    int time_sig_num_ = 4;
    int time_sig_den_idx_ = 1;
    bool loop_enabled_ = false;
    bool metronome_enabled_ = true;
    float metronome_gain_ = 0.7f;
    bool test_tone_enabled_ = false;
    float test_tone_freq_ = 440.0f;
    float master_gain_ = 0.85f;
};

} // namespace melovio::ui

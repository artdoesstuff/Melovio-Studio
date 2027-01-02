#pragma once

#include "../app/Studio.hpp"

namespace melovio::ui {

class TransportBar {
public:
    explicit TransportBar(melovio::app::Studio& studio);

    /// A bar at the top edge of the window. True when the audio settings are asked for.
    bool render();
    void toggleMetronome();
    void setMetronome(bool on, float gain);
    bool metronome() const noexcept { return metronome_enabled_; }
    float metronomeGain() const noexcept { return metronome_gain_; }

private:
    melovio::app::Studio& studio_;
    melovio::state::Project& project_;
    melovio::engine::EngineBridge& engine_;
    bool loop_enabled_ = false;
    float bpm_ = 120.0f;
    int beats_ = 4;
    bool bpm_held_ = false, beats_held_ = false;
    bool metronome_enabled_ = true;
    float metronome_gain_ = 0.7f;
};

} // namespace melovio::ui

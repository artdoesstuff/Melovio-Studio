#pragma once

#include "../app/Studio.hpp"

namespace melovio::ui {

class TransportBar {
public:
    explicit TransportBar(melovio::app::Studio& studio);

    /// A bar at the top edge of the window. True when the audio settings are asked for.
    bool render();

private:
    melovio::app::Studio& studio_;
    melovio::state::Project& project_;
    melovio::engine::EngineBridge& engine_;
    bool loop_enabled_ = false;
    bool metronome_enabled_ = true;
    float metronome_gain_ = 0.7f;
    bool test_tone_enabled_ = false;
};

} // namespace melovio::ui

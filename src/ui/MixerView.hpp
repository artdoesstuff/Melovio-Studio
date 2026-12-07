#pragma once

#include "../engine/EngineBridge.hpp"
#include "../state/ProjectState.hpp"

#include <cstdint>

namespace melovio::ui {

class MixerView {
public:
    MixerView(melovio::state::Project& project,
              melovio::engine::EngineBridge& engine);

    void renderMixer();
    void renderFxRack();

private:
    bool drawPanKnob(const char* id, float* pan_val);

    melovio::state::Project& project_;
    melovio::engine::EngineBridge& engine_;
    bool inspecting_master_ = false;
    int add_fx_idx_ = 1; // Default EQ
};

} // namespace melovio::ui

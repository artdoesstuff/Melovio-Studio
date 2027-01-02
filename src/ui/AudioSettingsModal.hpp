#pragma once

#include "../engine/AudioDeviceSDL3.hpp"
#include "../engine/EngineBridge.hpp"

namespace melovio::ui {

class AudioSettingsModal {
public:
    AudioSettingsModal(melovio::engine::AudioDeviceSDL3& audio, melovio::engine::EngineBridge& engine);

    void open();
    void render();

private:
    melovio::engine::AudioDeviceSDL3& audio_;
    melovio::engine::EngineBridge& engine_;
    bool test_tone_ = false;
    bool should_open_ = false;
    int selected_output_idx_ = 0;
    int selected_input_idx_ = 0;
    int sample_rate_idx_ = 1; // 48000
    int buffer_size_idx_ = 3; // 512
};

} // namespace melovio::ui

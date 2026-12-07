#pragma once

#include "../engine/AudioDeviceSDL3.hpp"

namespace melovio::ui {

class AudioSettingsModal {
public:
    explicit AudioSettingsModal(melovio::engine::AudioDeviceSDL3& audio);

    void open();
    void render();

private:
    melovio::engine::AudioDeviceSDL3& audio_;
    bool should_open_ = false;
    int selected_output_idx_ = 0;
    int selected_input_idx_ = 0;
    int sample_rate_idx_ = 1; // 48000
    int buffer_size_idx_ = 3; // 512
};

} // namespace melovio::ui

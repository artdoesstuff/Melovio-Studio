#pragma once

#include "EngineBridge.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace melovio::engine {

struct AudioDeviceInfo {
    SDL_AudioDeviceID id = 0;
    std::string name;
    int native_sample_rate = 48000;
    int native_channels = 2;
    int native_buffer_frames = 512;
};

struct AudioConfig {
    SDL_AudioDeviceID output_device_id = SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
    SDL_AudioDeviceID input_device_id = SDL_AUDIO_DEVICE_DEFAULT_RECORDING;
    int sample_rate = 48000;
    int buffer_frames = 512;
};

/// Real-time SDL3 audio stream host driving EngineBridge::renderBlock().
class AudioDeviceSDL3 {
public:
    explicit AudioDeviceSDL3(EngineBridge& engine);
    ~AudioDeviceSDL3();

    AudioDeviceSDL3(const AudioDeviceSDL3&) = delete;
    AudioDeviceSDL3& operator=(const AudioDeviceSDL3&) = delete;

    void refreshDeviceLists();
    const std::vector<AudioDeviceInfo>& outputDevices() const noexcept { return outputs_; }
    const std::vector<AudioDeviceInfo>& inputDevices() const noexcept { return inputs_; }

    bool open(const AudioConfig& cfg);
    void close();

    bool isOpen() const noexcept { return playback_stream_ != nullptr; }
    const AudioConfig& activeConfig() const noexcept { return active_config_; }
    const std::string& lastError() const noexcept { return last_error_; }

private:
    static void SDLCALL audioCallback(void* userdata,
                                      SDL_AudioStream* stream,
                                      int additional_amount,
                                      int total_amount);

    static constexpr std::size_t kScratchFrames = 2048u;

    EngineBridge& engine_;
    SDL_AudioStream* playback_stream_ = nullptr;
    AudioConfig active_config_{};
    std::vector<AudioDeviceInfo> outputs_;
    std::vector<AudioDeviceInfo> inputs_;
    std::string last_error_;
    std::array<float, kScratchFrames * 2u> scratch_buf_{};
};

} // namespace melovio::engine

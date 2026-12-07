#include "AudioDeviceSDL3.hpp"

#include <algorithm>
#include <cstdio>

namespace melovio::engine {

AudioDeviceSDL3::AudioDeviceSDL3(EngineBridge& engine)
    : engine_(engine) {
    refreshDeviceLists();
}

AudioDeviceSDL3::~AudioDeviceSDL3() {
    close();
}

void AudioDeviceSDL3::refreshDeviceLists() {
    outputs_.clear();
    inputs_.clear();

    // Always include system default entries at index 0
    outputs_.push_back(AudioDeviceInfo{
        SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, "System Default Output", 48000, 2, 512
    });
    inputs_.push_back(AudioDeviceInfo{
        SDL_AUDIO_DEVICE_DEFAULT_RECORDING, "System Default Input", 48000, 2, 512
    });

    int count = 0;
    if (SDL_AudioDeviceID* devs = SDL_GetAudioPlaybackDevices(&count)) {
        for (int i = 0; i < count; ++i) {
            AudioDeviceInfo info;
            info.id = devs[i];
            const char* nm = SDL_GetAudioDeviceName(devs[i]);
            info.name = nm ? nm : ("Output Device " + std::to_string(i + 1));
            SDL_AudioSpec spec{};
            int frames = 512;
            if (SDL_GetAudioDeviceFormat(devs[i], &spec, &frames)) {
                if (spec.freq > 0) info.native_sample_rate = spec.freq;
                if (spec.channels > 0) info.native_channels = spec.channels;
                if (frames > 0) info.native_buffer_frames = frames;
            }
            outputs_.push_back(std::move(info));
        }
        SDL_free(devs);
    }

    count = 0;
    if (SDL_AudioDeviceID* devs = SDL_GetAudioRecordingDevices(&count)) {
        for (int i = 0; i < count; ++i) {
            AudioDeviceInfo info;
            info.id = devs[i];
            const char* nm = SDL_GetAudioDeviceName(devs[i]);
            info.name = nm ? nm : ("Input Device " + std::to_string(i + 1));
            SDL_AudioSpec spec{};
            int frames = 512;
            if (SDL_GetAudioDeviceFormat(devs[i], &spec, &frames)) {
                if (spec.freq > 0) info.native_sample_rate = spec.freq;
                if (spec.channels > 0) info.native_channels = spec.channels;
                if (frames > 0) info.native_buffer_frames = frames;
            }
            inputs_.push_back(std::move(info));
        }
        SDL_free(devs);
    }
}

bool AudioDeviceSDL3::open(const AudioConfig& cfg) {
    close();
    last_error_.clear();

    const int safe_sr = std::clamp(cfg.sample_rate, 22050, 192000);
    const int safe_frames = std::clamp(cfg.buffer_frames, 64, 4096);

    char frames_str[32];
    std::snprintf(frames_str, sizeof(frames_str), "%d", safe_frames);
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, frames_str);

    SDL_AudioSpec spec{};
    spec.format = SDL_AUDIO_F32;
    spec.channels = 2;
    spec.freq = safe_sr;

    engine_.prepare(static_cast<std::uint32_t>(safe_sr));

    playback_stream_ = SDL_OpenAudioDeviceStream(
        cfg.output_device_id, &spec, &AudioDeviceSDL3::audioCallback, this);

    if (!playback_stream_) {
        last_error_ = SDL_GetError();
        return false;
    }

    if (!SDL_ResumeAudioStreamDevice(playback_stream_)) {
        last_error_ = SDL_GetError();
        SDL_DestroyAudioStream(playback_stream_);
        playback_stream_ = nullptr;
        return false;
    }

    active_config_ = cfg;
    active_config_.sample_rate = safe_sr;
    active_config_.buffer_frames = safe_frames;
    return true;
}

void AudioDeviceSDL3::close() {
    if (playback_stream_) {
        SDL_DestroyAudioStream(playback_stream_);
        playback_stream_ = nullptr;
    }
}

void SDLCALL AudioDeviceSDL3::audioCallback(void* userdata,
                                            SDL_AudioStream* stream,
                                            int additional_amount,
                                            int /*total_amount*/) {
    auto* self = static_cast<AudioDeviceSDL3*>(userdata);
    if (!self || !stream || additional_amount <= 0) return;

    static_assert(kScratchFrames <= EngineBridge::kMaxBlockFrames,
                  "AudioDeviceSDL3::kScratchFrames must not exceed EngineBridge::kMaxBlockFrames");
    constexpr int kBytesPerFrame = static_cast<int>(sizeof(float) * 2u);
    int bytes_remaining = additional_amount;

    while (bytes_remaining > 0) {
        const int frames_needed = (bytes_remaining + kBytesPerFrame - 1) / kBytesPerFrame;
        const std::size_t chunk_frames =
            std::min<std::size_t>(static_cast<std::size_t>(frames_needed), kScratchFrames);

        self->engine_.renderBlock(self->scratch_buf_.data(), chunk_frames);

        const int chunk_bytes = static_cast<int>(chunk_frames) * kBytesPerFrame;
        if (!SDL_PutAudioStreamData(stream, self->scratch_buf_.data(), chunk_bytes)) {
            break;
        }
        bytes_remaining -= chunk_bytes;
    }
}

} // namespace melovio::engine

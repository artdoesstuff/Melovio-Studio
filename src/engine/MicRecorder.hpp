#pragma once

#include <SDL3/SDL.h>

#include <cmath>
#include <string>
#include <vector>

namespace melovio::engine {

/// Records one voice from a microphone. Call poll() once per frame while it runs.
class MicRecorder {
public:
    static constexpr int kSampleRate = 48000;

    ~MicRecorder() { close(); }

    bool start(SDL_AudioDeviceID device, std::string* err) {
        close();
        take_.clear();
        const SDL_AudioSpec spec{SDL_AUDIO_F32, 1, kSampleRate};
        stream_ = SDL_OpenAudioDeviceStream(device, &spec, nullptr, nullptr);
        if (stream_ && SDL_ResumeAudioStreamDevice(stream_)) return true;
        if (err) *err = SDL_GetError();
        close();
        return false;
    }

    void poll() {
        if (!stream_) return;
        float block[2048];
        for (int got; (got = SDL_GetAudioStreamData(stream_, block, sizeof(block))) > 0;) {
            const auto n = static_cast<std::size_t>(got) / sizeof(float);
            float peak = 0.0f;
            for (std::size_t i = 0u; i < n; ++i) peak = std::fmax(peak, std::fabs(block[i]));
            level_ = std::fmax(peak, level_ * 0.8f);
            take_.insert(take_.end(), block, block + n);
        }
    }

    std::vector<float> stop() {
        poll();
        close();
        return std::move(take_);
    }

    bool recording() const noexcept { return stream_ != nullptr; }
    double seconds() const noexcept { return static_cast<double>(take_.size()) / kSampleRate; }
    float level() const noexcept { return level_; }

private:
    void close() {
        if (stream_) SDL_DestroyAudioStream(stream_);
        stream_ = nullptr;
        level_ = 0.0f;
    }
    SDL_AudioStream* stream_ = nullptr;
    std::vector<float> take_;
    float level_ = 0.0f;
};

} // namespace melovio::engine

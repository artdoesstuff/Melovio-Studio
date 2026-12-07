#pragma once

#include <wauvio.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace melovio::engine {

/// Strict real-time metronome click + test sine generator routed through Wauvio-CPP's core oscillators.
class MetronomeAndTone {
public:
    void prepare(std::uint32_t sample_rate) noexcept {
        sample_rate_ = (sample_rate > 0u) ? static_cast<double>(sample_rate) : 48000.0;
        reset();
    }

    void reset() noexcept {
        click_samples_left_ = 0u;
        click_phase_ = 0.0;
        click_env_ = 0.0f;
        tone_phase_ = 0.0;
    }

    void setMetronomeEnabled(bool enabled) noexcept { metronome_enabled_ = enabled; }
    void setMetronomeGain(float gain) noexcept { metronome_gain_ = std::clamp(gain, 0.0f, 1.5f); }
    void setTestToneEnabled(bool enabled) noexcept { test_tone_enabled_ = enabled; }
    void setTestToneFreq(double hz) noexcept { test_tone_freq_ = std::clamp(hz, 40.0, 12000.0); }

    void triggerClick(bool accent) noexcept {
        if (!metronome_enabled_) return;
        click_freq_ = accent ? 1320.0 : 880.0;
        click_samples_left_ = static_cast<std::uint32_t>(sample_rate_ * 0.032); // 32 ms crisp click
        click_phase_ = 0.0;
        click_env_ = accent ? 0.95f : 0.65f;
        click_decay_ = std::exp(-1.0f / static_cast<float>(sample_rate_ * 0.0065));
    }

    float tickSample() noexcept {
        float out = 0.0f;

        if (click_samples_left_ > 0u) {
            const float s = wauvio::osc::wave::sine(click_phase_);
            out += s * click_env_ * metronome_gain_;
            click_phase_ += wauvio::TWO_PI * click_freq_ / sample_rate_;
            if (click_phase_ >= wauvio::TWO_PI) click_phase_ -= wauvio::TWO_PI;
            click_env_ *= click_decay_;
            --click_samples_left_;
        }

        if (test_tone_enabled_) {
            const float s = wauvio::osc::wave::sine(tone_phase_);
            out += s * 0.25f;
            tone_phase_ += wauvio::TWO_PI * test_tone_freq_ / sample_rate_;
            if (tone_phase_ >= wauvio::TWO_PI) tone_phase_ -= wauvio::TWO_PI;
        }

        return out;
    }

private:
    double sample_rate_ = 48000.0;
    bool metronome_enabled_ = true;
    float metronome_gain_ = 0.7f;
    bool test_tone_enabled_ = false;
    double test_tone_freq_ = 440.0;

    std::uint32_t click_samples_left_ = 0u;
    double click_freq_ = 880.0;
    double click_phase_ = 0.0;
    float click_env_ = 0.0f;
    float click_decay_ = 0.995f;
    double tone_phase_ = 0.0;
};

} // namespace melovio::engine

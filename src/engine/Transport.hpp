#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace melovio::engine {

struct MusicalPosition {
    std::int32_t bar = 1;    ///< 1-based bar number
    std::int32_t beat = 1;   ///< 1-based beat within bar
    std::int32_t tick = 0;   ///< 0..(PPQ-1) ticks within beat
    double total_beats = 0.0;
    double seconds = 0.0;
};

/// Sample-accurate musical transport state owned exclusively by the audio thread.
class Transport {
public:
    static constexpr std::int32_t kPpq = 480;

    Transport() noexcept { recomputeSamplesPerBeat(); }

    void setSampleRate(std::uint32_t sr) noexcept {
        sample_rate_ = (sr > 0u) ? sr : 48000u;
        recomputeSamplesPerBeat();
    }

    std::uint32_t sampleRate() const noexcept { return sample_rate_; }

    void setBpm(double bpm) noexcept {
        if (!std::isfinite(bpm)) return;
        bpm_ = std::clamp(bpm, 20.0, 999.0);
        recomputeSamplesPerBeat();
    }

    double bpm() const noexcept { return bpm_; }

    void setTimeSignature(std::int32_t num, std::int32_t den) noexcept {
        time_sig_num_ = std::clamp(num, 1, 32);
        time_sig_den_ = (den == 2 || den == 4 || den == 8 || den == 16) ? den : 4;
        recomputeSamplesPerBeat();
    }

    std::int32_t timeSigNum() const noexcept { return time_sig_num_; }
    std::int32_t timeSigDen() const noexcept { return time_sig_den_; }

    void setPlaying(bool playing) noexcept { playing_ = playing; }
    bool isPlaying() const noexcept { return playing_; }

    void setLoopEnabled(bool enabled) noexcept { loop_enabled_ = enabled; }
    bool isLoopEnabled() const noexcept { return loop_enabled_; }

    void setLoopRange(std::uint64_t start_samples, std::uint64_t end_samples) noexcept {
        if (end_samples > start_samples) {
            loop_start_ = start_samples;
            loop_end_ = end_samples;
        }
    }

    std::uint64_t loopStart() const noexcept { return loop_start_; }
    std::uint64_t loopEnd() const noexcept { return loop_end_; }

    void seekSamples(std::uint64_t sample) noexcept {
        playhead_ = sample;
        last_beat_index_ = -1;
    }

    std::uint64_t playheadSamples() const noexcept { return playhead_; }

    /// Cached samples per beat (quarter note adjusted by denominator: beat = 4 / den quarter notes).
    double samplesPerBeat() const noexcept { return samples_per_beat_; }

    /// Advance transport by 1 sample. Returns true if a beat boundary was crossed,
    /// setting `is_bar_downbeat` when the beat is beat 1 of a bar.
    bool advanceOneSample(bool& is_bar_downbeat) noexcept {
        is_bar_downbeat = false;
        if (!playing_) return false;

        const double spb = samples_per_beat_;
        const std::int64_t cur_beat =
            (spb > 0.0) ? static_cast<std::int64_t>(std::floor(static_cast<double>(playhead_) / spb)) : 0;

        bool crossed = false;
        if (cur_beat != last_beat_index_) {
            last_beat_index_ = cur_beat;
            crossed = true;
            is_bar_downbeat = ((cur_beat % static_cast<std::int64_t>(time_sig_num_)) == 0);
        }

        ++playhead_;
        if (loop_enabled_ && loop_end_ > loop_start_ && playhead_ >= loop_end_) {
            playhead_ = loop_start_;
            last_beat_index_ = -1;
        }
        return crossed;
    }

    static MusicalPosition computePosition(std::uint64_t sample,
                                           std::uint32_t sample_rate,
                                           double bpm,
                                           std::int32_t sig_num,
                                           std::int32_t sig_den) noexcept {
        MusicalPosition pos;
        const double sr = (sample_rate > 0u) ? static_cast<double>(sample_rate) : 48000.0;
        const double safe_bpm = std::clamp(std::isfinite(bpm) ? bpm : 120.0, 20.0, 999.0);
        const std::int32_t safe_num = std::clamp(sig_num, 1, 32);
        const std::int32_t safe_den = (sig_den > 0) ? sig_den : 4;

        pos.seconds = static_cast<double>(sample) / sr;
        const double beat_sec = (60.0 / safe_bpm) * (4.0 / static_cast<double>(safe_den));
        pos.total_beats = (beat_sec > 0.0) ? (pos.seconds / beat_sec) : 0.0;

        const auto whole_beats = static_cast<std::int64_t>(std::floor(pos.total_beats));
        const double frac_beat = pos.total_beats - static_cast<double>(whole_beats);

        pos.bar = static_cast<std::int32_t>(whole_beats / safe_num) + 1;
        pos.beat = static_cast<std::int32_t>(whole_beats % safe_num) + 1;
        pos.tick = std::clamp(static_cast<std::int32_t>(std::floor(frac_beat * kPpq)), 0, kPpq - 1);
        return pos;
    }

    static std::string formatBarsBeatsTicks(const MusicalPosition& pos) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%03d:%02d:%03d", pos.bar, pos.beat, pos.tick);
        return std::string(buf);
    }

    static std::string formatTimecode(double seconds) {
        if (!std::isfinite(seconds) || seconds < 0.0) seconds = 0.0;
        const auto total_ms = static_cast<std::uint64_t>(std::llround(seconds * 1000.0));
        const std::uint64_t ms = total_ms % 1000u;
        const std::uint64_t total_sec = total_ms / 1000u;
        const std::uint64_t sec = total_sec % 60u;
        const std::uint64_t min = total_sec / 60u;
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%02llu:%02llu.%03llu",
                      static_cast<unsigned long long>(min),
                      static_cast<unsigned long long>(sec),
                      static_cast<unsigned long long>(ms));
        return std::string(buf);
    }

private:
    void recomputeSamplesPerBeat() noexcept {
        const double quarter_sec = 60.0 / bpm_;
        const double beat_sec = quarter_sec * (4.0 / static_cast<double>(time_sig_den_));
        samples_per_beat_ = beat_sec * static_cast<double>(sample_rate_);
    }

    std::uint32_t sample_rate_ = 48000u;
    double bpm_ = 120.0;
    std::int32_t time_sig_num_ = 4;
    std::int32_t time_sig_den_ = 4;
    double samples_per_beat_ = 24000.0;
    bool playing_ = false;
    bool loop_enabled_ = false;
    std::uint64_t playhead_ = 0u;
    std::uint64_t loop_start_ = 0u;
    std::uint64_t loop_end_ = 48000u * 4u;
    std::int64_t last_beat_index_ = -1;
};

} // namespace melovio::engine

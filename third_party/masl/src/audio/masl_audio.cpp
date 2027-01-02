#include "masl_audio.hpp"
#include "masl_vorbis_backend.hpp"
#include "miniaudio.h"
#include <filesystem>
#include <mutex>
#include <system_error>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace masl {

namespace {
bool analyze_audio_file_now(const std::string& file_path,
                        float offset_sec,
                        float fps,
                        float timeline_duration_sec,
                        AudioTrackDef& out_track,
                        std::string& out_error) {
    constexpr ma_uint32 SAMPLE_RATE = 44100;
    constexpr float PI = 3.14159265358979323846f;

    ma_decoding_backend_vtable* custom_backends[] = { get_vorbis_backend_vtable() };
    ma_decoder_config dec_cfg = ma_decoder_config_init(ma_format_f32, 1, SAMPLE_RATE);
    dec_cfg.ppCustomBackendVTables = custom_backends;
    dec_cfg.customBackendCount     = 1;

    ma_decoder decoder{};
    ma_result res = ma_decoder_init_file(file_path.c_str(), &dec_cfg, &decoder);
    if (res != MA_SUCCESS) {
        out_error = "Failed to decode audio file '" + file_path +
                    "' (supported formats: MP3, WAV, FLAC, OGG; miniaudio error " +
                    std::to_string(int(res)) + ")";
        return false;
    }

    out_track.file_path  = file_path;
    out_track.offset_sec = offset_sec;
    out_track.fps        = (fps > 0.0f) ? fps : 60.0f;

    const float total_dur = std::max(timeline_duration_sec, 1.0f);
    const uint32_t frame_count = std::max<uint32_t>(
        1u, static_cast<uint32_t>(std::ceil(total_dur * out_track.fps)) + 1u);

    out_track.level_env.assign(frame_count, 0.0f);
    out_track.bass_env.assign(frame_count, 0.0f);
    out_track.mid_env.assign(frame_count, 0.0f);
    out_track.high_env.assign(frame_count, 0.0f);
    out_track.beat_env.assign(frame_count, 0.0f);

    std::vector<double>   sum_sq_lvl(frame_count, 0.0);
    std::vector<double>   sum_sq_bass(frame_count, 0.0);
    std::vector<double>   sum_sq_mid(frame_count, 0.0);
    std::vector<double>   sum_sq_high(frame_count, 0.0);
    std::vector<uint32_t> bucket_counts(frame_count, 0u);

    // 3-band streaming crossover: bass (<150 Hz), mid (150-2000 Hz), high (>2000 Hz)
    const float dt         = 1.0f / float(SAMPLE_RATE);
    const float rc_bass    = 1.0f / (2.0f * PI * 150.0f);
    const float alpha_bass = dt / (rc_bass + dt);
    const float rc_mid     = 1.0f / (2.0f * PI * 2000.0f);
    const float alpha_mid  = dt / (rc_mid + dt);
    const float win_half_sec = std::max(0.5f / out_track.fps, 0.02f);

    float lp_b1 = 0.0f, lp_b2 = 0.0f;
    float lp_m1 = 0.0f, lp_m2 = 0.0f;
    uint64_t total_samples = 0;

    constexpr ma_uint64 CHUNK_FRAMES = 16384;
    std::vector<float> chunk(CHUNK_FRAMES);

    for (;;) {
        ma_uint64 frames_read = 0;
        res = ma_decoder_read_pcm_frames(&decoder, chunk.data(), CHUNK_FRAMES, &frames_read);
        if (frames_read > 0) {
            for (ma_uint64 i = 0; i < frames_read; ++i) {
                const float s = chunk[size_t(i)];
                lp_b1 += alpha_bass * (s - lp_b1);
                lp_b2 += alpha_bass * (lp_b1 - lp_b2);
                lp_m1 += alpha_mid * (s - lp_m1);
                lp_m2 += alpha_mid * (lp_m1 - lp_m2);

                const float b = lp_b2;
                const float m = lp_m2 - lp_b2;
                const float h = s - lp_m2;

                const float t = float(total_samples + i) / float(SAMPLE_RATE);
                const float raw_f0 = (t - win_half_sec - offset_sec) * out_track.fps - 0.5f;
                const float raw_f1 = (t + win_half_sec - offset_sec) * out_track.fps - 0.5f;
                const int64_t f0 = std::max<int64_t>(0, static_cast<int64_t>(std::ceil(raw_f0)));
                const int64_t f1 = std::min<int64_t>(int64_t(frame_count) - 1,
                                                     static_cast<int64_t>(std::floor(raw_f1)));
                if (f0 <= f1) {
                    const double s2 = double(s) * double(s);
                    const double b2 = double(b) * double(b);
                    const double m2 = double(m) * double(m);
                    const double h2 = double(h) * double(h);
                    for (int64_t f = f0; f <= f1; ++f) {
                        const size_t idx = static_cast<size_t>(f);
                        sum_sq_lvl[idx]  += s2;
                        sum_sq_bass[idx] += b2;
                        sum_sq_mid[idx]  += m2;
                        sum_sq_high[idx] += h2;
                        ++bucket_counts[idx];
                    }
                }
            }
            total_samples += frames_read;
        }
        if (res != MA_SUCCESS || frames_read == 0) {
            break;
        }
    }
    ma_decoder_uninit(&decoder);

    out_track.duration_sec = float(total_samples) / float(SAMPLE_RATE);
    if (total_samples == 0) {
        return true;
    }

    float peak_lvl  = 0.02f;
    float peak_bass = 0.01f;
    float peak_mid  = 0.01f;
    float peak_high = 0.005f;
    for (uint32_t f = 0; f < frame_count; ++f) {
        if (bucket_counts[f] == 0) continue;
        const double inv_n = 1.0 / double(bucket_counts[f]);
        const float r_lvl  = static_cast<float>(std::sqrt(sum_sq_lvl[f]  * inv_n));
        const float r_bass = static_cast<float>(std::sqrt(sum_sq_bass[f] * inv_n));
        const float r_mid  = static_cast<float>(std::sqrt(sum_sq_mid[f]  * inv_n));
        const float r_high = static_cast<float>(std::sqrt(sum_sq_high[f] * inv_n));
        out_track.level_env[f] = r_lvl;
        out_track.bass_env[f]  = r_bass;
        out_track.mid_env[f]   = r_mid;
        out_track.high_env[f]  = r_high;
        peak_lvl  = std::max(peak_lvl,  r_lvl);
        peak_bass = std::max(peak_bass, r_bass);
        peak_mid  = std::max(peak_mid,  r_mid);
        peak_high = std::max(peak_high, r_high);
    }

    float env_lvl = 0.0f, env_bass = 0.0f, env_mid = 0.0f, env_high = 0.0f;
    float prev_bass_raw = 0.0f, prev_lvl_raw = 0.0f;
    float beat_val = 0.0f;
    const float beat_decay = std::exp(-(1.0f / out_track.fps) / 0.16f);

    for (uint32_t f = 0; f < frame_count; ++f) {
        const float n_lvl  = std::clamp(out_track.level_env[f] / peak_lvl,  0.0f, 1.0f);
        const float n_bass = std::clamp(out_track.bass_env[f]  / peak_bass, 0.0f, 1.0f);
        const float n_mid  = std::clamp(out_track.mid_env[f]   / peak_mid,  0.0f, 1.0f);
        const float n_high = std::clamp(out_track.high_env[f]  / peak_high, 0.0f, 1.0f);

        env_lvl  = (n_lvl  > env_lvl)  ? (0.85f * n_lvl  + 0.15f * env_lvl)  : (0.35f * n_lvl  + 0.65f * env_lvl);
        env_bass = (n_bass > env_bass) ? (0.90f * n_bass + 0.10f * env_bass) : (0.30f * n_bass + 0.70f * env_bass);
        env_mid  = (n_mid  > env_mid)  ? (0.85f * n_mid  + 0.15f * env_mid)  : (0.35f * n_mid  + 0.65f * env_mid);
        env_high = (n_high > env_high) ? (0.90f * n_high + 0.10f * env_high) : (0.40f * n_high + 0.60f * env_high);

        const float onset = std::max(0.0f, n_bass - prev_bass_raw) * 1.5f +
                            std::max(0.0f, n_lvl  - prev_lvl_raw)  * 0.7f;
        prev_bass_raw = n_bass;
        prev_lvl_raw  = n_lvl;

        beat_val *= beat_decay;
        if (onset > 0.11f) {
            beat_val = std::max(beat_val, std::clamp(onset * 2.2f, 0.0f, 1.0f));
        }

        out_track.level_env[f] = std::clamp(env_lvl,  0.0f, 1.0f);
        out_track.bass_env[f]  = std::clamp(env_bass, 0.0f, 1.0f);
        out_track.mid_env[f]   = std::clamp(env_mid,  0.0f, 1.0f);
        out_track.high_env[f]  = std::clamp(env_high, 0.0f, 1.0f);
        out_track.beat_env[f]  = std::clamp(beat_val, 0.0f, 1.0f);
    }

    return true;
}

} // namespace

bool analyze_audio_file(const std::string& file_path,
                        float offset_sec,
                        float fps,
                        float timeline_duration_sec,
                        AudioTrackDef& out_track,
                        std::string& out_error) {
    // Listening to a whole song takes a second or more, and an editor compiles at every key. So the last songs are remembered,
    // until their files change.
    struct Heard {
        std::string                     path;
        std::filesystem::file_time_type time{};
        std::uintmax_t                  size = 0;
        float                           offset = 0.0f, fps = 0.0f, duration = 0.0f;
        AudioTrackDef                   track;
    };
    static std::mutex         guard;
    static std::vector<Heard> heard;

    Heard now;
    now.path = file_path;
    now.offset = offset_sec;
    now.fps = fps;
    now.duration = timeline_duration_sec;
    std::error_code no_time, no_size;
    now.time = std::filesystem::last_write_time(file_path, no_time);
    now.size = std::filesystem::file_size(file_path, no_size);
    const bool known = !no_time && !no_size;
    if (known) {
        const std::lock_guard<std::mutex> lock(guard);
        for (const Heard& h : heard) {
            if (h.path != now.path || h.time != now.time || h.size != now.size || h.offset != now.offset || h.fps != now.fps || h.duration != now.duration) continue;
            out_track = h.track;
            return true;
        }
    }
    if (!analyze_audio_file_now(file_path, offset_sec, fps, timeline_duration_sec, out_track, out_error)) return false;
    if (known) {
        now.track = out_track;
        const std::lock_guard<std::mutex> lock(guard);
        if (heard.size() >= 4u) heard.erase(heard.begin());
        heard.push_back(std::move(now));
    }
    return true;
}

} // namespace masl

#pragma once

#include <array>
#include <atomic>
#include <cstdint>

namespace melovio::engine {

struct ArrangementSnapshot;
struct PreviewAudioHandle;
struct DuckHandle;

enum class CommandType : std::uint8_t {
    Play = 0,
    Pause,
    Stop,
    ReturnToZero,
    SeekSamples,
    SetLoopEnabled,
    SetLoopRange,
    SetBpm,
    SetTimeSignature,
    SetMetronomeEnabled,
    SetMetronomeGain,
    SetTestToneEnabled,
    SetTestToneFreq,
    SetMasterGain,
    ResetClipFlags,
    SwapArrangement,
    PlayPreview,
    StopPreview,
    SwapDuck
};

struct EngineCommand {
    CommandType type = CommandType::Stop;
    std::uint64_t u64_a = 0u;
    std::uint64_t u64_b = 0u;
    double f64_a = 0.0;
    float f32_a = 0.0f;
    std::int32_t i32_a = 0;
    std::int32_t i32_b = 0;
    bool flag = false;
    ArrangementSnapshot* snapshot_ptr = nullptr;
    PreviewAudioHandle* preview_ptr = nullptr;
    DuckHandle* duck_ptr = nullptr;
};

struct EngineTelemetry {
    static constexpr std::size_t kMaxMeterTracks = 64u;

    std::atomic<std::uint64_t> playhead_samples{0u};
    std::atomic<std::uint32_t> sample_rate{48000u};
    std::atomic<bool> is_playing{false};
    std::atomic<bool> preview_playing{false};
    std::atomic<bool> loop_enabled{false};
    std::atomic<std::uint64_t> loop_start_samples{0u};
    std::atomic<std::uint64_t> loop_end_samples{48000u * 4u};
    std::atomic<double> bpm{120.0};
    std::atomic<std::int32_t> time_sig_num{4};
    std::atomic<std::int32_t> time_sig_den{4};

    std::atomic<float> master_peak_l{0.0f};
    std::atomic<float> master_peak_r{0.0f};
    std::atomic<float> master_rms_l{0.0f};
    std::atomic<float> master_rms_r{0.0f};
    std::atomic<bool> master_clip_l{false};
    std::atomic<bool> master_clip_r{false};

    std::array<std::atomic<float>, kMaxMeterTracks> track_peak{};

    std::atomic<float> cpu_load_pct{0.0f};
    std::atomic<std::uint32_t> xrun_count{0u};
};

} // namespace melovio::engine

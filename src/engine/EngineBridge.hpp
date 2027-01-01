#pragma once

#include "../state/ProjectState.hpp"
#include "EngineCommands.hpp"
#include "LockFree.hpp"
#include "Metronome.hpp"
#include "MixGraph.hpp"
#include "Transport.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace melovio::engine {

struct PreviewAudioHandle {
    std::shared_ptr<const melovio::state::AudioAsset> asset;
    const float* left = nullptr;
    const float* right = nullptr;
    std::size_t num_frames = 0u;
    std::size_t cursor = 0u;
};

struct ArrangementSnapshot {
    std::unique_ptr<MixGraph> graph;
};

/// The smart ducking of a mix, worked out in the background.
struct DuckHandle {
    std::shared_ptr<const DuckDips> dips;
};

class EngineBridge {
public:
    static constexpr std::size_t kCommandQueueSize = 1024u;
    static constexpr std::size_t kRetireQueueSize = 256u;
    static constexpr std::size_t kAnalysisTapSamples = 32768u;
    static constexpr std::size_t kMaxBlockFrames = 4096u;

    EngineBridge();
    ~EngineBridge();

    EngineBridge(const EngineBridge&) = delete;
    EngineBridge& operator=(const EngineBridge&) = delete;

    void prepare(std::uint32_t sample_rate) noexcept;
    void renderBlock(float* out_interleaved, std::size_t num_frames) noexcept;

    void syncArrangement(const melovio::state::Project& project);
    void playPreviewAsset(std::shared_ptr<const melovio::state::AudioAsset> asset);
    void stopPreview() noexcept;
    /// Call once per frame from the thread that owns this object: frees what the audio thread is done with and hands it
    /// newly computed smart ducking.
    void reclaimRetired();
    /// True while smart ducking is being worked out. Playback goes on with the last known one.
    bool isDuckPending() const;
    void waitForDuck();   ///< for tests

    bool sendCommand(const EngineCommand& cmd) noexcept;
    void play() noexcept;
    void pause() noexcept;
    void stop() noexcept;
    void returnToZero() noexcept;
    void seekSamples(std::uint64_t sample) noexcept;
    void setLoopEnabled(bool enabled) noexcept;
    void setLoopRange(std::uint64_t start_samples, std::uint64_t end_samples) noexcept;
    void setBpm(double bpm) noexcept;
    void setTimeSignature(std::int32_t num, std::int32_t den) noexcept;
    void setMetronomeEnabled(bool enabled) noexcept;
    void setMetronomeGain(float gain) noexcept;
    void setTestToneEnabled(bool enabled) noexcept;
    void setTestToneFreq(double hz) noexcept;
    void setMasterGain(float gain) noexcept;
    void resetClipFlags() noexcept;

    const EngineTelemetry& telemetry() const noexcept { return telemetry_; }
    std::size_t popAnalysisSamples(float* out, std::size_t max_floats) noexcept;

private:
    void drainCommands() noexcept;
    void renderSubBlock(float* out_interleaved, std::size_t n,
                        float& peak_l, float& peak_r,
                        double& sum_sq_l, double& sum_sq_r) noexcept;
    void requestDuck(const melovio::state::Project& project, int sample_rate);
    void duckLoop();

    // Smart ducking listens to the whole song first, so it runs on a thread of its own.
    struct DuckJob {
        melovio::state::Project project;
        int sample_rate = 48000;
    };
    AssetRateCache rates_;
    mutable std::mutex duck_mtx_;
    std::condition_variable duck_cv_;
    std::unique_ptr<DuckJob> duck_job_;
    std::unique_ptr<DuckHandle> duck_done_;
    std::atomic<bool> duck_stale_{false};   ///< a newer job makes the running one pointless
    bool duck_running_ = false;
    bool duck_quit_ = false;
    bool duck_on_ = false;
    std::thread duck_thread_;

    SpscRingBuffer<EngineCommand, kCommandQueueSize> cmd_queue_;
    SpscRingBuffer<ArrangementSnapshot*, kRetireQueueSize> retired_snapshots_;
    SpscRingBuffer<PreviewAudioHandle*, kRetireQueueSize> retired_previews_;
    SpscRingBuffer<DuckHandle*, kRetireQueueSize> retired_ducks_;
    SpscRingBuffer<float, kAnalysisTapSamples> analysis_tap_;
    EngineTelemetry telemetry_;

    // Audio-thread-only state & pre-allocated block scratch buffers (zero heap allocation in renderBlock)
    Transport transport_;
    MetronomeAndTone metronome_;
    ArrangementSnapshot* active_snapshot_ = nullptr;
    PreviewAudioHandle* active_preview_ = nullptr;
    DuckHandle* active_duck_ = nullptr;
    std::uint64_t next_pos_ = 0u;       ///< where the mix goes on if nobody jumps
    bool needs_sync_ = true;
    float master_gain_ = 0.85f;

    std::array<float, kMaxBlockFrames> mix_l_{};
    std::array<float, kMaxBlockFrames> mix_r_{};
    std::array<float, EngineTelemetry::kMaxMeterTracks> peaks_{};
};

} // namespace melovio::engine

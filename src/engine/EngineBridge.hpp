#pragma once

#include "../dsp/RtFxChain.hpp"
#include "../state/ProjectState.hpp"
#include "EngineCommands.hpp"
#include "LockFree.hpp"
#include "Metronome.hpp"
#include "Transport.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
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
    struct RenderClip {
        std::shared_ptr<const melovio::state::AudioAsset> asset;
        const float* left = nullptr;
        const float* right = nullptr;
        std::size_t asset_frames = 0u;
        std::uint64_t start_sample = 0u;
        std::uint64_t end_sample = 0u;
        std::uint64_t source_offset_sample = 0u;
        std::uint64_t fade_in_samples = 0u;
        std::uint64_t fade_out_samples = 0u;
        float gain = 1.0f;
    };

    struct RenderTrack {
        float gain_l = 0.85f;
        float gain_r = 0.85f;
        float send_reverb = 0.0f;
        float send_delay = 0.0f;
        bool audible = true;
        std::vector<RenderClip> clips;
        melovio::dsp::RtFxChain fx_chain;
    };

    std::vector<RenderTrack> tracks;
    melovio::dsp::RtFxChain master_fx;
    wauvio::fx::FdnReverb aux_reverb;
    wauvio::fx::StereoDelay aux_delay;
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
    void reclaimRetired() noexcept;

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

    SpscRingBuffer<EngineCommand, kCommandQueueSize> cmd_queue_;
    SpscRingBuffer<ArrangementSnapshot*, kRetireQueueSize> retired_snapshots_;
    SpscRingBuffer<PreviewAudioHandle*, kRetireQueueSize> retired_previews_;
    SpscRingBuffer<float, kAnalysisTapSamples> analysis_tap_;
    EngineTelemetry telemetry_;

    // Audio-thread-only state & pre-allocated block scratch buffers (zero heap allocation in renderBlock)
    Transport transport_;
    MetronomeAndTone metronome_;
    ArrangementSnapshot* active_snapshot_ = nullptr;
    PreviewAudioHandle* active_preview_ = nullptr;
    float master_gain_ = 0.85f;

    std::array<float, kMaxBlockFrames> mix_l_{};
    std::array<float, kMaxBlockFrames> mix_r_{};
    std::array<float, kMaxBlockFrames> tr_l_{};
    std::array<float, kMaxBlockFrames> tr_r_{};
    std::array<float, kMaxBlockFrames> aux_rv_l_{};
    std::array<float, kMaxBlockFrames> aux_rv_r_{};
    std::array<float, kMaxBlockFrames> aux_dl_l_{};
    std::array<float, kMaxBlockFrames> aux_dl_r_{};
};

} // namespace melovio::engine

#pragma once

#include "../state/ProjectState.hpp"

#include <array>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace melovio::dsp {

struct PeakBin {
    float min_val = 0.0f;
    float max_val = 0.0f;
    float rms = 0.0f;
};

struct PeakLevel {
    std::uint32_t samples_per_bin = 256u;
    std::vector<PeakBin> bins;
};

/// Multi-resolution mipmap waveform peak cache for instant zoom-independent rendering.
struct WaveformPeaks {
    std::uint64_t asset_id = 0;
    std::uint32_t sample_rate = 48000u;
    std::size_t total_frames = 0u;
    static constexpr std::array<std::uint32_t, 4> kLodSizes = {64u, 256u, 1024u, 4096u};
    std::array<PeakLevel, 4> levels;

    const PeakLevel& chooseLevel(double samples_per_pixel) const noexcept {
        for (std::size_t i = levels.size(); i > 0u; --i) {
            if (samples_per_pixel >= static_cast<double>(levels[i - 1u].samples_per_bin)) {
                return levels[i - 1u];
            }
        }
        return levels[0];
    }
};

/// Computes WaveformPeaks asynchronously on a background worker thread.
class PeakCacheWorker {
public:
    PeakCacheWorker();
    ~PeakCacheWorker();

    PeakCacheWorker(const PeakCacheWorker&) = delete;
    PeakCacheWorker& operator=(const PeakCacheWorker&) = delete;

    void requestPeaks(const std::shared_ptr<melovio::state::AudioAsset>& asset);
    std::shared_ptr<const WaveformPeaks> getPeaks(std::uint64_t asset_id) const;
    void invalidate(std::uint64_t asset_id);

    /// Synchronous helper used internally by the worker (and testable directly).
    static std::shared_ptr<WaveformPeaks> computePeaks(const melovio::state::AudioAsset& asset);

private:
    struct Job {
        std::shared_ptr<melovio::state::AudioAsset> asset;
        std::uint64_t generation = 0u;
    };

    void workerLoop();

    mutable std::mutex mtx_;
    std::condition_variable cv_;
    bool stop_ = false;
    std::deque<Job> queue_;
    std::unordered_set<std::uint64_t> queued_ids_;
    std::unordered_map<std::uint64_t, std::uint64_t> generation_;
    std::unordered_map<std::uint64_t, std::shared_ptr<const WaveformPeaks>> cache_;
    std::thread worker_;
};

} // namespace melovio::dsp

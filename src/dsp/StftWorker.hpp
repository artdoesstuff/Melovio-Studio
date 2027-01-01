#pragma once

#include "../state/ProjectState.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace melovio::dsp {

enum class WindowType : int { Hann = 0, Blackman, Hamming };
enum class FreqScale : int { Linear = 0, Logarithmic };
enum class ColorMap : int { Magma = 0, Viridis, Grayscale };

struct SpectrogramSettings {
    int fft_size = 2048;         ///< 512, 1024, 2048, 4096, 8192
    WindowType window = WindowType::Hann;
    FreqScale scale = FreqScale::Logarithmic;
    ColorMap colormap = ColorMap::Magma;
    float db_floor = -90.0f;
    float db_ceil = -6.0f;
    int max_width = 1024;
    int height = 256;
    std::size_t start_sample = 0u; ///< Inclusive start frame (0 = beginning)
    std::size_t end_sample = 0u;   ///< Exclusive end frame (0 = full asset length)
    double min_freq_hz = 20.0;     ///< Lower frequency bound in Hz
    double max_freq_hz = 0.0;      ///< Upper frequency bound in Hz (0 = Nyquist)
};

struct SpectrogramImage {
    std::uint64_t asset_id = 0;
    std::uint64_t generation = 0;
    int width = 0;
    int height = 0;
    std::size_t start_sample = 0u;
    std::size_t end_sample = 0u;
    double min_freq_hz = 20.0;
    double max_freq_hz = 0.0;
    std::uint32_t sample_rate = 48000u;
    std::vector<std::uint8_t> rgba; ///< width * height * 4
};

/// Computes STFT spectrograms asynchronously on a background thread using wauvio::fx::fft.
class StftWorker {
public:
    StftWorker();
    ~StftWorker();

    StftWorker(const StftWorker&) = delete;
    StftWorker& operator=(const StftWorker&) = delete;

    std::uint64_t request(const std::shared_ptr<melovio::state::AudioAsset>& asset,
                          const SpectrogramSettings& settings);

    bool isBusy() const noexcept { return busy_.load(std::memory_order_relaxed); }
    std::shared_ptr<SpectrogramImage> pollLatest();

    static std::shared_ptr<SpectrogramImage> computeSync(
        const melovio::state::AudioAsset& asset,
        const SpectrogramSettings& settings,
        std::uint64_t generation = 1u);

private:
    struct Job {
        std::shared_ptr<melovio::state::AudioAsset> asset;
        SpectrogramSettings settings;
        std::uint64_t generation = 0;
    };

    void workerLoop();

    mutable std::mutex mtx_;
    std::condition_variable cv_;
    bool stop_ = false;
    std::atomic<bool> busy_{false};
    std::atomic<std::uint64_t> next_gen_{0u};
    std::deque<Job> queue_;
    std::shared_ptr<SpectrogramImage> latest_;
    std::thread worker_;
};

} // namespace melovio::dsp

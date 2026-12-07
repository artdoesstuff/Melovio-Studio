#pragma once

#include <wauvio/fx/mastering/loudness.hpp>

#include <array>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace melovio::dsp {

/// Consumes lock-free interleaved stereo tap samples on the UI thread to drive live meters.
class LiveAnalyzers {
public:
    static constexpr std::size_t kFftSize = 2048u;
    static constexpr std::size_t kScopeSize = 512u;
    static constexpr std::size_t kShortTermBlocks = 30u; // 30 x 100ms = 3.0 s

    LiveAnalyzers();

    void prepare(std::uint32_t sample_rate);
    void resetLoudness();

    /// Feed interleaved stereo samples popped from EngineBridge::popAnalysisSamples().
    void pushInterleaved(const float* stereo_samples, std::size_t num_frames);

    const std::array<float, kFftSize / 2u>& spectrumDb() const noexcept { return spectrum_db_; }
    const std::array<float, kScopeSize>& scopeL() const noexcept { return scope_l_; }
    const std::array<float, kScopeSize>& scopeR() const noexcept { return scope_r_; }

    float phaseCorrelation() const noexcept { return correlation_; }
    double momentaryLufs() const noexcept { return momentary_lufs_; }
    double shortTermLufs() const noexcept { return short_term_lufs_; }
    double integratedLufs() const noexcept { return integrated_lufs_; }
    float samplePeakDb() const noexcept { return peak_db_; }

private:
    void computeSpectrum();

    std::uint32_t sample_rate_ = 48000u;
    std::array<float, kFftSize> ring_l_{};
    std::array<float, kFftSize> ring_r_{};
    std::size_t write_pos_ = 0u;

    // Preallocated FFT workspace and Hann window (zero per-frame heap allocations)
    std::vector<std::complex<float>> fft_buf_;
    std::array<float, kFftSize> hann_win_{};

    std::array<float, kFftSize / 2u> spectrum_db_{};
    std::array<float, kScopeSize> scope_l_{};
    std::array<float, kScopeSize> scope_r_{};
    float correlation_ = 1.0f;

    // Rolling BS.1770 K-weighted energy buffers (100 ms sub-blocks) in a fixed ring buffer
    wauvio::fx::KWeighting kw_l_;
    wauvio::fx::KWeighting kw_r_;
    std::size_t subblock_frames_ = 4800u; // 100 ms
    std::size_t subblock_acc_n_ = 0u;
    double subblock_acc_e_ = 0.0;
    std::array<double, kShortTermBlocks> recent_100ms_{};
    std::size_t recent_write_ = 0u;
    std::size_t recent_count_ = 0u;
    double integrated_sum_e_ = 0.0;
    std::uint64_t integrated_count_ = 0u;

    double momentary_lufs_ = -70.0;
    double short_term_lufs_ = -70.0;
    double integrated_lufs_ = -70.0;
    float peak_db_ = -96.0f;
};

} // namespace melovio::dsp

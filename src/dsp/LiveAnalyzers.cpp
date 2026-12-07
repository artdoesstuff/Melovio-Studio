#include "LiveAnalyzers.hpp"

#include <wauvio/fx/core/fx_common.hpp>

#include <algorithm>
#include <cmath>
#include <complex>

namespace melovio::dsp {

LiveAnalyzers::LiveAnalyzers()
    : fft_buf_(kFftSize) {
    spectrum_db_.fill(-96.0f);
    for (std::size_t i = 0u; i < kFftSize; ++i) {
        hann_win_[i] = static_cast<float>(
            0.5 - 0.5 * std::cos(wauvio::TWO_PI * static_cast<double>(i) / static_cast<double>(kFftSize - 1u)));
    }
    prepare(48000u);
}

void LiveAnalyzers::prepare(std::uint32_t sample_rate) {
    sample_rate_ = (sample_rate > 0u) ? sample_rate : 48000u;
    kw_l_.prepare(static_cast<double>(sample_rate_));
    kw_r_.prepare(static_cast<double>(sample_rate_));
    subblock_frames_ = std::max<std::size_t>(1u, static_cast<std::size_t>(sample_rate_ / 10u));
    resetLoudness();
}

void LiveAnalyzers::resetLoudness() {
    subblock_acc_n_ = 0u;
    subblock_acc_e_ = 0.0;
    recent_100ms_.fill(0.0);
    recent_write_ = 0u;
    recent_count_ = 0u;
    integrated_sum_e_ = 0.0;
    integrated_count_ = 0u;
    momentary_lufs_ = -70.0;
    short_term_lufs_ = -70.0;
    integrated_lufs_ = -70.0;
    peak_db_ = -96.0f;
}

void LiveAnalyzers::pushInterleaved(const float* stereo_samples, std::size_t num_frames) {
    if (!stereo_samples || num_frames == 0u) return;

    double sum_lr = 0.0, sum_ll = 0.0, sum_rr = 0.0;
    float block_peak = 0.0f;

    for (std::size_t i = 0u; i < num_frames; ++i) {
        const float raw_l = stereo_samples[i * 2u];
        const float raw_r = stereo_samples[i * 2u + 1u];
        const float l = std::isfinite(raw_l) ? raw_l : 0.0f;
        const float r = std::isfinite(raw_r) ? raw_r : 0.0f;

        ring_l_[write_pos_] = l;
        ring_r_[write_pos_] = r;
        write_pos_ = (write_pos_ + 1u) % kFftSize;

        block_peak = std::max(block_peak, std::max(std::fabs(l), std::fabs(r)));
        sum_lr += static_cast<double>(l) * static_cast<double>(r);
        sum_ll += static_cast<double>(l) * static_cast<double>(l);
        sum_rr += static_cast<double>(r) * static_cast<double>(r);

        // BS.1770 K-weighted energy
        const float kl = kw_l_.tick(l);
        const float kr = kw_r_.tick(r);
        subblock_acc_e_ += static_cast<double>(kl) * kl + static_cast<double>(kr) * kr;
        ++subblock_acc_n_;

        if (subblock_acc_n_ >= subblock_frames_) {
            const double mean_e = subblock_acc_e_ / static_cast<double>(subblock_acc_n_);
            subblock_acc_e_ = 0.0;
            subblock_acc_n_ = 0u;

            recent_100ms_[recent_write_] = mean_e;
            recent_write_ = (recent_write_ + 1u) % kShortTermBlocks;
            if (recent_count_ < kShortTermBlocks) ++recent_count_;

            // Momentary (400 ms = 4 most recent blocks)
            const std::size_t m_n = std::min<std::size_t>(4u, recent_count_);
            double m_sum = 0.0;
            for (std::size_t k = 0u; k < m_n; ++k) {
                const std::size_t idx = (recent_write_ + kShortTermBlocks - 1u - k) % kShortTermBlocks;
                m_sum += recent_100ms_[idx];
            }
            const double m_mean = m_sum / static_cast<double>(m_n);
            momentary_lufs_ = (m_mean > 1e-12) ? (-0.691 + 10.0 * std::log10(m_mean)) : -70.0;

            // Short-term (3 s = up to 30 blocks)
            double s_sum = 0.0;
            for (std::size_t k = 0u; k < recent_count_; ++k) {
                s_sum += recent_100ms_[k];
            }
            const double s_mean = s_sum / static_cast<double>(recent_count_);
            short_term_lufs_ = (s_mean > 1e-12) ? (-0.691 + 10.0 * std::log10(s_mean)) : -70.0;

            // Absolute gate (-70 LUFS) for running integrated
            if (momentary_lufs_ > -70.0) {
                integrated_sum_e_ += m_mean;
                ++integrated_count_;
                const double i_mean = integrated_sum_e_ / static_cast<double>(integrated_count_);
                integrated_lufs_ = (i_mean > 1e-12) ? (-0.691 + 10.0 * std::log10(i_mean)) : -70.0;
            }
        }
    }

    const double denom = std::sqrt(sum_ll * sum_rr);
    if (denom > 1e-9) {
        const float inst_corr = static_cast<float>(std::clamp(sum_lr / denom, -1.0, 1.0));
        correlation_ = correlation_ * 0.8f + inst_corr * 0.2f;
    }

    const float inst_pk_db = (block_peak > 1e-5f) ? (20.0f * std::log10(block_peak)) : -96.0f;
    peak_db_ = std::max(inst_pk_db, peak_db_ - 0.8f);

    // Triggered oscilloscope (find rising zero-crossing)
    std::size_t trig = (write_pos_ + kFftSize - kScopeSize) % kFftSize;
    for (std::size_t off = kScopeSize; off < kFftSize - 1u; ++off) {
        const std::size_t idx0 = (write_pos_ + kFftSize - off - 1u) % kFftSize;
        const std::size_t idx1 = (idx0 + 1u) % kFftSize;
        if (ring_l_[idx0] <= 0.0f && ring_l_[idx1] > 0.0f) {
            trig = idx1;
            break;
        }
    }
    for (std::size_t i = 0u; i < kScopeSize; ++i) {
        const std::size_t idx = (trig + i) % kFftSize;
        scope_l_[i] = ring_l_[idx];
        scope_r_[i] = ring_r_[idx];
    }

    computeSpectrum();
}

void LiveAnalyzers::computeSpectrum() {
    for (std::size_t i = 0u; i < kFftSize; ++i) {
        const std::size_t idx = (write_pos_ + i) % kFftSize;
        const float m = 0.5f * (ring_l_[idx] + ring_r_[idx]);
        fft_buf_[i] = std::complex<float>(m * hann_win_[i], 0.0f);
    }
    wauvio::fx::fft(fft_buf_, false);

    const float scale = 2.0f / static_cast<float>(kFftSize);
    for (std::size_t b = 0u; b < kFftSize / 2u; ++b) {
        const float mag = std::abs(fft_buf_[b]) * scale;
        const float db = std::clamp(20.0f * std::log10(std::max(mag, 1e-6f)), -96.0f, 0.0f);
        spectrum_db_[b] = spectrum_db_[b] * 0.72f + db * 0.28f;
    }
}

} // namespace melovio::dsp

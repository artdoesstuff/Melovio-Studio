#include "StftWorker.hpp"

#include <wauvio/fx/core/fx_common.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>

namespace melovio::dsp {

namespace {

void mapColor(ColorMap cm, float t, std::uint8_t& r, std::uint8_t& g, std::uint8_t& b) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    if (cm == ColorMap::Grayscale) {
        const auto v = static_cast<std::uint8_t>(t * 255.0f);
        r = g = b = v;
        return;
    }

    static constexpr std::array<std::array<float, 3>, 5> kMagma = {{
        {0.001f, 0.000f, 0.014f},
        {0.316f, 0.071f, 0.485f},
        {0.716f, 0.215f, 0.475f},
        {0.987f, 0.535f, 0.382f},
        {0.987f, 0.991f, 0.749f}
    }};
    static constexpr std::array<std::array<float, 3>, 5> kViridis = {{
        {0.267f, 0.005f, 0.329f},
        {0.230f, 0.322f, 0.546f},
        {0.128f, 0.567f, 0.551f},
        {0.369f, 0.789f, 0.383f},
        {0.993f, 0.906f, 0.144f}
    }};

    const auto& lut = (cm == ColorMap::Magma) ? kMagma : kViridis;
    const float scaled = t * 4.0f;
    const std::size_t i0 = std::min<std::size_t>(3u, static_cast<std::size_t>(scaled));
    const float f = scaled - static_cast<float>(i0);
    r = static_cast<std::uint8_t>((lut[i0][0] + (lut[i0 + 1u][0] - lut[i0][0]) * f) * 255.0f);
    g = static_cast<std::uint8_t>((lut[i0][1] + (lut[i0 + 1u][1] - lut[i0][1]) * f) * 255.0f);
    b = static_cast<std::uint8_t>((lut[i0][2] + (lut[i0 + 1u][2] - lut[i0][2]) * f) * 255.0f);
}

std::vector<float> makeWindow(std::size_t n, WindowType wt) {
    std::vector<float> w(n, 1.0f);
    if (n <= 1u) return w;
    const double denom = static_cast<double>(n - 1u);
    for (std::size_t i = 0u; i < n; ++i) {
        const double x = wauvio::TWO_PI * static_cast<double>(i) / denom;
        switch (wt) {
            case WindowType::Hann:
                w[i] = static_cast<float>(0.5 - 0.5 * std::cos(x));
                break;
            case WindowType::Blackman:
                w[i] = static_cast<float>(0.42 - 0.5 * std::cos(x) + 0.08 * std::cos(2.0 * x));
                break;
            case WindowType::Hamming:
                w[i] = static_cast<float>(0.54 - 0.46 * std::cos(x));
                break;
        }
    }
    return w;
}

} // namespace

StftWorker::StftWorker()
    : worker_(&StftWorker::workerLoop, this) {}

StftWorker::~StftWorker() {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        stop_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

std::uint64_t StftWorker::request(const std::shared_ptr<melovio::state::AudioAsset>& asset,
                                  const SpectrogramSettings& settings) {
    if (!asset) return 0u;
    const std::uint64_t gen = next_gen_.fetch_add(1u, std::memory_order_relaxed) + 1u;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        busy_.store(true, std::memory_order_relaxed);
        queue_.push_back(Job{asset, settings, gen});
    }
    cv_.notify_one();
    return gen;
}

std::shared_ptr<SpectrogramImage> StftWorker::pollLatest() {
    std::lock_guard<std::mutex> lk(mtx_);
    return std::move(latest_);
}

std::shared_ptr<SpectrogramImage> StftWorker::computeSync(
    const melovio::state::AudioAsset& asset,
    const SpectrogramSettings& settings,
    std::uint64_t generation) {
    auto img = std::make_shared<SpectrogramImage>();
    img->asset_id = asset.id;
    img->generation = generation;

    const std::size_t n_frames = asset.numFrames();
    if (n_frames == 0u) return img;

    std::size_t fft_n = 2048u;
    if (settings.fft_size == 512 || settings.fft_size == 1024 ||
        settings.fft_size == 2048 || settings.fft_size == 4096 || settings.fft_size == 8192) {
        fft_n = static_cast<std::size_t>(settings.fft_size);
    }

    const int width = std::clamp(settings.max_width, 64, 2048);
    const int height = std::clamp(settings.height, 64, 512);
    img->width = width;
    img->height = height;
    img->rgba.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u, 255u);

    const auto win = makeWindow(fft_n, settings.window);
    const std::size_t bins = fft_n / 2u;
    const double sr = static_cast<double>(std::max<std::uint32_t>(1u, asset.sample_rate));
    const double nyquist = sr * 0.5;

    const std::size_t s0 = std::min(settings.start_sample, n_frames - 1u);
    const std::size_t s1 = (settings.end_sample == 0u || settings.end_sample > n_frames)
        ? n_frames
        : std::max(s0 + 1u, settings.end_sample);
    const std::size_t span = s1 - s0;

    double f_lo = (settings.scale == FreqScale::Logarithmic)
        ? std::clamp(settings.min_freq_hz, 20.0, std::max(20.0, nyquist * 0.98))
        : std::clamp(settings.min_freq_hz, 0.0, std::max(0.0, nyquist * 0.98));
    double f_hi = (settings.max_freq_hz > f_lo && settings.max_freq_hz <= nyquist)
        ? settings.max_freq_hz
        : nyquist;
    if (f_hi <= f_lo) f_hi = std::min(nyquist, f_lo + 1.0);
    const double log_ratio = std::log(std::max(1.001, f_hi / std::max(1.0, f_lo)));

    img->start_sample = s0;
    img->end_sample = s1;
    img->min_freq_hz = f_lo;
    img->max_freq_hz = f_hi;
    img->sample_rate = asset.sample_rate;

    const float db_span = std::max(1.0f, settings.db_ceil - settings.db_floor);
    const float norm_scale = 2.0f / static_cast<float>(fft_n);
    const bool has_r = (asset.right.size() == n_frames);

    std::vector<std::complex<float>> fft_buf(fft_n);
    std::vector<float> mag_db(bins, settings.db_floor);

    for (int col = 0; col < width; ++col) {
        const double frac = (width > 1) ? (static_cast<double>(col) / static_cast<double>(width - 1)) : 0.0;
        const std::size_t center = (span > 1u)
            ? (s0 + static_cast<std::size_t>(frac * static_cast<double>(span - 1u)))
            : s0;
        const std::size_t half = fft_n / 2u;

        for (std::size_t i = 0u; i < fft_n; ++i) {
            float sample = 0.0f;
            if (center + i >= half) {
                const std::size_t idx = center + i - half;
                if (idx < n_frames) {
                    sample = has_r ? (0.5f * (asset.left[idx] + asset.right[idx])) : asset.left[idx];
                }
            }
            fft_buf[i] = std::complex<float>(sample * win[i], 0.0f);
        }

        wauvio::fx::fft(fft_buf, false);

        for (std::size_t b = 0u; b < bins; ++b) {
            const float mag = std::abs(fft_buf[b]) * norm_scale;
            mag_db[b] = 20.0f * std::log10(std::max(mag, 1e-7f));
        }

        for (int row = 0; row < height; ++row) {
            const double y_norm = 1.0 - (static_cast<double>(row) / static_cast<double>(height - 1));
            double hz = 0.0;
            if (settings.scale == FreqScale::Logarithmic) {
                hz = std::max(1.0, f_lo) * std::exp(y_norm * log_ratio);
            } else {
                hz = f_lo + y_norm * (f_hi - f_lo);
            }
            const double bin_f = (hz / nyquist) * static_cast<double>(bins - 1u);
            const std::size_t bi = std::min<std::size_t>(bins - 1u, static_cast<std::size_t>(std::max(0.0, bin_f)));
            const float norm_val = (mag_db[bi] - settings.db_floor) / db_span;

            std::uint8_t r = 0, g = 0, b = 0;
            mapColor(settings.colormap, norm_val, r, g, b);
            const std::size_t px = (static_cast<std::size_t>(row) * static_cast<std::size_t>(width) +
                                    static_cast<std::size_t>(col)) * 4u;
            img->rgba[px + 0u] = r;
            img->rgba[px + 1u] = g;
            img->rgba[px + 2u] = b;
            img->rgba[px + 3u] = 255u;
        }
    }

    return img;
}

void StftWorker::workerLoop() {
    while (true) {
        Job job;
        {
            std::unique_lock<std::mutex> lk(mtx_);
            cv_.wait(lk, [&] { return stop_ || !queue_.empty(); });
            if (stop_) return;
            job = std::move(queue_.back()); // Coalesce to most recent request
            queue_.clear();
        }
        if (!job.asset) continue;

        std::shared_ptr<SpectrogramImage> img;
        try {
            img = computeSync(*job.asset, job.settings, job.generation);
        } catch (...) {
            std::lock_guard<std::mutex> lk(mtx_);
            if (queue_.empty()) busy_.store(false, std::memory_order_relaxed);
            continue;
        }
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (job.generation >= next_gen_.load(std::memory_order_relaxed)) {
                latest_ = std::move(img);
            }
            if (queue_.empty()) busy_.store(false, std::memory_order_relaxed);
        }
    }
}

} // namespace melovio::dsp

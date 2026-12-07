#include "PeakCacheWorker.hpp"

#include <algorithm>
#include <cmath>

namespace melovio::dsp {

PeakCacheWorker::PeakCacheWorker()
    : worker_(&PeakCacheWorker::workerLoop, this) {}

PeakCacheWorker::~PeakCacheWorker() {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        stop_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

void PeakCacheWorker::requestPeaks(const std::shared_ptr<melovio::state::AudioAsset>& asset) {
    if (!asset) return;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (cache_.find(asset->id) != cache_.end()) return;
        if (queued_ids_.find(asset->id) != queued_ids_.end()) return;
        const std::uint64_t gen = generation_[asset->id];
        queued_ids_.insert(asset->id);
        queue_.push_back(Job{asset, gen});
    }
    cv_.notify_one();
}

std::shared_ptr<const WaveformPeaks> PeakCacheWorker::getPeaks(std::uint64_t asset_id) const {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = cache_.find(asset_id);
    return (it != cache_.end()) ? it->second : nullptr;
}

void PeakCacheWorker::invalidate(std::uint64_t asset_id) {
    std::lock_guard<std::mutex> lk(mtx_);
    cache_.erase(asset_id);
    queued_ids_.erase(asset_id);
    ++generation_[asset_id];
}

std::shared_ptr<WaveformPeaks> PeakCacheWorker::computePeaks(
    const melovio::state::AudioAsset& asset) {
    auto peaks = std::make_shared<WaveformPeaks>();
    peaks->asset_id = asset.id;
    peaks->sample_rate = asset.sample_rate;
    peaks->total_frames = asset.numFrames();

    const std::size_t n = asset.numFrames();
    const bool has_r = (asset.right.size() == n);

    for (std::size_t lvl = 0u; lvl < WaveformPeaks::kLodSizes.size(); ++lvl) {
        const std::uint32_t step = WaveformPeaks::kLodSizes[lvl];
        peaks->levels[lvl].samples_per_bin = step;
        const std::size_t num_bins = (n + step - 1u) / step;
        auto& bins = peaks->levels[lvl].bins;
        bins.resize(num_bins);

        for (std::size_t b = 0u; b < num_bins; ++b) {
            const std::size_t start = b * step;
            const std::size_t end = std::min(start + step, n);
            float mn = 1.0f;
            float mx = -1.0f;
            double sum_sq = 0.0;

            for (std::size_t i = start; i < end; ++i) {
                const float l = asset.left[i];
                const float r = has_r ? asset.right[i] : l;
                const float m = 0.5f * (l + r);
                if (m < mn) mn = m;
                if (m > mx) mx = m;
                sum_sq += static_cast<double>(m) * static_cast<double>(m);
            }
            if (start >= end) {
                mn = 0.0f;
                mx = 0.0f;
            }
            const double count = static_cast<double>(std::max<std::size_t>(1u, end - start));
            bins[b] = PeakBin{mn, mx, static_cast<float>(std::sqrt(sum_sq / count))};
        }
    }

    return peaks;
}

void PeakCacheWorker::workerLoop() {
    while (true) {
        Job job;
        {
            std::unique_lock<std::mutex> lk(mtx_);
            cv_.wait(lk, [&] { return stop_ || !queue_.empty(); });
            if (stop_) return;
            job = std::move(queue_.front());
            queue_.pop_front();
            if (job.asset) queued_ids_.erase(job.asset->id);
        }
        if (!job.asset) continue;

        std::shared_ptr<WaveformPeaks> peaks;
        try {
            peaks = computePeaks(*job.asset);
        } catch (...) {
            continue;
        }
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (generation_[job.asset->id] == job.generation) {
                cache_[job.asset->id] = std::move(peaks);
            }
        }
    }
}

} // namespace melovio::dsp

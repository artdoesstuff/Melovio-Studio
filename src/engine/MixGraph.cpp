#include "MixGraph.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace melovio::engine {

using melovio::state::AudioAsset;

std::shared_ptr<const AudioAsset> AssetRateCache::at(const std::shared_ptr<AudioAsset>& asset, int sample_rate) {
    if (!asset || asset->sample_rate == 0u || static_cast<int>(asset->sample_rate) == sample_rate) return asset;
    std::erase_if(entries_, [](const auto& e) { return e.second.from.expired(); });

    auto& e = entries_[asset->id];
    if (e.from.lock() != asset || e.samples != asset->left.data() || e.frames != asset->left.size() || e.sample_rate != sample_rate) {
        auto c = std::make_shared<AudioAsset>();
        c->sample_rate = static_cast<std::uint32_t>(sample_rate);
        c->provenance = asset->provenance;
        c->sub_flags = asset->sub_flags;
        c->watermarked = asset->watermarked;
        c->singers = asset->singers;
        const int from = static_cast<int>(asset->sample_rate);
        c->left = wauvio::fx::resample_linear(asset->left, from, sample_rate);
        c->right = (asset->right.size() == asset->left.size()) ? wauvio::fx::resample_linear(asset->right, from, sample_rate) : c->left;
        e = Entry{asset, asset->left.data(), asset->left.size(), sample_rate, std::move(c)};
    }
    return e.converted;
}

MixGraph::MixGraph(const melovio::state::Project& project, int sample_rate, AssetRateCache& rates)
    : sample_rate_(sample_rate > 0 ? sample_rate : 48000) {
    const double sr = sample_rate_;
    const auto samples = [sr](double seconds) {
        return static_cast<std::uint64_t>(std::max<long long>(0, std::llround(std::max(0.0, seconds) * sr)));
    };
    const bool any_solo = std::any_of(project.tracks.begin(), project.tracks.end(), [](const auto& t) { return t.solo; });
    const auto indexOf = [&](std::uint64_t id, std::size_t self) {
        for (std::size_t i = 0u; i < project.tracks.size(); ++i)
            if (i != self && project.tracks[i].id == id) return static_cast<int>(i);
        return -1;
    };

    tracks_.resize(project.tracks.size());
    for (std::size_t i = 0u; i < tracks_.size(); ++i) {
        const auto& t = project.tracks[i];
        auto& run = tracks_[i];
        run.audible = any_solo ? t.solo : !t.mute;
        run.needed = run.audible;
        run.in_front = t.in_front;
        if (t.vocoder.enabled) run.voice = indexOf(t.vocoder.voice_track, i);
        if (t.sidechain.enabled) run.key = indexOf(t.sidechain.key_track, i);
    }
    // A muted track that a heard one listens to still has to be rendered. A key may itself speak through a vocoder.
    for (const auto& run : tracks_) if (run.audible && run.key >= 0) tracks_[static_cast<std::size_t>(run.key)].needed = true;
    for (const auto& run : tracks_) if (run.needed && run.voice >= 0) tracks_[static_cast<std::size_t>(run.voice)].needed = true;

    bool any_front = false, any_band = false;
    double longest = 0.0;
    for (std::size_t i = 0u; i < tracks_.size(); ++i) {
        const auto& t = project.tracks[i];
        auto& run = tracks_[i];
        if (!run.needed) {
            for (const auto& c : t.clips) end_sample_ = std::max(end_sample_, samples(c.start_sec + c.duration_sec));
            continue;
        }

        const double angle = (std::clamp(static_cast<double>(t.pan), -1.0, 1.0) + 1.0) * 0.25 * wauvio::PI;
        run.gain_l = t.gain * static_cast<float>(std::cos(angle));
        run.gain_r = t.gain * static_cast<float>(std::sin(angle));
        run.send_reverb = std::clamp(t.send_reverb, 0.0f, 1.0f);
        run.send_delay = std::clamp(t.send_delay, 0.0f, 1.0f);
        run.inserts = melovio::dsp::buildPreparedFxChain(t.fx_chain, sample_rate_, project.bpm);
        run.dry.make();
        run.out.make();

        for (const auto& c : t.clips) {
            const std::uint64_t start = samples(c.start_sec);
            const std::uint64_t end = start + std::max<std::uint64_t>(1u, samples(c.duration_sec));
            end_sample_ = std::max(end_sample_, end);
            const auto asset = rates.at(project.findAsset(c.asset_id), sample_rate_);
            if (!asset || asset->numFrames() == 0u || c.duration_sec <= 0.0) continue;
            const auto& right = (asset->right.size() == asset->left.size()) ? asset->right : asset->left;
            run.clips.push_back({asset, asset->left.data(), right.data(), asset->numFrames(), start, end, samples(c.source_offset_sec),
                                 samples(c.fade_in_sec), samples(c.fade_out_sec), c.gain});
        }

        if (run.voice >= 0) {
            const auto& v = t.vocoder;
            run.vocoder = std::make_unique<wauvio::fx::Vocoder>();
            run.vocoder->bands = std::clamp(v.bands, 8, wauvio::fx::Vocoder::kMaxBands);
            run.vocoder->low_hz = std::clamp(v.low_hz, 40.0f, 1000.0f);
            run.vocoder->high_hz = std::clamp(v.high_hz, 2000.0f, 16000.0f);
            run.vocoder->follow_hz = v.follow_hz;
            run.vocoder->even = v.even;
            run.vocoder->breath = v.breath;
            run.vocoder->gain_db = v.gain_db;
            run.vocoder->mix = v.mix;
            run.vocoder->prepare(sample_rate_);
            run.spoken.make();
        }
        if (run.key >= 0) {
            const auto& s = t.sidechain;
            run.ducker = std::make_unique<wauvio::fx::Compressor>();
            run.ducker->threshold_db = s.threshold_db;
            run.ducker->ratio = s.ratio;
            run.ducker->attack_ms = s.attack_ms;
            run.ducker->release_ms = s.release_ms;
            run.ducker->knee_db = s.knee_db;
            run.ducker->makeup_db = s.makeup_db;
            run.ducker->detector = wauvio::fx::Compressor::Detect::Peak;
            run.ducker->stereo_link = 1.0;
            run.ducker->prepare(sample_rate_);
        }
        longest = std::max(longest, run.inserts.tailSeconds());
        if (run.audible) {
            uses_reverb_ = uses_reverb_ || run.send_reverb > 1e-4f;
            uses_delay_ = uses_delay_ || run.send_delay > 1e-4f;
            if (!run.clips.empty()) (run.in_front ? any_front : any_band) = true;
        }
    }
    wants_dips_ = project.smart_duck > 0.0f && any_front && any_band;
    for (int b = 0; b < Duck::kBands; ++b) {
        const double f = wauvio::fx::SmartDuck::band_hz(b);
        if (f > 0.45 * sr) continue;
        const auto c = wauvio::fx::design_biquad(wauvio::fx::FilterType::BandPass, sr, f, 4.5);
        const auto k = static_cast<std::size_t>(b);
        b0_[k] = c.b0;
        a1_[k] = c.a1;
        a2_[k] = c.a2;
    }

    master_ = melovio::dsp::buildPreparedFxChain(project.master_fx_chain, sample_rate_, project.bpm);

    // The first block makes the return effects allocate their delay lines, so it has to run here.
    to_reverb_.make();
    to_delay_.make();
    reverb_.decay_s = 2.4;
    reverb_.mix = 1.0;
    reverb_.prepare(sample_rate_);
    reverb_.process(to_reverb_.l.data(), to_reverb_.r.data(), kBlock);
    reverb_.reset();
    delay_.time_ms = 340.0;
    delay_.feedback = 0.42;
    delay_.ping_pong = true;
    delay_.mix = 1.0;
    delay_.prepare(sample_rate_);
    delay_.process(to_delay_.l.data(), to_delay_.r.data(), kBlock);
    delay_.reset();

    double returns = 0.0;
    if (uses_reverb_) returns = std::max(returns, reverb_.tail_seconds());
    if (uses_delay_) returns = std::max(returns, delay_.tail_seconds());
    tail_seconds_ = longest + returns + master_.tailSeconds();
}

void MixGraph::syncTo(std::uint64_t pos) noexcept {
    const double seconds = static_cast<double>(pos) / sample_rate_;
    for (auto& t : tracks_) t.inserts.syncTo(seconds);
    master_.syncTo(seconds);
}

void MixGraph::playClips(TrackRun& t, std::uint64_t pos, std::size_t n) noexcept {
    std::fill_n(t.dry.l.data(), n, 0.0f);
    std::fill_n(t.dry.r.data(), n, 0.0f);
    for (const auto& c : t.clips) {
        if (pos + n <= c.start || pos >= c.end) continue;
        const std::size_t from = (c.start > pos) ? static_cast<std::size_t>(c.start - pos) : 0u;
        const std::size_t to = static_cast<std::size_t>(std::min<std::uint64_t>(n, c.end - pos));
        for (std::size_t i = from; i < to; ++i) {
            const std::uint64_t rel = pos + i - c.start;
            const std::uint64_t src = c.source_offset + rel;
            if (src >= c.asset_frames) break;
            float env = c.gain;
            if (rel < c.fade_in) env *= static_cast<float>(rel) / static_cast<float>(c.fade_in);
            const std::uint64_t left = c.end - (pos + i);
            if (left <= c.fade_out) env *= static_cast<float>(left) / static_cast<float>(c.fade_out);
            t.dry.l[i] += c.left[src] * env;
            t.dry.r[i] += c.right[src] * env;
        }
    }
}

void MixGraph::duck(TrackRun& t, std::uint64_t pos, std::size_t n) noexcept {
    constexpr int kBands = Duck::kBands;
    constexpr std::size_t kStep = wauvio::fx::SmartDuck::kStep;
    const auto& rows = dips_->rows;
    const auto cuts = [&](std::uint64_t row) {
        std::array<double, kBands> c{};
        if (row < rows.size())
            for (std::size_t k = 0u; k < c.size(); ++k)
                c[k] = rows[row][k] > 0.0f ? (1.0 - wauvio::fx::db_to_lin(-rows[row][k])) / 1.51 : 0.0;   // neighbouring bands overlap
        return c;
    };
    auto& d = t.duck;
    std::array<double, kBands> cut{}, slope{};
    for (std::size_t i = 0u; i < n; ++i) {
        const std::uint64_t at = pos + i;
        const std::size_t within = static_cast<std::size_t>(at % kStep);
        if (i == 0u || within == 0u) {
            const auto from = cuts(at / kStep), to = cuts(at / kStep + 1u);
            for (std::size_t k = 0u; k < cut.size(); ++k) {
                slope[k] = (to[k] - from[k]) / static_cast<double>(kStep);
                cut[k] = from[k] + slope[k] * static_cast<double>(within);
            }
        }
        const double xl = t.out.l[i], xr = t.out.r[i];
        double l = 0.0, r = 0.0;
        for (std::size_t k = 0u; k < cut.size(); ++k) {
            const double il = b0_[k] * xl, yl = il + d.z1l[k];
            d.z1l[k] = d.z2l[k] - a1_[k] * yl;
            d.z2l[k] = -il - a2_[k] * yl;
            const double ir = b0_[k] * xr, yr = ir + d.z1r[k];
            d.z1r[k] = d.z2r[k] - a1_[k] * yr;
            d.z2r[k] = -ir - a2_[k] * yr;
            l += cut[k] * yl;
            r += cut[k] * yr;
            cut[k] += slope[k];
        }
        t.out.l[i] = static_cast<float>(xl - l);
        t.out.r[i] = static_cast<float>(xr - r);
    }
}

void MixGraph::render(std::uint64_t pos, float* L, float* R, std::size_t n, float* track_peaks, std::size_t num_peaks,
                      Listener* listener) noexcept {
    if (track_peaks) std::fill_n(track_peaks, num_peaks, 0.0f);
    for (std::size_t done = 0u; done < n;) {
        const std::size_t now = std::min(kBlock, n - done);
        renderBlock(pos + done, L + done, R + done, now, track_peaks, num_peaks, listener);
        done += now;
    }
}

void MixGraph::renderBlock(std::uint64_t pos, float* L, float* R, std::size_t n, float* peaks, std::size_t num_peaks,
                           Listener* listener) noexcept {
    std::fill_n(L, n, 0.0f);
    std::fill_n(R, n, 0.0f);

    // Every track is worked out up to one point before the next stage starts, so the order of the tracks doesn't matter.
    for (auto& t : tracks_) {
        if (!t.needed) continue;
        playClips(t, pos, n);
        t.inserts.processInPlace(t.dry.l.data(), t.dry.r.data(), n);
    }
    for (auto& t : tracks_) {
        if (!t.needed || !t.vocoder) continue;
        const Audio& voice = tracks_[static_cast<std::size_t>(t.voice)].dry;
        std::copy_n(t.dry.l.data(), n, t.spoken.l.data());
        std::copy_n(t.dry.r.data(), n, t.spoken.r.data());
        t.vocoder->process(t.spoken.l.data(), t.spoken.r.data(), voice.l.data(), voice.r.data(), n);
    }

    const bool mix = !listener || listener->wantsMix();
    std::fill_n(to_reverb_.l.data(), n, 0.0f);
    std::fill_n(to_reverb_.r.data(), n, 0.0f);
    std::fill_n(to_delay_.l.data(), n, 0.0f);
    std::fill_n(to_delay_.r.data(), n, 0.0f);

    for (std::size_t ti = 0u; ti < tracks_.size(); ++ti) {
        auto& t = tracks_[ti];
        if (!t.audible) continue;
        std::copy_n(t.afterVocoder().l.data(), n, t.out.l.data());
        std::copy_n(t.afterVocoder().r.data(), n, t.out.r.data());
        if (t.ducker) {
            const Audio& key = tracks_[static_cast<std::size_t>(t.key)].afterVocoder();
            t.ducker->process_sidechain(t.out.l.data(), t.out.r.data(), n, key.l.data(), key.r.data());
        }
        if (wants_dips_ && !t.in_front && dips_ && !dips_->rows.empty()) duck(t, pos, n);

        float peak = 0.0f;
        for (std::size_t i = 0u; i < n; ++i) {
            const float l = (t.out.l[i] *= t.gain_l);
            const float r = (t.out.r[i] *= t.gain_r);
            L[i] += l;
            R[i] += r;
            peak = std::max(peak, std::max(std::fabs(l), std::fabs(r)));
        }
        if (peaks && ti < num_peaks) peaks[ti] = std::max(peaks[ti], peak);
        if (listener) listener->onTrack(ti, pos, t.out.l.data(), t.out.r.data(), n);
        if (!mix) continue;
        if (t.send_reverb > 1e-4f) {
            for (std::size_t i = 0u; i < n; ++i) {
                to_reverb_.l[i] += t.out.l[i] * t.send_reverb;
                to_reverb_.r[i] += t.out.r[i] * t.send_reverb;
            }
        }
        if (t.send_delay > 1e-4f) {
            for (std::size_t i = 0u; i < n; ++i) {
                to_delay_.l[i] += t.out.l[i] * t.send_delay;
                to_delay_.r[i] += t.out.r[i] * t.send_delay;
            }
        }
    }
    if (!mix) return;

    const auto addReturn = [&](wauvio::fx::Effect& fx, Audio& bus) {
        fx.process(bus.l.data(), bus.r.data(), n);
        for (std::size_t i = 0u; i < n; ++i) {
            L[i] += bus.l[i] * 0.6f;
            R[i] += bus.r[i] * 0.6f;
        }
    };
    if (uses_reverb_) addReturn(reverb_, to_reverb_);
    if (uses_delay_) addReturn(delay_, to_delay_);
    master_.processInPlace(L, R, n);
}

std::shared_ptr<const DuckDips> computeDuckDips(const melovio::state::Project& project, int sample_rate, AssetRateCache& rates,
                                                const std::atomic<bool>* stop) {
    if (project.smart_duck <= 0.0f) return nullptr;
    MixGraph graph(project, sample_rate, rates);
    if (!graph.wantsDips()) return nullptr;
    graph.syncTo(0u);

    struct Split final : MixGraph::Listener {
        const MixGraph* graph = nullptr;
        wauvio::StereoBuffer voices, band;
        void onTrack(std::size_t track, std::uint64_t pos, const float* l, const float* r, std::size_t n) override {
            auto& to = graph->inFront(track) ? voices : band;
            for (std::size_t i = 0u; i < n; ++i) {
                to.L[pos + i] += l[i];
                to.R[pos + i] += r[i];
            }
        }
        bool wantsMix() const override { return false; }
    } split;
    split.graph = &graph;
    const auto frames = static_cast<std::size_t>(graph.endSample()) + static_cast<std::size_t>(sample_rate);
    split.voices = wauvio::StereoBuffer(frames, 0.0f);
    split.band = wauvio::StereoBuffer(frames, 0.0f);

    std::vector<float> l(MixGraph::kBlock), r(MixGraph::kBlock);
    for (std::size_t pos = 0u; pos < frames; pos += MixGraph::kBlock) {
        if (stop && stop->load(std::memory_order_relaxed)) return nullptr;
        graph.render(pos, l.data(), r.data(), std::min(MixGraph::kBlock, frames - pos), nullptr, 0u, &split);
    }
    wauvio::fx::SmartDuck ear;
    ear.amount = std::clamp(static_cast<double>(project.smart_duck), 0.0, 1.0);
    return std::make_shared<const DuckDips>(ear.listen(split.voices, split.band, sample_rate));
}

} // namespace melovio::engine

#include "EngineBridge.hpp"

#include <wauvio/core/common.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace melovio::engine {

EngineBridge::EngineBridge() {
    prepare(48000u);
}

EngineBridge::~EngineBridge() {
    if (duck_thread_.joinable()) {
        {
            std::lock_guard<std::mutex> lk(duck_mtx_);
            duck_quit_ = true;
            duck_stale_ = true;
        }
        duck_cv_.notify_all();
        duck_thread_.join();
    }
    duck_done_.reset();
    EngineCommand cmd;
    while (cmd_queue_.pop(cmd)) {
        if (cmd.type == CommandType::SwapArrangement && cmd.snapshot_ptr) delete cmd.snapshot_ptr;
        if (cmd.type == CommandType::PlayPreview && cmd.preview_ptr) delete cmd.preview_ptr;
        if (cmd.type == CommandType::SwapDuck) delete cmd.duck_ptr;
    }
    delete active_snapshot_;
    active_snapshot_ = nullptr;
    delete active_preview_;
    active_preview_ = nullptr;
    delete active_duck_;
    active_duck_ = nullptr;
    reclaimRetired();
}

void EngineBridge::prepare(std::uint32_t sample_rate) noexcept {
    const std::uint32_t sr = (sample_rate > 0u) ? sample_rate : 48000u;
    transport_.setSampleRate(sr);
    metronome_.prepare(sr);
    telemetry_.sample_rate.store(sr, std::memory_order_relaxed);
    telemetry_.loop_start_samples.store(transport_.loopStart(), std::memory_order_relaxed);
    telemetry_.loop_end_samples.store(transport_.loopEnd(), std::memory_order_relaxed);
}

void EngineBridge::syncArrangement(const melovio::state::Project& project) {
    reclaimRetired();

    const int sr_i = static_cast<int>(telemetry_.sample_rate.load(std::memory_order_relaxed));
    const double sr = static_cast<double>(sr_i > 0 ? sr_i : 48000);
    auto* snap = new ArrangementSnapshot();
    snap->graph = std::make_unique<MixGraph>(project, sr_i, rates_);
    const bool wants_duck = snap->graph->wantsDips();

    double project_end_sec = static_cast<double>(snap->graph->endSample()) / sr;
    for (const auto& t : project.tracks) {
        for (const auto& n : t.midi.notes) project_end_sec = std::max(project_end_sec, n.start_sec + n.duration_sec);
        for (const auto& n : t.vocal.notes) project_end_sec = std::max(project_end_sec, n.start_sec + n.duration_sec);
    }

    // Update loop range to cover the full arrangement length (rounded up to bar boundary)
    const double safe_bpm = std::clamp(project.bpm > 0.0 ? project.bpm : 120.0, 20.0, 999.0);
    const int safe_num = std::clamp(project.time_sig_num, 1, 32);
    const int safe_den = (project.time_sig_den > 0) ? project.time_sig_den : 4;
    const double bar_sec = (60.0 / safe_bpm) * (4.0 / static_cast<double>(safe_den)) * static_cast<double>(safe_num);
    double loop_end_sec = bar_sec * 4.0;
    if (project_end_sec > 0.01) {
        const double bars = std::ceil(std::max(1e-4, project_end_sec - 1e-4) / bar_sec);
        loop_end_sec = std::max(bar_sec, bars * bar_sec);
    }
    const auto loop_end_samples =
        static_cast<std::uint64_t>(std::max<long long>(1, std::llround(loop_end_sec * sr)));
    if (project.loop_end_sec > project.loop_start_sec)
        setLoopRange(static_cast<std::uint64_t>(std::llround(project.loop_start_sec * sr)), static_cast<std::uint64_t>(std::llround(project.loop_end_sec * sr)));
    else
        setLoopRange(0u, loop_end_samples);

    setMasterGain(project.master_gain);

    EngineCommand cmd;
    cmd.type = CommandType::SwapArrangement;
    cmd.snapshot_ptr = snap;
    if (!sendCommand(cmd)) {
        delete snap;
    }

    if (wants_duck) {
        requestDuck(project, sr_i);
    } else if (duck_on_) {
        std::lock_guard<std::mutex> lk(duck_mtx_);
        duck_job_.reset();
        duck_done_.reset();
        duck_stale_ = true;
    }
    duck_on_ = wants_duck;
}

void EngineBridge::requestDuck(const melovio::state::Project& project, int sample_rate) {
    auto job = std::make_unique<DuckJob>();
    job->project = project;
    job->sample_rate = sample_rate;
    {
        std::lock_guard<std::mutex> lk(duck_mtx_);
        duck_job_ = std::move(job);
        duck_done_.reset();
        duck_stale_ = true;
        if (!duck_thread_.joinable()) duck_thread_ = std::thread(&EngineBridge::duckLoop, this);
    }
    duck_cv_.notify_all();
}

void EngineBridge::duckLoop() {
    AssetRateCache rates;
    while (true) {
        std::unique_ptr<DuckJob> job;
        {
            std::unique_lock<std::mutex> lk(duck_mtx_);
            duck_cv_.wait(lk, [&] { return duck_quit_ || duck_job_; });
            if (duck_quit_) return;
            job = std::move(duck_job_);
            duck_stale_ = false;
            duck_running_ = true;
        }
        auto done = std::make_unique<DuckHandle>();
        try {
            done->dips = computeDuckDips(job->project, job->sample_rate, rates, &duck_stale_);
        } catch (const std::exception&) {}   // out of memory on a very long song: play without ducking
        {
            std::lock_guard<std::mutex> lk(duck_mtx_);
            duck_running_ = false;
            if (!duck_stale_) duck_done_ = std::move(done);
        }
        duck_cv_.notify_all();
    }
}

bool EngineBridge::isDuckPending() const {
    std::lock_guard<std::mutex> lk(duck_mtx_);
    return duck_job_ || duck_running_ || duck_done_;
}

void EngineBridge::waitForDuck() {
    {
        std::unique_lock<std::mutex> lk(duck_mtx_);
        duck_cv_.wait(lk, [&] { return !duck_job_ && !duck_running_; });
    }
    reclaimRetired();
}

void EngineBridge::playPreviewAsset(std::shared_ptr<const melovio::state::AudioAsset> asset) {
    reclaimRetired();
    if (!asset || asset->numFrames() == 0u) return;
    auto* h = new PreviewAudioHandle();
    h->asset = asset;
    h->left = asset->left.data();
    h->right = (asset->right.size() == asset->left.size()) ? asset->right.data() : asset->left.data();
    h->num_frames = asset->numFrames();
    h->cursor = 0u;

    EngineCommand cmd;
    cmd.type = CommandType::PlayPreview;
    cmd.preview_ptr = h;
    if (!sendCommand(cmd)) {
        delete h;
    }
}

void EngineBridge::stopPreview() noexcept {
    EngineCommand cmd;
    cmd.type = CommandType::StopPreview;
    (void)sendCommand(cmd);
}

void EngineBridge::reclaimRetired() {
    ArrangementSnapshot* old_snap = nullptr;
    while (retired_snapshots_.pop(old_snap)) delete old_snap;

    PreviewAudioHandle* old_prev = nullptr;
    while (retired_previews_.pop(old_prev)) delete old_prev;

    DuckHandle* old_duck = nullptr;
    while (retired_ducks_.pop(old_duck)) delete old_duck;

    std::lock_guard<std::mutex> lk(duck_mtx_);
    if (duck_done_) {
        EngineCommand cmd;
        cmd.type = CommandType::SwapDuck;
        cmd.duck_ptr = duck_done_.get();
        if (sendCommand(cmd)) (void)duck_done_.release();   // else try again next frame
    }
}

bool EngineBridge::sendCommand(const EngineCommand& cmd) noexcept { return cmd_queue_.push(cmd); }
void EngineBridge::play() noexcept { EngineCommand c; c.type = CommandType::Play; sendCommand(c); }
void EngineBridge::pause() noexcept { EngineCommand c; c.type = CommandType::Pause; sendCommand(c); }
void EngineBridge::stop() noexcept { EngineCommand c; c.type = CommandType::Stop; sendCommand(c); }
void EngineBridge::returnToZero() noexcept { EngineCommand c; c.type = CommandType::ReturnToZero; sendCommand(c); }
void EngineBridge::seekSamples(std::uint64_t sample) noexcept {
    EngineCommand c; c.type = CommandType::SeekSamples; c.u64_a = sample; sendCommand(c);
}
void EngineBridge::setLoopEnabled(bool enabled) noexcept {
    EngineCommand c; c.type = CommandType::SetLoopEnabled; c.flag = enabled; sendCommand(c);
}
void EngineBridge::setLoopRange(std::uint64_t start_samples, std::uint64_t end_samples) noexcept {
    EngineCommand c; c.type = CommandType::SetLoopRange; c.u64_a = start_samples; c.u64_b = end_samples; sendCommand(c);
}
void EngineBridge::setBpm(double bpm) noexcept {
    EngineCommand c; c.type = CommandType::SetBpm; c.f64_a = bpm; sendCommand(c);
}
void EngineBridge::setTimeSignature(std::int32_t num, std::int32_t den) noexcept {
    EngineCommand c; c.type = CommandType::SetTimeSignature; c.i32_a = num; c.i32_b = den; sendCommand(c);
}
void EngineBridge::setMetronomeEnabled(bool enabled) noexcept {
    EngineCommand c; c.type = CommandType::SetMetronomeEnabled; c.flag = enabled; sendCommand(c);
}
void EngineBridge::setMetronomeGain(float gain) noexcept {
    EngineCommand c; c.type = CommandType::SetMetronomeGain; c.f32_a = gain; sendCommand(c);
}
void EngineBridge::setTestToneEnabled(bool enabled) noexcept {
    EngineCommand c; c.type = CommandType::SetTestToneEnabled; c.flag = enabled; sendCommand(c);
}
void EngineBridge::setTestToneFreq(double hz) noexcept {
    EngineCommand c; c.type = CommandType::SetTestToneFreq; c.f64_a = hz; sendCommand(c);
}
void EngineBridge::setMasterGain(float gain) noexcept {
    EngineCommand c; c.type = CommandType::SetMasterGain; c.f32_a = gain; sendCommand(c);
}
void EngineBridge::resetClipFlags() noexcept {
    EngineCommand c; c.type = CommandType::ResetClipFlags; sendCommand(c);
}

std::size_t EngineBridge::popAnalysisSamples(float* out, std::size_t max_floats) noexcept {
    return analysis_tap_.popBulk(out, max_floats);
}

void EngineBridge::drainCommands() noexcept {
    EngineCommand cmd;
    while (cmd_queue_.pop(cmd)) {
        switch (cmd.type) {
            case CommandType::Play: transport_.setPlaying(true); break;
            case CommandType::Pause: transport_.setPlaying(false); break;
            case CommandType::Stop:
                transport_.setPlaying(false);
                transport_.seekSamples(0u);
                metronome_.reset();
                break;
            case CommandType::ReturnToZero: transport_.seekSamples(0u); break;
            case CommandType::SeekSamples: transport_.seekSamples(cmd.u64_a); break;
            case CommandType::SetLoopEnabled: transport_.setLoopEnabled(cmd.flag); break;
            case CommandType::SetLoopRange: transport_.setLoopRange(cmd.u64_a, cmd.u64_b); break;
            case CommandType::SetBpm: transport_.setBpm(cmd.f64_a); break;
            case CommandType::SetTimeSignature: transport_.setTimeSignature(cmd.i32_a, cmd.i32_b); break;
            case CommandType::SetMetronomeEnabled: metronome_.setMetronomeEnabled(cmd.flag); break;
            case CommandType::SetMetronomeGain: metronome_.setMetronomeGain(cmd.f32_a); break;
            case CommandType::SetTestToneEnabled: metronome_.setTestToneEnabled(cmd.flag); break;
            case CommandType::SetTestToneFreq: metronome_.setTestToneFreq(cmd.f64_a); break;
            case CommandType::SetMasterGain:
                if (std::isfinite(cmd.f32_a)) master_gain_ = std::clamp(cmd.f32_a, 0.0f, 2.0f);
                break;
            case CommandType::ResetClipFlags:
                telemetry_.master_clip_l.store(false, std::memory_order_relaxed);
                telemetry_.master_clip_r.store(false, std::memory_order_relaxed);
                break;
            case CommandType::SwapDuck:
                if (active_duck_ && !retired_ducks_.push(active_duck_)) {
                    (void)retired_ducks_.push(cmd.duck_ptr);
                    break;
                }
                active_duck_ = cmd.duck_ptr;
                break;
            case CommandType::SwapArrangement:
                needs_sync_ = true;
                if (active_snapshot_) {
                    if (retired_snapshots_.push(active_snapshot_)) {
                        active_snapshot_ = cmd.snapshot_ptr;
                    } else {
                        // Retire queue full (UI paused); retire the incoming snapshot instead of leaking active.
                        (void)retired_snapshots_.push(cmd.snapshot_ptr);
                    }
                } else {
                    active_snapshot_ = cmd.snapshot_ptr;
                }
                break;
            case CommandType::PlayPreview:
                if (active_preview_) {
                    if (retired_previews_.push(active_preview_)) {
                        active_preview_ = cmd.preview_ptr;
                    } else {
                        (void)retired_previews_.push(cmd.preview_ptr);
                    }
                } else {
                    active_preview_ = cmd.preview_ptr;
                }
                break;
            case CommandType::StopPreview:
                if (active_preview_ && retired_previews_.push(active_preview_)) active_preview_ = nullptr;
                break;
        }
    }
}

void EngineBridge::renderSubBlock(float* out_interleaved, std::size_t n,
                                  float& peak_l, float& peak_r,
                                  double& sum_sq_l, double& sum_sq_r) noexcept {
    MixGraph* graph = (transport_.isPlaying() && active_snapshot_) ? active_snapshot_->graph.get() : nullptr;
    if (graph) {
        const std::uint64_t pos = transport_.playheadSamples();
        if (needs_sync_ || pos != next_pos_) graph->syncTo(pos);
        needs_sync_ = false;
        next_pos_ = pos + n;
        graph->setDips(active_duck_ ? active_duck_->dips.get() : nullptr);
        graph->render(pos, mix_l_.data(), mix_r_.data(), n, peaks_.data(), peaks_.size());
    } else {
        std::fill_n(mix_l_.data(), n, 0.0f);
        std::fill_n(mix_r_.data(), n, 0.0f);
        peaks_.fill(0.0f);
    }
    for (std::size_t i = 0u; i < peaks_.size(); ++i) telemetry_.track_peak[i].store(peaks_[i], std::memory_order_relaxed);

    // Mix one-shot preview audition buffer
    if (active_preview_) {
        for (std::size_t i = 0u; i < n; ++i) {
            if (active_preview_->cursor < active_preview_->num_frames) {
                mix_l_[i] += active_preview_->left[active_preview_->cursor];
                mix_r_[i] += active_preview_->right[active_preview_->cursor];
                ++active_preview_->cursor;
            } else {
                if (retired_previews_.push(active_preview_)) {
                    active_preview_ = nullptr;
                }
                break;
            }
        }
    }

    telemetry_.preview_playing.store(active_preview_ != nullptr, std::memory_order_relaxed);

    // Advance transport + metronome/test-tone + compute master metering
    for (std::size_t i = 0u; i < n; ++i) {
        bool downbeat = false;
        if (transport_.advanceOneSample(downbeat)) {
            metronome_.triggerClick(downbeat);
        }

        const float click_and_tone = metronome_.tickSample();
        const float l = (mix_l_[i] + click_and_tone) * master_gain_;
        const float r = (mix_r_[i] + click_and_tone) * master_gain_;

        out_interleaved[i * 2u] = l;
        out_interleaved[i * 2u + 1u] = r;

        const float al = std::fabs(l);
        const float ar = std::fabs(r);
        if (al > peak_l) peak_l = al;
        if (ar > peak_r) peak_r = ar;
        sum_sq_l += static_cast<double>(l) * static_cast<double>(l);
        sum_sq_r += static_cast<double>(r) * static_cast<double>(r);
    }

    analysis_tap_.pushBulk(out_interleaved, n * 2u);
}

void EngineBridge::renderBlock(float* out_interleaved, std::size_t num_frames) noexcept {
    if (!out_interleaved || num_frames == 0u) return;

    wauvio::ScopedFlushDenormals flush_guard;
    const auto t0 = std::chrono::steady_clock::now();

    drainCommands();

    float peak_l = 0.0f;
    float peak_r = 0.0f;
    double sum_sq_l = 0.0;
    double sum_sq_r = 0.0;

    std::size_t done = 0u;
    while (done < num_frames) {
        std::size_t chunk = std::min(num_frames - done, kMaxBlockFrames);

        // Split cleanly at loop_end_ so audio wraps sample-accurately mid-block
        if (transport_.isPlaying() && transport_.isLoopEnabled() &&
            transport_.loopEnd() > transport_.loopStart()) {
            const std::uint64_t pos = transport_.playheadSamples();
            const std::uint64_t loop_end = transport_.loopEnd();
            if (pos < loop_end && pos + chunk > loop_end) {
                chunk = static_cast<std::size_t>(loop_end - pos);
            }
        }

        renderSubBlock(out_interleaved + done * 2u, chunk, peak_l, peak_r, sum_sq_l, sum_sq_r);
        done += chunk;
    }

    const float inv_n = 1.0f / static_cast<float>(num_frames);
    telemetry_.playhead_samples.store(transport_.playheadSamples(), std::memory_order_relaxed);
    telemetry_.is_playing.store(transport_.isPlaying(), std::memory_order_relaxed);
    telemetry_.loop_enabled.store(transport_.isLoopEnabled(), std::memory_order_relaxed);
    telemetry_.loop_start_samples.store(transport_.loopStart(), std::memory_order_relaxed);
    telemetry_.loop_end_samples.store(transport_.loopEnd(), std::memory_order_relaxed);
    telemetry_.bpm.store(transport_.bpm(), std::memory_order_relaxed);
    telemetry_.time_sig_num.store(transport_.timeSigNum(), std::memory_order_relaxed);
    telemetry_.time_sig_den.store(transport_.timeSigDen(), std::memory_order_relaxed);

    telemetry_.master_peak_l.store(peak_l, std::memory_order_relaxed);
    telemetry_.master_peak_r.store(peak_r, std::memory_order_relaxed);
    telemetry_.master_rms_l.store(std::sqrt(static_cast<float>(sum_sq_l) * inv_n), std::memory_order_relaxed);
    telemetry_.master_rms_r.store(std::sqrt(static_cast<float>(sum_sq_r) * inv_n), std::memory_order_relaxed);
    if (peak_l >= 1.0f) telemetry_.master_clip_l.store(true, std::memory_order_relaxed);
    if (peak_r >= 1.0f) telemetry_.master_clip_r.store(true, std::memory_order_relaxed);

    const auto t1 = std::chrono::steady_clock::now();
    const double elapsed_sec = std::chrono::duration<double>(t1 - t0).count();
    const double budget_sec = static_cast<double>(num_frames) / static_cast<double>(transport_.sampleRate());
    if (budget_sec > 0.0) {
        const float load = static_cast<float>((elapsed_sec / budget_sec) * 100.0);
        telemetry_.cpu_load_pct.store(load, std::memory_order_relaxed);
        if (load > 100.0f) telemetry_.xrun_count.fetch_add(1u, std::memory_order_relaxed);
    }
}

} // namespace melovio::engine

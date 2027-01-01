#include "MidiRenderWorker.hpp"

#include "InstrumentFactory.hpp"

#include <wauvio/midi.hpp>

#include <algorithm>
#include <cmath>

namespace melovio::engine {

MidiRenderWorker::MidiRenderWorker() {
    // An imported file can have 16 parts or more; leave a core for the interface and one for playback.
    const unsigned n = std::clamp(std::thread::hardware_concurrency(), 3u, 6u) - 2u;
    for (unsigned i = 0u; i < n; ++i) workers_.emplace_back(&MidiRenderWorker::workerLoop, this);
}

MidiRenderWorker::~MidiRenderWorker() {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        stop_ = true;
    }
    cv_.notify_all();
    for (auto& w : workers_) w.join();
}

void MidiRenderWorker::requestTrackRender(std::uint64_t track_id,
                                          const melovio::state::MidiTrackData& midi,
                                          std::uint32_t sample_rate) {
    Job j;
    j.track_id = track_id;
    j.version = midi.content_version;
    j.sample_rate = sample_rate;
    j.midi = midi;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        latest_version_[track_id] = midi.content_version;
        track_busy_[track_id] = true;
        // Coalesce any existing queued job for the same track
        bool replaced = false;
        for (auto& existing : queue_) {
            if (existing.track_id == track_id) {
                existing = std::move(j);
                replaced = true;
                break;
            }
        }
        if (!replaced) queue_.push_back(std::move(j));
    }
    cv_.notify_one();
}

bool MidiRenderWorker::isTrackRendering(std::uint64_t track_id) const {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = track_busy_.find(track_id);
    return (it != track_busy_.end()) && it->second;
}

std::vector<MidiRenderResult> MidiRenderWorker::pollCompleted() {
    std::lock_guard<std::mutex> lk(mtx_);
    std::vector<MidiRenderResult> out;
    out.swap(completed_);
    return out;
}

MidiRenderResult MidiRenderWorker::renderTrackSync(std::uint64_t track_id,
                                                   const melovio::state::MidiTrackData& midi,
                                                   std::uint32_t sample_rate) {
    MidiRenderResult res;
    res.track_id = track_id;
    res.content_version = midi.content_version;
    const int sr = (sample_rate > 0u) ? static_cast<int>(sample_rate) : 48000;

    try {
        const TrackSound sound = makeTrackSound(midi);
        res.warning = sound.problem;

        // Wauvio's own MIDI renderer plays the track, so notes sound the same as in an imported file.
        wauvio::midi::track::MidiMusic music;
        music.gm_levels = midi.gm_levels;
        music.parts.emplace_back();
        auto& part = music.parts.back();
        part.instrument = sound.instrument;
        part.drum_kit = sound.kit;
        part.is_percussion = sound.kit != nullptr;
        part.notes.reserve(midi.notes.size());
        for (const auto& n : midi.notes) {
            if (n.duration_sec <= 0.005 || n.velocity <= 0.0f) continue;
            wauvio::midi::track::ResolvedNote r;
            r.t = std::max(0.0, n.start_sec);
            r.dur = n.duration_sec;
            r.midi_note = std::clamp(n.midi_note, 0, 127);
            r.strength = wauvio::music::split_velocity(n.velocity, r.dyn);
            r.expression = n.expression;
            r.volume = n.volume;
            r.pan = std::clamp(n.pan, -1.0f, 1.0f);
            r.articulation = static_cast<wauvio::music::Articulation>(n.articulation);
            r.glide_from_midi = n.glide_from;
            r.pitch_bend_semitones = n.bend;
            r.pitch_bend_curve = n.bend_curve;
            r.level_curve = n.level_curve;
            music.duration_seconds = std::max(music.duration_seconds, r.t + r.dur);
            part.notes.push_back(std::move(r));
        }
        std::stable_sort(part.notes.begin(), part.notes.end(), [](const auto& a, const auto& b) { return a.t < b.t; });
        // Sounds may ring on for a while after the last note is let go.
        const std::size_t total = music.total_samples(sr) + static_cast<std::size_t>(4 * sr);
        wauvio::StereoBuffer mix = music.render_part(0u, sr, total);
        std::size_t end = mix.size();
        while (end > 1u && std::fabs(mix.L[end - 1u]) < 1e-5f && std::fabs(mix.R[end - 1u]) < 1e-5f) --end;
        mix.resize(end);

        auto asset = std::make_shared<melovio::state::AudioAsset>();
        asset->display_name = sound.name + " (MIDI)";
        asset->sample_rate = static_cast<std::uint32_t>(sr);
        asset->assign(std::move(mix));
        res.asset = std::move(asset);
    } catch (const std::exception& e) {
        res.error = e.what();
    } catch (...) {
        res.error = "Unknown MIDI synthesis error";
    }

    return res;
}

void MidiRenderWorker::workerLoop() {
    while (true) {
        Job job;
        {
            std::unique_lock<std::mutex> lk(mtx_);
            cv_.wait(lk, [&] { return stop_ || !queue_.empty(); });
            if (stop_) return;
            job = std::move(queue_.front());
            queue_.pop_front();

            auto it = latest_version_.find(job.track_id);
            if (it != latest_version_.end() && job.version < it->second) continue;
        }

        MidiRenderResult res;
        try {
            res = renderTrackSync(job.track_id, job.midi, job.sample_rate);
        } catch (const std::exception& e) {
            res.track_id = job.track_id;
            res.content_version = job.version;
            res.error = e.what();
        } catch (...) {
            res.track_id = job.track_id;
            res.content_version = job.version;
            res.error = "Unhandled worker exception";
        }

        {
            std::lock_guard<std::mutex> lk(mtx_);
            auto it = latest_version_.find(job.track_id);
            const bool is_stale = (it != latest_version_.end() && job.version < it->second);
            if (!is_stale) {
                track_busy_[job.track_id] = false;
                completed_.push_back(std::move(res));
            }
        }
    }
}

} // namespace melovio::engine

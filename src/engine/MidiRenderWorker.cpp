#include "MidiRenderWorker.hpp"

#include <wauvio/compose.hpp>
#include <wauvio/ext.hpp>
#include <wauvio/ext/tools/instrument_catalog.hpp>
#include <wauvio/sf2.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <type_traits>
#include <unordered_map>

namespace melovio::engine {

namespace {

template <typename T>
wauvio::music::InstrumentPtr makeInstForCatalog() {
    if constexpr (std::is_base_of_v<wauvio::music::Instrument, T>) {
        return std::make_shared<T>();
    } else if constexpr (std::is_base_of_v<wauvio::music::DrumKit, T>) {
        return std::make_shared<wauvio::compose::DrumKitInstrument>(std::make_shared<T>());
    } else {
        return nullptr;
    }
}

wauvio::music::InstrumentPtr createNamedInstrument(const std::string& name) {
    static const std::unordered_map<std::string, std::function<wauvio::music::InstrumentPtr()>> map = [] {
        std::unordered_map<std::string, std::function<wauvio::music::InstrumentPtr()>> m;
#define MELOVIO_MAP_INST(fam, cls, base) m[#cls] = &makeInstForCatalog<wauvio::instruments::cls>;
        WAUVIO_CLASS_CATALOG(MELOVIO_MAP_INST)
#undef MELOVIO_MAP_INST
        return m;
    }();
    auto it = map.find(name);
    if (it != map.end()) return it->second();
    return std::make_shared<wauvio::instruments::AcousticGrandPiano>();
}

struct CachedSf2 {
    std::filesystem::file_time_type mtime{};
    std::shared_ptr<wauvio::sf2::SoundFont> sf;
};

std::shared_ptr<wauvio::sf2::SoundFont> loadCachedSoundFont(const std::string& path) {
    static std::mutex cache_mtx;
    static std::unordered_map<std::string, CachedSf2> cache;

    std::error_code ec;
    const auto mtime = std::filesystem::last_write_time(path, ec);
    {
        std::lock_guard<std::mutex> lk(cache_mtx);
        auto it = cache.find(path);
        if (it != cache.end() && !ec && it->second.mtime == mtime && it->second.sf) {
            return it->second.sf;
        }
    }

    auto loaded = std::make_shared<wauvio::sf2::SoundFont>(path);
    {
        std::lock_guard<std::mutex> lk(cache_mtx);
        if (cache.size() >= 4u) cache.clear(); // Keep bounded memory footprint
        cache[path] = CachedSf2{mtime, loaded};
    }
    return loaded;
}

} // namespace

MidiRenderWorker::MidiRenderWorker()
    : worker_(&MidiRenderWorker::workerLoop, this) {}

MidiRenderWorker::~MidiRenderWorker() {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        stop_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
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
        wauvio::music::InstrumentPtr inst;
        if (!midi.sf2_path.empty()) {
            if (auto sf = loadCachedSoundFont(midi.sf2_path)) {
                inst = sf->create_instrument(midi.sf2_bank, 0, midi.sf2_program);
            }
        }
        if (!inst) {
            inst = createNamedInstrument(midi.instrument_name);
        }

        wauvio::seq::MasterBus bus(sr);
        for (const auto& n : midi.notes) {
            if (n.duration_sec <= 0.005) continue;
            wauvio::music::Note wn(n.midi_note, n.duration_sec,
                                   wauvio::music::velocity_to_dynamics(n.velocity));
            wauvio::StereoBuffer nb = inst->play(wn, sr).audio;
            bus.schedule(std::move(nb), std::max(0.0, n.start_sec), 1.0f);
        }

        wauvio::StereoBuffer mix = bus.mix_stereo();
        if (mix.L.empty()) mix.resize(1u, 0.0f);

        auto asset = std::make_shared<melovio::state::AudioAsset>();
        asset->display_name = midi.instrument_name + " (MIDI)";
        asset->sample_rate = static_cast<std::uint32_t>(sr);
        asset->left = std::move(mix.L);
        asset->right = std::move(mix.R);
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

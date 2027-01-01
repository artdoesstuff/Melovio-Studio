#pragma once

#include "../state/ProjectState.hpp"

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace melovio::engine {

struct MidiRenderResult {
    std::uint64_t track_id = 0;
    std::uint64_t content_version = 0;
    std::shared_ptr<melovio::state::AudioAsset> asset;
    std::string error;
    std::string warning;   ///< e.g. a missing SoundFont that a piano plays for
};

/// Renders MIDI tracks in the background. See InstrumentFactory for what they can play with.
class MidiRenderWorker {
public:
    MidiRenderWorker();
    ~MidiRenderWorker();

    MidiRenderWorker(const MidiRenderWorker&) = delete;
    MidiRenderWorker& operator=(const MidiRenderWorker&) = delete;

    void requestTrackRender(std::uint64_t track_id,
                            const melovio::state::MidiTrackData& midi,
                            std::uint32_t sample_rate);

    bool isTrackRendering(std::uint64_t track_id) const;
    std::vector<MidiRenderResult> pollCompleted();

    static MidiRenderResult renderTrackSync(std::uint64_t track_id,
                                            const melovio::state::MidiTrackData& midi,
                                            std::uint32_t sample_rate);

private:
    struct Job {
        std::uint64_t track_id = 0;
        std::uint64_t version = 0;
        std::uint32_t sample_rate = 48000u;
        melovio::state::MidiTrackData midi;
    };

    void workerLoop();

    mutable std::mutex mtx_;
    std::condition_variable cv_;
    bool stop_ = false;
    std::deque<Job> queue_;
    std::unordered_map<std::uint64_t, std::uint64_t> latest_version_;
    std::unordered_map<std::uint64_t, bool> track_busy_;
    std::vector<MidiRenderResult> completed_;
    std::vector<std::thread> workers_;
};

} // namespace melovio::engine

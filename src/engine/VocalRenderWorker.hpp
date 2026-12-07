#pragma once

#include "../state/ProjectState.hpp"
#include <melovio/format/mvc_schema.hpp>

#include <atomic>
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

struct VocalRenderResult {
    std::uint64_t track_id = 0;        ///< 0 for Voice Creator audition preview
    std::uint64_t content_version = 0;
    bool is_preview = false;
    std::shared_ptr<melovio::state::AudioAsset> asset;
    std::vector<std::string> diagnostics;
    std::string error;
};

/// Asynchronous background synthesis worker for Yune V3 vocal tracks and .mvc Voice Creator previews.
class VocalRenderWorker {
public:
    VocalRenderWorker();
    ~VocalRenderWorker();

    VocalRenderWorker(const VocalRenderWorker&) = delete;
    VocalRenderWorker& operator=(const VocalRenderWorker&) = delete;

    /// Queues a background render for a VocalSynth track (cancels older pending renders for the same track).
    void requestTrackRender(std::uint64_t track_id,
                            const melovio::state::VocalTrackData& vocal,
                            double bpm,
                            std::uint32_t sample_rate);

    /// Queues an audition render for Melovio Voice Creator (.mvc).
    void requestVoicePreview(const melovio::format::MvcVoice& mvc,
                             const std::string& lyric_phrase,
                             double bpm,
                             std::uint32_t sample_rate);

    bool isTrackRendering(std::uint64_t track_id) const;
    bool isPreviewRendering() const noexcept { return preview_busy_.load(std::memory_order_relaxed); }

    /// Polls completed synthesis jobs on the main UI thread.
    std::vector<VocalRenderResult> pollCompleted();

    /// Synchronous render helper (used by worker thread and unit tests).
    static VocalRenderResult renderTrackSync(std::uint64_t track_id,
                                             const melovio::state::VocalTrackData& vocal,
                                             double bpm,
                                             std::uint32_t sample_rate);

    static VocalRenderResult renderPreviewSync(const melovio::format::MvcVoice& mvc,
                                               const std::string& lyric_phrase,
                                               double bpm,
                                               std::uint32_t sample_rate);

private:
    struct Job {
        bool is_preview = false;
        std::uint64_t track_id = 0;
        std::uint64_t version = 0;
        double bpm = 120.0;
        std::uint32_t sample_rate = 48000u;
        melovio::state::VocalTrackData vocal;
        melovio::format::MvcVoice mvc;
        std::string preview_lyric;
    };

    void workerLoop();

    mutable std::mutex mtx_;
    std::condition_variable cv_;
    bool stop_ = false;
    std::deque<Job> queue_;
    std::unordered_map<std::uint64_t, std::uint64_t> latest_requested_version_;
    std::unordered_map<std::uint64_t, bool> track_busy_;
    std::atomic<bool> preview_busy_{false};
    std::vector<VocalRenderResult> completed_;
    std::thread worker_;
};

} // namespace melovio::engine

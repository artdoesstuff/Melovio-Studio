#pragma once

#include "../state/ProjectState.hpp"

#include <wauvio/fx/mastering/master.hpp>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace melovio::engine {

struct ExportOptions {
    std::string output_path;
    int bit_depth = 24;             ///< 16, 24, or 32 (float)
    std::uint32_t sample_rate = 48000u;
    bool export_stems = false;
    bool apply_mastering = false;
    wauvio::fx::MasterSettings master_settings =
        wauvio::fx::MasterSettings::for_preset(wauvio::fx::MasterPreset::Clean);
    melovio::state::ExportMetadata metadata;
};

/// The mastering settings of a project in Wauvio's terms.
wauvio::fx::MasterSettings masterSettings(const melovio::state::MasterData& mastering);

/// Writes artist/credit metadata to a WAV file (RIFF LIST/INFO + ID3v2.4 `id3 ` chunk) while preserving Wauvio's `wauv` chunk and `ISFT`/`ICMT`.
bool writeWavMetadata(const std::string& wav_path,
                      const melovio::state::ExportMetadata& meta,
                      std::string* err_out = nullptr);

/// Offline mixdown & stem bounce engine with thread-safe status & atomic progress reporting.
class OfflineExporter {
public:
    OfflineExporter() = default;
    ~OfflineExporter();

    bool startExport(const melovio::state::Project& project, const ExportOptions& opts);
    bool isRunning() const noexcept { return running_.load(std::memory_order_relaxed); }
    float progress() const noexcept { return progress_.load(std::memory_order_relaxed); }
    bool finishedOk() const noexcept { return ok_.load(std::memory_order_relaxed); }
    std::string statusText() const;

    /// The whole song as audio, exactly as it is exported. Writes the stems next to `output_path` when they are wanted.
    static wauvio::StereoBuffer mixDown(const melovio::state::Project& project, const ExportOptions& opts,
                                        std::atomic<float>* progress_out = nullptr);

    static bool exportSync(const melovio::state::Project& project,
                           const ExportOptions& opts,
                           std::atomic<float>* progress_out = nullptr,
                           std::string* err_out = nullptr);

private:
    std::thread worker_;
    std::atomic<bool> running_{false};
    std::atomic<bool> ok_{false};
    std::atomic<float> progress_{0.0f};
    mutable std::mutex status_mtx_;
    std::string status_;
};

} // namespace melovio::engine

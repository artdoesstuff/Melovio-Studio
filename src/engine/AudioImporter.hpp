#pragma once

#include "../state/ProjectState.hpp"

#include <cstdint>
#include <memory>
#include <string>

namespace melovio::engine {

struct ImportResult {
    std::shared_ptr<melovio::state::AudioAsset> asset;
    std::string error;
    bool ok() const noexcept { return asset != nullptr; }
};

/// Loads WAV natively via Wauvio-CPP (wauvio::fx::read_wav) and falls back to FFmpeg for MP3/FLAC/OGG/M4A.
ImportResult importAudioFile(const std::string& path, std::uint32_t target_sample_rate);

} // namespace melovio::engine

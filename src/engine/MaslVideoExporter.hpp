#pragma once

#include "../state/ProjectState.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

namespace melovio::engine {

struct VideoExportConfig {
    std::string output_mp4;
    std::uint32_t width = 1280u;
    std::uint32_t height = 720u;
    float fps = 60.0f;
    std::string audio_path;
    bool delete_audio_on_close = false;
    melovio::state::ExportMetadata metadata;
};

/// Pipes top-down RGBA8 video frames straight to FFmpeg (H.264 MP4 + optional audio mux + metadata).
class MaslVideoPipe {
public:
    MaslVideoPipe() = default;
    ~MaslVideoPipe();

    MaslVideoPipe(const MaslVideoPipe&) = delete;
    MaslVideoPipe& operator=(const MaslVideoPipe&) = delete;

    static bool isFfmpegAvailable();
    static std::string buildFfmpegCommand(const VideoExportConfig& cfg);

    bool open(const VideoExportConfig& cfg, std::string& err_out);
    bool writeRgbaFrame(const std::uint8_t* top_down_rgba, std::size_t byte_count, std::string& err_out);
    bool close(std::string& err_out);
    bool isOpen() const noexcept { return pipe_ != nullptr; }

private:
    FILE* pipe_ = nullptr;
    VideoExportConfig cfg_{};
};

} // namespace melovio::engine

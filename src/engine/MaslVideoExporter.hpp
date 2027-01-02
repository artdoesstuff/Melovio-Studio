#pragma once

#include "../platform/ChildProcess.hpp"
#include "../state/ProjectState.hpp"

#include <array>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace melovio::engine {

enum class VideoCodec { H264 = 0, H265, ProRes, Vp9 };
inline constexpr std::array<const char*, 4> kVideoCodecNames = {"H.264 (.mp4)", "H.265 (.mp4)", "ProRes 4444 (.mov)", "VP9 (.webm)"};
const char* videoCodecExtension(VideoCodec codec) noexcept;

struct VideoExportConfig {
    std::string output_mp4;             ///< any of the endings above
    std::uint32_t width = 1280u;        ///< of the frames that are written
    std::uint32_t height = 720u;
    std::uint32_t out_height = 0u;      ///< 0 = as written; else the picture is scaled to this height
    float fps = 60.0f;
    VideoCodec codec = VideoCodec::H264;
    int crf = 18;                       ///< lower is better and larger; not for ProRes
    double duration_sec = 0.0;          ///< 0 = not known. The audio is filled up with silence to this length
    std::string audio_path;
    double audio_start_sec = 0.0;       ///< where in the video the audio begins; negative leaves out its beginning
    bool delete_audio_on_close = false;
    melovio::state::ExportMetadata metadata;
};

/// Sends top-down RGBA8 frames to FFmpeg. A thread of its own does the writing, so a slow encoder doesn't hold up the window.
class MaslVideoPipe {
public:
    MaslVideoPipe() = default;
    ~MaslVideoPipe();

    MaslVideoPipe(const MaslVideoPipe&) = delete;
    MaslVideoPipe& operator=(const MaslVideoPipe&) = delete;

    static bool isFfmpegAvailable();
    static std::vector<std::string> ffmpegArguments(const VideoExportConfig& cfg);

    bool open(const VideoExportConfig& cfg, std::string& err_out);
    /// True while another frame can be taken without waiting.
    bool ready();
    bool writeRgbaFrame(const std::uint8_t* top_down_rgba, std::size_t byte_count, std::string& err_out);
    bool close(std::string& err_out);
    /// Ends the encoder and removes the unfinished file.
    void cancel();
    bool isOpen() const noexcept { return open_; }

private:
    void writeLoop();
    void joinWriter();

    static constexpr std::size_t kQueue = 4u;
    melovio::platform::ChildProcess ffmpeg_;
    VideoExportConfig cfg_{};
    bool open_ = false;

    std::thread writer_;
    std::mutex mtx_;
    std::condition_variable cv_;
    std::deque<std::vector<std::uint8_t>> queue_;
    std::vector<std::vector<std::uint8_t>> spare_;
    bool last_ = false;
    bool broken_ = false;
};

} // namespace melovio::engine

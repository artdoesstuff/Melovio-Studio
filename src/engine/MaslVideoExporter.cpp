#include "MaslVideoExporter.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <utility>

namespace melovio::engine {

namespace {
std::string number(double v) {
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%.6f", v);
    return buf;
}

std::filesystem::path filePath(const std::string& utf8) {
    return std::filesystem::path(reinterpret_cast<const char8_t*>(utf8.c_str()));
}
} // namespace

const char* videoCodecExtension(VideoCodec codec) noexcept {
    switch (codec) {
        case VideoCodec::ProRes: return ".mov";
        case VideoCodec::Vp9:    return ".webm";
        default:                 return ".mp4";
    }
}

MaslVideoPipe::~MaslVideoPipe() { cancel(); }

bool MaslVideoPipe::isFfmpegAvailable() {
    return melovio::platform::ChildProcess::run({"ffmpeg", "-version"}) == 0;
}

std::vector<std::string> MaslVideoPipe::ffmpegArguments(const VideoExportConfig& cfg) {
    const std::uint32_t w = std::max<std::uint32_t>(2u, cfg.width);
    const std::uint32_t h = std::max<std::uint32_t>(2u, cfg.height);
    const float fps = std::clamp(cfg.fps > 0.0f ? cfg.fps : 60.0f, 1.0f, 240.0f);
    const bool prores = cfg.codec == VideoCodec::ProRes;
    const bool vp9 = cfg.codec == VideoCodec::Vp9;

    std::vector<std::string> a = {"ffmpeg", "-y", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "rgba",
                                  "-s", std::to_string(w) + "x" + std::to_string(h), "-r", number(fps), "-i", "-"};
    const auto add = [&](std::initializer_list<std::string> more) { a.insert(a.end(), more); };

    const bool audio = !cfg.audio_path.empty();
    if (audio) {
        if (cfg.audio_start_sec < 0.0) add({"-ss", number(-cfg.audio_start_sec)});
        else if (cfg.audio_start_sec > 0.0) add({"-itsoffset", number(cfg.audio_start_sec)});
        add({"-i", cfg.audio_path, "-map", "0:v:0", "-map", "1:a:0"});
    }

    // FFmpeg would take HD colours for SD ones unless it is told which matrix to use.
    std::string vf;
    if (cfg.out_height > 0u && cfg.out_height != h) vf += "scale=-2:" + std::to_string(cfg.out_height / 2u * 2u) + ":flags=lanczos,";
    vf += "pad=ceil(iw/2)*2:ceil(ih/2)*2,scale=out_color_matrix=bt709:out_range=tv";
    add({"-vf", vf, "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709", "-color_range", "tv"});

    const std::string crf = std::to_string(std::clamp(cfg.crf, 0, 51));
    switch (cfg.codec) {
        case VideoCodec::H264: add({"-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "veryfast", "-crf", crf}); break;
        case VideoCodec::H265: add({"-c:v", "libx265", "-pix_fmt", "yuv420p", "-preset", "fast", "-crf", crf, "-tag:v", "hvc1", "-x265-params", "log-level=error"}); break;
        case VideoCodec::ProRes: add({"-c:v", "prores_ks", "-profile:v", "4444", "-pix_fmt", "yuva444p10le"}); break;
        case VideoCodec::Vp9: add({"-c:v", "libvpx-vp9", "-pix_fmt", "yuv420p", "-b:v", "0", "-crf", crf, "-row-mt", "1", "-deadline", "good", "-cpu-used", "4"}); break;
    }
    if (audio) {
        // The picture sets the length: shorter audio is filled up with silence, longer audio is cut.
        add({"-af", "apad"});
        if (prores) add({"-c:a", "pcm_s16le"});
        else if (vp9) add({"-c:a", "libopus", "-b:a", "192k"});
        else add({"-c:a", "aac", "-b:a", "256k"});
        if (cfg.duration_sec > 0.0) add({"-t", number(cfg.duration_sec)});
        else add({"-shortest"});
    }

    const auto meta = [&](const char* key, const std::string& value) {
        if (!value.empty()) add({"-metadata", std::string(key) + "=" + value});
    };
    meta("title", cfg.metadata.title);
    meta("artist", cfg.metadata.artist);
    meta("album", cfg.metadata.album);
    meta("album_artist", cfg.metadata.album_artist);
    meta("composer", cfg.metadata.composer);
    meta("genre", cfg.metadata.genre);
    meta("date", cfg.metadata.year);
    meta("comment", cfg.metadata.comment);
    meta("copyright", cfg.metadata.copyright);

    if (!vp9) add({"-movflags", "+faststart"});
    // A name that starts with "-" would be taken for an option.
    add({cfg.output_mp4.rfind('-', 0) == 0 ? "./" + cfg.output_mp4 : cfg.output_mp4});
    return a;
}

bool MaslVideoPipe::open(const VideoExportConfig& cfg, std::string& err_out) {
    if (open_) {
        err_out = "Video export pipe is already open.";
        return false;
    }
    if (cfg.output_mp4.empty()) {
        err_out = "The video has no file name.";
        return false;
    }
    if (!isFfmpegAvailable()) {
        err_out = "FFmpeg was not found. Install it to export videos.";
        return false;
    }
    if (!ffmpeg_.start(ffmpegArguments(cfg), err_out)) return false;
    cfg_ = cfg;
    open_ = true;
    last_ = broken_ = false;
    queue_.clear();
    writer_ = std::thread(&MaslVideoPipe::writeLoop, this);
    return true;
}

void MaslVideoPipe::writeLoop() {
    for (;;) {
        std::vector<std::uint8_t> frame;
        {
            std::unique_lock<std::mutex> lk(mtx_);
            cv_.wait(lk, [&] { return last_ || broken_ || !queue_.empty(); });
            if (broken_ || queue_.empty()) return;
            frame = std::move(queue_.front());
            queue_.pop_front();
        }
        const bool ok = ffmpeg_.write(frame.data(), frame.size());
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (!ok) broken_ = true;
            spare_.push_back(std::move(frame));
        }
        cv_.notify_all();
        if (!ok) return;
    }
}

bool MaslVideoPipe::ready() {
    std::lock_guard<std::mutex> lk(mtx_);
    return broken_ || queue_.size() < kQueue;
}

bool MaslVideoPipe::writeRgbaFrame(const std::uint8_t* top_down_rgba, std::size_t byte_count, std::string& err_out) {
    if (!open_ || !top_down_rgba || byte_count != static_cast<std::size_t>(cfg_.width) * cfg_.height * 4u) {
        err_out = "The frame doesn't fit the video.";
        return false;
    }
    {
        std::unique_lock<std::mutex> lk(mtx_);
        cv_.wait(lk, [&] { return broken_ || queue_.size() < kQueue; });
        if (broken_) {
            err_out = "FFmpeg stopped early.";
            return false;
        }
        std::vector<std::uint8_t> frame;
        if (!spare_.empty()) { frame = std::move(spare_.back()); spare_.pop_back(); }
        frame.assign(top_down_rgba, top_down_rgba + byte_count);
        queue_.push_back(std::move(frame));
    }
    cv_.notify_all();
    return true;
}

void MaslVideoPipe::joinWriter() {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        last_ = true;
    }
    cv_.notify_all();
    if (writer_.joinable()) writer_.join();
    queue_.clear();
    spare_.clear();
}

bool MaslVideoPipe::close(std::string& err_out) {
    if (!open_) return true;
    joinWriter();
    const int rc = ffmpeg_.finish();
    open_ = false;
    std::error_code ec;
    if (cfg_.delete_audio_on_close && !cfg_.audio_path.empty()) std::filesystem::remove(filePath(cfg_.audio_path), ec);
    cfg_ = {};
    if (rc != 0) err_out = "FFmpeg ended with error " + std::to_string(rc) + ".";
    return rc == 0;
}

void MaslVideoPipe::cancel() {
    if (!open_) return;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        broken_ = true;
    }
    // The writer may be waiting for FFmpeg to read, so FFmpeg has to end first.
    cv_.notify_all();
    ffmpeg_.stopReading();
    joinWriter();
    ffmpeg_.finish();
    open_ = false;
    std::error_code ec;
    if (cfg_.delete_audio_on_close && !cfg_.audio_path.empty()) std::filesystem::remove(filePath(cfg_.audio_path), ec);
    std::filesystem::remove(filePath(cfg_.output_mp4), ec);
    cfg_ = {};
}

} // namespace melovio::engine

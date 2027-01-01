#include "MaslVideoExporter.hpp"

#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

namespace melovio::engine {

namespace {

std::string shellQuote(const std::string& s) {
#ifdef _WIN32
    std::string out;
    out.reserve(s.size() + 2u);
    out.push_back('"');
    for (char c : s) {
        if (c == '"') out += "\\\"";
        else out.push_back(c);
    }
    out.push_back('"');
    return out;
#else
    std::string out;
    out.reserve(s.size() + 2u);
    out.push_back('\'');
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out.push_back(c);
    }
    out.push_back('\'');
    return out;
#endif
}

FILE* openWritePipe(const std::string& cmd) {
#ifdef _WIN32
    return _popen(cmd.c_str(), "wb");
#else
    return popen(cmd.c_str(), "w");
#endif
}

int closeWritePipe(FILE* p) {
#ifdef _WIN32
    return _pclose(p);
#else
    return pclose(p);
#endif
}

void addMetaFlag(std::string& cmd, const char* key, const std::string& val) {
    if (val.empty()) return;
    cmd += " -metadata " + shellQuote(std::string(key) + "=" + val);
}

} // namespace

MaslVideoPipe::~MaslVideoPipe() {
    if (pipe_) {
        std::string ignored;
        close(ignored);
    }
}

bool MaslVideoPipe::isFfmpegAvailable() {
#ifdef _WIN32
    const int rc = std::system("ffmpeg -version >NUL 2>&1");
#else
    const int rc = std::system("ffmpeg -version >/dev/null 2>&1");
#endif
    return rc == 0;
}

std::string MaslVideoPipe::buildFfmpegCommand(const VideoExportConfig& cfg) {
    const std::uint32_t w = std::max<std::uint32_t>(2u, cfg.width);
    const std::uint32_t h = std::max<std::uint32_t>(2u, cfg.height);
    const float fps = std::clamp(cfg.fps > 0.0f ? cfg.fps : 60.0f, 1.0f, 240.0f);

    char fps_buf[32];
    std::snprintf(fps_buf, sizeof(fps_buf), "%.3f", fps);

    std::string cmd = "ffmpeg -y -loglevel error"
                      " -f rawvideo -pix_fmt rgba"
                      " -s " + std::to_string(w) + "x" + std::to_string(h) +
                      " -r " + std::string(fps_buf) +
                      " -i -";

    if (!cfg.audio_path.empty()) {
        cmd += " -i " + shellQuote(cfg.audio_path);
    }

    cmd += " -vf \"pad=ceil(iw/2)*2:ceil(ih/2)*2\""
           " -c:v libx264 -pix_fmt yuv420p -preset veryfast -crf 18";

    if (!cfg.audio_path.empty()) {
        cmd += " -c:a aac -b:a 192k -shortest";
    }

    addMetaFlag(cmd, "title", cfg.metadata.title);
    addMetaFlag(cmd, "artist", cfg.metadata.artist);
    addMetaFlag(cmd, "album", cfg.metadata.album);
    addMetaFlag(cmd, "album_artist", cfg.metadata.album_artist);
    addMetaFlag(cmd, "composer", cfg.metadata.composer);
    addMetaFlag(cmd, "genre", cfg.metadata.genre);
    addMetaFlag(cmd, "date", cfg.metadata.year);
    addMetaFlag(cmd, "comment", cfg.metadata.comment);
    addMetaFlag(cmd, "copyright", cfg.metadata.copyright);

    cmd += " -movflags +faststart " + shellQuote(cfg.output_mp4);
    return cmd;
}

bool MaslVideoPipe::open(const VideoExportConfig& cfg, std::string& err_out) {
    if (pipe_) {
        err_out = "Video export pipe is already open.";
        return false;
    }
    if (cfg.output_mp4.empty()) {
        err_out = "Output MP4 path is empty.";
        return false;
    }
    if (!isFfmpegAvailable()) {
        err_out = "FFmpeg not found on PATH. Install ffmpeg to export MP4 video.";
        return false;
    }

#ifndef _WIN32
    std::signal(SIGPIPE, SIG_IGN);
#endif

    cfg_ = cfg;
    const std::string cmd = buildFfmpegCommand(cfg_);
    pipe_ = openWritePipe(cmd);
    if (!pipe_) {
        err_out = "Failed to spawn FFmpeg process.";
        return false;
    }
    return true;
}

bool MaslVideoPipe::writeRgbaFrame(const std::uint8_t* top_down_rgba, std::size_t byte_count, std::string& err_out) {
    if (!pipe_ || !top_down_rgba || byte_count == 0u) {
        err_out = "Video pipe is not open or frame buffer is empty.";
        return false;
    }
    const std::size_t written = std::fwrite(top_down_rgba, 1u, byte_count, pipe_);
    if (written != byte_count) {
        err_out = "FFmpeg pipe closed early while writing frame.";
        return false;
    }
    return true;
}

bool MaslVideoPipe::close(std::string& err_out) {
    bool ok = true;
    if (pipe_) {
        std::fflush(pipe_);
        const int rc = closeWritePipe(pipe_);
        pipe_ = nullptr;
        if (rc != 0) {
            err_out = "FFmpeg exited with status " + std::to_string(rc);
            ok = false;
        }
    }
    if (cfg_.delete_audio_on_close && !cfg_.audio_path.empty()) {
        std::error_code ec;
        std::filesystem::remove(cfg_.audio_path, ec);
    }
    cfg_ = {};
    return ok;
}

} // namespace melovio::engine

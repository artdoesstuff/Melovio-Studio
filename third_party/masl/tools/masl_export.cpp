#include "masl.h"
#include "ir/masl_ir.hpp"

#if defined(__APPLE__)
  #define GL_SILENCE_DEPRECATION
#endif
#include <GLFW/glfw3.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <deque>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
  #include <fcntl.h>
  #include <io.h>
#endif

namespace fs = std::filesystem;

namespace {

uint32_t png_crc32(const uint8_t* data, size_t len) {
    static uint32_t table[256];
    static bool initialized = false;
    if (!initialized) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            table[i] = c;
        }
        initialized = true;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        c = table[(c ^ data[i]) & 0xFFu] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu;
}

uint32_t png_adler32(const uint8_t* data, size_t len) {
    constexpr uint32_t MOD_ADLER = 65521u;
    uint32_t s1 = 1u;
    uint32_t s2 = 0u;
    for (size_t i = 0; i < len; ++i) {
        s1 = (s1 + data[i]) % MOD_ADLER;
        s2 = (s2 + s1) % MOD_ADLER;
    }
    return (s2 << 16) | s1;
}

void push_be32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >>  8) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >>  0) & 0xFFu));
}

void push_le16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>((v >> 0) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

void append_png_chunk(std::vector<uint8_t>& out,
                      const char type[4],
                      const uint8_t* payload,
                      size_t payload_len) {
    push_be32(out, static_cast<uint32_t>(payload_len));
    size_t type_offset = out.size();
    out.insert(out.end(), reinterpret_cast<const uint8_t*>(type),
               reinterpret_cast<const uint8_t*>(type) + 4);
    if (payload_len > 0 && payload != nullptr) {
        out.insert(out.end(), payload, payload + payload_len);
    }
    uint32_t crc = png_crc32(out.data() + type_offset, 4 + payload_len);
    push_be32(out, crc);
}

bool write_rgba_png(const fs::path& path,
                    uint32_t width,
                    uint32_t height,
                    const uint8_t* top_down_rgba) {
    const size_t row_bytes = static_cast<size_t>(width) * 4;
    const size_t raw_len   = static_cast<size_t>(height) * (1 + row_bytes);

    std::vector<uint8_t> raw_stream;
    raw_stream.reserve(raw_len);
    for (uint32_t y = 0; y < height; ++y) {
        raw_stream.push_back(0x00);
        const uint8_t* row = top_down_rgba + static_cast<size_t>(y) * row_bytes;
        raw_stream.insert(raw_stream.end(), row, row + row_bytes);
    }

    std::vector<uint8_t> zlib_stream;
    zlib_stream.reserve(raw_len + (raw_len / 65535 + 2) * 5 + 8);
    zlib_stream.push_back(0x78);
    zlib_stream.push_back(0x01);

    size_t offset = 0;
    while (offset < raw_stream.size()) {
        size_t remaining = raw_stream.size() - offset;
        uint16_t block_len = static_cast<uint16_t>(std::min<size_t>(65535, remaining));
        bool is_final = (offset + block_len == raw_stream.size());

        zlib_stream.push_back(is_final ? 0x01 : 0x00);
        push_le16(zlib_stream, block_len);
        push_le16(zlib_stream, static_cast<uint16_t>(~block_len));
        zlib_stream.insert(zlib_stream.end(),
                           raw_stream.begin() + static_cast<std::ptrdiff_t>(offset),
                           raw_stream.begin() + static_cast<std::ptrdiff_t>(offset + block_len));
        offset += block_len;
    }
    push_be32(zlib_stream, png_adler32(raw_stream.data(), raw_stream.size()));

    std::vector<uint8_t> png;
    png.reserve(zlib_stream.size() + 64);
    const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    png.insert(png.end(), sig, sig + 8);

    std::vector<uint8_t> ihdr;
    ihdr.reserve(13);
    push_be32(ihdr, width);
    push_be32(ihdr, height);
    ihdr.push_back(8);
    ihdr.push_back(6);
    ihdr.push_back(0);
    ihdr.push_back(0);
    ihdr.push_back(0);
    append_png_chunk(png, "IHDR", ihdr.data(), ihdr.size());
    append_png_chunk(png, "IDAT", zlib_stream.data(), zlib_stream.size());
    append_png_chunk(png, "IEND", nullptr, 0);

    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(png.data()),
              static_cast<std::streamsize>(png.size()));
    return out.good();
}

std::string read_text_file(const fs::path& path) {
    std::ifstream f(path);
    if (!f) return {};
    return std::string((std::istreambuf_iterator<char>(f)),
                        std::istreambuf_iterator<char>());
}

void upload_default_slot1_badge(masl_gl_renderer_t* gl) {
    constexpr uint32_t W = 64, H = 64;
    std::vector<uint8_t> rgba(W * H * 4);
    for (uint32_t y = 0; y < H; ++y) {
        for (uint32_t x = 0; x < W; ++x) {
            bool checker = ((x / 8) ^ (y / 8)) & 1;
            size_t i = (y * W + x) * 4;
            rgba[i + 0] = checker ? 226 : 36;
            rgba[i + 1] = checker ? 74  : 42;
            rgba[i + 2] = checker ? 51  : 54;
            rgba[i + 3] = 255;
        }
    }
    masl_gl_upload_image_rgba(gl, 1, W, H, rgba.data());
}

enum class ExportMode {
    None,
    PngSequence,
    FfmpegMp4,
    RawStdout,
    ContactSheet
};

struct ExportOptions {
    fs::path    script_path;
    ExportMode  mode             = ExportMode::None;
    fs::path    png_dir          = "out_frames";
    fs::path    mp4_path         = "output.mp4";
    fs::path    contact_path     = "contact_sheet.png";
    uint32_t    grid_cols        = 4;
    uint32_t    grid_rows        = 4;
    std::string ffmpeg_bin       = "ffmpeg";
    fs::path    audio_path;
    bool        has_audio        = false;
    float       audio_offset_sec = 0.0f;
    bool        has_audio_offset = false;
    bool        check_only       = false;
    bool        json_out         = false;
    float       safe_margin      = -1.0f;
    float       check_step       = 0.20f;
    uint32_t    workers          = 0;
    uint32_t    width            = 0;
    uint32_t    height           = 0;
    float       fps              = 0.0f;
    std::filesystem::path pack_path;
    float       start_sec        = 0.0f;
    float       duration_sec     = -1.0f;
    std::vector<std::pair<std::string, std::string>> vars;
};

void print_usage(const char* argv0) {
    std::fprintf(stderr,
        "Usage: %s <script.masl> [options]\n\n"
        "Output Modes (one required):\n"
        "  --mp4 <file.mp4>        Pipe raw RGBA frames directly to FFmpeg (H.264 yuv420p)\n"
        "  --png-dir <dir>         Render PNG frame sequence into <dir>\n"
        "  --contact-sheet <file>  Render a grid contact sheet PNG of sampled frames\n"
        "  --grid <CxR>            Contact sheet grid dimensions (default: 4x4)\n"
        "  --raw-stdout            Write raw top-down RGBA8 frames to stdout\n"
        "  --pack <file.msprt>     Write a particle pack: the script in one file, with its pictures in it\n"
        "  --check                 Compile and validate script without rendering\n"
        "  --safe-margin <px>      With --check, lint text glyph bounds against edge margin\n"
        "  --check-step <sec>      Sampling step for --safe-margin (default: 0.20s)\n"
        "  --json                  Emit machine-readable JSON for --check\n\n"
        "Render & Template Options:\n"
        "  --width <px>          Override output width\n"
        "  --height <px>         Override output height\n"
        "  --fps <rate>          Override framerate\n"
        "  --start <sec>         Start timestamp in seconds (default: 0.0)\n"
        "  --duration <sec>      Duration to render in seconds (default: full timeline)\n"
        "  --audio <file>        Supply/override audio track (MP3, WAV, FLAC, OGG)\n"
        "  --audio-offset <sec>  Audio sync offset in seconds (default: 0.0)\n"
        "  --ffmpeg-bin <path>   Path to ffmpeg executable (default: ffmpeg)\n"
        "  --workers <n>         Worker threads for PNG encoding (default: auto)\n"
        "  --var key=value       Override template variable (repeatable)\n",
        argv0);
}

bool parse_args(int argc, char** argv, ExportOptions& opts) {
    if (argc < 2) {
        print_usage(argv[0]);
        return false;
    }
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            print_usage(argv[0]);
            return false;
        } else if (arg == "--png-dir" && i + 1 < argc) {
            opts.mode = ExportMode::PngSequence;
            opts.png_dir = argv[++i];
        } else if (arg == "--mp4" && i + 1 < argc) {
            opts.mode = ExportMode::FfmpegMp4;
            opts.mp4_path = argv[++i];
        } else if (arg == "--pack" && i + 1 < argc) {
            opts.pack_path = argv[++i];
            opts.mode = ExportMode::ContactSheet;
        } else if (arg == "--raw-stdout") {
            opts.mode = ExportMode::RawStdout;
        } else if (arg == "--contact-sheet" && i + 1 < argc) {
            opts.mode = ExportMode::ContactSheet;
            opts.contact_path = argv[++i];
        } else if (arg == "--grid" && i + 1 < argc) {
            std::string g = argv[++i];
            auto x = g.find('x');
            if (x == std::string::npos) x = g.find('X');
            if (x != std::string::npos) {
                opts.grid_cols = std::max(1u, static_cast<uint32_t>(std::strtoul(g.substr(0, x).c_str(), nullptr, 10)));
                opts.grid_rows = std::max(1u, static_cast<uint32_t>(std::strtoul(g.substr(x + 1).c_str(), nullptr, 10)));
            }
        } else if (arg == "--check") {
            opts.check_only = true;
        } else if (arg == "--safe-margin" && i + 1 < argc) {
            opts.safe_margin = std::strtof(argv[++i], nullptr);
        } else if (arg == "--check-step" && i + 1 < argc) {
            opts.check_step = std::max(0.01f, std::strtof(argv[++i], nullptr));
        } else if (arg == "--json") {
            opts.json_out = true;
        } else if (arg == "--workers" && i + 1 < argc) {
            opts.workers = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        } else if (arg == "--width" && i + 1 < argc) {
            opts.width = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        } else if (arg == "--height" && i + 1 < argc) {
            opts.height = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        } else if (arg == "--fps" && i + 1 < argc) {
            opts.fps = std::strtof(argv[++i], nullptr);
        } else if (arg == "--start" && i + 1 < argc) {
            opts.start_sec = std::strtof(argv[++i], nullptr);
        } else if (arg == "--duration" && i + 1 < argc) {
            opts.duration_sec = std::strtof(argv[++i], nullptr);
        } else if (arg == "--audio" && i + 1 < argc) {
            opts.has_audio = true;
            opts.audio_path = argv[++i];
        } else if (arg == "--audio-offset" && i + 1 < argc) {
            opts.has_audio_offset = true;
            opts.audio_offset_sec = std::strtof(argv[++i], nullptr);
        } else if (arg == "--ffmpeg-bin" && i + 1 < argc) {
            opts.ffmpeg_bin = argv[++i];
        } else if (arg == "--var" && i + 1 < argc) {
            std::string kv = argv[++i];
            auto eq = kv.find('=');
            if (eq == std::string::npos || eq == 0) {
                std::fprintf(stderr, "Invalid --var format (expected key=value): %s\n", kv.c_str());
                return false;
            }
            opts.vars.emplace_back(kv.substr(0, eq), kv.substr(eq + 1));
        } else if (!arg.empty() && arg[0] != '-') {
            opts.script_path = arg;
        } else {
            std::fprintf(stderr, "Unknown or incomplete argument: %s\n", arg.c_str());
            print_usage(argv[0]);
            return false;
        }
    }
    if (opts.script_path.empty()) return false;
    if (!opts.check_only && opts.mode == ExportMode::None) {
        std::fprintf(stderr,
            "[masl_export] No output mode specified. Pass --mp4 <out.mp4>, --png-dir <dir>, "
            "--contact-sheet <out.png>, --raw-stdout, or --check.\n");
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    ExportOptions opts;
    if (!parse_args(argc, argv, opts)) {
        return 1;
    }

    std::string src = read_text_file(opts.script_path);
    if (src.empty()) {
        std::fprintf(stderr, "[masl_export] Failed to read script: %s\n",
                     opts.script_path.string().c_str());
        return 1;
    }

    if (opts.has_audio) {
        std::error_code ec;
        if (!fs::is_regular_file(opts.audio_path, ec)) {
            std::fprintf(stderr, "[masl_export] Audio file not found: %s\n",
                         opts.audio_path.string().c_str());
            return 1;
        }
    }

    masl_engine_t* engine = masl_create(16 * 1024 * 1024);
    for (const auto& kv : opts.vars) {
        masl_set_var(engine, kv.first.c_str(), kv.second.c_str());
    }
    if (opts.has_audio) {
        masl_set_audio(engine, opts.audio_path.string().c_str(),
                       opts.has_audio_offset ? opts.audio_offset_sec : 0.0f);
    } else if (opts.has_audio_offset) {
        masl_set_audio_offset(engine, opts.audio_offset_sec);
    }

    auto print_json_escaped = [](const std::string& s) {
        for (char c : s) {
            if (c == '"') std::printf("\\\"");
            else if (c == '\\') std::printf("\\\\");
            else if (c == '\n') std::printf("\\n");
            else if (c == '\r') std::printf("\\r");
            else if (c == '\t') std::printf("\\t");
            else std::putchar(c);
        }
    };
    auto parse_err_line = [](const std::string& err) -> int {
        if (err.rfind("Line ", 0) == 0) {
            int n = std::atoi(err.c_str() + 5);
            return n > 0 ? n : 1;
        }
        auto c1 = err.find(':');
        if (c1 != std::string::npos) {
            int n = std::atoi(err.c_str() + c1 + 1);
            if (n > 0) return n;
        }
        return 1;
    };

    std::string script_path_str = opts.script_path.string();
    if (!opts.pack_path.empty()) {
        const char* pack = masl_make_pack(engine, src.data(), src.size(), script_path_str.c_str());
        const bool  written = pack && (std::ofstream(opts.pack_path, std::ios::binary) << pack).good();
        if (!written) std::fprintf(stderr, "[masl_export] No pack was made: %s\n", pack ? "the file can't be written" : masl_get_error(engine));
        else std::fprintf(stderr, "[masl_export] Particle pack -> %s\n", opts.pack_path.string().c_str());
        masl_destroy(engine);
        return written ? 0 : 1;
    }
    if (!masl_compile_with_path(engine, src.data(), src.size(), script_path_str.c_str())) {
        std::string err = masl_get_error(engine) ? masl_get_error(engine) : "Compile error";
        if (opts.check_only && opts.json_out) {
            std::printf("{\"ok\":false,\"line\":%d,\"message\":\"", parse_err_line(err));
            print_json_escaped(err);
            std::printf("\"}\n");
        } else {
            std::fprintf(stderr, "[masl_export] Compile error: %s\n", err.c_str());
        }
        masl_destroy(engine);
        return 1;
    }

    masl_info_t info = masl_get_info(engine);
    if (opts.check_only) {
        uint32_t safe_violations = 0;
        uint32_t frames_linted   = 0;
        if (opts.safe_margin >= 0.0f) {
            const float end_t = (opts.duration_sec >= 0.0f)
                                    ? std::min(info.total_duration_sec, opts.start_sec + opts.duration_sec)
                                    : info.total_duration_sec;
            for (float t = opts.start_sec; t <= end_t + 1e-4f; t += opts.check_step) {
                float tc = std::min(t, std::max(0.0f, info.total_duration_sec - 0.001f));
                const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(engine, tc));
                if (!pkt) {
                    std::fprintf(stderr, "[masl_export] VM eval error at t=%.3fs: %s\n", tc, masl_get_error(engine));
                    masl_destroy(engine);
                    return 1;
                }
                ++frames_linted;
                for (uint32_t c = 0; c < pkt->command_count; ++c) {
                    const masl::DrawCmd& cmd = pkt->commands[c];
                    if (cmd.type != static_cast<uint32_t>(masl::PrimType::Glyph)) continue;
                    float alpha = static_cast<float>((cmd.fill_color >> 24) & 0xFFu) / 255.0f;
                    if (alpha < 0.22f) continue; // ignore decorative low-alpha watermarks
                    float x0 = cmd.geom[0], y0 = cmd.geom[1];
                    float x1 = x0 + cmd.geom[2], y1 = y0 + cmd.geom[3];
                    float a = cmd.xform[0], b = cmd.xform[1], cc = cmd.xform[2];
                    float d = cmd.xform[3], tx = cmd.xform[4], ty = cmd.xform[5];
                    float xs[4] = { a*x0 + cc*y0 + tx, a*x1 + cc*y0 + tx, a*x0 + cc*y1 + tx, a*x1 + cc*y1 + tx };
                    float ys[4] = { b*x0 + d*y0 + ty, b*x1 + d*y0 + ty, b*x0 + d*y1 + ty, b*x1 + d*y1 + ty };
                    float xmin = std::min({xs[0], xs[1], xs[2], xs[3]});
                    float xmax = std::max({xs[0], xs[1], xs[2], xs[3]});
                    float ymin = std::min({ys[0], ys[1], ys[2], ys[3]});
                    float ymax = std::max({ys[0], ys[1], ys[2], ys[3]});
                    if (xmin < opts.safe_margin || xmax > float(info.width) - opts.safe_margin ||
                        ymin < opts.safe_margin || ymax > float(info.height) - opts.safe_margin) {
                        if (!opts.json_out && safe_violations < 25) {
                            std::fprintf(stderr, "SAFE-MARGIN VIOLATION t=%6.2fs box=[%.1f..%.1f, %.1f..%.1f]\n",
                                         tc, xmin, xmax, ymin, ymax);
                        }
                        ++safe_violations;
                    }
                }
            }
        }
        if (opts.json_out) {
            std::printf("{\"ok\":%s,\"width\":%u,\"height\":%u,\"fps\":%.4f,\"duration\":%.4f,\"shots\":%u,\"assets\":%u,\"frames_linted\":%u,\"safe_margin_violations\":%u}\n",
                        safe_violations == 0 ? "true" : "false",
                        info.width, info.height, info.fps, info.total_duration_sec,
                        info.shot_count, info.asset_count, frames_linted, safe_violations);
        } else {
            std::printf("OK: %s (%ux%u @ %.2ffps, %.2fs, %u shots, %u assets",
                        script_path_str.c_str(), info.width, info.height,
                        info.fps, info.total_duration_sec, info.shot_count, info.asset_count);
            if (opts.safe_margin >= 0.0f) {
                std::printf(", %u frames linted, %u safe-margin violations", frames_linted, safe_violations);
            }
            std::printf(")\n");
        }
        masl_destroy(engine);
        return safe_violations > 0 ? 2 : 0;
    }
    const uint32_t out_w   = (opts.width > 0)  ? opts.width  : info.width;
    const uint32_t out_h   = (opts.height > 0) ? opts.height : info.height;
    const float    out_fps = (opts.fps > 0.0f) ? opts.fps    : info.fps;
    const float    total_d = (opts.duration_sec >= 0.0f)
                                 ? opts.duration_sec
                                 : std::max(0.0f, info.total_duration_sec - opts.start_sec);

    if (out_w == 0 || out_h == 0 || out_fps <= 0.0f) {
        std::fprintf(stderr, "[masl_export] Invalid output dimensions or FPS.\n");
        masl_destroy(engine);
        return 1;
    }

    const uint32_t frame_count = std::max<uint32_t>(
        1u, static_cast<uint32_t>(std::ceil(total_d * out_fps - 1e-6f)));

    if (!glfwInit()) {
        std::fprintf(stderr, "[masl_export] Failed to initialize GLFW.\n");
        masl_destroy(engine);
        return 1;
    }
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#if defined(__APPLE__)
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
#endif

    GLFWwindow* hidden_win = glfwCreateWindow(16, 16, "masl_export_offscreen", nullptr, nullptr);
    if (!hidden_win) {
        std::fprintf(stderr, "[masl_export] Failed to create offscreen OpenGL 3.3 context.\n");
        glfwTerminate();
        masl_destroy(engine);
        return 1;
    }
    glfwMakeContextCurrent(hidden_win);

    masl_gl_renderer_t* gl = masl_gl_create(out_w, out_h);
    upload_default_slot1_badge(gl);
    masl_gl_sync_assets(gl, engine);

    if (opts.mode == ExportMode::ContactSheet) {
        const uint32_t cols = std::max(1u, opts.grid_cols);
        const uint32_t rows = std::max(1u, opts.grid_rows);
        const uint32_t total_cells = cols * rows;
        const uint32_t cell_w = std::max(1u, out_w / cols);
        const uint32_t cell_h = std::max(1u, out_h / rows);
        const uint32_t sheet_w = cell_w * cols;
        const uint32_t sheet_h = cell_h * rows;
        std::vector<uint8_t> sheet(size_t(sheet_w) * size_t(sheet_h) * 4, 24);
        std::vector<uint8_t> frame_buf(size_t(out_w) * size_t(out_h) * 4);

        bool cs_ok = true;
        for (uint32_t idx = 0; idx < total_cells; ++idx) {
            const float frac = (total_cells > 1) ? (float(idx) + 0.5f) / float(total_cells) : 0.0f;
            const float t = opts.start_sec + frac * total_d;
            const void* packet = masl_eval_frame(engine, t);
            if (!packet) { cs_ok = false; break; }
            masl_gl_render(gl, packet);
            if (!masl_gl_readback_rgba(gl, frame_buf.data())) { cs_ok = false; break; }

            const uint32_t gx = (idx % cols) * cell_w;
            const uint32_t gy = (idx / cols) * cell_h;
            for (uint32_t dy = 0; dy < cell_h; ++dy) {
                const uint32_t sy = std::min(out_h - 1, (dy * out_h) / cell_h);
                for (uint32_t dx = 0; dx < cell_w; ++dx) {
                    const uint32_t sx = std::min(out_w - 1, (dx * out_w) / cell_w);
                    const uint8_t* sp = &frame_buf[(size_t(sy) * out_w + sx) * 4];
                    uint8_t* dp = &sheet[(size_t(gy + dy) * sheet_w + (gx + dx)) * 4];
                    if (dx == 0 || dy == 0) {
                        dp[0] = 30; dp[1] = 30; dp[2] = 36; dp[3] = 255;
                    } else {
                        dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2]; dp[3] = 255;
                    }
                }
            }
        }
        if (cs_ok) {
            cs_ok = write_rgba_png(opts.contact_path, sheet_w, sheet_h, sheet.data());
        }
        masl_gl_destroy(gl);
        glfwDestroyWindow(hidden_win);
        glfwTerminate();
        masl_destroy(engine);
        if (cs_ok) {
            std::fprintf(stderr, "[masl_export] Contact sheet (%ux%u, %ux%u grid) -> %s\n",
                         sheet_w, sheet_h, cols, rows, opts.contact_path.string().c_str());
            return 0;
        }
        std::fprintf(stderr, "[masl_export] Failed writing contact sheet: %s\n",
                     opts.contact_path.string().c_str());
        return 1;
    }

    FILE* pipe_out = nullptr;
    if (opts.mode == ExportMode::PngSequence) {
        std::error_code ec;
        fs::create_directories(opts.png_dir, ec);
    } else if (opts.mode == ExportMode::FfmpegMp4) {
        const char* audio_path_c = masl_get_audio_path(engine);
        const std::string audio_path = audio_path_c ? audio_path_c : "";
        const float audio_seek = opts.start_sec + masl_get_audio_offset(engine);

        std::ostringstream cmd_ss;
        cmd_ss << "\"" << opts.ffmpeg_bin << "\" -y -loglevel error "
               << "-f rawvideo -pixel_format rgba "
               << "-video_size " << out_w << "x" << out_h << " "
               << "-framerate " << out_fps << " -i - ";

        if (!audio_path.empty()) {
            if (audio_seek > 1e-4f) {
                cmd_ss << "-ss " << audio_seek << " ";
            } else if (audio_seek < -1e-4f) {
                cmd_ss << "-itsoffset " << (-audio_seek) << " ";
            }
            cmd_ss << "-i \"" << audio_path << "\" ";
        }

        // Name the HD colour matrix: ffmpeg otherwise converts with BT.601 and players decode as BT.709
        cmd_ss << "-vf scale=out_color_matrix=bt709:out_range=tv,format=yuv420p "
               << "-colorspace bt709 -color_primaries bt709 -color_trc bt709 -color_range tv "
               << "-c:v libx264 -pix_fmt yuv420p -crf 18 ";
        if (!audio_path.empty()) {
            cmd_ss << "-map 0:v:0 -map 1:a:0 -c:a aac -b:a 192k -shortest ";
        }
        cmd_ss << "\"" << opts.mp4_path.string() << "\"";

        const std::string cmd = cmd_ss.str();
#if defined(_WIN32)
        pipe_out = _popen(cmd.c_str(), "wb");
#else
        pipe_out = popen(cmd.c_str(), "w");
#endif
        if (!pipe_out) {
            std::fprintf(stderr, "[masl_export] Failed to launch FFmpeg: %s\n", cmd.c_str());
            masl_gl_destroy(gl);
            glfwDestroyWindow(hidden_win);
            glfwTerminate();
            masl_destroy(engine);
            return 1;
        }
    } else if (opts.mode == ExportMode::RawStdout) {
#if defined(_WIN32)
        _setmode(_fileno(stdout), _O_BINARY);
#endif
        pipe_out = stdout;
    }

    if (opts.mode != ExportMode::RawStdout) {
        const char* active_audio = masl_get_audio_path(engine);
        if (active_audio && *active_audio) {
            std::fprintf(stderr, "[masl_export] Audio: %s (offset %.2fs)\n",
                         active_audio, masl_get_audio_offset(engine));
        }
    }
    std::fprintf(stderr, "[masl_export] Rendering %u frames (%ux%u @ %.2f fps)...\n",
                 frame_count, out_w, out_h, out_fps);

    const size_t frame_bytes = static_cast<size_t>(out_w) * static_cast<size_t>(out_h) * 4;

    uint32_t worker_count = 1;
    if (opts.mode == ExportMode::PngSequence) {
        uint32_t hc = std::thread::hardware_concurrency();
        worker_count = opts.workers > 0 ? opts.workers : std::clamp(hc ? hc : 2u, 1u, 4u);
    }

    struct FrameJob {
        uint32_t             frame_idx = 0;
        std::vector<uint8_t> pixels;
    };
    std::mutex              q_mtx;
    std::condition_variable q_cv_push;
    std::condition_variable q_cv_pop;
    std::deque<FrameJob>    job_queue;
    std::vector<std::vector<uint8_t>> free_bufs;
    bool                    producer_done = false;
    std::atomic<bool>       write_error{false};
    const size_t            max_queued = std::max<size_t>(4, size_t(worker_count) * 2);

    auto borrow_buf = [&]() -> std::vector<uint8_t> {
        std::unique_lock<std::mutex> lk(q_mtx);
        q_cv_push.wait(lk, [&]() {
            return job_queue.size() < max_queued || write_error.load();
        });
        if (!free_bufs.empty()) {
            auto b = std::move(free_bufs.back());
            free_bufs.pop_back();
            if (b.size() != frame_bytes) b.resize(frame_bytes);
            return b;
        }
        return std::vector<uint8_t>(frame_bytes);
    };

    auto enqueue_job = [&](uint32_t fidx, std::vector<uint8_t>&& buf) {
        {
            std::lock_guard<std::mutex> lk(q_mtx);
            job_queue.push_back({fidx, std::move(buf)});
        }
        q_cv_pop.notify_one();
    };

    std::vector<std::thread> workers;
    for (uint32_t w = 0; w < worker_count; ++w) {
        workers.emplace_back([&]() {
            for (;;) {
                FrameJob job;
                {
                    std::unique_lock<std::mutex> lk(q_mtx);
                    q_cv_pop.wait(lk, [&]() {
                        return !job_queue.empty() || producer_done || write_error.load();
                    });
                    if (write_error.load() || (job_queue.empty() && producer_done)) {
                        return;
                    }
                    job = std::move(job_queue.front());
                    job_queue.pop_front();
                    q_cv_push.notify_one();
                }

                if (opts.mode == ExportMode::PngSequence) {
                    char filename[64];
                    std::snprintf(filename, sizeof(filename), "frame_%06u.png", job.frame_idx);
                    fs::path out_file = opts.png_dir / filename;
                    if (!write_rgba_png(out_file, out_w, out_h, job.pixels.data())) {
                        std::fprintf(stderr, "\n[masl_export] Failed writing %s\n",
                                     out_file.string().c_str());
                        write_error.store(true);
                        q_cv_push.notify_all();
                        q_cv_pop.notify_all();
                        return;
                    }
                } else {
                    size_t written = std::fwrite(job.pixels.data(), 1, frame_bytes, pipe_out);
                    if (written != frame_bytes) {
                        std::fprintf(stderr, "\n[masl_export] Pipe write failed at frame %u\n", job.frame_idx);
                        write_error.store(true);
                        q_cv_push.notify_all();
                        q_cv_pop.notify_all();
                        return;
                    }
                }

                {
                    std::lock_guard<std::mutex> lk(q_mtx);
                    if (free_bufs.size() < max_queued) {
                        free_bufs.push_back(std::move(job.pixels));
                    }
                }
            }
        });
    }

    bool ok = true;
    for (uint32_t f = 0; f < frame_count; ++f) {
        if (write_error.load()) { ok = false; break; }
        const float t = opts.start_sec + static_cast<float>(f) / out_fps;
        const void* packet = masl_eval_frame(engine, t);
        if (!packet) {
            std::fprintf(stderr, "\n[masl_export] VM eval error at frame %u (t=%.3fs): %s\n",
                         f, t, masl_get_error(engine));
            ok = false;
            break;
        }

        masl_gl_render(gl, packet);
        if (f == 0) {
            if (!masl_gl_readback_rgba_pipelined(gl, nullptr, true, false)) {
                std::fprintf(stderr, "\n[masl_export] Async readback start failed at frame 0\n");
                ok = false;
                break;
            }
        } else {
            std::vector<uint8_t> buf = borrow_buf();
            if (write_error.load()) { ok = false; break; }
            if (!masl_gl_readback_rgba_pipelined(gl, buf.data(), true, true)) {
                std::fprintf(stderr, "\n[masl_export] Pipelined readback failed at frame %u\n", f);
                ok = false;
                break;
            }
            enqueue_job(f - 1, std::move(buf));
        }

        if (opts.mode != ExportMode::RawStdout && ((f + 1) % 30 == 0 || f + 1 == frame_count)) {
            std::fprintf(stderr, "\r[masl_export] Frame %u / %u (%.1f%%)",
                         f + 1, frame_count,
                         100.0 * double(f + 1) / double(frame_count));
            std::fflush(stderr);
        }
    }

    if (ok && frame_count > 0 && !write_error.load()) {
        std::vector<uint8_t> last_buf = borrow_buf();
        if (!masl_gl_readback_rgba_pipelined(gl, last_buf.data(), false, true)) {
            std::fprintf(stderr, "\n[masl_export] Final PBO readback failed\n");
            ok = false;
        } else {
            enqueue_job(frame_count - 1, std::move(last_buf));
        }
    }

    {
        std::lock_guard<std::mutex> lk(q_mtx);
        producer_done = true;
    }
    q_cv_pop.notify_all();
    for (auto& th : workers) th.join();
    if (write_error.load()) ok = false;

    if (opts.mode != ExportMode::RawStdout) {
        std::fprintf(stderr, "\n");
    }

    if (opts.mode == ExportMode::FfmpegMp4 && pipe_out) {
#if defined(_WIN32)
        int rc = _pclose(pipe_out);
#else
        int rc = pclose(pipe_out);
#endif
        if (rc != 0) {
            std::fprintf(stderr, "[masl_export] FFmpeg exited with status %d\n", rc);
            ok = false;
        }
    } else if (opts.mode == ExportMode::RawStdout && pipe_out) {
        std::fflush(pipe_out);
    }

    masl_gl_destroy(gl);
    glfwDestroyWindow(hidden_win);
    glfwTerminate();
    masl_destroy(engine);

    if (ok) {
        if (opts.mode == ExportMode::PngSequence) {
            std::fprintf(stderr, "[masl_export] Done -> %s/frame_000000.png .. frame_%06u.png\n",
                         opts.png_dir.string().c_str(), frame_count - 1);
        } else if (opts.mode == ExportMode::FfmpegMp4) {
            std::fprintf(stderr, "[masl_export] Done -> %s\n", opts.mp4_path.string().c_str());
        }
    }
    return ok ? 0 : 1;
}

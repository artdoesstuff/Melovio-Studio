#include "masl.h"
#include "miniaudio.h"
#include <GLFW/glfw3.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

constexpr uint32_t hud_rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) noexcept {
    return (uint32_t(a) << 24) | (uint32_t(b) << 16) | (uint32_t(g) << 8) | uint32_t(r);
}

struct PlayerAudio {
    ma_resource_manager rm{};
    bool                rm_ok = false;
    ma_engine           engine{};
    bool                engine_ok    = false;
    ma_sound  sound{};
    bool      sound_loaded = false;
    uint32_t  sample_rate  = 44100;
    float     length_sec   = 0.0f;
    float     offset_sec   = 0.0f;

    bool init() {
        auto* vorbis_vt = static_cast<ma_decoding_backend_vtable*>(
            const_cast<void*>(masl_get_miniaudio_vorbis_backend()));
        ma_decoding_backend_vtable* custom_backends[] = { vorbis_vt };

        ma_resource_manager_config rm_cfg = ma_resource_manager_config_init();
        rm_cfg.ppCustomDecodingBackendVTables = custom_backends;
        rm_cfg.customDecodingBackendCount     = 1;
        rm_ok = (ma_resource_manager_init(&rm_cfg, &rm) == MA_SUCCESS);

        ma_engine_config eng_cfg = ma_engine_config_init();
        if (rm_ok) eng_cfg.pResourceManager = &rm;

        ma_result r = ma_engine_init(&eng_cfg, &engine);
        engine_ok = (r == MA_SUCCESS);
        if (!engine_ok) {
            if (rm_ok) { ma_resource_manager_uninit(&rm); rm_ok = false; }
            std::fprintf(stderr, "[MASL] Audio device unavailable (err %d); continuing muted\n", int(r));
        }
        return engine_ok;
    }

    void unload() {
        if (sound_loaded) {
            ma_sound_stop(&sound);
            ma_sound_uninit(&sound);
            sound_loaded = false;
        }
        length_sec = 0.0f;
    }

    void load_from_engine(const masl_engine_t* masl_eng, double current_playhead) {
        if (!engine_ok) return;
        const char* p = masl_get_audio_path(masl_eng);
        offset_sec = masl_get_audio_offset(masl_eng);
        std::string audio_path = p ? p : "";

        unload();
        if (audio_path.empty()) return;

        ma_result r = ma_sound_init_from_file(
            &engine, audio_path.c_str(),
            MA_SOUND_FLAG_STREAM | MA_SOUND_FLAG_NO_SPATIALIZATION,
            nullptr, nullptr, &sound);
        if (r != MA_SUCCESS) {
            std::fprintf(stderr, "[MASL] Failed to load audio '%s' (err %d)\n",
                         audio_path.c_str(), int(r));
            return;
        }
        sound_loaded = true;

        ma_format fmt = ma_format_unknown;
        ma_uint32 ch  = 0, sr = 44100;
        if (ma_sound_get_data_format(&sound, &fmt, &ch, &sr, nullptr, 0) == MA_SUCCESS && sr > 0) {
            sample_rate = sr;
        }
        ma_sound_get_length_in_seconds(&sound, &length_sec);

        const double target = current_playhead + double(offset_sec);
        if (target >= 0.0 && (length_sec <= 0.0f || target < double(length_sec))) {
            ma_sound_seek_to_pcm_frame(&sound, static_cast<ma_uint64>(target * double(sample_rate)));
        }
    }

    void sync(double playhead, bool paused) {
        if (!engine_ok || !sound_loaded) return;

        const double target   = playhead + double(offset_sec);
        const bool   in_range = (target >= 0.0) && (length_sec <= 0.0f || target < double(length_sec));

        if (paused || !in_range) {
            if (ma_sound_is_playing(&sound)) {
                ma_sound_stop(&sound);
            }
            ma_sound_set_volume(&sound, 0.0f);
            return;
        }

        ma_sound_set_volume(&sound, 1.0f);
        float cur_sec = 0.0f;
        ma_sound_get_cursor_in_seconds(&sound, &cur_sec);
        if (std::fabs(double(cur_sec) - target) > 0.065) {
            ma_sound_seek_to_pcm_frame(&sound, static_cast<ma_uint64>(target * double(sample_rate)));
        }
        if (!ma_sound_is_playing(&sound)) {
            ma_sound_start(&sound);
        }
    }

    void destroy() {
        unload();
        if (engine_ok) {
            ma_engine_uninit(&engine);
            engine_ok = false;
        }
        if (rm_ok) {
            ma_resource_manager_uninit(&rm);
            rm_ok = false;
        }
    }
};

struct WatchedFile {
    fs::path            path;
    fs::file_time_type  last_write{};
    bool                has_time = false;
    uint32_t            asset_slot = 0; // non-zero only for file-backed image assets
};

struct WatchSet {
    std::vector<WatchedFile> program_files; // main script, imports, audio track
    std::vector<WatchedFile> asset_files;   // image files referenced in `assets { ... }`
};

fs::file_time_type query_mtime(const fs::path& p, bool& out_ok) {
    std::error_code ec;
    auto t = fs::last_write_time(p, ec);
    out_ok = !ec;
    return t;
}

void refresh_watch_set(const fs::path& script_path,
                       const masl_engine_t* engine,
                       WatchSet& out_watch) {
    out_watch.program_files.clear();
    out_watch.asset_files.clear();

    auto add_prog_file = [&](const fs::path& p) {
        if (p.empty()) return;
        WatchedFile wf{};
        wf.path = p;
        wf.last_write = query_mtime(p, wf.has_time);
        out_watch.program_files.push_back(std::move(wf));
    };

    add_prog_file(script_path);

    const uint32_t imp_count = masl_get_import_count(engine);
    for (uint32_t i = 0; i < imp_count; ++i) {
        const char* p = masl_get_import_path(engine, i);
        if (p && *p) add_prog_file(fs::path(p));
    }

    const char* audio_p = masl_get_audio_path(engine);
    if (audio_p && *audio_p) {
        add_prog_file(fs::path(audio_p));
    }

    const uint32_t asset_count = masl_get_asset_count(engine);
    for (uint32_t i = 0; i < asset_count; ++i) {
        const char* ap = masl_get_asset_path(engine, i);
        if (ap && *ap) {
            WatchedFile wf{};
            wf.path = fs::path(ap);
            wf.asset_slot = masl_get_asset_slot(engine, i);
            wf.last_write = query_mtime(wf.path, wf.has_time);
            out_watch.asset_files.push_back(std::move(wf));
        }
    }
}

struct HudLayout {
    float bar_x, bar_y, bar_w, bar_h;
    float btn_x, btn_y, btn_sz;
    float track_x, track_y, track_w, track_h;
    float tc_right_x, tc_y, font_size;
};

HudLayout compute_hud_layout(uint32_t canvas_w, uint32_t canvas_h) {
    const float W = std::max(float(canvas_w), 320.0f);
    const float H = std::max(float(canvas_h), 240.0f);

    HudLayout L{};
    const float margin_x = std::max(20.0f, W * 0.025f);
    L.bar_h = std::clamp(H * 0.072f, 44.0f, 74.0f);
    L.bar_w = W - 2.0f * margin_x;
    L.bar_x = margin_x;
    L.bar_y = H - L.bar_h - std::max(14.0f, H * 0.022f);

    L.btn_sz = L.bar_h - 16.0f;
    L.btn_x  = L.bar_x + 10.0f;
    L.btn_y  = L.bar_y + 8.0f;

    L.font_size  = std::clamp(L.bar_h * 0.34f, 15.0f, 24.0f);
    L.tc_right_x = L.bar_x + L.bar_w - 16.0f;
    L.tc_y       = L.bar_y + (L.bar_h - L.font_size) * 0.5f;

    const float tc_reserved = L.font_size * 11.2f;
    L.track_x = L.btn_x + L.btn_sz + 18.0f;
    L.track_w = std::max(60.0f, (L.tc_right_x - tc_reserved - 18.0f) - L.track_x);
    L.track_h = std::clamp(L.bar_h * 0.16f, 6.0f, 12.0f);
    L.track_y = L.bar_y + (L.bar_h - L.track_h) * 0.5f;
    return L;
}

void format_timecode(double sec, char* out, size_t out_sz) {
    if (sec < 0.0) sec = 0.0;
    const long total_cs = static_cast<long>(std::floor(sec * 100.0 + 0.5));
    const long cs       = total_cs % 100;
    const long secs     = (total_cs / 100) % 60;
    const long mins     = std::min(total_cs / 6000, 9999L);
    std::snprintf(out, out_sz, "%02ld:%02ld.%02ld", mins, secs, cs);
}

struct PlayerState {
    bool     paused    = false;
    bool     show_hud  = true;
    bool     scrubbing = false;
    double   playhead  = 0.0;
    double   duration  = 1.0;
    uint32_t canvas_w  = 1280;
    uint32_t canvas_h  = 720;
};

bool window_to_canvas(GLFWwindow* win,
                      const PlayerState& state,
                      double mx, double my,
                      float& out_cx, float& out_cy) {
    int win_w = 0, win_h = 0;
    int fb_w = 0, fb_h = 0;
    glfwGetWindowSize(win, &win_w, &win_h);
    glfwGetFramebufferSize(win, &fb_w, &fb_h);
    if (win_w <= 0 || win_h <= 0 || fb_w <= 0 || fb_h <= 0) return false;

    const double fb_x = mx * (double(fb_w) / double(win_w));
    const double fb_y = my * (double(fb_h) / double(win_h));

    const float src_aspect = float(state.canvas_w) / std::max(float(state.canvas_h), 1.0f);
    const float dst_aspect = float(fb_w) / std::max(float(fb_h), 1.0f);
    int vx = 0, vy = 0, vw = fb_w, vh = fb_h;
    if (dst_aspect > src_aspect) {
        vw = int(float(fb_h) * src_aspect);
        vx = (fb_w - vw) / 2;
    } else {
        vh = int(float(fb_w) / src_aspect);
        vy = (fb_h - vh) / 2;
    }
    if (vw <= 0 || vh <= 0) return false;

    out_cx = float(((fb_x - double(vx)) / double(vw)) * double(state.canvas_w));
    out_cy = float(((fb_y - double(vy)) / double(vh)) * double(state.canvas_h));
    return true;
}

void scrub_to_canvas_x(PlayerState& state, float cx, const HudLayout& L) {
    const float frac = std::clamp((cx - L.track_x) / std::max(L.track_w, 1.0f), 0.0f, 1.0f);
    state.playhead = double(frac) * state.duration;
}

void emit_timeline_hud(masl_engine_t* engine, const PlayerState& state) {
    if (!state.show_hud) return;

    const HudLayout L = compute_hud_layout(state.canvas_w, state.canvas_h);
    masl_hud_begin(engine);

    // Translucent HUD container pill
    masl_hud_rounded_rect(engine,
                          L.bar_x, L.bar_y, L.bar_w, L.bar_h, 12.0f,
                          hud_rgba(14, 16, 22, 218),
                          hud_rgba(255, 255, 255, 42), 1.5f);

    // Play / Pause button box + icon
    masl_hud_rounded_rect(engine,
                          L.btn_x, L.btn_y, L.btn_sz, L.btn_sz, 8.0f,
                          state.paused ? hud_rgba(226, 74, 51, 52) : hud_rgba(255, 255, 255, 24),
                          state.paused ? hud_rgba(226, 74, 51, 160) : hud_rgba(255, 255, 255, 48),
                          1.25f);

    const float icx = L.btn_x + L.btn_sz * 0.5f;
    const float icy = L.btn_y + L.btn_sz * 0.5f;
    const float ir  = L.btn_sz * 0.25f;

    if (state.paused) {
        // Play triangle
        masl_hud_triangle(engine,
                          icx - ir * 0.72f, icy - ir * 0.95f,
                          icx + ir * 1.05f, icy,
                          icx - ir * 0.72f, icy + ir * 0.95f,
                          hud_rgba(246, 243, 236, 255));
    } else {
        // Pause bars
        const float bw = std::max(3.0f, ir * 0.48f);
        const float bh = ir * 1.8f;
        const float gap = bw * 0.75f;
        masl_hud_rounded_rect(engine, icx - gap * 0.5f - bw, icy - bh * 0.5f, bw, bh, 1.5f,
                              hud_rgba(246, 243, 236, 255), 0, 0.0f);
        masl_hud_rounded_rect(engine, icx + gap * 0.5f, icy - bh * 0.5f, bw, bh, 1.5f,
                              hud_rgba(246, 243, 236, 255), 0, 0.0f);
    }

    // Scrub track background
    masl_hud_rounded_rect(engine,
                          L.track_x, L.track_y, L.track_w, L.track_h, L.track_h * 0.5f,
                          hud_rgba(255, 255, 255, 46), 0, 0.0f);

    const float dur  = std::max(float(state.duration), 1e-4f);
    const float frac = std::clamp(float(state.playhead) / dur, 0.0f, 1.0f);

    // Scrub progress fill
    if (frac > 0.001f) {
        const float fill_w = std::max(L.track_h, L.track_w * frac);
        masl_hud_rounded_rect(engine,
                              L.track_x, L.track_y, fill_w, L.track_h, L.track_h * 0.5f,
                              hud_rgba(226, 74, 51, 240), 0, 0.0f);
    }

    // Vertical tick marks at shot boundaries
    const uint32_t shot_count = masl_get_shot_count(engine);
    const float tick_top = L.track_y - 7.0f;
    const float tick_bot = L.track_y + L.track_h + 7.0f;
    for (uint32_t i = 0; i < shot_count; ++i) {
        const float s_start = masl_get_shot_start_sec(engine, i);
        const float tx      = L.track_x + std::clamp(s_start / dur, 0.0f, 1.0f) * L.track_w;
        masl_hud_line(engine, tx, tick_top, tx, tick_bot, 2.0f, hud_rgba(242, 238, 229, 210));
        if (i + 1 == shot_count) {
            const float s_end = s_start + masl_get_shot_duration_sec(engine, i);
            const float ex    = L.track_x + std::clamp(s_end / dur, 0.0f, 1.0f) * L.track_w;
            masl_hud_line(engine, ex, tick_top, ex, tick_bot, 2.0f, hud_rgba(242, 238, 229, 210));
        }
    }

    // Playhead knob
    const float knob_x = L.track_x + L.track_w * frac;
    const float knob_y = L.track_y + L.track_h * 0.5f;
    masl_hud_circle(engine, knob_x, knob_y, L.track_h * 0.92f,
                    hud_rgba(246, 243, 236, 255),
                    hud_rgba(20, 22, 28, 255), 2.0f);

    // MM:SS.ff timecode + play/pause indicator label
    char cur_tc[32], dur_tc[32], tc_line[80];
    format_timecode(state.playhead, cur_tc, sizeof(cur_tc));
    format_timecode(state.duration, dur_tc, sizeof(dur_tc));
    std::snprintf(tc_line, sizeof(tc_line), "%s / %s", cur_tc, dur_tc);
    masl_hud_text(engine, tc_line,
                  L.tc_right_x, L.tc_y, L.font_size, 1.0f,
                  hud_rgba(242, 238, 229, 245));

    masl_hud_end(engine);
}

std::string read_text_file(const fs::path& path) {
    std::ifstream f(path);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

bool reload_script(masl_engine_t* engine,
                   masl_gl_renderer_t* gl,
                   PlayerAudio* audio,
                   WatchSet* watch,
                   double playhead,
                   const fs::path& script_path) {
    std::string src = read_text_file(script_path);
    std::string path_str = script_path.string();
    if (!masl_compile_with_path(engine, src.data(), src.size(), path_str.c_str())) {
        std::fprintf(stderr, "[MASL] Compile error: %s\n", masl_get_error(engine));
        return false;
    }
    if (gl != nullptr) {
        masl_gl_sync_assets(gl, engine);
    }
    if (audio != nullptr) {
        audio->load_from_engine(engine, playhead);
    }
    if (watch != nullptr) {
        refresh_watch_set(script_path, engine, *watch);
    }
    masl_info_t info = masl_get_info(engine);
    std::printf("[MASL] Loaded %s (%ux%u @ %.0ffps, %.2fs, %u shots, %u imports, %u assets)\n",
                path_str.c_str(),
                info.width, info.height, info.fps,
                info.total_duration_sec, info.shot_count,
                masl_get_import_count(engine), info.asset_count);
    return true;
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

void key_callback(GLFWwindow* win, int key, int /*scancode*/, int action, int /*mods*/) {
    if (action != GLFW_PRESS && action != GLFW_REPEAT) return;
    auto* state = static_cast<PlayerState*>(glfwGetWindowUserPointer(win));
    if (!state) return;

    if (key == GLFW_KEY_TAB && action == GLFW_PRESS) {
        state->show_hud = !state->show_hud;
    } else if (key == GLFW_KEY_SPACE && action == GLFW_PRESS) {
        state->paused = !state->paused;
    } else if (key == GLFW_KEY_RIGHT) {
        state->playhead = std::min(state->duration, state->playhead + 0.1);
    } else if (key == GLFW_KEY_LEFT) {
        state->playhead = std::max(0.0, state->playhead - 0.1);
    } else if (key == GLFW_KEY_R && action == GLFW_PRESS) {
        state->playhead = 0.0;
    }
}

void mouse_button_callback(GLFWwindow* win, int button, int action, int /*mods*/) {
    if (button != GLFW_MOUSE_BUTTON_LEFT) return;
    auto* state = static_cast<PlayerState*>(glfwGetWindowUserPointer(win));
    if (!state) return;

    if (action == GLFW_RELEASE) {
        state->scrubbing = false;
        return;
    }
    if (action != GLFW_PRESS || !state->show_hud) return;

    double mx = 0.0, my = 0.0;
    glfwGetCursorPos(win, &mx, &my);
    float cx = 0.0f, cy = 0.0f;
    if (!window_to_canvas(win, *state, mx, my, cx, cy)) return;

    const HudLayout L = compute_hud_layout(state->canvas_w, state->canvas_h);

    // Play / Pause button hit test
    if (cx >= L.btn_x - 4.0f && cx <= L.btn_x + L.btn_sz + 4.0f &&
        cy >= L.btn_y - 4.0f && cy <= L.btn_y + L.btn_sz + 4.0f) {
        state->paused = !state->paused;
        return;
    }

    // Scrub bar hit test
    if (cx >= L.track_x - 8.0f && cx <= L.track_x + L.track_w + 8.0f &&
        cy >= L.bar_y && cy <= L.bar_y + L.bar_h) {
        state->scrubbing = true;
        scrub_to_canvas_x(*state, cx, L);
    }
}

void cursor_pos_callback(GLFWwindow* win, double mx, double my) {
    auto* state = static_cast<PlayerState*>(glfwGetWindowUserPointer(win));
    if (!state || !state->scrubbing || !state->show_hud) return;

    float cx = 0.0f, cy = 0.0f;
    if (!window_to_canvas(win, *state, mx, my, cx, cy)) return;

    const HudLayout L = compute_hud_layout(state->canvas_w, state->canvas_h);
    scrub_to_canvas_x(*state, cx, L);
}

} // namespace

int main(int argc, char** argv) {
    fs::path script_path = "examples/showcase.masl";
    masl_engine_t* engine = masl_create(16 * 1024 * 1024);
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--var" && i + 1 < argc) {
            std::string kv = argv[++i];
            auto eq = kv.find('=');
            if (eq != std::string::npos && eq > 0) {
                masl_set_var(engine, kv.substr(0, eq).c_str(), kv.substr(eq + 1).c_str());
            }
        } else if (!arg.empty() && arg[0] != '-') {
            script_path = arg;
        }
    }
    WatchSet watch{};
    if (!reload_script(engine, nullptr, nullptr, &watch, 0.0, script_path)) {
        masl_destroy(engine);
        return 1;
    }
    masl_info_t info = masl_get_info(engine);

    if (!glfwInit()) {
        masl_destroy(engine);
        return 1;
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#if defined(__APPLE__)
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
#endif

    GLFWwindow* win = glfwCreateWindow(int(info.width), int(info.height), "Melovio Player", nullptr, nullptr);
    if (!win) {
        glfwTerminate();
        masl_destroy(engine);
        return 1;
    }
    glfwMakeContextCurrent(win);
    glfwSwapInterval(1);

    PlayerState state{};
    state.duration = info.total_duration_sec;
    state.canvas_w = info.width;
    state.canvas_h = info.height;
    glfwSetWindowUserPointer(win, &state);
    glfwSetKeyCallback(win, key_callback);
    glfwSetMouseButtonCallback(win, mouse_button_callback);
    glfwSetCursorPosCallback(win, cursor_pos_callback);

    masl_gl_renderer_t* gl = masl_gl_create(info.width, info.height);
    upload_default_slot1_badge(gl);
    masl_gl_sync_assets(gl, engine);

    PlayerAudio audio{};
    audio.init();
    audio.load_from_engine(engine, state.playhead);

    double prev_wall   = glfwGetTime();
    double watch_accum = 0.0;

    while (!glfwWindowShouldClose(win)) {
        glfwPollEvents();

        double now = glfwGetTime();
        double dt  = now - prev_wall;
        prev_wall  = now;
        watch_accum += dt;

        // Poll main script, imports, audio track, and file-backed image assets for changes
        if (watch_accum >= 0.15) {
            watch_accum = 0.0;

            bool need_full_reload = false;
            for (WatchedFile& wf : watch.program_files) {
                bool ok = false;
                auto cur = query_mtime(wf.path, ok);
                if (ok && (!wf.has_time || cur != wf.last_write)) {
                    wf.last_write = cur;
                    wf.has_time   = true;
                    need_full_reload = true;
                }
            }

            if (need_full_reload) {
                if (reload_script(engine, gl, &audio, &watch, state.playhead, script_path)) {
                    info = masl_get_info(engine);
                    state.duration = info.total_duration_sec;
                    state.canvas_w = info.width;
                    state.canvas_h = info.height;
                    state.playhead = std::min(state.playhead, state.duration);
                    masl_gl_resize(gl, info.width, info.height);
                }
            } else {
                for (WatchedFile& af : watch.asset_files) {
                    bool ok = false;
                    auto cur = query_mtime(af.path, ok);
                    if (ok && (!af.has_time || cur != af.last_write)) {
                        af.last_write = cur;
                        af.has_time   = true;
                        if (masl_gl_load_image_file(gl, af.asset_slot, af.path.string().c_str())) {
                            std::printf("[MASL] Reloaded asset slot %u: %s\n",
                                        af.asset_slot, af.path.string().c_str());
                        }
                    }
                }
            }
        }

        if (!state.paused && !state.scrubbing) {
            state.playhead += dt;
            if (info.total_duration_sec > 0.0f && state.playhead > info.total_duration_sec) {
                state.playhead = 0.0;
            }
        }

        audio.sync(state.playhead, state.paused || state.scrubbing);

        static std::string last_eval_err;
        const void* packet = masl_eval_frame(engine, static_cast<float>(state.playhead));
        if (packet) {
            last_eval_err.clear();
            emit_timeline_hud(engine, state);
            masl_gl_render(gl, packet);
            int fb_w = 0, fb_h = 0;
            glfwGetFramebufferSize(win, &fb_w, &fb_h);
            masl_gl_blit_to_screen(gl, uint32_t(fb_w), uint32_t(fb_h));
        } else {
            const char* err = masl_get_error(engine);
            if (err && last_eval_err != err) {
                last_eval_err = err;
                std::fprintf(stderr, "[MASL] Eval error at t=%.3fs: %s\n", state.playhead, err);
            }
        }

        glfwSwapBuffers(win);
    }

    audio.destroy();
    masl_gl_destroy(gl);
    masl_destroy(engine);
    glfwTerminate();
    return 0;
}

#include "masl.h"
#include "audio/masl_vorbis_backend.hpp"
#include "backends/gl/masl_gl.hpp"
#include "compiler/compiler.hpp"
#include "font/masl_font.hpp"
#include "ir/masl_ir.hpp"
#include "vm/vm.hpp"
#include <algorithm>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

struct masl_engine {
    std::vector<uint8_t>                         arena_storage;
    masl::FrameArena                             arena;
    masl::FontAtlas                              font_atlas;
    masl::CompiledProgram                        program;
    masl::CpuLayerCache                          layer_cache;
    masl::FramePacket                            packet{};
    std::string                                  last_error;
    std::unordered_map<std::string, std::string> cli_vars;
    masl::AudioOverride                          audio_override;
    std::string                                  loaded_font_path;
    bool                                         hud_active = false;

    explicit masl_engine(size_t arena_bytes)
        : arena_storage(arena_bytes > 0 ? arena_bytes : (4 * 1024 * 1024)),
          arena(arena_storage.data(), arena_storage.size()) {
        masl::build_default_font_atlas(font_atlas);
    }
};

namespace {

constexpr float kIdXform[6] = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};

masl::DrawCmd* alloc_hud_cmd(masl_engine_t* engine) {
    if (!engine || !engine->hud_active || !engine->packet.commands) return nullptr;
    if (engine->packet.command_count >= engine->packet.command_capacity) return nullptr;
    auto* cmds = const_cast<masl::DrawCmd*>(engine->packet.commands);
    masl::DrawCmd* c = &cmds[engine->packet.command_count++];
    std::memset(c, 0, sizeof(masl::DrawCmd));
    std::memcpy(c->xform, kIdXform, sizeof(c->xform));
    c->feather = 1.0f;
    return c;
}

} // namespace

extern "C" {

masl_engine_t* masl_create(size_t frame_arena_bytes) {
    return new masl_engine(frame_arena_bytes);
}

void masl_destroy(masl_engine_t* engine) {
    delete engine;
}

void masl_clear_vars(masl_engine_t* engine) {
    if (!engine) return;
    engine->cli_vars.clear();
}

bool masl_set_var(masl_engine_t* engine, const char* name, const char* value) {
    if (!engine || !name || !*name || !value) return false;
    engine->cli_vars[std::string(name)] = std::string(value);
    return true;
}

void masl_clear_audio(masl_engine_t* engine) {
    if (!engine) return;
    engine->audio_override = masl::AudioOverride{};
}

bool masl_set_audio(masl_engine_t* engine, const char* file_path, float offset_sec) {
    if (!engine || !file_path || !*file_path) return false;
    engine->audio_override.has_path   = true;
    engine->audio_override.file_path  = std::string(file_path);
    engine->audio_override.has_offset = true;
    engine->audio_override.offset_sec = offset_sec;
    return true;
}

bool masl_set_audio_offset(masl_engine_t* engine, float offset_sec) {
    if (!engine) return false;
    engine->audio_override.has_offset = true;
    engine->audio_override.offset_sec = offset_sec;
    return true;
}

bool masl_compile(masl_engine_t* engine, const char* source, size_t length) {
    return masl_compile_with_path(engine, source, length, nullptr);
}

bool masl_compile_with_path(masl_engine_t* engine,
                            const char* source,
                            size_t length,
                            const char* file_path) {
    if (!engine || !source) return false;
    engine->last_error.clear();
    if (!masl::compile_masl(std::string_view(source, length),
                            engine->program,
                            engine->last_error,
                            file_path ? std::string_view(file_path) : std::string_view{},
                            &engine->cli_vars,
                            &engine->audio_override)) {
        return false;
    }
    engine->layer_cache.clear();
    bool need_font_rebake = (engine->program.font_path != engine->loaded_font_path);
    if (!need_font_rebake) {
        for (const std::string& s : engine->program.str_pool) {
            size_t i = 0;
            while (i < s.size()) {
                uint32_t cp = masl::next_utf8_cp(s, i);
                if (cp >= 127u && !engine->font_atlas.has_glyph(cp)) {
                    need_font_rebake = true;
                    break;
                }
            }
            if (need_font_rebake) break;
        }
    }
    if (need_font_rebake || engine->program.font_paths.size() > 1) {
        std::vector<std::string> fpaths = engine->program.font_paths;
        if (fpaths.empty()) fpaths.push_back(engine->program.font_path);
        if (!masl::build_font_atlas_for_fonts(fpaths,
                                              engine->program.str_pool,
                                              engine->font_atlas)) {
            engine->last_error = "Failed to load font file(s)";
            return false;
        }
        engine->loaded_font_path = engine->program.font_path;
    }
    return true;
}

const char* masl_get_error(const masl_engine_t* engine) {
    if (!engine) return "Null engine";
    return engine->last_error.c_str();
}

masl_info_t masl_get_info(const masl_engine_t* engine) {
    masl_info_t info{};
    if (!engine) return info;
    info.width              = engine->program.width;
    info.height             = engine->program.height;
    info.fps                = engine->program.fps;
    info.total_duration_sec = engine->program.total_duration();
    info.shot_count         = static_cast<uint32_t>(engine->program.shots.size());
    info.asset_count        = static_cast<uint32_t>(engine->program.assets.size());
    return info;
}

uint32_t masl_get_import_count(const masl_engine_t* engine) {
    if (!engine) return 0;
    return static_cast<uint32_t>(engine->program.imported_files.size());
}

const char* masl_get_import_path(const masl_engine_t* engine, uint32_t index) {
    if (!engine || index >= engine->program.imported_files.size()) return "";
    return engine->program.imported_files[index].c_str();
}

uint32_t masl_get_asset_count(const masl_engine_t* engine) {
    if (!engine) return 0;
    return static_cast<uint32_t>(engine->program.assets.size());
}

uint32_t masl_get_asset_slot(const masl_engine_t* engine, uint32_t index) {
    if (!engine || index >= engine->program.assets.size()) return 0;
    return engine->program.assets[index].slot_id;
}

const char* masl_get_asset_path(const masl_engine_t* engine, uint32_t index) {
    if (!engine || index >= engine->program.assets.size()) return "";
    return engine->program.assets[index].file_path.c_str();
}

uint32_t masl_get_shot_count(const masl_engine_t* engine) {
    if (!engine) return 0;
    return static_cast<uint32_t>(engine->program.shots.size());
}

float masl_get_shot_start_sec(const masl_engine_t* engine, uint32_t index) {
    if (!engine || index >= engine->program.shots.size()) return 0.0f;
    return engine->program.shots[index].start_sec;
}

float masl_get_shot_duration_sec(const masl_engine_t* engine, uint32_t index) {
    if (!engine || index >= engine->program.shots.size()) return 0.0f;
    return engine->program.shots[index].duration_sec;
}

const char* masl_get_shot_name(const masl_engine_t* engine, uint32_t index) {
    if (!engine || index >= engine->program.shots.size()) return "";
    return engine->program.shots[index].name.c_str();
}

const char* masl_get_audio_path(const masl_engine_t* engine) {
    if (!engine) return "";
    return engine->program.audio.file_path.c_str();
}

float masl_get_audio_offset(const masl_engine_t* engine) {
    if (!engine) return 0.0f;
    return engine->program.audio.offset_sec;
}

const void* masl_get_miniaudio_vorbis_backend(void) {
    return static_cast<const void*>(masl::get_vorbis_backend_vtable());
}

const void* masl_eval_frame(masl_engine_t* engine, float time_sec) {
    if (!engine) return nullptr;
    engine->hud_active = false;
    engine->last_error.clear();
    if (!masl::VirtualMachine::eval(engine->program,
                                    engine->font_atlas,
                                    time_sec,
                                    engine->arena,
                                    engine->packet,
                                    engine->last_error,
                                    &engine->layer_cache)) {
        return nullptr;
    }
    return &engine->packet;
}

const char* masl_get_active_caption(const masl_engine_t* engine) {
    if (!engine || !engine->packet.active_caption) return "";
    return engine->packet.active_caption;
}

void masl_hud_begin(masl_engine_t* engine) {
    if (!engine) return;
    if (!engine->packet.commands) {
        const size_t avail = engine->arena.remaining();
        const uint32_t cap = std::min<uint32_t>(
            masl::VirtualMachine::MAX_CMDS,
            static_cast<uint32_t>((avail / 2u) / sizeof(masl::DrawCmd)));
        engine->packet.commands = cap ? engine->arena.alloc<masl::DrawCmd>(cap) : nullptr;
        engine->packet.command_capacity = engine->packet.commands ? cap : 0;
    }
    if (!engine->packet.path_segments) {
        const size_t avail = engine->arena.remaining();
        const uint32_t cap = std::min<uint32_t>(
            masl::VirtualMachine::MAX_SEGS,
            static_cast<uint32_t>(avail / sizeof(masl::PathSeg)));
        engine->packet.path_segments = cap ? engine->arena.alloc<masl::PathSeg>(cap) : nullptr;
        engine->packet.path_seg_capacity = engine->packet.path_segments ? cap : 0;
    }
    if (!engine->packet.commands) return;

    engine->hud_active = true;
    engine->packet.has_hud_layer = false;
    std::memset(&engine->packet.hud_layer, 0, sizeof(masl::LayerSlice));
    engine->packet.hud_layer.name_hash  = 0x48554431u;
    engine->packet.hud_layer.blend      = masl::BlendMode::Normal;
    engine->packet.hud_layer.opacity    = 1.0f;
    engine->packet.hud_layer.dissolve   = 1.0f;
    engine->packet.hud_layer.cmd_offset = engine->packet.command_count;
}

void masl_hud_rect(masl_engine_t* engine, float x, float y, float w, float h,
                   uint32_t fill_rgba, uint32_t stroke_rgba, float stroke_w) {
    masl::DrawCmd* c = alloc_hud_cmd(engine);
    if (!c) return;
    c->type         = static_cast<uint32_t>(masl::PrimType::Rect);
    c->flags        = masl::PRIM_SCREEN_SPACE;
    if ((fill_rgba >> 24) != 0) c->flags |= masl::PRIM_HAS_FILL;
    if (stroke_w > 0.0f && (stroke_rgba >> 24) != 0) c->flags |= masl::PRIM_HAS_STROKE;
    c->fill_color   = fill_rgba;
    c->stroke_color = stroke_rgba;
    c->geom[0] = x; c->geom[1] = y; c->geom[2] = w; c->geom[3] = h;
    c->params[1] = stroke_w;
}

void masl_hud_rounded_rect(masl_engine_t* engine, float x, float y, float w, float h, float r,
                           uint32_t fill_rgba, uint32_t stroke_rgba, float stroke_w) {
    masl::DrawCmd* c = alloc_hud_cmd(engine);
    if (!c) return;
    c->type         = static_cast<uint32_t>(masl::PrimType::RoundedRect);
    c->flags        = masl::PRIM_SCREEN_SPACE;
    if ((fill_rgba >> 24) != 0) c->flags |= masl::PRIM_HAS_FILL;
    if (stroke_w > 0.0f && (stroke_rgba >> 24) != 0) c->flags |= masl::PRIM_HAS_STROKE;
    c->fill_color   = fill_rgba;
    c->stroke_color = stroke_rgba;
    c->geom[0] = x; c->geom[1] = y; c->geom[2] = w; c->geom[3] = h;
    c->params[0] = r; c->params[1] = stroke_w; c->params[3] = r;
}

void masl_hud_circle(masl_engine_t* engine, float cx, float cy, float r,
                     uint32_t fill_rgba, uint32_t stroke_rgba, float stroke_w) {
    masl::DrawCmd* c = alloc_hud_cmd(engine);
    if (!c) return;
    c->type         = static_cast<uint32_t>(masl::PrimType::Circle);
    c->flags        = masl::PRIM_SCREEN_SPACE;
    if ((fill_rgba >> 24) != 0) c->flags |= masl::PRIM_HAS_FILL;
    if (stroke_w > 0.0f && (stroke_rgba >> 24) != 0) c->flags |= masl::PRIM_HAS_STROKE;
    c->fill_color   = fill_rgba;
    c->stroke_color = stroke_rgba;
    c->geom[0] = cx; c->geom[1] = cy; c->geom[2] = r; c->geom[3] = r;
    c->params[0] = r; c->params[1] = stroke_w;
}

void masl_hud_line(masl_engine_t* engine, float x0, float y0, float x1, float y1,
                   float width, uint32_t color_rgba) {
    masl::DrawCmd* c = alloc_hud_cmd(engine);
    if (!c) return;
    c->type         = static_cast<uint32_t>(masl::PrimType::Line);
    c->flags        = masl::PRIM_SCREEN_SPACE | masl::PRIM_HAS_STROKE;
    c->stroke_color = color_rgba;
    c->geom[0] = x0; c->geom[1] = y0; c->geom[2] = x1; c->geom[3] = y1;
    c->params[1] = width;
}

void masl_hud_triangle(masl_engine_t* engine,
                       float x0, float y0, float x1, float y1, float x2, float y2,
                       uint32_t fill_rgba) {
    if (!engine || !engine->hud_active || !engine->packet.path_segments) return;
    if (engine->packet.path_seg_count + 3 > engine->packet.path_seg_capacity) return;
    masl::DrawCmd* c = alloc_hud_cmd(engine);
    if (!c) return;

    const uint32_t seg_offset = engine->packet.path_seg_count;
    auto* segs = const_cast<masl::PathSeg*>(engine->packet.path_segments);
    segs[seg_offset + 0] = {x0, y0, 0.0f, 0.0f, x1, y1, 0.0f, 1.0f};
    segs[seg_offset + 1] = {x1, y1, 0.0f, 0.0f, x2, y2, 0.0f, 2.0f};
    segs[seg_offset + 2] = {x2, y2, 0.0f, 0.0f, x0, y0, 0.0f, 3.0f};
    engine->packet.path_seg_count += 3;

    c->type       = static_cast<uint32_t>(masl::PrimType::Path);
    c->flags      = masl::PRIM_SCREEN_SPACE | masl::PRIM_HAS_FILL;
    c->fill_color = fill_rgba;
    c->geom[0]    = std::min({x0, x1, x2});
    c->geom[1]    = std::min({y0, y1, y2});
    c->geom[2]    = std::max({x0, x1, x2});
    c->geom[3]    = std::max({y0, y1, y2});
    c->params[0]  = float(seg_offset);
    c->params[1]  = 0.0f;
    c->params[2]  = 3.0f;
}

void masl_hud_text(masl_engine_t* engine, const char* text,
                   float x, float y, float size, float align, uint32_t color_rgba) {
    if (!engine || !engine->hud_active || !engine->packet.commands || !text || !*text) return;
    auto* cmds = const_cast<masl::DrawCmd*>(engine->packet.commands);
    // HUD sizes are the text's full line height, so host overlays fit whatever font is loaded
    const float em_size = size / std::max(0.1f, engine->font_atlas.box_height());
    masl::emit_text_glyph_cmds(engine->font_atlas,
                               text, x, y, em_size, align,
                               color_rgba, masl::PRIM_SCREEN_SPACE, kIdXform,
                               cmds, engine->packet.command_count,
                               engine->packet.command_capacity);
}

void masl_hud_end(masl_engine_t* engine) {
    if (!engine || !engine->hud_active) return;
    engine->hud_active = false;
    engine->packet.hud_layer.cmd_count =
        engine->packet.command_count - engine->packet.hud_layer.cmd_offset;
    engine->packet.has_hud_layer = (engine->packet.hud_layer.cmd_count > 0);
}

masl_gl_renderer_t* masl_gl_create(uint32_t width, uint32_t height) {
    return reinterpret_cast<masl_gl_renderer_t*>(new masl::OpenGLRenderer(width, height));
}

void masl_gl_resize(masl_gl_renderer_t* gl, uint32_t width, uint32_t height) {
    if (!gl) return;
    reinterpret_cast<masl::OpenGLRenderer*>(gl)->resize(width, height);
}

bool masl_gl_upload_image_rgba(masl_gl_renderer_t* gl,
                               uint32_t asset_id,
                               uint32_t width,
                               uint32_t height,
                               const uint8_t* rgba_pixels) {
    if (!gl) return false;
    return reinterpret_cast<masl::OpenGLRenderer*>(gl)->upload_image_rgba(
        asset_id, width, height, rgba_pixels);
}

bool masl_gl_load_image_file(masl_gl_renderer_t* gl,
                             uint32_t asset_id,
                             const char* file_path) {
    if (!gl) return false;
    return reinterpret_cast<masl::OpenGLRenderer*>(gl)->load_image_file(asset_id, file_path);
}

void masl_gl_sync_assets(masl_gl_renderer_t* gl, const masl_engine_t* engine) {
    if (!gl || !engine) return;
    auto* renderer = reinterpret_cast<masl::OpenGLRenderer*>(gl);
    for (const auto& asset : engine->program.assets) {
        if (!asset.file_path.empty()) {
            renderer->load_image_file(asset.slot_id, asset.file_path.c_str());
        }
    }
}

void masl_gl_render(masl_gl_renderer_t* gl, const void* frame_packet) {
    if (!gl || !frame_packet) return;
    reinterpret_cast<masl::OpenGLRenderer*>(gl)->render(
        *reinterpret_cast<const masl::FramePacket*>(frame_packet));
}

void masl_gl_blit_to_screen(masl_gl_renderer_t* gl, uint32_t window_w, uint32_t window_h) {
    if (!gl) return;
    reinterpret_cast<masl::OpenGLRenderer*>(gl)->blit_to_screen(window_w, window_h);
}

bool masl_gl_readback_rgba(masl_gl_renderer_t* gl, uint8_t* out_top_down_rgba) {
    if (!gl || !out_top_down_rgba) return false;
    return reinterpret_cast<masl::OpenGLRenderer*>(gl)->readback_rgba(out_top_down_rgba);
}

bool masl_gl_readback_rgba_pipelined(masl_gl_renderer_t* gl,
                                     uint8_t* out_prev_top_down_rgba,
                                     bool start_current,
                                     bool read_previous) {
    if (!gl) return false;
    return reinterpret_cast<masl::OpenGLRenderer*>(gl)->readback_rgba_pipelined(
        out_prev_top_down_rgba, start_current, read_previous);
}

uint32_t masl_gl_get_output_texture(const masl_gl_renderer_t* gl) {
    if (!gl) return 0;
    return reinterpret_cast<const masl::OpenGLRenderer*>(gl)->output_texture();
}

void masl_gl_destroy(masl_gl_renderer_t* gl) {
    delete reinterpret_cast<masl::OpenGLRenderer*>(gl);
}

} // extern "C"

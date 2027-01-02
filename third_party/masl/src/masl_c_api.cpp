#include "masl.h"
#include "audio/masl_vorbis_backend.hpp"
#include "backends/gl/masl_gl.hpp"
#include "compiler/compiler.hpp"
#include "compiler/mssl.hpp"
#include "compiler/pack.hpp"
#include "compiler/sdf3d.hpp"
#include "font/masl_font.hpp"
#include "ir/masl_ir.hpp"
#include "vm/vm.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct masl_engine {
    float live_audio = -1.0f;   // below 0: the levels of the audio file
    bool  live_values = false;
    float preview_bpm = 120.0f;
    std::vector<uint8_t>                         arena_storage;
    masl::FrameArena                             arena;
    masl::FontAtlas                              font_atlas;
    masl::CompiledProgram                        program;
    masl::CpuLayerCache                          layer_cache;
    masl::FramePacket                            packet{};
    std::string                                  last_error;
    std::string                                  last_glsl;
    std::string                                  last_pack;
    std::unordered_map<std::string, std::string> cli_vars;
    masl::AudioOverride                          audio_override;
    std::vector<std::string>                     baked_fonts{std::string{}};    // what the letters were made from
    std::unordered_set<uint32_t>                 baked_letters;
    bool                                         hud_active = false;
    masl::OpenFiles                              open_files;
    size_t                                       sdf3d_p0_pool_base = SIZE_MAX;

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

void masl_set_audio_levels(masl_engine_t* engine, float level) {
    if (engine) engine->live_audio = std::clamp(level, 0.0f, 1.0f);
}

void masl_set_live_values(masl_engine_t* engine, bool on) {
    if (engine) engine->live_values = on;
}

void masl_set_sdf3d_preview_bpm(masl_engine_t* engine, float bpm) {
    if (!engine || !(bpm > 0.0f)) return;
    engine->preview_bpm = bpm;
    if (engine->sdf3d_p0_pool_base != SIZE_MAX) engine->program.bpm = bpm;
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
    struct Scope {
        Scope(const masl::OpenFiles& files, bool live) { masl::set_open_files(&files); masl::set_live_values(live); }
        ~Scope() { masl::set_open_files(nullptr); masl::set_live_values(false); }
    } const open_files(engine->open_files, engine->live_values);
    if (!masl::compile_masl(std::string_view(source, length),
                            engine->program,
                            engine->last_error,
                            file_path ? std::string_view(file_path) : std::string_view{},
                            &engine->cli_vars,
                            &engine->audio_override)) {
        return false;
    }
    engine->sdf3d_p0_pool_base = SIZE_MAX;
    engine->layer_cache.clear();
    // Making the letters takes far longer than all the rest. So it happens only for fonts and letters that are new, and not
    // again and again for letters that the font simply does not have.
    std::vector<std::string> fonts = engine->program.font_paths;
    if (fonts.empty()) fonts.push_back(engine->program.font_path);
    const bool other_fonts = fonts != engine->baked_fonts;
    std::unordered_set<uint32_t> letters;
    bool new_letters = false;
    for (const std::string& s : engine->program.str_pool) {
        for (size_t i = 0; i < s.size();) {
            const uint32_t cp = masl::next_utf8_cp(s, i);
            if (cp < 127u || !letters.insert(cp).second || engine->baked_letters.count(cp) != 0u) continue;
            new_letters = new_letters || fonts.size() > 1u || !engine->font_atlas.has_glyph(cp);
        }
    }
    if (other_fonts || new_letters) {
        if (!masl::build_font_atlas_for_fonts(fonts, engine->program.str_pool, engine->font_atlas)) {
            engine->last_error = "Failed to load font file(s)";
            engine->baked_fonts.assign(1u, "?");
            return false;
        }
        engine->baked_fonts   = std::move(fonts);
        engine->baked_letters = std::move(letters);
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

bool masl_get_asset_size(const masl_engine_t* engine, uint32_t index, uint32_t* out_width, uint32_t* out_height) {
    if (!engine || index >= engine->program.assets.size()) return false;
    const masl::AssetDef& a = engine->program.assets[index];
    if (out_width) *out_width = a.width;
    if (out_height) *out_height = a.height;
    return a.width > 0u && a.height > 0u;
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
    engine->layer_cache.live_audio = engine->live_audio;
    if (!masl::VirtualMachine::eval(engine->program,
                                    engine->font_atlas,
                                    time_sec,
                                    engine->arena,
                                    engine->packet,
                                    engine->last_error,
                                    &engine->layer_cache)) {
        return nullptr;
    }
    if (engine->live_audio >= 0.0f) {
        auto& p = engine->packet;
        p.audio_level = p.audio_bass = p.audio_mid = p.audio_high = p.audio_beat = engine->live_audio;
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

bool masl_compile_mssl_to_glsl(masl_engine_t* engine,
                               const char* source,
                               size_t length,
                               bool is_draw) {
    if (!engine || !source) return false;
    engine->last_error.clear();
    engine->last_glsl.clear();
    masl::MsslCompileResult res = masl::compile_mssl(std::string_view(source, length), is_draw, false);
    if (!res.ok) {
        engine->last_error = res.error;
        return false;
    }
    engine->last_glsl = std::move(res.glsl);
    return true;
}

const char* masl_get_transpiled_glsl(const masl_engine_t* engine) {
    if (!engine) return "";
    return engine->last_glsl.c_str();
}

bool masl_compile_mssl_preview(masl_engine_t* engine,
                               const char* source,
                               size_t length) {
    if (!engine || !source) return false;
    engine->last_error.clear();
    engine->last_glsl.clear();

    masl::MsslCompileResult res = masl::compile_mssl(std::string_view(source, length), true, false);
    if (!res.ok) {
        engine->last_error = res.error;
        return false;
    }
    engine->last_glsl = res.glsl;

    masl::CompiledProgram prog{};
    prog.width  = 1280u;
    prog.height = 720u;
    prog.fps    = 60.0f;

    auto emit_u8 = [&](uint8_t v) { prog.code.push_back(v); };
    auto emit_u16 = [&](uint16_t v) {
        prog.code.push_back(uint8_t(v & 0xFFu));
        prog.code.push_back(uint8_t((v >> 8u) & 0xFFu));
    };
    auto emit_op = [&](masl::OpCode op) { emit_u8(static_cast<uint8_t>(op)); };
    auto emit_f32 = [&](float v) {
        const auto idx = static_cast<uint16_t>(prog.f32_pool.size());
        prog.f32_pool.push_back(v);
        emit_op(masl::OpCode::CONST_F32);
        emit_u16(idx);
    };
    auto emit_u32 = [&](uint32_t v) {
        const auto idx = static_cast<uint16_t>(prog.u32_pool.size());
        prog.u32_pool.push_back(v);
        emit_op(masl::OpCode::CONST_U32);
        emit_u16(idx);
    };

    if (!res.is_post) {
        prog.custom_shaders.push_back(masl::wrap_draw_shader(res.glsl));

        float p[16]{};
        for (const auto& mp : res.params) {
            if (mp.slot >= 0 && mp.slot < 16) p[mp.slot] = mp.default_val;
        }
        uint32_t c[8]{};
        for (const auto& mc : res.colors) {
            if (mc.slot >= 0 && mc.slot < 8) c[mc.slot] = mc.rgba_u32;
        }
        // Push order for DRAW_SHADER_RECT: x, y, w, h, tex0..3, p0..15, c0..7
        emit_f32(0.0f); emit_f32(0.0f); emit_f32(float(prog.width)); emit_f32(float(prog.height));
        for (int i = 0; i < 4; ++i) emit_f32(0.0f);
        for (int i = 0; i < 16; ++i) emit_f32(p[i]);
        for (int i = 0; i < 8; ++i) emit_u32(c[i]);
        emit_op(masl::OpCode::DRAW_SHADER_RECT);
        emit_u16(0u);
    } else {
        prog.custom_shaders.push_back(res.glsl);
        // Clear dark background + draw two contrasting rounded shapes so post shaders are clearly visible
        emit_u32(masl::pack_rgba(19, 20, 24, 255));
        emit_op(masl::OpCode::CLEAR_LAYER);

        // Card 1 (Mint-Cyan)
        emit_f32(280.0f); emit_f32(180.0f); emit_f32(340.0f); emit_f32(360.0f); emit_f32(28.0f);
        emit_u32(masl::pack_rgba(56, 217, 200, 255)); emit_u32(masl::pack_rgba(236, 239, 245, 255));
        emit_f32(3.0f); emit_f32(1.0f); emit_f32(0.0f);
        emit_op(masl::OpCode::DRAW_ROUNDED_RECT);
        emit_u16(masl::PRIM_HAS_FILL | masl::PRIM_HAS_STROKE);

        // Card 2 (Soft Violet)
        emit_f32(660.0f); emit_f32(180.0f); emit_f32(340.0f); emit_f32(360.0f); emit_f32(28.0f);
        emit_u32(masl::pack_rgba(150, 120, 255, 255)); emit_u32(masl::pack_rgba(242, 184, 75, 255));
        emit_f32(3.0f); emit_f32(1.0f); emit_f32(0.0f);
        emit_op(masl::OpCode::DRAW_ROUNDED_RECT);
        emit_u16(masl::PRIM_HAS_FILL | masl::PRIM_HAS_STROKE);

        float p[4]{};
        for (const auto& mp : res.params) {
            if (mp.slot >= 0 && mp.slot < 4) p[mp.slot] = mp.default_val;
        }
        for (int i = 0; i < 4; ++i) emit_f32(p[i]);
        emit_op(masl::OpCode::POST_SHADER);
        emit_u16(0u);
    }
    emit_op(masl::OpCode::HALT);

    masl::ShotDef shot{};
    shot.name         = res.shader_name.empty() ? "mssl_preview" : res.shader_name;
    shot.start_sec    = 0.0f;
    shot.duration_sec = 60.0f;
    shot.code_offset  = 0u;
    shot.local_count  = 0u;
    prog.shots.push_back(std::move(shot));

    engine->sdf3d_p0_pool_base = SIZE_MAX;
    engine->program = std::move(prog);
    engine->layer_cache.clear();
    return true;
}

uint32_t masl_get_draw_cmd_count(const masl_engine_t* engine) {
    if (!engine) return 0u;
    return engine->packet.command_count;
}

bool masl_get_draw_cmd_bounds(const masl_engine_t* engine,
                              uint32_t index,
                              float out_bbox[4],
                              uint32_t* out_source_line,
                              uint32_t* out_prim_type) {
    if (!engine || !engine->packet.commands || index >= engine->packet.command_count) return false;
    const masl::DrawCmd& c = engine->packet.commands[index];
    if (out_bbox) {
        float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
        const auto ptype = static_cast<masl::PrimType>(c.type);
        if (ptype == masl::PrimType::Circle) {
            x0 = c.geom[0] - c.geom[2];
            y0 = c.geom[1] - c.geom[2];
            x1 = c.geom[0] + c.geom[2];
            y1 = c.geom[1] + c.geom[2];
        } else if (ptype == masl::PrimType::Line) {
            const float pad = std::max(1.0f, c.params[1] * 0.5f);
            x0 = std::min(c.geom[0], c.geom[2]) - pad;
            y0 = std::min(c.geom[1], c.geom[3]) - pad;
            x1 = std::max(c.geom[0], c.geom[2]) + pad;
            y1 = std::max(c.geom[1], c.geom[3]) + pad;
        } else if (ptype == masl::PrimType::Path) {
            x0 = c.geom[0]; y0 = c.geom[1];
            x1 = c.geom[2]; y1 = c.geom[3];
        } else {
            x0 = c.geom[0];
            y0 = c.geom[1];
            x1 = c.geom[0] + c.geom[2];
            y1 = c.geom[1] + c.geom[3];
        }
        auto tx = [&](float x, float y) -> float { return c.xform[0] * x + c.xform[2] * y + c.xform[4]; };
        auto ty = [&](float x, float y) -> float { return c.xform[1] * x + c.xform[3] * y + c.xform[5]; };
        const float xs[4] = {tx(x0, y0), tx(x1, y0), tx(x0, y1), tx(x1, y1)};
        const float ys[4] = {ty(x0, y0), ty(x1, y0), ty(x0, y1), ty(x1, y1)};
        out_bbox[0] = std::min({xs[0], xs[1], xs[2], xs[3]});
        out_bbox[1] = std::min({ys[0], ys[1], ys[2], ys[3]});
        out_bbox[2] = std::max({xs[0], xs[1], xs[2], xs[3]});
        out_bbox[3] = std::max({ys[0], ys[1], ys[2], ys[3]});
    }
    if (out_source_line) {
        *out_source_line = (engine->packet.command_lines && index < engine->packet.command_line_count)
                               ? engine->packet.command_lines[index] : 0u;
    }
    if (out_prim_type) {
        *out_prim_type = c.type;
    }
    return true;
}

void masl_set_open_files(masl_engine_t* engine, const char* const* names, const char* const* sources, uint32_t count) {
    if (!engine) return;
    engine->open_files.clear();
    for (uint32_t i = 0; names && sources && i < count; ++i)
        if (names[i] && sources[i]) engine->open_files[std::filesystem::path(names[i]).lexically_normal().generic_string()] = sources[i];
}

bool masl_get_draw_cmd_transform(const masl_engine_t* engine, uint32_t index, float out_xform[6]) {
    if (!engine || !engine->packet.commands || index >= engine->packet.command_count || !out_xform) return false;
    for (int i = 0; i < 6; ++i) out_xform[i] = engine->packet.commands[index].xform[i];
    return true;
}

bool masl_get_draw_cmd_geometry(const masl_engine_t* engine, uint32_t index, float out_geom[4]) {
    if (!engine || !engine->packet.commands || index >= engine->packet.command_count || !out_geom) return false;
    for (int i = 0; i < 4; ++i) out_geom[i] = engine->packet.commands[index].geom[i];
    return true;
}

bool masl_get_draw_cmd_page(const masl_engine_t* engine, uint32_t index, float out_xform[6]) {
    if (!masl_get_draw_cmd_transform(engine, index, out_xform)) return false;
    const masl::FramePacket& pkt = engine->packet;
    if (!pkt.command_places || index >= pkt.command_line_count) return true;
    const masl::CmdPlace at = pkt.command_places[index];
    if ((at.turn == 0.0f && at.size == 1.0f) || at.size == 0.0f) return true;
    // The same without the turn and the size. The middle stays where it is.
    const masl::DrawCmd& c = pkt.commands[index];
    const auto type = static_cast<masl::PrimType>(c.type);
    float x = c.geom[0] + c.geom[2] * 0.5f, y = c.geom[1] + c.geom[3] * 0.5f;
    if (type == masl::PrimType::Circle) { x = c.geom[0]; y = c.geom[1]; }
    else if (type == masl::PrimType::Line || type == masl::PrimType::Path) { x = (c.geom[0] + c.geom[2]) * 0.5f; y = (c.geom[1] + c.geom[3]) * 0.5f; }
    const float cs = std::cos(at.turn) / at.size, sn = std::sin(at.turn) / at.size;
    const float* m = c.xform;
    out_xform[0] = m[0] * cs - m[2] * sn;
    out_xform[1] = m[1] * cs - m[3] * sn;
    out_xform[2] = m[0] * sn + m[2] * cs;
    out_xform[3] = m[1] * sn + m[3] * cs;
    out_xform[4] = m[0] * x + m[2] * y + m[4] - out_xform[0] * x - out_xform[2] * y;
    out_xform[5] = m[1] * x + m[3] * y + m[5] - out_xform[1] * x - out_xform[3] * y;
    return true;
}

const char* masl_make_pack(masl_engine_t* engine, const char* source, size_t length, const char* file_path) {
    if (!engine || !source) return nullptr;
    engine->last_error.clear();
    namespace fs = std::filesystem;
    const fs::path folder = file_path ? fs::path(file_path).parent_path() : fs::path();
    const auto read = [&](const std::string& name, std::vector<uint8_t>& out) {
        std::ifstream f(folder / name, std::ios::binary);
        if (!f) return false;
        out.assign(std::istreambuf_iterator<char>(f), {});
        return out.size() <= masl::PackLimits::kFile;
    };
    if (!masl::embed_pictures(std::string_view(source, length), read, engine->last_pack, engine->last_error)) return nullptr;
    if (engine->last_pack.size() > masl::PackLimits::kFile) { engine->last_error = "This particle pack would be too large"; return nullptr; }
    // Others will read it as a pack, so it has to hold up as one.
    masl::CompiledProgram as_pack;
    if (!masl::compile_masl(engine->last_pack, as_pack, engine->last_error, (folder / "pack.msprt").string())) return nullptr;
    return engine->last_pack.c_str();
}

bool masl_compile_sdf3d_to_glsl(masl_engine_t* engine,
                                const char* source,
                                size_t length,
                                bool is_scene,
                                const char* base_dir) {
    if (!engine || !source) return false;
    engine->last_error.clear();
    engine->last_glsl.clear();
    masl::Sdf3DCompileResult res = masl::compile_sdf3d(
        std::string_view(source, length), is_scene, base_dir ? base_dir : "");
    if (!res.ok) {
        engine->last_error = res.error;
        return false;
    }
    engine->last_glsl = std::move(res.glsl);
    return true;
}

bool masl_compile_sdf3d_preview(masl_engine_t* engine,
                                const char* source,
                                size_t length,
                                bool is_scene,
                                const char* base_dir,
                                const char* const* mem_names,
                                const char* const* mem_sources,
                                uint32_t mem_count) {
    if (!engine || !source) return false;
    engine->last_error.clear();
    engine->last_glsl.clear();

    masl::Sdf3DFileResolver resolver;
    if (mem_names && mem_sources && mem_count > 0u) {
        resolver = [mem_names, mem_sources, mem_count](
            const std::string& rel_path, std::string& out_src, std::string& out_resolved) -> bool {
            const std::string rel_fname = std::filesystem::path(rel_path).filename().string();
            for (uint32_t i = 0u; i < mem_count; ++i) {
                if (!mem_names[i] || !mem_sources[i]) continue;
                const std::string mname(mem_names[i]);
                const std::string mfname = std::filesystem::path(mname).filename().string();
                if (mname == rel_path || mfname == rel_fname) {
                    out_src = mem_sources[i];
                    out_resolved = mname;
                    return true;
                }
            }
            return false;
        };
    }

    masl::Sdf3DCompileResult res = masl::compile_sdf3d(
        std::string_view(source, length), is_scene, base_dir ? base_dir : "", resolver, engine->live_values);
    if (!res.ok) {
        engine->last_error = res.error;
        return false;
    }
    engine->last_glsl = res.glsl;

    masl::CompiledProgram prog{};
    prog.width  = 1280u;
    prog.height = 720u;
    prog.fps    = 60.0f;

    auto emit_u8 = [&](uint8_t v) { prog.code.push_back(v); };
    auto emit_u16 = [&](uint16_t v) {
        prog.code.push_back(uint8_t(v & 0xFFu));
        prog.code.push_back(uint8_t((v >> 8u) & 0xFFu));
    };
    auto emit_op = [&](masl::OpCode op) { emit_u8(static_cast<uint8_t>(op)); };
    auto emit_f32 = [&](float v) {
        const auto idx = static_cast<uint16_t>(prog.f32_pool.size());
        prog.f32_pool.push_back(v);
        emit_op(masl::OpCode::CONST_F32);
        emit_u16(idx);
    };
    auto emit_u32 = [&](uint32_t v) {
        const auto idx = static_cast<uint16_t>(prog.u32_pool.size());
        prog.u32_pool.push_back(v);
        emit_op(masl::OpCode::CONST_U32);
        emit_u16(idx);
    };

    prog.bpm = engine->preview_bpm;
    const std::string scene_name = res.name;
    masl::add_scene_shader(prog, std::move(res));

    emit_f32(0.0f); emit_f32(0.0f); emit_f32(float(prog.width)); emit_f32(float(prog.height));
    for (int i = 0; i < 4; ++i) emit_f32(0.0f); // tex0..3
    const size_t p0_pool_base = prog.f32_pool.size();
    for (int i = 0; i < 16; ++i) emit_f32(0.0f); // p0..15 stored consecutively
    for (int i = 0; i < 8; ++i) emit_u32(0u);    // c0..7
    emit_op(masl::OpCode::DRAW_SHADER_RECT);
    emit_u16(0u);
    emit_op(masl::OpCode::HALT);

    masl::ShotDef shot{};
    shot.name         = scene_name.empty() ? "sdf3d_preview" : scene_name;
    shot.start_sec    = 0.0f;
    shot.duration_sec = 60.0f;
    shot.code_offset  = 0u;
    shot.local_count  = 0u;
    prog.shots.push_back(std::move(shot));

    engine->sdf3d_p0_pool_base = p0_pool_base;
    engine->program = std::move(prog);
    engine->layer_cache.clear();
    return true;
}

void masl_set_sdf3d_preview_camera(masl_engine_t* engine,
                                   const float cam_pos[3],
                                   const float cam_target[3],
                                   float fov_deg,
                                   bool show_grid,
                                   int shading_mode) {
    if (!engine || engine->sdf3d_p0_pool_base == SIZE_MAX) return;
    const size_t base = engine->sdf3d_p0_pool_base;
    if (base + 10u > engine->program.f32_pool.size()) return;
    auto& pool = engine->program.f32_pool;
    if (cam_pos) {
        pool[base + 0u] = cam_pos[0];
        pool[base + 1u] = cam_pos[1];
        pool[base + 2u] = cam_pos[2];
        pool[base + 3u] = 1.0f; // enable camera override
    }
    if (cam_target) {
        pool[base + 4u] = cam_target[0];
        pool[base + 5u] = cam_target[1];
        pool[base + 6u] = cam_target[2];
    }
    pool[base + 7u] = std::clamp(fov_deg, 15.0f, 120.0f);
    pool[base + 8u] = show_grid ? 1.0f : 0.0f;
    pool[base + 9u] = static_cast<float>(std::clamp(shading_mode, 0, 3));
}

void masl_set_sdf3d_preview_selection(masl_engine_t* engine, int place, const float rgb[3]) {
    if (!engine || engine->sdf3d_p0_pool_base == SIZE_MAX) return;
    const size_t base = engine->sdf3d_p0_pool_base;
    auto& pool = engine->program.f32_pool;
    if (base + 15u > pool.size()) return;
    pool[base + 10u] = static_cast<float>(std::max(place + 1, 0));
    for (size_t c = 0; rgb && c < 3u; ++c) pool[base + 12u + c] = rgb[c];
}

void masl_set_sdf3d_preview_size(masl_engine_t* engine, uint32_t width, uint32_t height) {
    if (!engine || engine->sdf3d_p0_pool_base == SIZE_MAX || width == 0u || height == 0u) return;
    const size_t base = engine->sdf3d_p0_pool_base;
    if (base < 6u || base > engine->program.f32_pool.size()) return;
    engine->program.width  = width;
    engine->program.height = height;
    engine->program.f32_pool[base - 6u] = float(width);     // the rectangle that the scene is drawn in
    engine->program.f32_pool[base - 5u] = float(height);
}

} // extern "C"

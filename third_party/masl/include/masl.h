#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct masl_engine masl_engine_t;
typedef struct masl_gl_renderer masl_gl_renderer_t;

typedef struct {
    uint32_t width;
    uint32_t height;
    float    fps;
    float    total_duration_sec;
    uint32_t shot_count;
    uint32_t asset_count;
} masl_info_t;

// Core Engine Lifecycle & Compilation
masl_engine_t* masl_create(size_t frame_arena_bytes);
void           masl_destroy(masl_engine_t* engine);

// Pre-compile template variable & audio overrides (--var, --audio)
void           masl_clear_vars(masl_engine_t* engine);
bool           masl_set_var(masl_engine_t* engine, const char* name, const char* value);
void           masl_clear_audio(masl_engine_t* engine);
bool           masl_set_audio(masl_engine_t* engine, const char* file_path, float offset_sec);
bool           masl_set_audio_offset(masl_engine_t* engine, float offset_sec);
/* Loudness from 0 to 1 that shaders see from the next frame on, for sound that is playing rather than in a file. */
void           masl_set_audio_levels(masl_engine_t* engine, float level);

bool           masl_compile(masl_engine_t* engine, const char* source, size_t length);
bool           masl_compile_with_path(masl_engine_t* engine,
                                      const char* source,
                                      size_t length,
                                      const char* file_path);
const char*    masl_get_error(const masl_engine_t* engine);
masl_info_t    masl_get_info(const masl_engine_t* engine);

// Resolved file paths imported or loaded (CSV/JSON) during compilation
uint32_t       masl_get_import_count(const masl_engine_t* engine);
const char*    masl_get_import_path(const masl_engine_t* engine, uint32_t index);

// Declared asset metadata
uint32_t       masl_get_asset_count(const masl_engine_t* engine);
uint32_t       masl_get_asset_slot(const masl_engine_t* engine, uint32_t index);
const char*    masl_get_asset_path(const masl_engine_t* engine, uint32_t index);
bool           masl_get_asset_size(const masl_engine_t* engine, uint32_t index, uint32_t* out_width, uint32_t* out_height); // false if the file can't be read

// Shot boundary metadata
uint32_t       masl_get_shot_count(const masl_engine_t* engine);
float          masl_get_shot_start_sec(const masl_engine_t* engine, uint32_t index);
float          masl_get_shot_duration_sec(const masl_engine_t* engine, uint32_t index);
const char*    masl_get_shot_name(const masl_engine_t* engine, uint32_t index);

// Declared audio track metadata (empty string if none)
const char*    masl_get_audio_path(const masl_engine_t* engine);
float          masl_get_audio_offset(const masl_engine_t* engine);
const void*    masl_get_miniaudio_vorbis_backend(void);

// Evaluates bytecode at `time_sec` (zero heap allocations).
const void*    masl_eval_frame(masl_engine_t* engine, float time_sec);
const char*    masl_get_active_caption(const masl_engine_t* engine);

// Screen-space HUD overlay helpers (appended to active FramePacket via FrameArena; zero heap allocs)
void           masl_hud_begin(masl_engine_t* engine);
void           masl_hud_rect(masl_engine_t* engine, float x, float y, float w, float h,
                             uint32_t fill_rgba, uint32_t stroke_rgba, float stroke_w);
void           masl_hud_rounded_rect(masl_engine_t* engine, float x, float y, float w, float h, float r,
                                     uint32_t fill_rgba, uint32_t stroke_rgba, float stroke_w);
void           masl_hud_circle(masl_engine_t* engine, float cx, float cy, float r,
                               uint32_t fill_rgba, uint32_t stroke_rgba, float stroke_w);
void           masl_hud_line(masl_engine_t* engine, float x0, float y0, float x1, float y1,
                             float width, uint32_t color_rgba);
void           masl_hud_triangle(masl_engine_t* engine,
                                 float x0, float y0, float x1, float y1, float x2, float y2,
                                 uint32_t fill_rgba);
void           masl_hud_text(masl_engine_t* engine, const char* text,
                             float x, float y, float size, float align, uint32_t color_rgba);
void           masl_hud_end(masl_engine_t* engine);

// Default OpenGL 3.3+ Backend (requires active GL context in host app)
masl_gl_renderer_t* masl_gl_create(uint32_t width, uint32_t height);
void                masl_gl_resize(masl_gl_renderer_t* gl, uint32_t width, uint32_t height);

// Upload raw RGBA8 pixels into an asset slot (for host-managed buffers/images)
bool                masl_gl_upload_image_rgba(masl_gl_renderer_t* gl,
                                              uint32_t asset_id,
                                              uint32_t width,
                                              uint32_t height,
                                              const uint8_t* rgba_pixels);

// Load an image file (.png, .jpg, .bmp, .tga, etc.) from disk into an asset slot
bool                masl_gl_load_image_file(masl_gl_renderer_t* gl,
                                            uint32_t asset_id,
                                            const char* file_path);

// Automatically loads all file-backed `assets { ... }` declared in the compiled script
void                masl_gl_sync_assets(masl_gl_renderer_t* gl, const masl_engine_t* engine);

void                masl_gl_render(masl_gl_renderer_t* gl, const void* frame_packet);
void                masl_gl_blit_to_screen(masl_gl_renderer_t* gl, uint32_t window_w, uint32_t window_h);
bool                masl_gl_readback_rgba(masl_gl_renderer_t* gl, uint8_t* out_top_down_rgba);
bool                masl_gl_readback_rgba_pipelined(masl_gl_renderer_t* gl,
                                                    uint8_t* out_prev_top_down_rgba,
                                                    bool start_current,
                                                    bool read_previous);
uint32_t            masl_gl_get_output_texture(const masl_gl_renderer_t* gl);
void                masl_gl_destroy(masl_gl_renderer_t* gl);

// MASL 1.0: Native MSSL (.mssl) transpiler, live preview, and viewport picking helpers
bool                masl_compile_mssl_to_glsl(masl_engine_t* engine,
                                              const char* source,
                                              size_t length,
                                              bool is_draw);
const char*         masl_get_transpiled_glsl(const masl_engine_t* engine);
bool                masl_compile_mssl_preview(masl_engine_t* engine,
                                              const char* source,
                                              size_t length);
uint32_t            masl_get_draw_cmd_count(const masl_engine_t* engine);
bool                masl_get_draw_cmd_bounds(const masl_engine_t* engine,
                                             uint32_t index,
                                             float out_bbox[4],
                                             uint32_t* out_source_line,
                                             uint32_t* out_prim_type);
/* .mssl, .msobj and .msscene files as they are in an editor: the next compilation reads these texts and not the files.
   A name without a folder stands in for a file of that name that was not saved yet. Copies what it is given. */
void                masl_set_open_files(masl_engine_t* engine, const char* const* names, const char* const* sources, uint32_t count);

/* Where translate(), rotate() and scale() put this command: x' = m0 x + m2 y + m4, y' = m1 x + m3 y + m5. */
bool                masl_get_draw_cmd_transform(const masl_engine_t* engine, uint32_t index, float out_xform[6]);
/* Its own numbers, before any transform: x, y, w, h for a rectangle. */
bool                masl_get_draw_cmd_geometry(const masl_engine_t* engine, uint32_t index, float out_geom[4]);
/* The same transform without the `rotate:` and `scale:` of the drawing call itself: what the numbers in the script count in. */
bool                masl_get_draw_cmd_page(const masl_engine_t* engine, uint32_t index, float out_xform[6]);

// Makes a particle pack (.msprt) out of a script that holds only emitters, rigs, fns, colors and pictures: one text with the
// pictures in it. Null if something in it can't be in a pack; masl_get_error() says what. Valid until the next call.
const char*         masl_make_pack(masl_engine_t* engine, const char* source, size_t length, const char* file_path);

// Keeps the numbers of 3D scenes out of their shaders, for editors: changing a position, size or color then needs no new shader.
// It counts for the next masl_compile* call. Leave it off for playing and exporting, where fixed numbers are a little faster.
void                masl_set_live_values(masl_engine_t* engine, bool on);

// Procedural 3D SDF (.msobj / .msscene) compiler, live preview & orbit camera override
bool                masl_compile_sdf3d_to_glsl(masl_engine_t* engine,
                                               const char* source,
                                               size_t length,
                                               bool is_scene,
                                               const char* base_dir);
bool                masl_compile_sdf3d_preview(masl_engine_t* engine,
                                               const char* source,
                                               size_t length,
                                               bool is_scene,
                                               const char* base_dir,
                                               const char* const* mem_names,
                                               const char* const* mem_sources,
                                               uint32_t mem_count);
void                masl_set_sdf3d_preview_camera(masl_engine_t* engine,
                                                  const float cam_pos[3],
                                                  const float cam_target[3],
                                                  float fov_deg,
                                                  bool show_grid,
                                                  int shading_mode);

/* shading_mode 3 draws numbers instead of a picture: the nearest `place` of each pixel, counted from 1 in the order of the
   file, as red * 256 + green * 16 + blue, each (byte / 16). 0 = nothing that was placed. */

/* Draws a line around one `place`, counted from 0; -1 for none. */
void                masl_set_sdf3d_preview_selection(masl_engine_t* engine, int place, const float rgb[3]);

/* The size in pixels that the 3D preview is drawn in, 1280 x 720 after compiling. Give the renderer the same. */
void                masl_set_sdf3d_preview_size(masl_engine_t* engine, uint32_t width, uint32_t height);

/* The tempo for times in beats, 120 unless set. */
void                masl_set_sdf3d_preview_bpm(masl_engine_t* engine, float bpm);

#ifdef __cplusplus
}
#endif

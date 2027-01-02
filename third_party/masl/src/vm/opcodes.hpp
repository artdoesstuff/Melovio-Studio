#pragma once

#include "../sim/scene.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace masl {

enum class OpCode : uint8_t {
    // Constants & Memory
    CONST_F32 = 0,    // [u16 pool_idx] -> push f32
    CONST_U32,        // [u16 pool_idx] -> push u32 (bitcast to stack slot)
    LOAD_LOCAL,       // [u8 slot]      -> push locals[slot]
    STORE_LOCAL,      // [u8 slot]      -> pop -> locals[slot]
    LOAD_TIME,        // []             -> push global time_sec
    LOAD_FRAME,       // []             -> push float(frame_index)
    LOAD_SHOT_TIME,   // []             -> push time relative to active shot
    LOAD_SHOT_DUR,    // []             -> push active shot duration
    LOAD_AUDIO_LEVEL, // []             -> push audio_level [0..1]
    LOAD_AUDIO_BASS,  // []             -> push bass [0..1]
    LOAD_AUDIO_MID,   // []             -> push audio_mid [0..1]
    LOAD_AUDIO_HIGH,  // []             -> push audio_high [0..1]
    LOAD_AUDIO_BEAT,  // []             -> push beat [0..1]
    LOAD_ARRAY_ELEM,      // [u16 arr_idx]  -> pops index, pushes arrays[arr_idx][i]
    LOAD_ARRAY_ELEM_DYN,  // []             -> pops index, pops arr_id -> pushes arrays[arr_id][i]
    ARRAY_LEN_DYN,        // []             -> pops arr_id -> pushes float(len)
    LOAD_STR_ARRAY_ELEM,  // [u16 sarr_idx] -> pops index, pushes u32 str_handle
    LOAD_STR_ARRAY_ELEM_DYN, // []          -> pops index, pops sarr_id -> pushes u32 str_handle
    STR_ARRAY_LEN_DYN,    // []             -> pops sarr_id -> pushes float(len)
    LOAD_BPM,             // []             -> push prog.bpm
    LOAD_SONG_BEAT,       // []             -> push global_time * bpm / 60.0
    LOAD_SONG_BAR,        // []             -> push global_time * bpm / 240.0
    MEASURE_TEXT,         // []             -> pops (str_handle, size, font_slot) -> pushes width
    GLYPH_COUNT,          // []             -> pops str_handle -> pushes UTF-8 codepoint count
    GLYPH_AT,             // []             -> pops (str_handle, idx) -> pushes single-cp handle (0x40000000|cp)

    // Arithmetic & Math
    ADD, SUB, MUL, DIV, MOD,
    NEG, ABS, SIN, COS, TAN, ATAN, ATAN2, LERP, SQRT, POW, EXP, MIN, MAX, CLAMP, FLOOR, CEIL, FRACT, SIGN, SMOOTHSTEP, HASH2,
    NOISE2, NOISE3, RAND1,
    PACK_RGBA, PACK_HSLA, SCALE_ALPHA, MIX_COLOR,

    // Comparisons & Logic
    CMP_LT, CMP_LE, CMP_GT, CMP_GE, CMP_EQ, CMP_NE,
    NOT, PINGPONG, SPRING, PULSE, SINCE_LAST,

    // Control Flow & Rigs
    JMP,             // [i16 rel_offset]
    JMP_IF_FALSE,    // [i16 rel_offset] -> pop cond
    LOOP,            // [i16 neg_offset] -> decrements fuel watchdog
    CALL_RIG,        // [u16 rig_idx, u8 arg_count]
    RET_RIG,         // []
    RET_VAL,         // [] -> pops return value and returns to caller

    // Animation & Transforms
    TWEEN,           // [u8 ease_id] -> pops (start, end, t0, t1), pushes eased val
    EVAL_EASE,       // [u8 ease_id] -> pops t, pushes eased t
    KEYFRAME_EVAL,   // [u8 count, u8 ease_1 .. u8 ease_{n-1}] -> pops N*(t_i, v_i), pushes f32
    PUSH_XFORM,      // []
    POP_XFORM,       // []
    TRANSLATE,       // [] -> pops (x, y)
    ROTATE,          // [] -> pops (deg)
    SCALE,           // [] -> pops (sx, sy)
    SKEW,            // [] -> pops (kx_deg, ky_deg)

    // Scene, Layers & Clipping
    SET_CAMERA,      // [] -> pops (zoom, pan_x, pan_y, rot_deg, shake_amp, shake_freq)
    ALLOC_AUX4,      // [] -> pops (x, y, z, w), pushes 1-based aux_idx
    ALLOC_GRAD_STOPS,// [u8 count] -> pops count*(color, pos), pushes 0-based aux_idx
    BEGIN_LAYER,     // [u16 str_idx, u8 blend_mode, u8 shade_mode, u8 cache_flag] -> pops (opacity, blur, dissolve, sway, flutter, offset_x)
    END_LAYER,       // []
    CLEAR_LAYER,     // [] -> pops (rgba_u32)
    BEGIN_CLIP,      // []
    END_CLIP_SHAPE,  // [u8 invert_flag]
    END_CLIP,        // []

    DRAW_RECT,         // [u8 flags] -> pops (x, y, w, h, fill, stroke, stroke_w, feather, grad_pow, grad_angle, corner_r)
    DRAW_ROUNDED_RECT, // [u8 flags] -> pops (x, y, w, h, r, fill, stroke, stroke_w, feather)
    DRAW_CIRCLE,       // [u16 flags_u16] -> pops (cx, cy, r, fill, stroke, stroke_w, feather, aux, tex, trim0, trim1, dash, gap, dash_off)
    DRAW_LINE,         // [u16 flags_u16] -> pops (x0, y0, x1, y1, width, color, feather, trim0, trim1, dash, gap, dash_off)
    DRAW_TEXT,         // [u16 str_idx, u8 flags] -> pops (x, y, size, color, align)
    DRAW_TEXT_FMT,     // [u16 tmpl_idx, u16 flags] -> pops (x, y, exprs..., track, lh, maxw, size, col, align, font_slot, stroke_col, stroke_w, sh_dx, sh_dy, sh_col)
    DRAW_TEXT_DYN,     // [u16 flags] -> pops (str_handle, x, y, track, lh, maxw, size, col, align, font_slot, stroke_col, stroke_w, sh_dx, sh_dy, sh_col)
    DRAW_BLIT,         // [u8 flags] -> pops (asset_id, x, y, w, h, u0, v0, u1, v1, tint)
    DRAW_MIST,         // [u8 flags] -> pops (x, y, w, h, scale, offset_x, top_w, bot_w, color)
    DRAW_PATTERN,      // [u8 subtype, u16 flags] -> pops (x, y, w, h, p0, p1, p2, p3, col_a, col_b, feather)
    DRAW_SHADER_RECT,  // [u16 shader_idx] -> pops (x, y, w, h, tex0..3, p0..15, c0..7)
    DRAW_STAR,         // [u16 flags] -> pops (cx, cy, r_out, r_in, pts, rot_deg, fill, stroke, stroke_w, sh_idx)
    DRAW_POLY,         // [u16 flags] -> pops (cx, cy, r, sides, rot_deg, fill, stroke, stroke_w, sh_idx)
    DRAW_ARC,          // [u16 flags] -> pops (cx, cy, r, start_deg, end_deg, stroke, stroke_w, dash, gap, doff, sh_idx)
    SET_TEXT_STYLE,    // [u8 style_flags] -> pops (fill_end, ext_dx, ext_dy, ext_col, out_st_col, out_st_w)
    DRAW_PARTICLES,    // [u8 shape] -> pops (count, seed, x, y, w, h, vx, vy, size, col_a, col_b, t_val)

    // Vector Paths (polygons & quadratic/cubic Beziers)
    BEGIN_PATH,        // []
    PATH_MOVE_TO,      // [] -> pops (x, y)
    PATH_LINE_TO,      // [] -> pops (x, y)
    PATH_QUAD_TO,      // [] -> pops (cx, cy, x, y)
    PATH_CUBIC_TO,     // [] -> pops (c1x, c1y, c2x, c2y, x, y)
    PATH_CLOSE,        // []
    END_PATH,          // [u16 flags_u16] -> pops (fill, stroke, stroke_w, feather, trim0, trim1, dash, gap, dash_off)

    // Post-Processing & Captions
    POST_OP,         // [u8 post_op_type] -> pops (color_u32, p0, p1, p2, p3)
    POST_SHADER,     // [u16 shader_idx]  -> pops (p0, p1, p2, p3)
    CAPTION,         // [u16 str_idx] -> pops (t0, t1)
    TRACE,           // [u16 str_idx] -> pops f32 and logs on frame 0

    // MASL 1.0 extensions
    CUBIC_BEZIER,    // [] -> pops (t, x1, y1, x2, y2), pushes eased float
    SET_SOURCE_LINE, // [u16 line] -> sets active 1-based source line for emitted DrawCmds
    PLACE_ELEMENT,   // [] -> pops (rotate_deg, scale, opacity), applied to the DrawCmds since SET_SOURCE_LINE, around their middle

    // MASL 1.1: particles and physics
    EMITTER_BEGIN,   // [] -> pops (rate, burst, at, every, until, life_min, life_max, seed): which particles are alive
    EMITTER_NEXT,    // [i16 offset] -> the clock shows when the next particle was born; after the last one it shows now again, and this jumps
    EMITTER_DRAW,    // [u8 shape] [u8 EmitterFlags] -> pops what describes the flight and the look of this particle
    EMITTER_NUMBER,  // [] -> pushes the number of this particle, from 0
    PHYSICS_BEGIN,   // [u8 PhysicsFlags] -> pops (gravity_x, gravity_y, floor, ceiling, left, right, bounce, friction)
    PHYSICS_BODY,    // [u8 shape] -> pops (x, y, w, h, angle, vx, vy, spin, mass, bounce, friction, drag, fixed), pushes its number
    PHYSICS_SPRING,  // [u8 1 = to a point] -> pops (a, b or x, y, length, freq, damping)
    PHYSICS_KICK,    // [] -> pops (body, at, every, vx, vy, spin)
    PHYSICS_END,
    BODY_VALUE,      // [u8 0 = x, 1 = y, 2 = rotation] -> pops a body, pushes where it is
    BODY_COUNT,      // [] -> how many bodies there are so far

    HALT
};

enum EmitterFlags : uint8_t {
    EMITTER_HAS_FLOOR     = 1,
    EMITTER_HAS_COLOR_END = 2,
    EMITTER_HAS_SIZE_END  = 4
};

enum class EmitterShape : uint8_t { Circle = 0, Square, Confetti, Spark, Glow, Image };

enum PhysicsFlags : uint8_t {
    PHYSICS_FLOOR   = 1,
    PHYSICS_CEILING = 2,
    PHYSICS_LEFT    = 4,
    PHYSICS_RIGHT   = 8
};

enum class EaseType : uint8_t {
    Linear = 0,
    SineIn, SineOut, SineInOut,
    QuadIn, QuadOut, QuadInOut,
    CubicIn, CubicOut, CubicInOut,
    QuintIn, QuintOut, QuintInOut,
    BackOut, BackInOut,
    ElasticOut,
    BounceOut,
    FirstCurve = 128    // 128 + i is `ease bezier(x1, y1, x2, y2)`, entry i of CompiledProgram::ease_curves
};

enum class TransitionMode : uint8_t {
    None = 0,
    Crossfade,
    DipToColor,
    Wipe,
    Slide
};

struct TransitionSpec {
    TransitionMode mode         = TransitionMode::None;
    float          duration_sec = 0.0f;
    float          angle_deg    = 0.0f;
    float          feather      = 0.03f;
    uint32_t       color        = 0xFF000000u;
    EaseType       ease         = EaseType::SineInOut;
    bool           pad          = false;
};

struct RigDef {
    std::string name;
    uint32_t    code_offset;
    uint8_t     param_count;
    uint8_t     local_count;
    bool        is_fn = false;
};

struct ShotDef {
    std::string    name;
    float          start_sec;
    float          duration_sec;
    uint32_t       code_offset;
    uint8_t        local_count;
    TransitionSpec transition;
};

struct AssetDef {
    std::string name;
    uint32_t    slot_id;
    std::string file_path;
    uint32_t    width  = 0;
    uint32_t    height = 0;
};

struct AudioTrackDef {
    std::string        file_path;
    float              offset_sec   = 0.0f;
    float              fps          = 60.0f;
    float              duration_sec = 0.0f;
    std::vector<float> level_env; // Per-frame RMS loudness [0..1]
    std::vector<float> bass_env;  // Per-frame low-pass energy (<150Hz) [0..1]
    std::vector<float> mid_env;   // Per-frame mid-band energy (150-2000Hz) [0..1]
    std::vector<float> high_env;  // Per-frame high-band energy (>2000Hz) [0..1]
    std::vector<float> beat_env;  // Per-frame onset beat pulse [0..1]
};

struct TextSegment {
    bool     is_expr   = false;
    uint16_t str_idx   = 0;
    uint8_t  fmt_kind  = 0; // 0 = auto (%.6g), 1 = fixed (%.*f), 2 = int (%lld)
    uint8_t  precision = 0;
    uint8_t  width     = 0;
    bool     zero_pad  = false;
};

struct TextTemplate {
    uint8_t                  expr_count = 0;
    std::vector<TextSegment> segments;
};

struct CompiledProgram {
    uint32_t width      = 1920;
    uint32_t height     = 1080;
    float    fps        = 60.0f;
    float    bpm        = 120.0f;
    uint64_t compile_id = 1;

    std::vector<uint8_t>            code;
    std::vector<float>              f32_pool;
    std::vector<uint32_t>           u32_pool;
    std::vector<std::string>        str_pool;
    std::vector<TextTemplate>       text_templates;
    std::vector<std::vector<float>>    arrays;
    std::vector<std::vector<uint16_t>> str_arrays;

    std::vector<AssetDef>           assets;
    std::vector<RigDef>             rigs;
    std::vector<ShotDef>            shots;
    std::vector<std::string>        imported_files;
    std::string                     font_path;
    std::vector<std::string>        font_paths; // [0]=default, [1..7]=named font slots
    std::vector<std::array<float, 4>> ease_curves;  // x1, y1, x2, y2; at most 128
    std::vector<std::string>        custom_shaders; // GLSL fragment shaders for post { shader(...) } and shader_rect(...)
    std::vector<std::shared_ptr<const SceneExtras>> shader_scenes; // by index of custom_shaders; empty for what is not a 3D scene
    AudioTrackDef                   audio;

    float total_duration() const noexcept {
        if (shots.empty()) return 0.0f;
        const auto& last = shots.back();
        return last.start_sec + last.duration_sec;
    }
};

} // namespace masl

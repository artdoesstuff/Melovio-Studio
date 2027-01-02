#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace masl {

class FrameArena {
public:
    FrameArena(uint8_t* buffer, size_t capacity)
        : base_(buffer), capacity_(capacity), offset_(0) {}

    void reset() noexcept { offset_ = 0; }

    template <typename T>
    T* alloc(size_t count = 1) noexcept {
        static_assert(std::is_trivially_destructible_v<T>,
                      "Arena types must be trivially destructible");
        const size_t align = alignof(T);
        const size_t aligned = (offset_ + (align - 1)) & ~(align - 1);
        const size_t bytes = sizeof(T) * count;

        if (aligned + bytes > capacity_) {
            return nullptr;
        }
        offset_ = aligned + bytes;
        return reinterpret_cast<T*>(base_ + aligned);
    }

    size_t bytes_used() const noexcept { return offset_; }
    size_t remaining() const noexcept { return capacity_ > offset_ ? (capacity_ - offset_) : 0; }

private:
    uint8_t* base_;
    size_t   capacity_;
    size_t   offset_;
};

enum class PrimType : uint32_t {
    Rect         = 1,
    RoundedRect  = 2,
    Circle       = 3,
    Line         = 4,
    Glyph        = 5,
    Blit         = 6,
    Path         = 7,
    Noise        = 8,
    BeginClip    = 9,
    EndClipShape = 10,
    EndClip      = 11,
    Pattern      = 12,
    ShaderRect   = 13
};

enum PrimFlags : uint32_t {
    PRIM_NONE         = 0,
    PRIM_HAS_FILL     = 1 << 0,
    PRIM_HAS_STROKE   = 1 << 1,
    PRIM_SCREEN_SPACE = 1 << 2,
    PRIM_GRADIENT_V   = 1 << 3,
    PRIM_EXP_FALLOFF  = 1 << 4,
    PRIM_MOON_SURFACE = 1 << 5,
    PRIM_HAS_TRIM     = 1 << 6,
    PRIM_GRADIENT_R     = 1 << 7,
    PRIM_HAS_DASH       = 1 << 8,
    PRIM_GRADIENT_MULTI = 1 << 9,
    PRIM_HAS_SHADOW     = 1 << 10,
    PRIM_FILL_EVENODD   = 1 << 11,
    PRIM_CAP_BUTT       = 1 << 12,
    PRIM_CAP_SQUARE     = 1 << 13,
    PRIM_TEXT_VERTICAL  = 1 << 14,
    PRIM_VALIGN_MIDDLE  = 1 << 15
};

constexpr uint32_t pack_rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) noexcept {
    return (uint32_t(a) << 24) | (uint32_t(b) << 16) | (uint32_t(g) << 8) | uint32_t(r);
}

struct alignas(16) DrawCmd {
    uint32_t type;         // PrimType
    uint32_t flags;        // PrimFlags bitmask
    uint32_t fill_color;   // Packed RGBA8 (or tint for Blit, or gradient start)
    uint32_t stroke_color; // Packed RGBA8 (or gradient end)

    float    xform[6];     // Resolved 2x3 affine world transform: [a, b, c, d, tx, ty]
    uint32_t asset_id;     // Texture asset slot (Blit) or packed (trim_start_u16 | trim_end_u16<<16)
    float    feather;      // Anti-aliasing width in px

    // Geometry:
    //   Rect/RoundedRect/Glyph/Blit/Noise: [x, y, w, h]
    //   Circle: [cx, cy, r, r]
    //   Line: [x0, y0, x1, y1]
    //   Path: [bbox_min_x, bbox_min_y, bbox_max_x, bbox_max_y]
    float    geom[4];

    // Parameters:
    //   Rect/RoundedRect: [grad_pow_or_r, stroke_width, grad_angle_rad, corner_r]
    //   Circle: [r, stroke_width, aux, tex_or_packed_dash]
    //   Line: [0, stroke_width, 0, packed_dash]
    //   Glyph/Blit: [u0, v0, u1, v1]
    //   Path: [float(seg_offset), stroke_width, float(seg_count), packed_dash]
    //   ShaderRect: [tex0..tex3 asset slots]; asset_id = custom shader index,
    //               stroke_color = aux offset of 4 param vec4s + 8 packed colours
    float    params[4];
};

static_assert(sizeof(DrawCmd) == 80, "DrawCmd must remain 80 bytes");
static_assert(std::is_trivially_copyable_v<DrawCmd>, "DrawCmd must be POD");

// 32-byte (2 x vec4) path segment for GPU texture buffer evaluation
struct alignas(16) PathSeg {
    float p0x, p0y; // Start point
    float p1x, p1y; // Quadratic Bezier control point (unused when is_quad == 0)
    float p2x, p2y; // End point
    float is_quad;  // 0.0 = line segment (p0 -> p2), 1.0 = quadratic Bezier (p0, p1, p2)
    float pad;      // Cumulative arc length at end of this segment
};

static_assert(sizeof(PathSeg) == 32, "PathSeg must remain 32 bytes");
static_assert(std::is_trivially_copyable_v<PathSeg>, "PathSeg must be POD");

struct alignas(16) AuxVec4 {
    float x, y, z, w;
};
static_assert(sizeof(AuxVec4) == 16, "AuxVec4 must remain 16 bytes");

enum class BlendMode : uint32_t {
    Normal   = 0,
    Multiply = 1,
    Screen   = 2,
    Overlay  = 3,
    Mask     = 4,
    Cutout   = 5,
    Additive = 6
};

enum class LayerShadeMode : uint32_t {
    None    = 0,
    TreeRim = 1,
    HillRim = 2
};

struct LayerSlice {
    uint32_t       name_hash;
    BlendMode      blend;
    float          opacity;
    uint32_t       cmd_offset;
    uint32_t       cmd_count;
    uint32_t       clear_color;
    bool           has_clear;
    float          blur_radius;
    float          dissolve;
    float          sway_px;
    float          flutter_time;
    float          offset_x;
    LayerShadeMode shade_mode;
    bool           cache_static;
    uint64_t       cache_key;
    float          alpha_gain;
    float          persp_x;
    float          persp_y;
    float          persp_fov;
};

enum class PostOpType : uint32_t {
    Grain          = 1,
    Posterize      = 2,
    Threshold      = 3,
    ChromaticShift = 4,
    BoxBlur        = 5,
    Letterbox      = 6,
    Bloom          = 7,
    Vignette       = 8,
    Contrast       = 9,
    ZoomBlur       = 10,
    Glitch         = 11,
    ColorGrade     = 12,
    HalftonePost   = 13,
    Trail          = 14,
    Refract        = 15,
    CustomShader   = 16,
    DepthOfField   = 17,    // these two only in the post { } of a 3D scene
    DepthGlow      = 18
};

struct alignas(16) PostPass {
    PostOpType op;
    uint32_t   color;
    uint32_t   shader_idx; // CustomShader: index into FramePacket::custom_shaders
    uint32_t   layer_tag;  // 0 = whole shot, otherwise 1 + index into FramePacket::layers
    float      params[4];
};

struct CameraState {
    float xform[6];
    float zoom;
};

enum class TransitionType : uint32_t {
    None       = 0,
    Crossfade  = 1,
    DipToColor = 2,
    Wipe       = 3,
    Slide      = 4
};

struct alignas(16) TransitionDesc {
    TransitionType type;
    float          progress;   // Eased [0.0 .. 1.0]
    float          angle_rad;  // Direction for Wipe / Slide
    float          feather;    // Edge softness for Wipe
    uint32_t       color;      // Packed RGBA8 for DipToColor
    uint32_t       pad[3];
};

struct ShotSlice {
    CameraState camera;
    uint32_t    layer_offset;
    uint32_t    layer_count;
    uint32_t    post_offset;
    uint32_t    post_count;
};

/// The `rotate:` (in radians) and `scale:` of the call that made a DrawCmd. They are in its xform, too.
struct CmdPlace {
    float turn;
    float size;
};

struct FramePacket {
    uint32_t          width;
    uint32_t          height;
    uint32_t          frame_index;
    float             time_sec;
    CameraState       camera;

    const DrawCmd*    commands;
    uint32_t          command_count;

    const PathSeg*    path_segments;
    uint32_t          path_seg_count;

    const AuxVec4*    aux_vec4;
    uint32_t          aux_count;

    const LayerSlice* layers;
    uint32_t          layer_count;

    const PostPass*   post_passes;
    uint32_t          post_count;

    ShotSlice         shots[2];
    uint32_t          shot_count;
    TransitionDesc    transition;

    LayerSlice        caption_layer;
    bool              has_caption_layer;
    const char*       active_caption;

    LayerSlice        hud_layer;
    bool              has_hud_layer;

    const uint8_t*    font_atlas_pixels;
    uint32_t          font_atlas_w;
    uint32_t          font_atlas_h;
    uint32_t          font_atlas_is_sdf;
    uint64_t          font_atlas_version;

    uint32_t          command_capacity;
    uint32_t          path_seg_capacity;
    const char* const* custom_shaders;
    uint32_t           custom_shader_count;
    const float* const* shader_live;            // per custom shader: numbers for its uLive, or null
    const uint32_t*    shader_live_count;

    // MASL 1.0: live audio envelopes & optional per-DrawCmd 1-based source line map
    float             audio_level;
    float             audio_bass;
    float             audio_mid;
    float             audio_high;
    float             audio_beat;
    const uint32_t*   command_lines;
    uint32_t          command_line_count;
    const CmdPlace*   command_places;   // as many as command_lines
};

} // namespace masl

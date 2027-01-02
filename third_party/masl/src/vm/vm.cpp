#include "vm.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace masl {

namespace {

constexpr float PI = 3.14159265358979323846f;

// Classic Ken Perlin 3D Improved Noise permutation table
constexpr uint8_t kPerm256[256] = {
    151,160,137,91,90,15,131,13,201,95,96,53,194,233,7,225,
    140,36,103,30,69,142,8,99,37,240,21,10,23,190,6,148,
    247,120,234,75,0,26,197,62,94,252,219,203,117,35,11,32,
    57,177,33,88,237,149,56,87,174,20,125,136,171,168,68,175,
    74,165,71,134,139,48,27,166,77,146,158,231,83,111,229,122,
    60,211,133,230,220,105,92,41,55,46,245,40,244,102,143,54,
    65,25,63,161,1,216,80,73,209,76,132,187,208,89,18,169,
    200,196,135,130,116,188,159,86,164,100,109,198,173,186,3,64,
    52,217,226,250,124,123,5,202,38,147,118,126,255,82,85,212,
    207,206,59,227,47,16,58,17,182,189,28,42,223,183,170,213,
    119,248,152,2,44,154,163,70,221,153,101,155,167,43,172,9,
    129,22,39,253,19,98,108,110,79,113,224,232,178,185,112,104,
    218,246,97,228,251,34,242,193,238,210,144,12,191,179,162,241,
    81,51,145,235,249,14,239,107,49,192,214,31,181,199,106,157,
    184,84,204,176,115,121,50,45,127,4,150,254,138,236,205,93,
    222,114,67,29,24,72,243,141,128,195,78,66,215,61,156,180
};

inline uint8_t perm_at(int i) noexcept { return kPerm256[i & 255]; }
inline float fade_perlin(float t) noexcept { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }
inline float lerp_f(float a, float b, float t) noexcept { return a + t * (b - a); }

inline float grad_perlin(int hash, float x, float y, float z) noexcept {
    int h = hash & 15;
    float u = h < 8 ? x : y;
    float v = h < 4 ? y : (h == 12 || h == 14 ? x : z);
    return ((h & 1) == 0 ? u : -u) + ((h & 2) == 0 ? v : -v);
}

float perlin_noise3(float x, float y, float z) noexcept {
    int X = static_cast<int>(std::floor(x)) & 255;
    int Y = static_cast<int>(std::floor(y)) & 255;
    int Z = static_cast<int>(std::floor(z)) & 255;
    x -= std::floor(x);
    y -= std::floor(y);
    z -= std::floor(z);

    float u = fade_perlin(x);
    float v = fade_perlin(y);
    float w = fade_perlin(z);

    int A  = perm_at(X) + Y;
    int AA = perm_at(A) + Z;
    int AB = perm_at(A + 1) + Z;
    int B  = perm_at(X + 1) + Y;
    int BA = perm_at(B) + Z;
    int BB = perm_at(B + 1) + Z;

    float g000 = grad_perlin(perm_at(AA),     x,        y,        z);
    float g100 = grad_perlin(perm_at(BA),     x - 1.0f, y,        z);
    float g010 = grad_perlin(perm_at(AB),     x,        y - 1.0f, z);
    float g110 = grad_perlin(perm_at(BB),     x - 1.0f, y - 1.0f, z);
    float g001 = grad_perlin(perm_at(AA + 1), x,        y,        z - 1.0f);
    float g101 = grad_perlin(perm_at(BA + 1), x - 1.0f, y,        z - 1.0f);
    float g011 = grad_perlin(perm_at(AB + 1), x,        y - 1.0f, z - 1.0f);
    float g111 = grad_perlin(perm_at(BB + 1), x - 1.0f, y - 1.0f, z - 1.0f);

    float res = lerp_f(
        lerp_f(lerp_f(g000, g100, u), lerp_f(g010, g110, u), v),
        lerp_f(lerp_f(g001, g101, u), lerp_f(g011, g111, u), v),
        w);
    return std::clamp(res, -1.0f, 1.0f);
}

inline float eval_cubic_bezier(float t, float x1, float y1, float x2, float y2) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    x1 = std::clamp(x1, 0.0f, 1.0f);
    x2 = std::clamp(x2, 0.0f, 1.0f);
    auto sample_x = [&](float u) noexcept {
        const float iu = 1.0f - u;
        return 3.0f * iu * iu * u * x1 + 3.0f * iu * u * u * x2 + u * u * u;
    };
    auto sample_dx = [&](float u) noexcept {
        const float iu = 1.0f - u;
        return 3.0f * iu * iu * x1 + 6.0f * iu * u * (x2 - x1) + 3.0f * u * u * (1.0f - x2);
    };
    auto sample_y = [&](float u) noexcept {
        const float iu = 1.0f - u;
        return 3.0f * iu * iu * u * y1 + 3.0f * iu * u * u * y2 + u * u * u;
    };
    float u = t;
    for (int i = 0; i < 6; ++i) {
        const float err = sample_x(u) - t;
        if (std::fabs(err) < 1e-5f) return sample_y(u);
        const float dx = sample_dx(u);
        if (std::fabs(dx) < 1e-5f) break;
        u = std::clamp(u - err / dx, 0.0f, 1.0f);
    }
    float lo = 0.0f, hi = 1.0f;
    u = t;
    for (int i = 0; i < 16; ++i) {
        const float x = sample_x(u);
        if (std::fabs(x - t) < 1e-5f) break;
        if (x < t) lo = u;
        else hi = u;
        u = 0.5f * (lo + hi);
    }
    return sample_y(u);
}

inline float eval_ease(EaseType type, float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    switch (type) {
        case EaseType::Linear:     return t;
        case EaseType::SineIn:     return 1.0f - std::cos((t * PI) * 0.5f);
        case EaseType::SineOut:    return std::sin((t * PI) * 0.5f);
        case EaseType::SineInOut:  return -(std::cos(PI * t) - 1.0f) * 0.5f;
        case EaseType::QuadIn:     return t * t;
        case EaseType::QuadOut:    return 1.0f - (1.0f - t) * (1.0f - t);
        case EaseType::QuadInOut:  return t < 0.5f ? 2.0f * t * t : 1.0f - std::pow(-2.0f * t + 2.0f, 2.0f) * 0.5f;
        case EaseType::CubicIn:    return t * t * t;
        case EaseType::CubicOut:   return 1.0f - std::pow(1.0f - t, 3.0f);
        case EaseType::CubicInOut: return t < 0.5f ? 4.0f * t * t * t : 1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) * 0.5f;
        case EaseType::QuintIn:    return t * t * t * t * t;
        case EaseType::QuintOut:   return 1.0f - std::pow(1.0f - t, 5.0f);
        case EaseType::QuintInOut: return t < 0.5f ? 16.0f * t * t * t * t * t : 1.0f - std::pow(-2.0f * t + 2.0f, 5.0f) * 0.5f;
        case EaseType::BackOut: {
            constexpr float c1 = 1.70158f;
            constexpr float c3 = c1 + 1.0f;
            const float u = t - 1.0f;
            return 1.0f + c3 * u * u * u + c1 * u * u;
        }
        case EaseType::BackInOut: {
            constexpr float c1 = 1.70158f;
            constexpr float c2 = c1 * 1.525f;
            if (t < 0.5f) {
                const float u = 2.0f * t;
                return (u * u * ((c2 + 1.0f) * u - c2)) * 0.5f;
            }
            const float u = 2.0f * t - 2.0f;
            return (u * u * ((c2 + 1.0f) * u + c2) + 2.0f) * 0.5f;
        }
        case EaseType::ElasticOut: {
            if (t <= 0.0f) return 0.0f;
            if (t >= 1.0f) return 1.0f;
            constexpr float c4 = (2.0f * PI) / 3.0f;
            return std::pow(2.0f, -10.0f * t) * std::sin((t * 10.0f - 0.75f) * c4) + 1.0f;
        }
        case EaseType::BounceOut: {
            constexpr float n1 = 7.5625f;
            constexpr float d1 = 2.75f;
            if (t < 1.0f / d1) {
                return n1 * t * t;
            } else if (t < 2.0f / d1) {
                const float u = t - 1.5f / d1;
                return n1 * u * u + 0.75f;
            } else if (t < 2.5f / d1) {
                const float u = t - 2.25f / d1;
                return n1 * u * u + 0.9375f;
            } else {
                const float u = t - 2.625f / d1;
                return n1 * u * u + 0.984375f;
            }
        }
        case EaseType::FirstCurve: break;
    }
    return t;
}

struct Mat2D {
    float m[6];

    static Mat2D identity() noexcept { return {{1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f}}; }

    static Mat2D mul(const Mat2D& p, const Mat2D& c) noexcept {
        return {{
            p.m[0] * c.m[0] + p.m[2] * c.m[1],
            p.m[1] * c.m[0] + p.m[3] * c.m[1],
            p.m[0] * c.m[2] + p.m[2] * c.m[3],
            p.m[1] * c.m[2] + p.m[3] * c.m[3],
            p.m[0] * c.m[4] + p.m[2] * c.m[5] + p.m[4],
            p.m[1] * c.m[4] + p.m[3] * c.m[5] + p.m[5]
        }};
    }
};

uint32_t fnv1a_hash(const std::string& s) noexcept {
    uint32_t h = 2166136261u;
    for (unsigned char c : s) {
        h ^= c;
        h *= 16777619u;
    }
    return h;
}

inline float u32_bits_to_f32(uint32_t u) noexcept {
    float v = 0.0f;
    std::memcpy(&v, &u, sizeof(v));
    return v;
}

inline float eval_ease(const CompiledProgram& prog, EaseType type, float t) noexcept {
    const size_t curve = static_cast<size_t>(type) - static_cast<size_t>(EaseType::FirstCurve);     // huge for the named ones
    if (curve >= prog.ease_curves.size()) return eval_ease(type, t);
    const auto& c = prog.ease_curves[curve];
    return eval_cubic_bezier(std::clamp(t, 0.0f, 1.0f), c[0], c[1], c[2], c[3]);
}

static std::string_view resolve_str_handle(const CompiledProgram& prog, uint32_t h, char utf8_buf[8]) noexcept {
    if ((h & 0x40000000u) != 0u) {
        uint32_t cp = h & 0x1FFFFFu;
        int len = 0;
        if (cp < 0x80u) {
            utf8_buf[0] = static_cast<char>(cp); len = 1;
        } else if (cp < 0x800u) {
            utf8_buf[0] = static_cast<char>(0xC0u | (cp >> 6));
            utf8_buf[1] = static_cast<char>(0x80u | (cp & 0x3Fu));
            len = 2;
        } else if (cp < 0x10000u) {
            utf8_buf[0] = static_cast<char>(0xE0u | (cp >> 12));
            utf8_buf[1] = static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
            utf8_buf[2] = static_cast<char>(0x80u | (cp & 0x3Fu));
            len = 3;
        } else {
            utf8_buf[0] = static_cast<char>(0xF0u | (cp >> 18));
            utf8_buf[1] = static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu));
            utf8_buf[2] = static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
            utf8_buf[3] = static_cast<char>(0x80u | (cp & 0x3Fu));
            len = 4;
        }
        return std::string_view(utf8_buf, static_cast<size_t>(len));
    }
    if (h < prog.str_pool.size()) {
        return prog.str_pool[h];
    }
    return {};
}


inline uint32_t f32_to_u32_bits(float v) noexcept {
    uint32_t u;
    std::memcpy(&u, &v, sizeof(uint32_t));
    return u;
}

inline float u32_to_f32_bits(uint32_t u) noexcept {
    float v;
    std::memcpy(&v, &u, sizeof(float));
    return v;
}

inline uint32_t pack_trim_u32(float t0, float t1) noexcept {
    uint32_t a = static_cast<uint32_t>(std::lround(std::clamp(t0, 0.0f, 1.0f) * 65535.0f));
    uint32_t b = static_cast<uint32_t>(std::lround(std::clamp(t1, 0.0f, 1.0f) * 65535.0f));
    return (a & 0xFFFFu) | ((b & 0xFFFFu) << 16u);
}

inline float pack_dash_f32(float dash_len, float gap_len, float dash_offset) noexcept {
    if (dash_len <= 0.0f) return 0.0f;
    float period = dash_len + std::max(0.0f, gap_len);
    if (period <= 1e-5f) return 0.0f;
    uint32_t d11 = static_cast<uint32_t>(std::clamp(std::round(dash_len * 4.0f), 1.0f, 2047.0f));
    uint32_t g11 = static_cast<uint32_t>(std::clamp(std::round(std::max(0.0f, gap_len) * 4.0f), 0.0f, 2047.0f));
    float norm_off = std::fmod(dash_offset, period) / period;
    if (norm_off < 0.0f) norm_off += 1.0f;
    uint32_t p10 = static_cast<uint32_t>(std::clamp(std::round(norm_off * 1023.0f), 0.0f, 1023.0f));
    uint32_t packed = d11 | (g11 << 11u) | (p10 << 22u);
    return u32_to_f32_bits(packed);
}

/// The box of a DrawCmd in its own coordinates: x0, y0, x1, y1.
inline std::array<float, 4> own_box(const DrawCmd& c) noexcept {
    const float* g = c.geom;
    switch (static_cast<PrimType>(c.type)) {
        case PrimType::Circle: return {g[0] - g[2], g[1] - g[2], g[0] + g[2], g[1] + g[2]};
        case PrimType::Line:   return {std::min(g[0], g[2]), std::min(g[1], g[3]), std::max(g[0], g[2]), std::max(g[1], g[3])};
        case PrimType::Path:   return {g[0], g[1], g[2], g[3]};
        default:               return {g[0], g[1], g[0] + g[2], g[1] + g[3]};
    }
}

/// Turns and sizes what one drawing call made, around its middle. `page` is the transform that it was drawn under.
void place_element(DrawCmd* first, DrawCmd* last, const Mat2D& page, float turn, float size) noexcept {
    const float* m   = page.m;
    const float  det = m[0] * m[3] - m[1] * m[2];
    if (first >= last || std::fabs(det) < 1e-12f) return;
    Mat2D back{{m[3] / det, -m[1] / det, -m[2] / det, m[0] / det, 0.0f, 0.0f}};
    back.m[4] = -(back.m[0] * m[4] + back.m[2] * m[5]);
    back.m[5] = -(back.m[1] * m[4] + back.m[3] * m[5]);

    float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
    for (const DrawCmd* c = first; c != last; ++c) {
        Mat2D own;
        std::memcpy(own.m, c->xform, sizeof(own.m));
        own = Mat2D::mul(back, own);
        const auto box = own_box(*c);
        for (int i = 0; i < 4; ++i) {
            const float x = box[(i & 1) ? 2 : 0], y = box[(i & 2) ? 3 : 1];
            const float at[2] = {own.m[0] * x + own.m[2] * y + own.m[4], own.m[1] * x + own.m[3] * y + own.m[5]};
            for (int k = 0; k < 2; ++k) { lo[k] = std::min(lo[k], at[k]); hi[k] = std::max(hi[k], at[k]); }
        }
    }
    const float mx = (lo[0] + hi[0]) * 0.5f, my = (lo[1] + hi[1]) * 0.5f;
    const float c = std::cos(turn) * size, s = std::sin(turn) * size;
    const Mat2D around{{c, s, -s, c, mx - c * mx + s * my, my - s * mx - c * my}};
    const Mat2D whole = Mat2D::mul(Mat2D::mul(page, around), back);
    for (DrawCmd* d = first; d != last; ++d) {
        Mat2D own;
        std::memcpy(own.m, d->xform, sizeof(own.m));
        own = Mat2D::mul(whole, own);
        std::memcpy(d->xform, own.m, sizeof(own.m));
    }
}

/// Makes what one drawing call made more transparent, with the colors that it keeps in the aux buffer.
void fade_element(DrawCmd* first, DrawCmd* last, AuxVec4* auxs, uint32_t aux_first, uint32_t aux_last, float opacity) noexcept {
    const auto fade = [opacity](uint32_t col) noexcept {
        return (col & 0x00FFFFFFu) | (static_cast<uint32_t>(std::lround(float(col >> 24) * opacity)) << 24);
    };
    const auto mine = [&](uint32_t i) noexcept { return i >= aux_first && i < aux_last; };
    uint32_t shadow_done = 0, grad_done = 0; // the letters of a text share these
    for (DrawCmd* c = first; c != last; ++c) {
        const auto type = static_cast<PrimType>(c->type);
        if (type == PrimType::ShaderRect) continue;
        c->fill_color   = fade(c->fill_color);
        c->stroke_color = fade(c->stroke_color);
        if (const uint32_t sh = c->flags >> 16u; sh > 0u && sh != shadow_done && mine(sh - 1u)) {
            auxs[sh - 1u].w = u32_to_f32_bits(fade(f32_to_u32_bits(auxs[sh - 1u].w)));
            shadow_done = sh;
        }
        if ((c->flags & PRIM_GRADIENT_MULTI) != 0u) {
            const uint32_t from = c->asset_id & 0xFFFFu, count = c->asset_id >> 16u;
            for (uint32_t i = from; i < from + count; ++i) {
                if (mine(i)) auxs[i].y = u32_to_f32_bits(fade(f32_to_u32_bits(auxs[i].y)));
            }
        } else if (type == PrimType::Glyph && (c->flags & PRIM_GRADIENT_V) != 0u && c->asset_id > 0u && c->asset_id != grad_done &&
                   mine(c->asset_id - 1u)) {
            auxs[c->asset_id - 1u].w *= opacity;
            grad_done = c->asset_id;
        }
    }
}


struct CallFrame {
    uint32_t return_ip;
    uint32_t local_base;
    uint32_t local_count;
};

struct PathBuilder {
    bool     active      = false;
    uint32_t seg_offset  = 0;
    float    sub_start_x = 0.0f;
    float    sub_start_y = 0.0f;
    float    cur_x       = 0.0f;
    float    cur_y       = 0.0f;
    float    cum_len     = 0.0f;
    bool     has_point   = false;
    float    min_x       =  1e9f;
    float    min_y       =  1e9f;
    float    max_x       = -1e9f;
    float    max_y       = -1e9f;

    void include_pt(float x, float y) noexcept {
        min_x = std::min(min_x, x);
        min_y = std::min(min_y, y);
        max_x = std::max(max_x, x);
        max_y = std::max(max_y, y);
    }

    void add_line(PathSeg* segs, uint32_t& count, uint32_t max_segs, float x1, float y1) noexcept {
        if (!has_point || count >= max_segs) return;
        const float dx = x1 - cur_x;
        const float dy = y1 - cur_y;
        cum_len += std::sqrt(dx * dx + dy * dy);

        PathSeg& s = segs[count++];
        s.p0x = cur_x; s.p0y = cur_y;
        s.p1x = 0.0f;  s.p1y = 0.0f;
        s.p2x = x1;    s.p2y = y1;
        s.is_quad = 0.0f;
        s.pad = cum_len;
        include_pt(cur_x, cur_y);
        include_pt(x1, y1);
        cur_x = x1;
        cur_y = y1;
    }

    void add_quad(PathSeg* segs, uint32_t& count, uint32_t max_segs,
                  float cx, float cy, float x1, float y1) noexcept {
        if (!has_point || count >= max_segs) return;
        float approx_len = 0.0f;
        float px = cur_x, py = cur_y;
        for (int k = 1; k <= 8; ++k) {
            float t  = float(k) * 0.125f;
            float mt = 1.0f - t;
            float nx = mt * mt * cur_x + 2.0f * mt * t * cx + t * t * x1;
            float ny = mt * mt * cur_y + 2.0f * mt * t * cy + t * t * y1;
            approx_len += std::hypot(nx - px, ny - py);
            px = nx; py = ny;
        }
        cum_len += approx_len;

        PathSeg& s = segs[count++];
        s.p0x = cur_x; s.p0y = cur_y;
        s.p1x = cx;    s.p1y = cy;
        s.p2x = x1;    s.p2y = y1;
        s.is_quad = 1.0f;
        s.pad = cum_len;
        include_pt(cur_x, cur_y);
        include_pt(cx, cy);
        include_pt(x1, y1);
        cur_x = x1;
        cur_y = y1;
    }
};

bool eval_shot_slice(const CompiledProgram& prog,
                     const FontAtlas& font,
                     const ShotDef& shot,
                     uint32_t shot_index,
                     float global_time,
                     uint32_t frame_index,
                     FrameArena& arena,
                     CpuLayerCache* cpu_cache,
                     DrawCmd* cmds, uint32_t& cmd_count, uint32_t max_cmds,
                     PathSeg* segs, uint32_t& seg_count, uint32_t max_segs,
                     AuxVec4* auxs, uint32_t& aux_count, uint32_t max_aux,
                     LayerSlice* layers, uint32_t& layer_count, uint32_t max_layers,
                     PostPass* posts, uint32_t& post_count, uint32_t max_posts,
                     ShotSlice& out_slice,
                     const std::string*& out_caption,
                     std::string& out_error,
                     uint32_t* cmd_lines = nullptr,
                     CmdPlace* cmd_places = nullptr) {
    std::memset(&out_slice, 0, sizeof(ShotSlice));
    out_slice.camera.zoom = 1.0f;
    Mat2D id = Mat2D::identity();
    std::memcpy(out_slice.camera.xform, id.m, sizeof(id.m));
    out_slice.layer_offset = layer_count;
    out_slice.post_offset  = post_count;

    const float shot_now    = std::clamp(global_time - shot.start_sec, 0.0f, shot.duration_sec);
    const float shot_dur    = shot.duration_sec;
    const float global_now  = global_time;
    const uint32_t frame_now = frame_index;
    float shot_time = shot_now;
    const auto level_at = [&](const std::vector<float>& env) { return frame_index < env.size() ? env[frame_index] : 0.0f; };
    float audio_level = 0.0f, audio_bass = 0.0f, audio_mid = 0.0f, audio_high = 0.0f, audio_beat = 0.0f;
    const auto read_levels = [&] {
        audio_level = level_at(prog.audio.level_env);
        audio_bass  = level_at(prog.audio.bass_env);
        audio_mid   = level_at(prog.audio.mid_env);
        audio_high  = level_at(prog.audio.high_env);
        audio_beat  = level_at(prog.audio.beat_env);
    };
    read_levels();
    // What the script reads as the time can be another moment of the shot for a while: the birth of a particle, or the start.
    const auto set_clock = [&](float seconds) {
        shot_time   = seconds;
        global_time = shot.start_sec + seconds;
        frame_index = uint32_t(std::floor(std::max(global_time, 0.0f) * prog.fps));
        read_levels();
    };
    const auto clock_to_now = [&] {
        shot_time   = shot_now;
        global_time = global_now;
        frame_index = frame_now;
        read_levels();
    };

    thread_local SimCache own_sims;     // for those who evaluate without a cache
    SimCache& sims = cpu_cache ? cpu_cache->sims : own_sims;

    struct EmitterRun {
        std::vector<Particle> alive;
        size_t                next = 0;
        uint32_t              seed = 1;
    };
    thread_local EmitterRun emitting;

    struct BodyGroup {
        std::shared_ptr<Simulation> sim;
        uint32_t                    first = 0;
    };
    std::vector<BodyGroup> body_groups;
    uint32_t               body_total = 0;
    SimDef                 building;
    float                  body_bounce = 0.3f, body_friction = 0.5f;
    bool                   in_physics = false;
    // A body's place in the block that is being described, or -1.
    const auto body_here = [&](float number) -> int32_t {
        const float i = std::round(number) - float(body_total);
        return i >= 0.0f && i < float(building.bodies.size()) ? int32_t(i) : -1;
    };

    /// What the music and the clock were at a moment of this shot.
    const auto clock_at = [&](float seconds) {
        const float    t = shot.start_sec + seconds, live = cpu_cache ? cpu_cache->live_audio : -1.0f;
        const uint32_t f = uint32_t(std::max(t * prog.fps, 0.0f));
        const auto level = [&](const std::vector<float>& env) { return live >= 0.0f ? live : f < env.size() ? env[f] : 0.0f; };
        return SceneClock{t, t * prog.bpm / 60.0f, level(prog.audio.level_env), level(prog.audio.bass_env), level(prog.audio.mid_env), level(prog.audio.high_env)};
    };

    bool        in_layer = false;
    bool        explicit_layer = false; // inside a `layer {}` block, not the implicit default layer
    uint32_t    layer_start_post = 0;
    bool        layer_cache_hit = false;
    uint32_t    layer_start_seg = 0;
    uint32_t layer_start_aux = 0;
    uint32_t    layer_ordinal = 0;
    PathBuilder pb{};
    struct TextStyleExt {
        bool     active      = false;
        bool     has_grad    = false;
        uint32_t fill_end    = 0;
        float    ext_dx      = 0.0f;
        float    ext_dy      = 0.0f;
        uint32_t ext_col     = 0;
        uint32_t out_st_col  = 0;
        float    out_st_w    = 0.0f;
    } text_ext{};

    float     stack[VirtualMachine::MAX_STACK];
    uint32_t  sp = 0;

    float     locals[VirtualMachine::MAX_LOCALS] = {};
    uint32_t  local_base = 0;
    uint32_t  cur_local_count = shot.local_count;

    CallFrame call_stack[VirtualMachine::MAX_CALL_DEPTH];
    uint32_t  csp = 0;

    Mat2D     xform_stack[VirtualMachine::MAX_XFORM_DEPTH];
    uint32_t  xsp = 0;
    xform_stack[0] = Mat2D::identity();

    const uint8_t* code      = prog.code.data();
    const size_t   code_size = prog.code.size();
    uint32_t       ip        = shot.code_offset;
    uint32_t       fuel      = VirtualMachine::MAX_INSTRUCTIONS;

    auto push = [&](float v) -> bool {
        if (sp >= VirtualMachine::MAX_STACK) { out_error = "VM stack overflow"; return false; }
        stack[sp++] = v;
        return true;
    };
    auto pop = [&]() -> float {
        return sp > 0 ? stack[--sp] : 0.0f;
    };
    auto read_u8 = [&]() -> uint8_t { return code[ip++]; };
    auto read_u16 = [&]() -> uint16_t {
        uint16_t v = uint16_t(code[ip]) | (uint16_t(code[ip + 1]) << 8);
        ip += 2;
        return v;
    };
    auto read_i16 = [&]() -> int16_t { return static_cast<int16_t>(read_u16()); };
    auto read_u32 = [&]() -> uint32_t {
        uint32_t v = uint32_t(code[ip]) | (uint32_t(code[ip + 1]) << 8) |
                     (uint32_t(code[ip + 2]) << 16) | (uint32_t(code[ip + 3]) << 24);
        ip += 4;
        return v;
    };

    auto ensure_layer = [&]() -> bool {
        if (in_layer) return true;
        if (layer_count >= max_layers) { out_error = "Max layers exceeded"; return false; }
        LayerSlice& L  = layers[layer_count];
        L.name_hash    = fnv1a_hash("__default");
        L.blend        = BlendMode::Normal;
        L.opacity      = 1.0f;
        L.cmd_offset   = cmd_count;
        L.cmd_count    = 0;
        L.clear_color  = 0;
        L.has_clear    = false;
        L.blur_radius  = 0.0f;
        L.dissolve     = 1.0f;
        L.sway_px      = 0.0f;
        L.flutter_time = 0.0f;
        L.offset_x     = 0.0f;
        L.shade_mode   = LayerShadeMode::None;
        L.cache_static = false;
        L.cache_key    = 0;
        L.alpha_gain   = 1.0f;
        L.persp_x      = 0.0f;
        L.persp_y      = 0.0f;
        L.persp_fov    = 1.8f;
        layer_cache_hit = false;
        layer_start_seg = seg_count;
        layer_start_aux = aux_count;
        in_layer       = true;
        explicit_layer = false;
        return true;
    };

    uint32_t cur_source_line = 0;
    uint32_t elem_cmds = 0, elem_aux = 0; // where the element being drawn starts
    while (ip < code_size) {
        if (--fuel == 0) {
            out_error = "VM instruction budget exceeded (infinite loop guard)";
            return false;
        }

        const uint32_t prev_cmd_count = cmd_count;
        const auto op = static_cast<OpCode>(read_u8());
        switch (op) {
            case OpCode::CONST_F32: {
                uint16_t idx = read_u16();
                if (!push(prog.f32_pool[idx])) return false;
                break;
            }
            case OpCode::CONST_U32: {
                uint16_t idx = read_u16();
                if (!push(u32_to_f32_bits(prog.u32_pool[idx]))) return false;
                break;
            }
            case OpCode::LOAD_LOCAL: {
                uint8_t slot = read_u8();
                if (!push(locals[local_base + slot])) return false;
                break;
            }
            case OpCode::STORE_LOCAL: {
                uint8_t slot = read_u8();
                locals[local_base + slot] = pop();
                break;
            }
            case OpCode::LOAD_TIME:        if (!push(global_time)) return false; break;
            case OpCode::LOAD_FRAME:       if (!push(float(frame_index))) return false; break;
            case OpCode::LOAD_SHOT_TIME:   if (!push(shot_time)) return false; break;
            case OpCode::LOAD_SHOT_DUR:    if (!push(shot_dur)) return false; break;
            case OpCode::LOAD_AUDIO_LEVEL: if (!push(audio_level)) return false; break;
            case OpCode::LOAD_AUDIO_BASS:  if (!push(audio_bass)) return false; break;
            case OpCode::LOAD_AUDIO_MID:   if (!push(audio_mid)) return false; break;
            case OpCode::LOAD_AUDIO_HIGH:  if (!push(audio_high)) return false; break;
            case OpCode::LOAD_AUDIO_BEAT:  if (!push(audio_beat)) return false; break;
            case OpCode::LOAD_ARRAY_ELEM: {
                uint16_t arr_idx = read_u16();
                int32_t  elem_i  = static_cast<int32_t>(std::floor(pop() + 0.0001f));
                float val = 0.0f;
                if (arr_idx < prog.arrays.size()) {
                    const auto& arr = prog.arrays[arr_idx];
                    if (elem_i >= 0 && static_cast<size_t>(elem_i) < arr.size()) {
                        val = arr[static_cast<size_t>(elem_i)];
                    }
                }
                if (!push(val)) return false;
                break;
            }
            case OpCode::LOAD_ARRAY_ELEM_DYN: {
                int32_t  elem_i  = static_cast<int32_t>(std::floor(pop() + 0.0001f));
                uint32_t arr_idx = f32_to_u32_bits(pop());
                float val = 0.0f;
                if (arr_idx < prog.arrays.size()) {
                    const auto& arr = prog.arrays[arr_idx];
                    if (elem_i >= 0 && static_cast<size_t>(elem_i) < arr.size()) {
                        val = arr[static_cast<size_t>(elem_i)];
                    }
                }
                if (!push(val)) return false;
                break;
            }
            case OpCode::ARRAY_LEN_DYN: {
                uint32_t arr_idx = f32_to_u32_bits(pop());
                float n = 0.0f;
                if (arr_idx < prog.arrays.size()) {
                    n = static_cast<float>(prog.arrays[arr_idx].size());
                } else if (arr_idx >= 0x80000000u) {
                    uint32_t sidx = arr_idx & 0x7FFFFFFFu;
                    if (sidx < prog.str_arrays.size()) {
                        n = static_cast<float>(prog.str_arrays[sidx].size());
                    }
                }
                if (!push(n)) return false;
                break;
            }
            case OpCode::LOAD_STR_ARRAY_ELEM: {
                uint16_t sarr_idx = read_u16();
                int32_t  elem_i   = static_cast<int32_t>(std::floor(pop() + 0.0001f));
                uint32_t sid = 0;
                if (sarr_idx < prog.str_arrays.size()) {
                    const auto& arr = prog.str_arrays[sarr_idx];
                    if (elem_i >= 0 && static_cast<size_t>(elem_i) < arr.size()) {
                        sid = arr[static_cast<size_t>(elem_i)];
                    }
                }
                if (!push(u32_bits_to_f32(sid))) return false;
                break;
            }
            case OpCode::LOAD_STR_ARRAY_ELEM_DYN: {
                int32_t  elem_i   = static_cast<int32_t>(std::floor(pop() + 0.0001f));
                uint32_t sarr_idx = f32_to_u32_bits(pop()) & 0x7FFFFFFFu;
                uint32_t sid = 0;
                if (sarr_idx < prog.str_arrays.size()) {
                    const auto& arr = prog.str_arrays[sarr_idx];
                    if (elem_i >= 0 && static_cast<size_t>(elem_i) < arr.size()) {
                        sid = arr[static_cast<size_t>(elem_i)];
                    }
                }
                if (!push(u32_bits_to_f32(sid))) return false;
                break;
            }
            case OpCode::STR_ARRAY_LEN_DYN: {
                uint32_t sarr_idx = f32_to_u32_bits(pop()) & 0x7FFFFFFFu;
                float n = (sarr_idx < prog.str_arrays.size())
                              ? static_cast<float>(prog.str_arrays[sarr_idx].size())
                              : 0.0f;
                if (!push(n)) return false;
                break;
            }
            case OpCode::LOAD_BPM: {
                if (!push(prog.bpm)) return false;
                break;
            }
            case OpCode::LOAD_SONG_BEAT: {
                if (!push(global_time * prog.bpm / 60.0f)) return false;
                break;
            }
            case OpCode::LOAD_SONG_BAR: {
                if (!push(global_time * prog.bpm / 240.0f)) return false;
                break;
            }
            case OpCode::MEASURE_TEXT: {
                uint8_t  fslot = static_cast<uint8_t>(std::clamp(int(std::lround(pop())), 0, 7));
                float    sz    = pop();
                uint32_t sh    = f32_to_u32_bits(pop());
                char u8[8]{};
                std::string_view sv = resolve_str_handle(prog, sh, u8);
                if (!push(font.measure_text(sv, sz, fslot))) return false;
                break;
            }
            case OpCode::GLYPH_COUNT: {
                uint32_t sh = f32_to_u32_bits(pop());
                char u8[8]{};
                std::string_view sv = resolve_str_handle(prog, sh, u8);
                uint32_t cnt = 0;
                for (size_t k = 0; k < sv.size(); ) { next_utf8_cp(sv, k); ++cnt; }
                if (!push(static_cast<float>(cnt))) return false;
                break;
            }
            case OpCode::GLYPH_AT: {
                int32_t  gidx = static_cast<int32_t>(std::floor(pop() + 0.0001f));
                uint32_t sh   = f32_to_u32_bits(pop());
                char u8[8]{};
                std::string_view sv = resolve_str_handle(prog, sh, u8);
                uint32_t out_cp = ' ';
                if (gidx >= 0) {
                    int32_t cur = 0;
                    for (size_t k = 0; k < sv.size(); ) {
                        uint32_t cp = next_utf8_cp(sv, k);
                        if (cur == gidx) { out_cp = cp; break; }
                        ++cur;
                    }
                }
                if (!push(u32_bits_to_f32(0x40000000u | (out_cp & 0x1FFFFFu)))) return false;
                break;
            }

            case OpCode::ADD: { float b = pop(), a = pop(); push(a + b); break; }
            case OpCode::SUB: { float b = pop(), a = pop(); push(a - b); break; }
            case OpCode::MUL: { float b = pop(), a = pop(); push(a * b); break; }
            case OpCode::DIV: { float b = pop(), a = pop(); push(b != 0.0f ? a / b : 0.0f); break; }
            case OpCode::MOD: { float b = pop(), a = pop(); push(b != 0.0f ? std::fmod(a, b) : 0.0f); break; }
            case OpCode::NEG: { push(-pop()); break; }
            case OpCode::ABS: { push(std::fabs(pop())); break; }
            case OpCode::SIN: { push(std::sin(pop())); break; }
            case OpCode::COS: { push(std::cos(pop())); break; }
            case OpCode::TAN: { push(std::tan(pop())); break; }
            case OpCode::ATAN: { push(std::atan(pop())); break; }
            case OpCode::ATAN2: { float x = pop(), y = pop(); push(std::atan2(y, x)); break; }
            case OpCode::LERP: { float t = pop(), b = pop(), a = pop(); push(a + (b - a) * t); break; }
            case OpCode::SQRT: { float v = pop(); push(v > 0.0f ? std::sqrt(v) : 0.0f); break; }
            case OpCode::POW:  { float b = pop(), a = pop(); push(std::pow(std::max(a, 0.0f), b)); break; }
            case OpCode::EXP:  { push(std::exp(std::clamp(pop(), -30.0f, 30.0f))); break; }
            case OpCode::MIN: { float b = pop(), a = pop(); push(std::min(a, b)); break; }
            case OpCode::MAX: { float b = pop(), a = pop(); push(std::max(a, b)); break; }
            case OpCode::CLAMP: {
                float hi = pop(), lo = pop(), v = pop();
                push(std::clamp(v, lo, hi));
                break;
            }
            case OpCode::FLOOR: { push(std::floor(pop())); break; }
            case OpCode::CEIL:  { push(std::ceil(pop())); break; }
            case OpCode::FRACT: { float a = pop(); push(a - std::floor(a)); break; }
            case OpCode::SIGN:  { float a = pop(); push(a > 0.0f ? 1.0f : (a < 0.0f ? -1.0f : 0.0f)); break; }
            case OpCode::SMOOTHSTEP: {
                float x = pop(), e1 = pop(), e0 = pop();
                float t = std::clamp((x - e0) / (e1 - e0 + 1e-6f), 0.0f, 1.0f);
                push(t * t * (3.0f - 2.0f * t));
                break;
            }
            case OpCode::HASH2: {
                float fb = pop(), fa = pop();
                uint32_t a = static_cast<uint32_t>(std::llround(double(fa)));
                uint32_t b = static_cast<uint32_t>(std::llround(double(fb)));
                uint32_t x = (a * 73856093u) ^ ((b + 10u) * 19349663u);
                x = (x ^ (x >> 13)) * 1274126177u;
                x ^= (x >> 16);
                push(float(x % 100003u) / 100003.0f);
                break;
            }
            case OpCode::NOISE2: {
                float y = pop(), x = pop();
                push(perlin_noise3(x, y, 0.0f));
                break;
            }
            case OpCode::NOISE3: {
                float z = pop(), y = pop(), x = pop();
                push(perlin_noise3(x, y, z));
                break;
            }
            case OpCode::RAND1: {
                float s = pop();
                uint32_t h = f32_to_u32_bits(s == 0.0f ? 0.0f : s);
                h ^= h >> 16u;
                h *= 0x7feb352du;
                h ^= h >> 15u;
                h *= 0x846ca68bu;
                h ^= h >> 16u;
                push(float(h & 0x00FFFFFFu) / float(0x01000000u));
                break;
            }
            case OpCode::PACK_RGBA: {
                uint8_t a = static_cast<uint8_t>(std::clamp(pop(), 0.0f, 255.0f));
                uint8_t b = static_cast<uint8_t>(std::clamp(pop(), 0.0f, 255.0f));
                uint8_t g = static_cast<uint8_t>(std::clamp(pop(), 0.0f, 255.0f));
                uint8_t r = static_cast<uint8_t>(std::clamp(pop(), 0.0f, 255.0f));
                push(u32_to_f32_bits(pack_rgba(r, g, b, a)));
                break;
            }
            case OpCode::PACK_HSLA: {
                float a01 = std::clamp(pop(), 0.0f, 1.0f);
                float l   = std::clamp(pop(), 0.0f, 1.0f);
                float s   = std::clamp(pop(), 0.0f, 1.0f);
                float h   = std::fmod(pop(), 360.0f);
                if (h < 0.0f) h += 360.0f;
                float c = (1.0f - std::fabs(2.0f * l - 1.0f)) * s;
                float x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
                float m = l - c * 0.5f;
                float rf = 0, gf = 0, bf = 0;
                if      (h < 60.0f)  { rf = c; gf = x; } 
                else if (h < 120.0f) { rf = x; gf = c; }
                else if (h < 180.0f) { gf = c; bf = x; }
                else if (h < 240.0f) { gf = x; bf = c; }
                else if (h < 300.0f) { rf = x; bf = c; }
                else                 { rf = c; bf = x; }
                uint8_t r8 = static_cast<uint8_t>(std::lround((rf + m) * 255.0f));
                uint8_t g8 = static_cast<uint8_t>(std::lround((gf + m) * 255.0f));
                uint8_t b8 = static_cast<uint8_t>(std::lround((bf + m) * 255.0f));
                uint8_t a8 = static_cast<uint8_t>(std::lround(a01 * 255.0f));
                push(u32_to_f32_bits(pack_rgba(r8, g8, b8, a8)));
                break;
            }
            case OpCode::SCALE_ALPHA: {
                float    alpha01 = std::clamp(pop(), 0.0f, 1.0f);
                uint32_t col     = f32_to_u32_bits(pop());
                uint8_t  a       = static_cast<uint8_t>(std::round(float((col >> 24) & 0xFFu) * alpha01));
                uint32_t out_col = (col & 0x00FFFFFFu) | (uint32_t(a) << 24);
                push(u32_to_f32_bits(out_col));
                break;
            }
            case OpCode::MIX_COLOR: {
                float    t  = std::clamp(pop(), 0.0f, 1.0f);
                uint32_t c1 = f32_to_u32_bits(pop());
                uint32_t c0 = f32_to_u32_bits(pop());
                auto mix8 = [t](uint32_t a, uint32_t b) -> uint8_t {
                    float fa = float(a & 0xFFu);
                    float fb = float(b & 0xFFu);
                    return static_cast<uint8_t>(std::clamp(fa + (fb - fa) * t, 0.0f, 255.0f));
                };
                uint32_t res = pack_rgba(mix8(c0, c1), mix8(c0 >> 8, c1 >> 8),
                                         mix8(c0 >> 16, c1 >> 16), mix8(c0 >> 24, c1 >> 24));
                push(u32_to_f32_bits(res));
                break;
            }

            case OpCode::CMP_LT: { float b = pop(), a = pop(); push(a <  b ? 1.0f : 0.0f); break; }
            case OpCode::CMP_LE: { float b = pop(), a = pop(); push(a <= b ? 1.0f : 0.0f); break; }
            case OpCode::CMP_GT: { float b = pop(), a = pop(); push(a >  b ? 1.0f : 0.0f); break; }
            case OpCode::CMP_GE: { float b = pop(), a = pop(); push(a >= b ? 1.0f : 0.0f); break; }
            case OpCode::CMP_EQ: { float b = pop(), a = pop(); push(std::fabs(a - b) < 1e-5f ? 1.0f : 0.0f); break; }
            case OpCode::CMP_NE: { float b = pop(), a = pop(); push(std::fabs(a - b) >= 1e-5f ? 1.0f : 0.0f); break; }
            case OpCode::NOT:    { push(pop() == 0.0f ? 1.0f : 0.0f); break; }
            case OpCode::PINGPONG: {
                float len = pop(), x = pop();
                if (len <= 1e-6f) { push(0.0f); break; }
                float p = 2.0f * len;
                float m = std::fmod(x, p);
                if (m < 0.0f) m += p;
                push(m <= len ? m : (p - m));
                break;
            }
            case OpCode::PULSE: {
                float decay  = std::max(pop(), 0.001f);
                uint32_t aid = f32_to_u32_bits(pop());
                float tv     = pop();
                float out    = 0.0f;
                if (aid < prog.arrays.size()) {
                    const auto& arr = prog.arrays[aid];
                    if (!arr.empty()) {
                        auto it = std::upper_bound(arr.begin(), arr.end(), tv);
                        if (it != arr.begin()) {
                            --it;
                            float dt = tv - *it;
                            if (dt >= 0.0f && dt < decay * 8.0f) {
                                out = std::exp(-dt / decay);
                            }
                        }
                    }
                }
                push(out);
                break;
            }
            case OpCode::SINCE_LAST: {
                uint32_t aid = f32_to_u32_bits(pop());
                float tv     = pop();
                float out    = 999.0f;
                if (aid < prog.arrays.size()) {
                    const auto& arr = prog.arrays[aid];
                    if (!arr.empty()) {
                        auto it = std::upper_bound(arr.begin(), arr.end(), tv);
                        if (it != arr.begin()) {
                            --it;
                            out = std::max(0.0f, tv - *it);
                        }
                    }
                }
                push(out);
                break;
            }
            case OpCode::SPRING: {
                float zeta = std::clamp(pop(), 0.01f, 2.0f);
                float freq = std::max(pop(), 0.01f);
                float t    = pop();
                if (t <= 0.0f) { push(0.0f); break; }
                float w = 2.0f * PI * freq;
                float val = 1.0f;
                if (zeta < 0.999f) {
                    float sq = std::sqrt(1.0f - zeta * zeta);
                    float wd = w * sq;
                    float ex = std::exp(-std::min(zeta * w * t, 30.0f));
                    val = 1.0f - ex * (std::cos(wd * t) + (zeta / sq) * std::sin(wd * t));
                } else {
                    float ex = std::exp(-std::min(zeta * w * t, 30.0f));
                    val = 1.0f - ex * (1.0f + zeta * w * t);
                }
                push(val);
                break;
            }

            case OpCode::JMP: {
                int16_t off = read_i16();
                ip = uint32_t(int32_t(ip) + off);
                break;
            }
            case OpCode::JMP_IF_FALSE: {
                int16_t off = read_i16();
                if (pop() == 0.0f) {
                    ip = uint32_t(int32_t(ip) + off);
                }
                break;
            }
            case OpCode::LOOP: {
                int16_t off = read_i16();
                ip = uint32_t(int32_t(ip) + off);
                break;
            }

            case OpCode::CALL_RIG: {
                uint16_t rig_idx   = read_u16();
                uint8_t  arg_count = read_u8();
                if (rig_idx >= prog.rigs.size()) {
                    out_error = "Invalid rig index";
                    return false;
                }
                const auto& rig = prog.rigs[rig_idx];
                if (arg_count != rig.param_count) {
                    out_error = "Rig argument count mismatch";
                    return false;
                }
                if (csp >= VirtualMachine::MAX_CALL_DEPTH || xsp + 1 >= VirtualMachine::MAX_XFORM_DEPTH) {
                    out_error = "Rig call depth exceeded";
                    return false;
                }
                uint32_t next_base = local_base + std::max<uint32_t>(cur_local_count, 1u);
                if (next_base + rig.local_count > VirtualMachine::MAX_LOCALS) {
                    out_error = "VM local variable overflow";
                    return false;
                }
                std::memset(&locals[next_base], 0, size_t(rig.local_count) * sizeof(float));
                for (int i = int(arg_count) - 1; i >= 0; --i) {
                    locals[next_base + i] = pop();
                }
                xform_stack[xsp + 1] = xform_stack[xsp];
                ++xsp;

                call_stack[csp++] = {ip, local_base, cur_local_count};
                local_base      = next_base;
                cur_local_count = rig.local_count;
                ip = rig.code_offset;
                break;
            }
            case OpCode::RET_RIG: {
                if (csp == 0) { out_error = "Unbalanced RET_RIG"; return false; }
                --xsp;
                auto frame      = call_stack[--csp];
                local_base      = frame.local_base;
                cur_local_count = frame.local_count;
                ip = frame.return_ip;
                break;
            }
            case OpCode::RET_VAL: {
                if (csp == 0) { out_error = "Unbalanced RET_VAL"; return false; }
                float ret_v = pop();
                --xsp;
                auto frame      = call_stack[--csp];
                local_base      = frame.local_base;
                cur_local_count = frame.local_count;
                ip = frame.return_ip;
                if (!push(ret_v)) return false;
                break;
            }

            case OpCode::EVAL_EASE: {
                auto ease = static_cast<EaseType>(read_u8());
                push(eval_ease(prog, ease, pop()));
                break;
            }

            case OpCode::TWEEN: {
                auto ease = static_cast<EaseType>(read_u8());
                float t1    = pop();
                float t0    = pop();
                float end_v = pop();
                float beg_v = pop();
                float raw_t = (t1 > t0) ? (shot_time - t0) / (t1 - t0) : (shot_time >= t0 ? 1.0f : 0.0f);
                float k     = eval_ease(prog, ease, raw_t);
                push(beg_v + (end_v - beg_v) * k);
                break;
            }

            case OpCode::KEYFRAME_EVAL: {
                uint8_t count = read_u8();
                EaseType seg_eases[256]{};
                for (uint8_t i = 0; i + 1 < count; ++i) {
                    seg_eases[i] = static_cast<EaseType>(read_u8());
                }
                float kf_t[256]{};
                float kf_v[256]{};
                for (int i = int(count) - 1; i >= 0; --i) {
                    kf_v[i] = pop();
                    kf_t[i] = pop();
                }

                float result = kf_v[0];
                if (shot_time <= kf_t[0]) {
                    result = kf_v[0];
                } else if (shot_time >= kf_t[count - 1]) {
                    result = kf_v[count - 1];
                } else {
                    for (uint8_t i = 0; i + 1 < count; ++i) {
                        if (shot_time >= kf_t[i] && shot_time <= kf_t[i + 1]) {
                            float span  = kf_t[i + 1] - kf_t[i];
                            float raw_t = (span > 1e-6f) ? (shot_time - kf_t[i]) / span : 1.0f;
                            float k     = eval_ease(prog, seg_eases[i], raw_t);
                            result      = kf_v[i] + (kf_v[i + 1] - kf_v[i]) * k;
                            break;
                        }
                    }
                }
                if (!push(result)) return false;
                break;
            }

            case OpCode::PUSH_XFORM: {
                if (xsp + 1 >= VirtualMachine::MAX_XFORM_DEPTH) { out_error = "Transform stack overflow"; return false; }
                xform_stack[xsp + 1] = xform_stack[xsp];
                ++xsp;
                break;
            }
            case OpCode::POP_XFORM: {
                if (xsp > 0) --xsp;
                break;
            }
            case OpCode::TRANSLATE: {
                float ty = pop(), tx = pop();
                Mat2D t{{1.0f, 0.0f, 0.0f, 1.0f, tx, ty}};
                xform_stack[xsp] = Mat2D::mul(xform_stack[xsp], t);
                break;
            }
            case OpCode::ROTATE: {
                float rad = pop() * (PI / 180.0f);
                float c = std::cos(rad), s = std::sin(rad);
                Mat2D r{{c, s, -s, c, 0.0f, 0.0f}};
                xform_stack[xsp] = Mat2D::mul(xform_stack[xsp], r);
                break;
            }
            case OpCode::SKEW: {
                float ky_deg = pop();
                float kx_deg = pop();
                constexpr float D2R = 3.14159265358979323846f / 180.0f;
                float tx = std::tan(std::clamp(kx_deg, -80.0f, 80.0f) * D2R);
                float ty = std::tan(std::clamp(ky_deg, -80.0f, 80.0f) * D2R);
                Mat2D sk = {{1.0f, ty, tx, 1.0f, 0.0f, 0.0f}};
                xform_stack[xsp] = Mat2D::mul(xform_stack[xsp], sk);
                break;
            }
            case OpCode::SCALE: {
                float sy = pop(), sx = pop();
                Mat2D sc{{sx, 0.0f, 0.0f, sy, 0.0f, 0.0f}};
                xform_stack[xsp] = Mat2D::mul(xform_stack[xsp], sc);
                break;
            }

            case OpCode::SET_CAMERA: {
                float shake_freq = pop(), shake_amp = pop(), rot_deg = pop();
                float pan_y = pop(), pan_x = pop(), zoom = pop();
                float sx = 0.0f, sy = 0.0f;
                if (shake_amp > 0.0f && shake_freq > 0.0f) {
                    float st = shot_time * shake_freq;
                    sx = perlin_noise3(st, 17.3f, 0.0f) * shake_amp;
                    sy = perlin_noise3(st, 91.7f, 0.0f) * shake_amp;
                }
                float rad = rot_deg * (PI / 180.0f);
                float cs = std::cos(rad) * zoom;
                float sn = std::sin(rad) * zoom;
                float cx = prog.width * 0.5f;
                float cy = prog.height * 0.5f;
                float ox = -(cx + pan_x + sx);
                float oy = -(cy + pan_y + sy);
                out_slice.camera.zoom     = zoom;
                out_slice.camera.xform[0] = cs;
                out_slice.camera.xform[1] = sn;
                out_slice.camera.xform[2] = -sn;
                out_slice.camera.xform[3] = cs;
                out_slice.camera.xform[4] = cs * ox - sn * oy + cx;
                out_slice.camera.xform[5] = sn * ox + cs * oy + cy;
                break;
            }

            case OpCode::ALLOC_AUX4: {
                float w = pop(), z = pop(), y = pop(), x = pop();
                if (aux_count >= max_aux) { out_error = "Max aux buffer entries exceeded"; return false; }
                auxs[aux_count++] = {x, y, z, w};
                if (!push(float(aux_count))) return false;
                break;
            }

            case OpCode::ALLOC_GRAD_STOPS: {
                uint8_t cnt = read_u8();
                if (aux_count + cnt > max_aux) { out_error = "Max aux buffer entries exceeded"; return false; }
                float positions[16]{};
                float colors[16]{};
                for (int i = int(cnt) - 1; i >= 0; --i) {
                    positions[i] = pop();
                    colors[i]    = pop();
                }
                uint32_t base_idx = aux_count;
                for (uint8_t i = 0; i < cnt; ++i) {
                    auxs[aux_count++] = {positions[i], colors[i], 0.0f, 0.0f};
                }
                if (!push(float(base_idx))) return false;
                break;
            }

            case OpCode::BEGIN_LAYER: {
                uint16_t str_idx    = read_u16();
                auto     blend      = static_cast<BlendMode>(read_u8());
                auto     shade      = static_cast<LayerShadeMode>(read_u8());
                uint8_t  cache_flag = read_u8();
                uint32_t end_ip     = read_u32();
                float    pfov       = pop();
                float    py_deg     = pop();
                float    px_deg     = pop();
                float    gain       = pop();
                float    off_x      = pop();
                float    flutter    = pop();
                float    sway       = pop();
                float    diss       = pop();
                float    blur       = pop();
                float    opacity    = pop();
                if (in_layer) {
                    layers[layer_count].cmd_count = cmd_count - layers[layer_count].cmd_offset;
                    ++layer_count;
                    in_layer = false;
                }
                if (layer_count >= max_layers) { out_error = "Max layers exceeded"; return false; }
                LayerSlice& L  = layers[layer_count];
                L.name_hash    = fnv1a_hash(prog.str_pool[str_idx]);
                L.blend        = blend;
                L.opacity      = std::clamp(opacity, 0.0f, 1.0f);
                L.cmd_offset   = cmd_count;
                L.cmd_count    = 0;
                L.clear_color  = 0;
                L.has_clear    = false;
                L.blur_radius  = std::max(0.0f, blur);
                L.dissolve     = std::clamp(diss, 0.0f, 1.0f);
                L.sway_px      = sway;
                L.flutter_time = flutter;
                L.offset_x     = off_x;
                L.shade_mode   = shade;
                L.cache_static = (cache_flag != 0);
                L.alpha_gain   = std::max(0.0f, gain);
                L.persp_x      = px_deg;
                L.persp_y      = py_deg;
                L.persp_fov    = std::max(0.3f, pfov);
                uint64_t key   = prog.compile_id * 1099511628211ull;
                key ^= uint64_t(shot_index + 1) * 0x9e3779b97f4a7c15ull;
                key ^= uint64_t(layer_ordinal + 1) * 0xbf58476d1ce4e5b9ull;
                key ^= uint64_t(L.name_hash) << 17u;
                for (int ci = 0; ci < 6; ++ci) {
                    int32_t q = static_cast<int32_t>(std::llround(double(out_slice.camera.xform[ci]) * 1024.0));
                    key ^= uint64_t(static_cast<uint32_t>(q)) + 0x9e3779b97f4a7c15ull + (key << 6) + (key >> 2);
                }
                L.cache_key     = key;
                layer_cache_hit = false;
                layer_start_seg = seg_count;
                layer_start_aux = aux_count;
                layer_start_post = post_count;
                ++layer_ordinal;
                in_layer = true;
                explicit_layer = true;

                if (L.cache_static && cpu_cache != nullptr && end_ip > ip && end_ip <= code_size) {
                    if (const CpuCachedLayer* cached = cpu_cache->find(key)) {
                        const uint32_t add_c = static_cast<uint32_t>(cached->cmds.size());
                        const uint32_t add_s = static_cast<uint32_t>(cached->segs.size());
                        const uint32_t add_a = static_cast<uint32_t>(cached->auxs.size());
                        if (cmd_count + add_c <= max_cmds && seg_count + add_s <= max_segs && aux_count + add_a <= max_aux &&
                            post_count + cached->posts.size() <= max_posts) {
                            const uint32_t base_s = seg_count;
                            const uint32_t base_a = aux_count;
                            if (add_s > 0) {
                                std::memcpy(segs + seg_count, cached->segs.data(), add_s * sizeof(PathSeg));
                                seg_count += add_s;
                            }
                            if (add_a > 0) {
                                std::memcpy(auxs + aux_count, cached->auxs.data(), add_a * sizeof(AuxVec4));
                                aux_count += add_a;
                            }
                            std::memcpy(cmds + cmd_count, cached->cmds.data(), add_c * sizeof(DrawCmd));
                            for (uint32_t k = 0; k < add_c; ++k) {
                                DrawCmd& dc = cmds[cmd_count + k];
                                if (dc.type == static_cast<uint32_t>(PrimType::Path)) {
                                    dc.params[0] += float(base_s);
                                }
                                if ((dc.flags & PRIM_GRADIENT_MULTI) != 0u && add_a > 0) {
                                    uint32_t off = (dc.asset_id & 0xFFFFu) + base_a;
                                    uint32_t cnt = (dc.asset_id >> 16u) & 0xFFFFu;
                                    dc.asset_id = (off & 0xFFFFu) | ((cnt & 0xFFFFu) << 16u);
                                } else if (dc.type == static_cast<uint32_t>(PrimType::Glyph) && (dc.flags & PRIM_GRADIENT_V) != 0u && dc.asset_id > 0u && add_a > 0) {
                                    dc.asset_id += base_a;
                                }
                                if (dc.type == static_cast<uint32_t>(PrimType::ShaderRect)) {
                                    dc.stroke_color += base_a;
                                }
                                uint32_t sh_idx = (dc.flags >> 16u) & 0xFFFFu;
                                if (sh_idx > 0u && add_a > 0) {
                                    sh_idx += base_a;
                                    dc.flags = (dc.flags & 0xFFFFu) | ((sh_idx & 0xFFFFu) << 16u);
                                }
                            }
                            cmd_count += add_c;
                            for (PostPass cp : cached->posts) {
                                cp.layer_tag = layer_count + 1;
                                posts[post_count++] = cp;
                            }
                            L.has_clear   = cached->has_clear;
                            L.clear_color = cached->clear_color;
                            layer_cache_hit = true;
                            ip = end_ip;
                        }
                    }
                }
                break;
            }
            case OpCode::END_LAYER: {
                if (in_layer) {
                    LayerSlice& L = layers[layer_count];
                    L.cmd_count = cmd_count - L.cmd_offset;
                    if (L.cache_static && !layer_cache_hit && cpu_cache != nullptr && L.cmd_count > 0) {
                        cpu_cache->store(L.cache_key, L.has_clear, L.clear_color,
                                         cmds + L.cmd_offset, L.cmd_count,
                                         segs, layer_start_seg, seg_count - layer_start_seg,
                                         auxs, layer_start_aux, aux_count - layer_start_aux,
                                         posts + layer_start_post, post_count - layer_start_post);
                    }
                    ++layer_count;
                    in_layer = false;
                    explicit_layer = false;
                    layer_cache_hit = false;
                }
                break;
            }
            case OpCode::CLEAR_LAYER: {
                uint32_t rgba = f32_to_u32_bits(pop());
                if (!ensure_layer()) return false;
                layers[layer_count].clear_color = rgba;
                layers[layer_count].has_clear   = true;
                break;
            }

            case OpCode::BEGIN_CLIP: {
                if (!ensure_layer()) return false;
                if (cmd_count >= max_cmds) { out_error = "Max DrawCmds exceeded"; return false; }
                DrawCmd& c = cmds[cmd_count++];
                std::memset(&c, 0, sizeof(DrawCmd));
                c.type = static_cast<uint32_t>(PrimType::BeginClip);
                break;
            }
            case OpCode::END_CLIP_SHAPE: {
                uint8_t inv = read_u8();
                if (!ensure_layer()) return false;
                if (cmd_count < max_cmds) {
                    DrawCmd& c = cmds[cmd_count++];
                    std::memset(&c, 0, sizeof(DrawCmd));
                    c.type  = static_cast<uint32_t>(PrimType::EndClipShape);
                    c.flags = inv ? 1u : 0u;
                }
                break;
            }
            case OpCode::END_CLIP: {
                if (!ensure_layer()) return false;
                if (cmd_count >= max_cmds) { out_error = "Max DrawCmds exceeded"; return false; }
                DrawCmd& c = cmds[cmd_count++];
                std::memset(&c, 0, sizeof(DrawCmd));
                c.type = static_cast<uint32_t>(PrimType::EndClip);
                break;
            }

            case OpCode::DRAW_RECT: {
                uint16_t flags      = read_u16();
                uint32_t grad_cnt   = static_cast<uint32_t>(pop());
                uint32_t grad_off   = static_cast<uint32_t>(pop());
                uint32_t shadow_idx = static_cast<uint32_t>(pop());
                float    corner_r   = pop();
                float    grad_ang   = pop() * (PI / 180.0f);
                float    grad_pow   = pop();
                float    feather    = std::max(0.0f, pop());
                float    stroke_w   = pop();
                uint32_t stroke     = f32_to_u32_bits(pop());
                uint32_t fill       = f32_to_u32_bits(pop());
                float    h          = pop();
                float    w          = pop();
                float    y          = pop();
                float    x          = pop();
                if (!ensure_layer()) return false;
                if (cmd_count >= max_cmds) { out_error = "Max DrawCmds exceeded"; return false; }
                DrawCmd& c = cmds[cmd_count++];
                std::memset(&c, 0, sizeof(DrawCmd));
                c.type         = static_cast<uint32_t>(corner_r > 0.0f ? PrimType::RoundedRect : PrimType::Rect);
                c.flags        = uint32_t(flags) | ((shadow_idx & 0xFFFFu) << 16u);
                c.fill_color   = fill;
                c.stroke_color = stroke;
                std::memcpy(c.xform, xform_stack[xsp].m, sizeof(c.xform));
                c.feather      = feather;
                c.geom[0] = x; c.geom[1] = y; c.geom[2] = w; c.geom[3] = h;
                c.params[0] = grad_pow;
                c.params[1] = stroke_w;
                c.params[2] = grad_ang;
                c.params[3] = corner_r;
                if (flags & PRIM_GRADIENT_MULTI) {
                    c.asset_id = (grad_off & 0xFFFFu) | ((grad_cnt & 0xFFFFu) << 16u);
                }
                break;
            }

            case OpCode::DRAW_ROUNDED_RECT: {
                uint16_t flags      = read_u16();
                uint32_t shadow_idx = static_cast<uint32_t>(pop());
                float    feather    = std::max(0.0f, pop());
                float    stroke_w   = pop();
                uint32_t stroke     = f32_to_u32_bits(pop());
                uint32_t fill       = f32_to_u32_bits(pop());
                float    r          = pop();
                float    h          = pop();
                float    w          = pop();
                float    y          = pop();
                float    x          = pop();
                if (!ensure_layer()) return false;
                if (cmd_count >= max_cmds) { out_error = "Max DrawCmds exceeded"; return false; }
                DrawCmd& c = cmds[cmd_count++];
                std::memset(&c, 0, sizeof(DrawCmd));
                c.type         = static_cast<uint32_t>(PrimType::RoundedRect);
                c.flags        = uint32_t(flags) | ((shadow_idx & 0xFFFFu) << 16u);
                c.fill_color   = fill;
                c.stroke_color = stroke;
                std::memcpy(c.xform, xform_stack[xsp].m, sizeof(c.xform));
                c.feather      = feather;
                c.geom[0] = x; c.geom[1] = y; c.geom[2] = w; c.geom[3] = h;
                c.params[0] = r; c.params[1] = stroke_w; c.params[3] = r;
                break;
            }

            case OpCode::DRAW_CIRCLE: {
                uint16_t flags      = read_u16();
                uint32_t grad_cnt   = static_cast<uint32_t>(pop());
                uint32_t grad_off   = static_cast<uint32_t>(pop());
                uint32_t shadow_idx = static_cast<uint32_t>(pop());
                float    dash_off   = pop();
                float    gap_len    = pop();
                float    dash_len   = pop();
                float    trim1      = pop();
                float    trim0      = pop();
                float    tex_sc     = pop();
                float    aux_p      = pop();
                float    feather    = std::max(0.0f, pop());
                float    stroke_w   = pop();
                uint32_t stroke     = f32_to_u32_bits(pop());
                uint32_t fill       = f32_to_u32_bits(pop());
                float    r          = pop();
                float    cy         = pop();
                float    cx         = pop();
                if (!ensure_layer()) return false;
                if (cmd_count >= max_cmds) { out_error = "Max DrawCmds exceeded"; return false; }
                DrawCmd& c = cmds[cmd_count++];
                std::memset(&c, 0, sizeof(DrawCmd));
                c.type         = static_cast<uint32_t>(PrimType::Circle);
                c.flags        = uint32_t(flags) | ((shadow_idx & 0xFFFFu) << 16u);
                c.fill_color   = fill;
                c.stroke_color = stroke;
                std::memcpy(c.xform, xform_stack[xsp].m, sizeof(c.xform));
                c.feather      = feather;
                c.geom[0] = cx; c.geom[1] = cy; c.geom[2] = r; c.geom[3] = r;
                c.params[0] = r; c.params[1] = stroke_w; c.params[2] = aux_p; c.params[3] = tex_sc;
                if (flags & PRIM_GRADIENT_MULTI) {
                    c.asset_id = (grad_off & 0xFFFFu) | ((grad_cnt & 0xFFFFu) << 16u);
                } else if (flags & PRIM_HAS_TRIM) {
                    c.asset_id = pack_trim_u32(trim0, trim1);
                }
                if (flags & PRIM_HAS_DASH) {
                    c.params[3] = pack_dash_f32(dash_len, gap_len, dash_off);
                }
                break;
            }

            case OpCode::DRAW_LINE: {
                uint16_t flags      = read_u16();
                uint32_t shadow_idx = static_cast<uint32_t>(pop());
                float    dash_off   = pop();
                float    gap_len    = pop();
                float    dash_len   = pop();
                float    trim1      = pop();
                float    trim0      = pop();
                float    feather    = std::max(0.0f, pop());
                uint32_t color      = f32_to_u32_bits(pop());
                float    width      = pop();
                float    y1         = pop();
                float    x1         = pop();
                float    y0         = pop();
                float    x0         = pop();
                if (!ensure_layer()) return false;
                if (cmd_count >= max_cmds) { out_error = "Max DrawCmds exceeded"; return false; }
                DrawCmd& c = cmds[cmd_count++];
                std::memset(&c, 0, sizeof(DrawCmd));
                c.type         = static_cast<uint32_t>(PrimType::Line);
                c.flags        = uint32_t(flags) | ((shadow_idx & 0xFFFFu) << 16u);
                c.stroke_color = color;
                std::memcpy(c.xform, xform_stack[xsp].m, sizeof(c.xform));
                c.feather      = feather;
                c.geom[0] = x0; c.geom[1] = y0; c.geom[2] = x1; c.geom[3] = y1;
                c.params[1] = width;
                if (flags & PRIM_HAS_TRIM) {
                    c.asset_id = pack_trim_u32(trim0, trim1);
                }
                if (flags & PRIM_HAS_DASH) {
                    c.params[3] = pack_dash_f32(dash_len, gap_len, dash_off);
                }
                break;
            }

            case OpCode::DRAW_TEXT: {
                uint16_t str_idx = read_u16();
                uint16_t flags   = read_u16();
                uint32_t sh_col  = f32_to_u32_bits(pop());
                float    sh_dy   = pop();
                float    sh_dx   = pop();
                float    st_w    = pop();
                uint32_t st_col  = f32_to_u32_bits(pop());
                uint8_t  fslot   = static_cast<uint8_t>(std::clamp(int(std::lround(pop())), 0, 7));
                float    align   = pop();
                uint32_t color   = f32_to_u32_bits(pop());
                float    size    = pop();
                float    max_w   = pop();
                float    line_h  = pop();
                float    track   = pop();
                float    y       = pop();
                float    x       = pop();
                if (!ensure_layer()) return false;
                emit_text_glyph_cmds(font, prog.str_pool[str_idx], x, y, size, align,
                                     color, flags, xform_stack[xsp].m,
                                     cmds, cmd_count, max_cmds,
                                     track, line_h, max_w, fslot, st_col, st_w, sh_dx, sh_dy, sh_col,
                                     text_ext.fill_end, text_ext.active && text_ext.has_grad,
                                     text_ext.active ? text_ext.ext_dx : 0.0f,
                                     text_ext.active ? text_ext.ext_dy : 0.0f,
                                     text_ext.active ? text_ext.ext_col : 0u,
                                     text_ext.active ? text_ext.out_st_col : 0u,
                                     text_ext.active ? text_ext.out_st_w : 0.0f,
                                     auxs, &aux_count, max_aux);
                text_ext.active = false;
                break;
            }

            case OpCode::DRAW_TEXT_DYN: {
                uint16_t flags   = read_u16();
                uint32_t sh_col  = f32_to_u32_bits(pop());
                float    sh_dy   = pop();
                float    sh_dx   = pop();
                float    st_w    = pop();
                uint32_t st_col  = f32_to_u32_bits(pop());
                uint8_t  fslot   = static_cast<uint8_t>(std::clamp(int(std::lround(pop())), 0, 7));
                float    align   = pop();
                uint32_t color   = f32_to_u32_bits(pop());
                float    size    = pop();
                float    max_w   = pop();
                float    line_h  = pop();
                float    track   = pop();
                float    y       = pop();
                float    x       = pop();
                uint32_t sh      = f32_to_u32_bits(pop());
                if (!ensure_layer()) return false;
                char u8[8]{};
                std::string_view sv = resolve_str_handle(prog, sh, u8);
                emit_text_glyph_cmds(font, sv, x, y, size, align,
                                     color, flags, xform_stack[xsp].m,
                                     cmds, cmd_count, max_cmds,
                                     track, line_h, max_w, fslot, st_col, st_w, sh_dx, sh_dy, sh_col,
                                     text_ext.fill_end, text_ext.active && text_ext.has_grad,
                                     text_ext.active ? text_ext.ext_dx : 0.0f,
                                     text_ext.active ? text_ext.ext_dy : 0.0f,
                                     text_ext.active ? text_ext.ext_col : 0u,
                                     text_ext.active ? text_ext.out_st_col : 0u,
                                     text_ext.active ? text_ext.out_st_w : 0.0f,
                                     auxs, &aux_count, max_aux);
                text_ext.active = false;
                break;
            }

            case OpCode::DRAW_TEXT_FMT: {
                uint16_t tmpl_idx = read_u16();
                uint16_t flags    = read_u16();
                const TextTemplate& tmpl = prog.text_templates[tmpl_idx];

                uint32_t sh_col = f32_to_u32_bits(pop());
                float    sh_dy  = pop();
                float    sh_dx  = pop();
                float    st_w   = pop();
                uint32_t st_col = f32_to_u32_bits(pop());
                uint8_t  fslot  = static_cast<uint8_t>(std::clamp(int(std::lround(pop())), 0, 7));
                float    align  = pop();
                uint32_t color  = f32_to_u32_bits(pop());
                float    size   = pop();
                float    max_w  = pop();
                float    line_h = pop();
                float    track  = pop();

                float expr_vals[32]{};
                const uint32_t k = std::min<uint32_t>(tmpl.expr_count, 32u);
                for (int i = int(k) - 1; i >= 0; --i) {
                    expr_vals[i] = pop();
                }

                float y = pop();
                float x = pop();
                if (!ensure_layer()) return false;

                constexpr size_t MAX_FMT_BYTES = 512;
                char* buf = arena.alloc<char>(MAX_FMT_BYTES);
                if (!buf) {
                    out_error = "FrameArena capacity exceeded";
                    return false;
                }

                size_t   pos   = 0;
                uint32_t arg_i = 0;
                for (const TextSegment& seg : tmpl.segments) {
                    if (pos >= MAX_FMT_BYTES - 1) break;
                    const size_t avail = MAX_FMT_BYTES - pos;
                    if (!seg.is_expr) {
                        const std::string& lit = prog.str_pool[seg.str_idx];
                        const size_t copy_len = std::min(lit.size(), avail - 1);
                        std::memcpy(buf + pos, lit.data(), copy_len);
                        pos += copy_len;
                    } else {
                        float v = (arg_i < k) ? expr_vals[arg_i++] : 0.0f;
                        if (std::fabs(v) < 1e-6f) v = 0.0f;
                        char tmp[64];
                        int n = 0;
                        if (seg.fmt_kind == 2) {
                            long long iv = static_cast<long long>(std::llround(double(v)));
                            if (seg.width > 0) {
                                const char* fmt = seg.zero_pad ? "%0*lld" : "%*lld";
                                n = std::snprintf(tmp, sizeof(tmp), fmt, int(seg.width), iv);
                            } else {
                                n = std::snprintf(tmp, sizeof(tmp), "%lld", iv);
                            }
                        } else if (seg.fmt_kind == 1) {
                            if (seg.width > 0) {
                                const char* fmt = seg.zero_pad ? "%0*.*f" : "%*.*f";
                                n = std::snprintf(tmp, sizeof(tmp), fmt,
                                                  int(seg.width), int(seg.precision), double(v));
                            } else {
                                n = std::snprintf(tmp, sizeof(tmp), "%.*f",
                                                  int(seg.precision), double(v));
                            }
                        } else {
                            if (seg.width > 0) {
                                const char* fmt = seg.zero_pad ? "%0*.6g" : "%*.6g";
                                n = std::snprintf(tmp, sizeof(tmp), fmt, int(seg.width), double(v));
                            } else {
                                n = std::snprintf(tmp, sizeof(tmp), "%.6g", double(v));
                            }
                        }
                        if (n > 0) {
                            const size_t copy_len = std::min(static_cast<size_t>(n), avail - 1);
                            std::memcpy(buf + pos, tmp, copy_len);
                            pos += copy_len;
                        }
                    }
                }
                buf[pos] = '\0';

                emit_text_glyph_cmds(font, std::string_view(buf, pos), x, y, size, align,
                                     color, flags, xform_stack[xsp].m,
                                     cmds, cmd_count, max_cmds,
                                     track, line_h, max_w, fslot, st_col, st_w, sh_dx, sh_dy, sh_col,
                                     text_ext.fill_end, text_ext.active && text_ext.has_grad,
                                     text_ext.active ? text_ext.ext_dx : 0.0f,
                                     text_ext.active ? text_ext.ext_dy : 0.0f,
                                     text_ext.active ? text_ext.ext_col : 0u,
                                     text_ext.active ? text_ext.out_st_col : 0u,
                                     text_ext.active ? text_ext.out_st_w : 0.0f,
                                     auxs, &aux_count, max_aux);
                text_ext.active = false;
                break;
            }

            case OpCode::DRAW_BLIT: {
                uint16_t flags      = read_u16();
                uint32_t shadow_idx = static_cast<uint32_t>(pop());
                float    corner_r   = std::max(0.0f, pop());
                uint32_t tint       = f32_to_u32_bits(pop());
                float    v1         = pop();
                float    u1         = pop();
                float    v0         = pop();
                float    u0         = pop();
                float    h          = pop();
                float    w          = pop();
                float    y          = pop();
                float    x          = pop();
                uint32_t asset_id   = static_cast<uint32_t>(pop());
                if (!ensure_layer()) return false;
                if (cmd_count >= max_cmds) { out_error = "Max DrawCmds exceeded"; return false; }
                DrawCmd& c = cmds[cmd_count++];
                std::memset(&c, 0, sizeof(DrawCmd));
                c.type       = static_cast<uint32_t>(PrimType::Blit);
                c.flags      = uint32_t(flags) | PRIM_HAS_FILL | ((shadow_idx & 0xFFFFu) << 16u);
                c.fill_color = tint;
                c.asset_id   = asset_id;
                c.feather    = corner_r;
                std::memcpy(c.xform, xform_stack[xsp].m, sizeof(c.xform));
                c.geom[0]    = x; c.geom[1] = y; c.geom[2] = w; c.geom[3] = h;
                c.params[0]  = u0; c.params[1] = v0; c.params[2] = u1; c.params[3] = v1;
                break;
            }

            case OpCode::DRAW_PATTERN: {
                uint8_t  subtype = read_u8();
                uint16_t flags   = read_u16();
                float    feather = pop();
                uint32_t col_b   = f32_to_u32_bits(pop());
                uint32_t col_a   = f32_to_u32_bits(pop());
                float    p3      = pop();
                float    p2      = pop();
                float    p1      = pop();
                float    p0      = pop();
                float    h       = pop();
                float    w       = pop();
                float    y       = pop();
                float    x       = pop();
                if (!ensure_layer()) return false;
                if (cmd_count < max_cmds) {
                    DrawCmd& c   = cmds[cmd_count++];
                    std::memset(&c, 0, sizeof(DrawCmd));
                    c.type         = static_cast<uint32_t>(PrimType::Pattern);
                    c.flags        = flags | PRIM_HAS_FILL;
                    c.fill_color   = col_a;
                    c.stroke_color = col_b;
                    std::memcpy(c.xform, xform_stack[xsp].m, sizeof(c.xform));
                    c.asset_id     = static_cast<uint32_t>(subtype);
                    c.feather      = feather;
                    c.geom[0] = x; c.geom[1] = y; c.geom[2] = w; c.geom[3] = h;
                    c.params[0] = p0; c.params[1] = p1; c.params[2] = p2; c.params[3] = p3;
                }
                break;
            }
            case OpCode::DRAW_SHADER_RECT: {
                uint16_t sidx = read_u16();
                uint32_t cols[8];
                float    p[16], tex[4];
                for (int i = 7; i >= 0; --i)  cols[i] = f32_to_u32_bits(pop());
                for (int i = 15; i >= 0; --i) p[i]    = pop();
                for (int i = 3; i >= 0; --i)  tex[i]  = pop();
                float h = pop(), w = pop(), y = pop(), x = pop();
                if (!ensure_layer()) return false;
                if (cmd_count >= max_cmds) { out_error = "Max DrawCmds exceeded"; return false; }
                if (aux_count + 6 > max_aux) { out_error = "Max aux buffer entries exceeded"; return false; }
                DrawCmd& c = cmds[cmd_count++];
                std::memset(&c, 0, sizeof(DrawCmd));
                c.type         = static_cast<uint32_t>(PrimType::ShaderRect);
                c.flags        = PRIM_HAS_FILL;
                c.asset_id     = sidx;
                c.stroke_color = aux_count;
                std::memcpy(c.xform, xform_stack[xsp].m, sizeof(c.xform));
                c.geom[0] = x; c.geom[1] = y; c.geom[2] = w; c.geom[3] = h;
                for (int i = 0; i < 4; ++i) c.params[i] = tex[i];
                static_assert(sizeof(p) == 4 * sizeof(AuxVec4) && sizeof(cols) == 2 * sizeof(AuxVec4));
                std::memcpy(auxs + aux_count, p, sizeof(p));
                std::memcpy(auxs + aux_count + 4, cols, sizeof(cols));
                aux_count += 6;
                const SceneExtras* scene = sidx < prog.shader_scenes.size() ? prog.shader_scenes[sidx].get() : nullptr;
                if (scene && (scene->moves() || !scene->post.empty())) {
                    thread_local SceneFrame now;
                    scene_frame(*scene, shot_time, prog.bpm, sims, clock_at, now);
                    const size_t count = 1u + now.post.size() + now.moving.size();
                    if (aux_count + count > max_aux) { out_error = "Max aux buffer entries exceeded"; return false; }
                    auxs[aux_count++] = {float(now.post.size()), float(now.moving.size()), 0.0f, 0.0f};
                    aux_count = uint32_t(std::copy(now.post.begin(), now.post.end(), auxs + aux_count) - auxs);
                    aux_count = uint32_t(std::copy(now.moving.begin(), now.moving.end(), auxs + aux_count) - auxs);
                    c.fill_color = uint32_t(count);
                }
                break;
            }
            case OpCode::DRAW_STAR: {
                uint16_t flags  = read_u16();
                uint32_t sh_idx = static_cast<uint32_t>(std::max(0.0f, pop()));
                float    sw     = pop();
                uint32_t stroke = f32_to_u32_bits(pop());
                uint32_t fill   = f32_to_u32_bits(pop());
                float    rot_d  = pop();
                int      pts    = std::clamp(int(std::lround(pop())), 3, 64);
                float    r_in   = pop();
                float    r_out  = pop();
                float    cy     = pop();
                float    cx     = pop();
                if (!ensure_layer()) return false;
                const uint32_t seg_start = seg_count;
                const int nverts = pts * 2;
                constexpr float PI2 = 6.28318530717958647692f;
                const float base_a = (rot_d - 90.0f) * (PI2 / 360.0f);
                float bminx = 1e9f, bminy = 1e9f, bmaxx = -1e9f, bmaxy = -1e9f;
                float cum_len = 0.0f;
                for (int i = 0; i < nverts && seg_count < max_segs; ++i) {
                    int j = (i + 1) % nverts;
                    float a0 = base_a + PI2 * float(i) / float(nverts);
                    float a1 = base_a + PI2 * float(j) / float(nverts);
                    float r0 = (i & 1) ? r_in : r_out;
                    float r1 = (j & 1) ? r_in : r_out;
                    float x0 = cx + std::cos(a0) * r0, y0 = cy + std::sin(a0) * r0;
                    float x1 = cx + std::cos(a1) * r1, y1 = cy + std::sin(a1) * r1;
                    bminx = std::min(bminx, x0); bminy = std::min(bminy, y0);
                    bmaxx = std::max(bmaxx, x0); bmaxy = std::max(bmaxy, y0);
                    cum_len += std::hypot(x1 - x0, y1 - y0);
                    PathSeg& s = segs[seg_count++];
                    s.p0x = x0; s.p0y = y0; s.p1x = 0.0f; s.p1y = 0.0f;
                    s.p2x = x1; s.p2y = y1; s.is_quad = 0.0f; s.pad = cum_len;
                }
                if (cmd_count < max_cmds && seg_count > seg_start) {
                    DrawCmd& c = cmds[cmd_count++];
                    std::memset(&c, 0, sizeof(DrawCmd));
                    c.type         = static_cast<uint32_t>(PrimType::Path);
                    c.flags        = static_cast<uint32_t>(flags) | ((sh_idx & 0xFFFFu) << 16u);
                    c.fill_color   = fill;
                    c.stroke_color = stroke;
                    std::memcpy(c.xform, xform_stack[xsp].m, sizeof(c.xform));
                    c.feather      = 1.0f;
                    c.geom[0] = bminx; c.geom[1] = bminy; c.geom[2] = bmaxx; c.geom[3] = bmaxy;
                    c.params[0] = float(seg_start);
                    c.params[1] = sw;
                    c.params[2] = float(seg_count - seg_start);
                }
                break;
            }
            case OpCode::DRAW_POLY: {
                uint16_t flags  = read_u16();
                uint32_t sh_idx = static_cast<uint32_t>(std::max(0.0f, pop()));
                float    sw     = pop();
                uint32_t stroke = f32_to_u32_bits(pop());
                uint32_t fill   = f32_to_u32_bits(pop());
                float    rot_d  = pop();
                int      sides  = std::clamp(int(std::lround(pop())), 3, 64);
                float    r      = pop();
                float    cy     = pop();
                float    cx     = pop();
                if (!ensure_layer()) return false;
                const uint32_t seg_start = seg_count;
                constexpr float PI2 = 6.28318530717958647692f;
                const float base_a = (rot_d - 90.0f) * (PI2 / 360.0f);
                float bminx = 1e9f, bminy = 1e9f, bmaxx = -1e9f, bmaxy = -1e9f;
                float cum_len = 0.0f;
                for (int i = 0; i < sides && seg_count < max_segs; ++i) {
                    int j = (i + 1) % sides;
                    float a0 = base_a + PI2 * float(i) / float(sides);
                    float a1 = base_a + PI2 * float(j) / float(sides);
                    float x0 = cx + std::cos(a0) * r, y0 = cy + std::sin(a0) * r;
                    float x1 = cx + std::cos(a1) * r, y1 = cy + std::sin(a1) * r;
                    bminx = std::min(bminx, x0); bminy = std::min(bminy, y0);
                    bmaxx = std::max(bmaxx, x0); bmaxy = std::max(bmaxy, y0);
                    cum_len += std::hypot(x1 - x0, y1 - y0);
                    PathSeg& s = segs[seg_count++];
                    s.p0x = x0; s.p0y = y0; s.p1x = 0.0f; s.p1y = 0.0f;
                    s.p2x = x1; s.p2y = y1; s.is_quad = 0.0f; s.pad = cum_len;
                }
                if (cmd_count < max_cmds && seg_count > seg_start) {
                    DrawCmd& c = cmds[cmd_count++];
                    std::memset(&c, 0, sizeof(DrawCmd));
                    c.type         = static_cast<uint32_t>(PrimType::Path);
                    c.flags        = static_cast<uint32_t>(flags) | ((sh_idx & 0xFFFFu) << 16u);
                    c.fill_color   = fill;
                    c.stroke_color = stroke;
                    std::memcpy(c.xform, xform_stack[xsp].m, sizeof(c.xform));
                    c.feather      = 1.0f;
                    c.geom[0] = bminx; c.geom[1] = bminy; c.geom[2] = bmaxx; c.geom[3] = bmaxy;
                    c.params[0] = float(seg_start);
                    c.params[1] = sw;
                    c.params[2] = float(seg_count - seg_start);
                }
                break;
            }
            case OpCode::DRAW_ARC: {
                uint16_t flags  = read_u16();
                uint32_t sh_idx = static_cast<uint32_t>(std::max(0.0f, pop()));
                float    doff   = pop();
                float    gap    = pop();
                float    dash   = pop();
                float    sw     = pop();
                uint32_t stroke = f32_to_u32_bits(pop());
                float    end_d  = pop();
                float    beg_d  = pop();
                float    r      = pop();
                float    cy     = pop();
                float    cx     = pop();
                if (!ensure_layer()) return false;
                float span_d = end_d - beg_d;
                if (std::fabs(span_d) > 1e-3f && r > 0.1f) {
                    const uint32_t seg_start = seg_count;
                    int steps = std::clamp(int(std::ceil(std::fabs(span_d) / 10.0f)), 4, 72);
                    constexpr float D2R = 3.14159265358979323846f / 180.0f;
                    float bminx = 1e9f, bminy = 1e9f, bmaxx = -1e9f, bmaxy = -1e9f;
                    float cum_len = 0.0f;
                    for (int i = 0; i < steps && seg_count < max_segs; ++i) {
                        float a0 = (beg_d + span_d * float(i) / float(steps)) * D2R;
                        float a1 = (beg_d + span_d * float(i + 1) / float(steps)) * D2R;
                        float x0 = cx + std::cos(a0) * r, y0 = cy + std::sin(a0) * r;
                        float x1 = cx + std::cos(a1) * r, y1 = cy + std::sin(a1) * r;
                        bminx = std::min({bminx, x0, x1}); bminy = std::min({bminy, y0, y1});
                        bmaxx = std::max({bmaxx, x0, x1}); bmaxy = std::max({bmaxy, y0, y1});
                        cum_len += std::hypot(x1 - x0, y1 - y0);
                        PathSeg& s = segs[seg_count++];
                        s.p0x = x0; s.p0y = y0; s.p1x = 0.0f; s.p1y = 0.0f;
                        s.p2x = x1; s.p2y = y1; s.is_quad = 0.0f; s.pad = cum_len;
                    }
                    if (cmd_count < max_cmds && seg_count > seg_start) {
                        DrawCmd& c = cmds[cmd_count++];
                        std::memset(&c, 0, sizeof(DrawCmd));
                        uint32_t dflags = static_cast<uint32_t>(flags) | PRIM_HAS_STROKE | ((sh_idx & 0xFFFFu) << 16u);
                        if (dash > 0.0f) dflags |= PRIM_HAS_DASH;
                        c.type         = static_cast<uint32_t>(PrimType::Path);
                        c.flags        = dflags;
                        c.stroke_color = stroke;
                        std::memcpy(c.xform, xform_stack[xsp].m, sizeof(c.xform));
                        c.feather      = 1.0f;
                        c.geom[0] = bminx; c.geom[1] = bminy; c.geom[2] = bmaxx; c.geom[3] = bmaxy;
                        c.params[0] = float(seg_start);
                        c.params[1] = sw;
                        c.params[2] = float(seg_count - seg_start);
                        if (dash > 0.0f) {
                            uint32_t dlen = std::min(2047u, static_cast<uint32_t>(std::max(0.0f, dash * 4.0f)));
                            uint32_t glen = std::min(2047u, static_cast<uint32_t>(std::max(0.0f, gap * 4.0f)));
                            float ph = doff - std::floor(doff);
                            uint32_t pbits = std::min(1023u, static_cast<uint32_t>(ph * 1023.0f));
                            uint32_t packed = dlen | (glen << 11u) | (pbits << 22u);
                            std::memcpy(&c.params[3], &packed, 4);
                        }
                    }
                }
                break;
            }
            case OpCode::SET_TEXT_STYLE: {
                uint8_t sflags = read_u8();
                text_ext.out_st_w   = pop();
                text_ext.out_st_col = f32_to_u32_bits(pop());
                text_ext.ext_col    = f32_to_u32_bits(pop());
                text_ext.ext_dy     = pop();
                text_ext.ext_dx     = pop();
                text_ext.fill_end   = f32_to_u32_bits(pop());
                text_ext.has_grad   = (sflags & 1u) != 0u;
                text_ext.active     = true;
                break;
            }
            case OpCode::DRAW_PARTICLES: {
                uint8_t shape = read_u8();
                float tv      = pop();
                uint32_t col_b = f32_to_u32_bits(pop());
                uint32_t col_a = f32_to_u32_bits(pop());
                float sz_base  = std::max(1.0f, pop());
                float vy       = pop();
                float vx       = pop();
                float bh       = std::max(1.0f, pop());
                float bw       = std::max(1.0f, pop());
                float by       = pop();
                float bx       = pop();
                float seed     = pop();
                int count      = std::clamp(int(std::lround(pop())), 0, 512);
                if (!ensure_layer()) return false;
                auto h01 = [](float a, float b) noexcept {
                    float v = std::sin(a * 127.1f + b * 311.7f) * 43758.5453f;
                    return v - std::floor(v);
                };
                for (int i = 0; i < count && cmd_count < max_cmds; ++i) {
                    float fi = float(i) + seed * 17.3f;
                    float rx = h01(fi, 1.1f);
                    float ry = h01(fi, 2.3f);
                    float rs = 0.55f + 0.90f * h01(fi, 3.7f);
                    float rc = h01(fi, 5.1f);
                    float rph = h01(fi, 7.9f) * 6.2831853f;
                    float px = bx + std::fmod(rx * bw + vx * tv * (0.6f + 0.8f * rs) + bw * 100.0f, bw);
                    float py = by + std::fmod(ry * bh + vy * tv * (0.6f + 0.8f * rs) + bh * 100.0f, bh);
                    px += std::sin(tv * (1.2f + rs) + rph) * (sz_base * 0.8f);
                    float tw = 0.45f + 0.55f * (0.5f + 0.5f * std::sin(tv * (2.5f + 2.0f * rs) + rph));
                    uint32_t ca = col_a, cb = ((col_b >> 24) > 0u) ? col_b : col_a;
                    uint8_t r = uint8_t((ca & 0xFF) + int((cb & 0xFF) - (ca & 0xFF)) * rc);
                    uint8_t g = uint8_t(((ca >> 8) & 0xFF) + int(((cb >> 8) & 0xFF) - ((ca >> 8) & 0xFF)) * rc);
                    uint8_t b = uint8_t(((ca >> 16) & 0xFF) + int(((cb >> 16) & 0xFF) - ((ca >> 16) & 0xFF)) * rc);
                    uint8_t a = uint8_t(float(((ca >> 24) & 0xFF) + int(((cb >> 24) & 0xFF) - ((ca >> 24) & 0xFF)) * rc) * tw);
                    uint32_t col = pack_rgba(r, g, b, a);
                    float rad = sz_base * rs;
                    if (shape == 0) {
                        DrawCmd& c = cmds[cmd_count++];
                        std::memset(&c, 0, sizeof(DrawCmd));
                        c.type = static_cast<uint32_t>(PrimType::Circle);
                        c.flags = PRIM_HAS_FILL;
                        c.fill_color = col;
                        std::memcpy(c.xform, xform_stack[xsp].m, sizeof(c.xform));
                        c.feather = 1.0f;
                        c.geom[0] = px; c.geom[1] = py; c.geom[2] = rad; c.geom[3] = rad;
                        c.params[0] = rad;
                    } else if (shape == 2) {
                        // Rotating confetti rect
                        float ang = tv * (1.5f + rs * 2.0f) + rph;
                        float cs = std::cos(ang), sn = std::sin(ang);
                        Mat2D rot{{cs, sn, -sn, cs, px, py}};
                        Mat2D xf = Mat2D::mul(xform_stack[xsp], rot);
                        DrawCmd& c = cmds[cmd_count++];
                        std::memset(&c, 0, sizeof(DrawCmd));
                        c.type = static_cast<uint32_t>(PrimType::Rect);
                        c.flags = PRIM_HAS_FILL;
                        c.fill_color = col;
                        std::memcpy(c.xform, xf.m, sizeof(c.xform));
                        c.feather = 1.0f;
                        c.geom[0] = -rad; c.geom[1] = -rad * 0.45f; c.geom[2] = rad * 2.0f; c.geom[3] = rad * 0.9f;
                    } else {
                        // Diamond / 4-pt petal
                        float ang = (shape == 3) ? (tv * 1.4f + rph) : (0.785398f);
                        float cs = std::cos(ang), sn = std::sin(ang);
                        Mat2D rot{{cs, sn, -sn, cs, px, py}};
                        Mat2D xf = Mat2D::mul(xform_stack[xsp], rot);
                        DrawCmd& c = cmds[cmd_count++];
                        std::memset(&c, 0, sizeof(DrawCmd));
                        c.type = static_cast<uint32_t>(PrimType::Rect);
                        c.flags = PRIM_HAS_FILL;
                        c.fill_color = col;
                        std::memcpy(c.xform, xf.m, sizeof(c.xform));
                        c.feather = 1.0f;
                        float aspect = (shape == 3) ? 0.55f : 1.0f;
                        c.geom[0] = -rad; c.geom[1] = -rad * aspect; c.geom[2] = rad * 2.0f; c.geom[3] = rad * 2.0f * aspect;
                    }
                }
                break;
            }
            case OpCode::DRAW_MIST: {
                uint8_t  flags = read_u8();
                uint32_t color = f32_to_u32_bits(pop());
                float    bot_w = pop();
                float    top_w = pop();
                float    off_x = pop();
                float    scale = pop();
                float    h     = pop();
                float    w     = pop();
                float    y     = pop();
                float    x     = pop();
                if (!ensure_layer()) return false;
                if (cmd_count >= max_cmds) { out_error = "Max DrawCmds exceeded"; return false; }
                DrawCmd& c = cmds[cmd_count++];
                std::memset(&c, 0, sizeof(DrawCmd));
                c.type       = static_cast<uint32_t>(PrimType::Noise);
                c.flags      = flags | PRIM_HAS_FILL;
                c.fill_color = color;
                std::memcpy(c.xform, xform_stack[xsp].m, sizeof(c.xform));
                c.feather    = 1.0f;
                c.geom[0] = x; c.geom[1] = y; c.geom[2] = w; c.geom[3] = h;
                c.params[0] = scale; c.params[1] = off_x; c.params[2] = top_w; c.params[3] = bot_w;
                break;
            }

            case OpCode::BEGIN_PATH: {
                pb = PathBuilder{};
                pb.active     = true;
                pb.seg_offset = seg_count;
                break;
            }

            case OpCode::PATH_MOVE_TO: {
                float y = pop(), x = pop();
                if (pb.active) {
                    pb.sub_start_x = pb.cur_x = x;
                    pb.sub_start_y = pb.cur_y = y;
                    pb.has_point   = true;
                    pb.include_pt(x, y);
                }
                break;
            }

            case OpCode::PATH_LINE_TO: {
                float y = pop(), x = pop();
                if (pb.active) {
                    if (!pb.has_point) {
                        pb.sub_start_x = pb.cur_x = x;
                        pb.sub_start_y = pb.cur_y = y;
                        pb.has_point   = true;
                        pb.include_pt(x, y);
                    } else {
                        pb.add_line(segs, seg_count, max_segs, x, y);
                    }
                }
                break;
            }

            case OpCode::PATH_QUAD_TO: {
                float y = pop(), x = pop(), cy = pop(), cx = pop();
                if (pb.active && pb.has_point) {
                    pb.add_quad(segs, seg_count, max_segs, cx, cy, x, y);
                }
                break;
            }

            case OpCode::PATH_CUBIC_TO: {
                float y = pop(), x = pop(), c2y = pop(), c2x = pop(), c1y = pop(), c1x = pop();
                if (pb.active && pb.has_point) {
                    const float p0x = pb.cur_x, p0y = pb.cur_y;
                    const float m01x = 0.5f * (p0x + c1x), m01y = 0.5f * (p0y + c1y);
                    const float m12x = 0.5f * (c1x + c2x), m12y = 0.5f * (c1y + c2y);
                    const float m23x = 0.5f * (c2x + x),   m23y = 0.5f * (c2y + y);
                    const float qLx  = 0.5f * (m01x + m12x), qLy = 0.5f * (m01y + m12y);
                    const float qRx  = 0.5f * (m12x + m23x), qRy = 0.5f * (m12y + m23y);
                    const float midx = 0.5f * (qLx + qRx),   midy = 0.5f * (qLy + qRy);

                    auto emit_half_cubic = [&](float ax, float ay, float b1x, float b1y,
                                               float b2x, float b2y, float dx, float dy) {
                        const float qa1x = ax + 0.75f * (b1x - ax);
                        const float qa1y = ay + 0.75f * (b1y - ay);
                        const float qa2x = dx + 0.75f * (b2x - dx);
                        const float qa2y = dy + 0.75f * (b2y - dy);
                        const float qmx  = 0.5f * (qa1x + qa2x);
                        const float qmy  = 0.5f * (qa1y + qa2y);
                        pb.add_quad(segs, seg_count, max_segs, qa1x, qa1y, qmx, qmy);
                        pb.add_quad(segs, seg_count, max_segs, qa2x, qa2y, dx, dy);
                    };
                    emit_half_cubic(p0x, p0y, m01x, m01y, qLx, qLy, midx, midy);
                    emit_half_cubic(midx, midy, qRx, qRy, m23x, m23y, x, y);
                }
                break;
            }

            case OpCode::PATH_CLOSE: {
                if (pb.active && pb.has_point) {
                    if (std::fabs(pb.cur_x - pb.sub_start_x) > 1e-4f ||
                        std::fabs(pb.cur_y - pb.sub_start_y) > 1e-4f) {
                        pb.add_line(segs, seg_count, max_segs, pb.sub_start_x, pb.sub_start_y);
                    }
                }
                break;
            }

            case OpCode::END_PATH: {
                uint16_t flags      = read_u16();
                uint32_t shadow_idx = static_cast<uint32_t>(pop());
                float    dash_off   = pop();
                float    gap_len  = pop();
                float    dash_len = pop();
                float    trim1    = pop();
                float    trim0    = pop();
                float    feather  = std::max(0.0f, pop());
                float    stroke_w = pop();
                uint32_t stroke   = f32_to_u32_bits(pop());
                uint32_t fill     = f32_to_u32_bits(pop());

                uint32_t count = seg_count - pb.seg_offset;
                if (pb.active && count > 0) {
                    if (!ensure_layer()) return false;
                    if (cmd_count >= max_cmds) { out_error = "Max DrawCmds exceeded"; return false; }
                    DrawCmd& c = cmds[cmd_count++];
                    std::memset(&c, 0, sizeof(DrawCmd));
                    c.type         = static_cast<uint32_t>(PrimType::Path);
                    c.flags        = uint32_t(flags) | ((shadow_idx & 0xFFFFu) << 16u);
                    c.fill_color   = fill;
                    c.stroke_color = stroke;
                    std::memcpy(c.xform, xform_stack[xsp].m, sizeof(c.xform));
                    c.feather      = feather;
                    c.geom[0]      = pb.min_x;
                    c.geom[1]      = pb.min_y;
                    c.geom[2]      = pb.max_x;
                    c.geom[3]      = pb.max_y;
                    c.params[0]    = float(pb.seg_offset);
                    c.params[1]    = stroke_w;
                    c.params[2]    = float(count);
                    if (flags & PRIM_HAS_TRIM) {
                        c.asset_id = pack_trim_u32(trim0, trim1);
                    }
                    if (flags & PRIM_HAS_DASH) {
                        c.params[3] = pack_dash_f32(dash_len, gap_len, dash_off);
                    }
                }
                pb.active = false;
                break;
            }

            case OpCode::POST_SHADER: {
                uint16_t sidx = read_u16();
                float p3 = pop(), p2 = pop(), p1 = pop(), p0 = pop();
                if (post_count >= max_posts) { out_error = "Max PostPasses exceeded"; return false; }
                PostPass& P  = posts[post_count++];
                P.op         = PostOpType::CustomShader;
                P.color      = 0;
                P.shader_idx = sidx;
                P.layer_tag  = explicit_layer ? layer_count + 1 : 0;
                P.params[0] = p0; P.params[1] = p1; P.params[2] = p2; P.params[3] = p3;
                break;
            }
            case OpCode::POST_OP: {
                auto ptype = static_cast<PostOpType>(read_u8());
                float p3 = pop(), p2 = pop(), p1 = pop(), p0 = pop();
                uint32_t col = f32_to_u32_bits(pop());
                if (post_count >= max_posts) { out_error = "Max PostPasses exceeded"; return false; }
                if (ptype == PostOpType::Trail && explicit_layer) {
                    out_error = "trail() is not supported in a layer's post block; use it in the shot's post block";
                    return false;
                }
                PostPass& p = posts[post_count++];
                std::memset(&p, 0, sizeof(PostPass));
                p.layer_tag = explicit_layer ? layer_count + 1 : 0;
                p.op        = ptype;
                p.color     = col;
                p.params[0] = p0; p.params[1] = p1; p.params[2] = p2; p.params[3] = p3;
                break;
            }

            case OpCode::CAPTION: {
                uint16_t str_idx = read_u16();
                float t1 = pop(), t0 = pop();
                if (shot_time >= t0 && shot_time <= t1) {
                    out_caption = &prog.str_pool[str_idx];
                }
                break;
            }

            case OpCode::TRACE: {
                uint16_t str_idx = read_u16();
                float val = pop();
                if (frame_index == 0) {
                    std::fprintf(stderr, "[MASL trace] %s = %g\n",
                                 prog.str_pool[str_idx].c_str(), double(val));
                }
                break;
            }

            case OpCode::CUBIC_BEZIER: {
                float y2 = pop();
                float x2 = pop();
                float y1 = pop();
                float x1 = pop();
                float t  = pop();
                if (!push(eval_cubic_bezier(t, x1, y1, x2, y2))) return false;
                break;
            }

            case OpCode::SET_SOURCE_LINE: {
                cur_source_line = static_cast<uint32_t>(read_u16());
                elem_cmds = cmd_count;
                elem_aux  = aux_count;
                break;
            }

            case OpCode::PLACE_ELEMENT: {
                const float opacity = std::clamp(pop(), 0.0f, 1.0f);
                const float size    = pop();
                const float turn    = pop() * (PI / 180.0f);
                const uint32_t end  = std::min(cmd_count, max_cmds);
                if (turn != 0.0f || size != 1.0f) place_element(cmds + elem_cmds, cmds + end, xform_stack[xsp], turn, size);
                for (uint32_t k = elem_cmds; cmd_places && k < end; ++k) cmd_places[k] = {turn, size};
                if (opacity < 1.0f) fade_element(cmds + elem_cmds, cmds + end, auxs, elem_aux, aux_count, opacity);
                break;
            }

            case OpCode::EMITTER_BEGIN: {
                Emission e;
                e.seed     = uint32_t(int64_t(std::clamp(pop(), -1e9f, 1e9f)));
                e.life_max = pop();
                e.life_min = pop();
                e.until    = pop();
                e.every    = pop();
                e.at       = pop();
                e.burst    = std::clamp(pop(), 0.0f, 100000.0f);
                e.rate     = std::clamp(pop(), 0.0f, 100000.0f);
                if (e.until <= -1.0f) e.until = e.at;       // no end
                else if (e.until <= e.at) e.rate = e.burst = 0.0f;
                const auto usable = [](float v) { return std::isfinite(v); };
                emitting.alive.clear();
                emitting.next = 0;
                emitting.seed = e.seed;
                if (usable(e.at) && usable(e.every) && usable(e.until) && usable(e.life_min) && usable(e.life_max) && usable(e.rate) && usable(e.burst)) {
                    living_particles(e, shot_time, 4096u, emitting.alive);
                }
                break;
            }
            case OpCode::EMITTER_NEXT: {
                const int16_t done = read_i16();
                if (emitting.next < emitting.alive.size()) {
                    set_clock(emitting.alive[emitting.next++].birth);
                } else {
                    clock_to_now();
                    ip = uint32_t(int64_t(ip) + done);
                }
                break;
            }
            case OpCode::EMITTER_NUMBER:
                push(emitting.next > 0 && emitting.next <= emitting.alive.size() ? float((emitting.alive[emitting.next - 1].id >> 1) & 0xFFFFu) : 0.0f);
                break;
            case OpCode::EMITTER_DRAW: {
                const auto    shape = static_cast<EmitterShape>(read_u8());
                const uint8_t has   = read_u8();
                const float    image     = pop();
                const uint32_t color_end = f32_to_u32_bits(pop()), color = f32_to_u32_bits(pop());
                const float spin_hi = pop(), spin_lo = pop(), sway = pop();
                const float size_end = pop(), size_hi = pop(), size_lo = pop();
                const float bounce = pop(), floor_y = pop(), drag = pop(), wind = pop(), gravity = pop();
                const float speed_hi = pop(), speed_lo = pop(), spread = pop(), angle = pop();
                const float area_h = pop(), area_w = pop(), y = pop(), x = pop();
                if (emitting.next == 0 || emitting.next > emitting.alive.size()) break;
                const Particle& p = emitting.alive[emitting.next - 1];
                const auto  rnd   = [&](uint32_t what) { return particle_random(emitting.seed, p.id, what); };
                const float age   = std::max(shot_now - p.birth, 0.0f), share = std::clamp(age / p.life, 0.0f, 1.0f);
                const float begin = size_lo + (size_hi - size_lo) * rnd(7);
                const float end   = (has & EMITTER_HAS_SIZE_END) == 0 ? (shape == EmitterShape::Confetti || shape == EmitterShape::Image ? begin : 0.0f)
                                  : size_lo > 0.0f ? size_end * begin / size_lo : size_end;
                const float size  = begin + (end - begin) * share;
                Flight f;
                const float way   = (angle + spread * (rnd(4) * 2.0f - 1.0f)) * (PI / 180.0f), speed = speed_lo + (speed_hi - speed_lo) * rnd(6);
                f.speed     = {std::cos(way) * speed, std::sin(way) * speed, 0.0f};
                f.pull      = {wind, gravity, 0.0f};
                f.drag      = std::max(drag, 0.0f);
                f.has_floor = (has & EMITTER_HAS_FLOOR) != 0;
                f.floor     = floor_y - size;
                f.bounce    = bounce;
                FlightPoint at = particle_at(f, {x + area_w * (rnd(1) - 0.5f), y + area_h * (rnd(2) - 0.5f), 0.0f}, age);
                const float phase = rnd(5) * 2.0f * PI;
                at.pos.x += sway * (std::sin(age * (2.0f + 2.0f * rnd(8)) + phase) - std::sin(phase));
                if (!(size > 0.01f) || !std::isfinite(at.pos.x) || !std::isfinite(at.pos.y) || !std::isfinite(size)) break;

                const uint32_t last = (has & EMITTER_HAS_COLOR_END) != 0 ? color_end : color & 0x00FFFFFFu;
                uint32_t now = 0;
                for (int ch = 0; ch < 4; ++ch) {
                    const float a = float((color >> (8 * ch)) & 0xFFu), b = float((last >> (8 * ch)) & 0xFFu);
                    now |= uint32_t(std::lround(a + (b - a) * share)) << (8 * ch);
                }
                if ((now >> 24) == 0u) break;
                if (!ensure_layer()) return false;
                if (cmd_count >= max_cmds) { out_error = "Max DrawCmds exceeded"; return false; }
                DrawCmd& c = cmds[cmd_count++];
                std::memset(&c, 0, sizeof(DrawCmd));
                c.flags      = PRIM_HAS_FILL;
                c.fill_color = now;
                c.feather    = 1.0f;
                std::memcpy(c.xform, xform_stack[xsp].m, sizeof(c.xform));
                const float spin = spin_lo + (spin_hi - spin_lo) * rnd(9);
                const auto turned = [&](float turn) {
                    const float cs = std::cos(turn), sn = std::sin(turn);
                    const Mat2D m  = Mat2D::mul(xform_stack[xsp], Mat2D{{cs, sn, -sn, cs, at.pos.x, at.pos.y}});
                    std::memcpy(c.xform, m.m, sizeof(c.xform));
                };
                switch (shape) {
                    case EmitterShape::Circle:
                    case EmitterShape::Glow:
                        c.type    = static_cast<uint32_t>(PrimType::Circle);
                        c.geom[0] = at.pos.x; c.geom[1] = at.pos.y; c.geom[2] = size; c.geom[3] = size;
                        c.params[0] = size;
                        if (shape == EmitterShape::Glow) { c.flags |= PRIM_EXP_FALLOFF; c.params[2] = size * 0.35f; }
                        break;
                    case EmitterShape::Spark: {
                        const float fast = std::sqrt(at.speed.x * at.speed.x + at.speed.y * at.speed.y);
                        const float tail = std::min(std::max(fast * 0.05f, size), size * 12.0f) / std::max(fast, 1e-3f);
                        c.type         = static_cast<uint32_t>(PrimType::Line);
                        c.flags        = PRIM_HAS_STROKE;
                        c.stroke_color = now;
                        c.geom[0] = at.pos.x - at.speed.x * tail; c.geom[1] = at.pos.y - at.speed.y * tail;
                        c.geom[2] = at.pos.x; c.geom[3] = at.pos.y;
                        c.params[1] = size;
                        break;
                    }
                    case EmitterShape::Square:
                    case EmitterShape::Confetti: {
                        const bool flutter = shape == EmitterShape::Confetti;
                        turned((spin * (PI / 180.0f) + (flutter && spin == 0.0f ? 3.0f * (rnd(9) - 0.5f) : 0.0f)) * age + (flutter ? phase : 0.0f));
                        // A piece of paper that tumbles looks narrower from time to time.
                        const float h = flutter ? size * 0.6f * std::max(std::fabs(std::cos(age * (4.0f + 5.0f * rnd(10)) + phase)), 0.12f) : size;
                        c.type    = static_cast<uint32_t>(PrimType::Rect);
                        c.geom[0] = -size; c.geom[1] = -h; c.geom[2] = size * 2.0f; c.geom[3] = h * 2.0f;
                        break;
                    }
                    case EmitterShape::Image: {
                        const uint32_t slot = image > 0.0f && image < 65536.0f ? uint32_t(image) : 0u;
                        float wide = 1.0f, high = 1.0f;
                        for (const AssetDef& a : prog.assets) {
                            if (a.slot_id != slot || a.width == 0u || a.height == 0u) continue;
                            const float longer = float(std::max(a.width, a.height));
                            wide = float(a.width) / longer;
                            high = float(a.height) / longer;
                        }
                        turned(spin * (PI / 180.0f) * age);
                        c.type      = static_cast<uint32_t>(PrimType::Blit);
                        c.feather   = 0.0f;
                        c.asset_id  = slot;
                        c.geom[0] = -size * wide; c.geom[1] = -size * high; c.geom[2] = size * 2.0f * wide; c.geom[3] = size * 2.0f * high;
                        c.params[2] = 1.0f; c.params[3] = 1.0f;
                        break;
                    }
                }
                break;
            }

            case OpCode::PHYSICS_BEGIN: {
                const uint8_t has = read_u8();
                body_friction = std::max(pop(), 0.0f);
                body_bounce   = std::clamp(pop(), 0.0f, 1.0f);
                const float right = pop(), left = pop(), ceiling = pop(), floor_y = pop(), gy = pop(), gx = pop();
                if (body_groups.size() >= 64u) { out_error = "At most 64 physics blocks can run in one picture"; return false; }
                building         = SimDef{};
                building.flat    = 1;
                building.unit    = 100.0f;
                building.gravity = {gx, gy, 0.0f};
                const auto plane = [&](uint8_t flag, Vec3f normal, float offset) {
                    if ((has & flag) != 0) building.planes.push_back({normal, offset, 0.0f, body_friction});
                };
                plane(PHYSICS_FLOOR,   {0, -1, 0}, -floor_y);
                plane(PHYSICS_CEILING, {0, 1, 0}, ceiling);
                plane(PHYSICS_LEFT,    {1, 0, 0}, left);
                plane(PHYSICS_RIGHT,   {-1, 0, 0}, -right);
                in_physics = true;
                set_clock(0.0f);
                break;
            }
            case OpCode::PHYSICS_BODY: {
                BodyDef b;
                b.shape = read_u8() == 0u ? BodyDef::Ball : BodyDef::Box;
                b.fixed = pop() != 0.0f ? 1u : 0u;
                b.drag  = std::max(pop(), 0.0f);
                const float friction = pop(), bounce = pop();
                b.friction = friction < 0.0f ? body_friction : friction;
                b.bounce   = bounce < 0.0f ? body_bounce : std::min(bounce, 1.0f);
                b.mass     = std::max(pop(), 0.0f);
                b.spin.z   = pop() * (PI / 180.0f);
                b.vel.y    = pop();
                b.vel.x    = pop();
                const float turn = pop() * (PI / 360.0f), h = std::fabs(pop()), w = std::fabs(pop());
                b.rot   = {0.0f, 0.0f, std::sin(turn), std::cos(turn)};
                b.half  = b.shape == BodyDef::Ball ? Vec3f{w, w, w} : Vec3f{w * 0.5f, h * 0.5f, 1.0f};
                b.pos.y = pop();
                b.pos.x = pop();
                if (building.bodies.size() >= Simulation::kMaxBodies) {
                    out_error = "At most " + std::to_string(Simulation::kMaxBodies) + " bodies can be in one physics block";
                    return false;
                }
                if (!push(float(body_total + building.bodies.size()))) return false;
                building.bodies.push_back(b);
                break;
            }
            case OpCode::PHYSICS_SPRING: {
                const bool to_point = read_u8() != 0u;
                SpringDef sp;
                sp.damping = std::max(pop(), 0.0f);
                sp.freq    = std::max(pop(), 0.0f);
                sp.length  = pop();
                const float y = pop(), x = pop();
                sp.a = body_here(pop());
                if (to_point) sp.point = {x, y, 0.0f};
                else if ((sp.b = body_here(x)) < 0) break;
                if (sp.a >= 0 && building.springs.size() < 1024u) building.springs.push_back(sp);
                break;
            }
            case OpCode::PHYSICS_KICK: {
                KickDef k;
                k.spin.z = pop() * (PI / 180.0f);
                k.vel.y  = pop();
                k.vel.x  = pop();
                k.every  = pop();
                k.at     = pop();
                k.body   = body_here(pop());
                if (k.body >= 0 && building.kicks.size() < 65536u) building.kicks.push_back(k);
                break;
            }
            case OpCode::PHYSICS_END: {
                clock_to_now();
                in_physics = false;
                if (building.bodies.empty()) break;
                body_groups.push_back({sims.get(building, shot_now), body_total});
                body_total += uint32_t(building.bodies.size());
                break;
            }
            case OpCode::BODY_VALUE: {
                const uint8_t what   = read_u8();
                const float   number = std::round(pop());
                float         value  = 0.0f;
                if (!in_physics && number >= 0.0f && number < float(body_total)) {
                    const auto next = std::upper_bound(body_groups.begin(), body_groups.end(), uint32_t(number),
                                                       [](uint32_t n, const BodyGroup& g) { return n < g.first; });
                    const BodyGroup& g   = *std::prev(next);
                    const BodyPose   at  = g.sim->pose(uint32_t(number) - g.first, shot_time);
                    value = what == 0u ? at.pos.x : what == 1u ? at.pos.y : 2.0f * std::atan2(at.rot.z, at.rot.w) * (180.0f / PI);
                }
                if (!push(value)) return false;
                break;
            }
            case OpCode::BODY_COUNT:
                if (!push(float(body_total + (in_physics ? building.bodies.size() : 0u)))) return false;
                break;

            case OpCode::HALT: {
                ip = static_cast<uint32_t>(code_size);
                break;
            }
        }
        if (cmd_lines && cmd_count > prev_cmd_count) {
            for (uint32_t k = prev_cmd_count; k < cmd_count && k < max_cmds; ++k) {
                cmd_lines[k] = cur_source_line;
            }
        }
    }

    if (in_layer) {
        layers[layer_count].cmd_count = cmd_count - layers[layer_count].cmd_offset;
        ++layer_count;
    }

    out_slice.layer_count = layer_count - out_slice.layer_offset;
    out_slice.post_count  = post_count - out_slice.post_offset;
    return true;
}

} // namespace

namespace {

float measure_span(const FontAtlas& font, std::string_view span, float size, float tracking, uint8_t font_slot = 0) noexcept {
    if (span.empty() || size <= 0.0f) return 0.0f;
    float total = 0.0f;
    uint32_t prev_cp = 0;
    size_t i = 0;
    while (i < span.size()) {
        const uint32_t cp = next_utf8_cp(span, i);
        if (prev_cp != 0) {
            total += tracking + font.get_kerning(prev_cp, cp, size);
        }
        total += font.lookup_glyph_slot(cp, font_slot).xadvance * size;
        prev_cp = cp;
    }
    return total;
}

void emit_text_line(const FontAtlas& font, std::string_view line,
                    float x, float baseline_y, float size, float align,
                    float tracking, uint32_t color, uint32_t flags,
                    const float xform[6],
                    DrawCmd* cmds, uint32_t& cmd_count, uint32_t max_cmds,
                    uint8_t font_slot = 0) noexcept {
    if (line.empty()) return;
    const float line_w = measure_span(font, line, size, tracking, font_slot);
    float cursor_x = x - line_w * align;
    uint32_t prev_cp = 0;
    size_t i = 0;
    while (i < line.size()) {
        const uint32_t cp = next_utf8_cp(line, i);
        if (prev_cp != 0) {
            cursor_x += tracking + font.get_kerning(prev_cp, cp, size);
        }
        const GlyphMetric& g = font.lookup_glyph_slot(cp, font_slot);
        if (g.visible && cmd_count < max_cmds) {
            DrawCmd& c = cmds[cmd_count++];
            std::memset(&c, 0, sizeof(DrawCmd));
            c.type       = static_cast<uint32_t>(PrimType::Glyph);
            c.flags      = flags | PRIM_HAS_FILL;
            c.fill_color = color;
            std::memcpy(c.xform, xform, sizeof(c.xform));
            c.geom[0]    = cursor_x + g.xoff * size;
            c.geom[1]    = baseline_y + g.yoff * size;
            c.geom[2]    = g.w * size;
            c.geom[3]    = g.h * size;
            c.params[0]  = g.u0;
            c.params[1]  = g.v0;
            c.params[2]  = g.u1;
            c.params[3]  = g.v1;
        }
        cursor_x += g.xadvance * size;
        prev_cp = cp;
    }
}

} // namespace

static bool is_vertical_rot_cp(uint32_t cp) noexcept {
    return cp == 0x30FCu || cp == 0x2014u || cp == 0x2013u ||
           cp == 0x300Cu || cp == 0x300Du || cp == 0x300Eu || cp == 0x300Fu;
}

static void emit_vertical_col(const FontAtlas& font, std::string_view col_str,
                              float col_x, float start_y, float size, float lh,
                              float tracking, uint32_t color, uint32_t flags,
                              const float xform[6],
                              DrawCmd* cmds, uint32_t& cmd_count, uint32_t max_cmds,
                              uint8_t font_slot = 0) noexcept {
    if (col_str.empty()) return;
    Mat2D parent{};
    std::memcpy(parent.m, xform, sizeof(parent.m));
    const float step_y = size * lh + tracking;
    float cur_y = start_y;
    size_t i = 0;
    while (i < col_str.size()) {
        const uint32_t raw_cp = next_utf8_cp(col_str, i);
        const uint32_t vcp = map_vertical_punct(raw_cp);
        const bool use_mapped = (vcp != raw_cp) && font.has_glyph(vcp);
        const uint32_t cp = use_mapped ? vcp : raw_cp;
        const GlyphMetric& g = font.lookup_glyph_slot(cp, font_slot);
        if (g.visible && cmd_count < max_cmds) {
            DrawCmd& c = cmds[cmd_count++];
            std::memset(&c, 0, sizeof(DrawCmd));
            c.type       = static_cast<uint32_t>(PrimType::Glyph);
            c.flags      = flags | PRIM_HAS_FILL;
            c.fill_color = color;
            const float gx = col_x - g.xadvance * size * 0.5f + g.xoff * size;
            // Centre the ascender-to-descender box on the 1em cell
            const float base_y = cur_y + size * (0.5f + 0.5f * (font.ascent_of(font_slot) + font.descent_of(font_slot)));
            const float gy = base_y + g.yoff * size;
            const float gw = g.w * size;
            const float gh = g.h * size;
            if (!use_mapped && is_vertical_rot_cp(cp)) {
                const float rcx = col_x;
                const float rcy = cur_y + size * 0.5f;
                Mat2D rot90{{0.0f, 1.0f, -1.0f, 0.0f, rcx + rcy, rcy - rcx}};
                Mat2D mx = Mat2D::mul(parent, rot90);
                std::memcpy(c.xform, mx.m, sizeof(c.xform));
            } else {
                std::memcpy(c.xform, xform, sizeof(c.xform));
            }
            c.geom[0] = gx; c.geom[1] = gy; c.geom[2] = gw; c.geom[3] = gh;
            c.params[0] = g.u0; c.params[1] = g.v0; c.params[2] = g.u1; c.params[3] = g.v1;
        }
        cur_y += step_y;
    }
}

static void emit_text_glyph_pass(const FontAtlas& font,
                                 std::string_view text,
                                 float x, float y, float size,
                                 float align, uint32_t color, uint32_t flags,
                                 const float xform[6],
                                 DrawCmd* cmds, uint32_t& cmd_count, uint32_t max_cmds,
                                 float tracking, float line_height, float max_width,
                                 uint8_t font_slot) noexcept;

void emit_text_glyph_cmds(const FontAtlas& font,
                          std::string_view text,
                          float x, float y, float size,
                          float align, uint32_t color, uint32_t flags,
                          const float xform[6],
                          DrawCmd* cmds, uint32_t& cmd_count, uint32_t max_cmds,
                          float tracking,
                          float line_height,
                          float max_width,
                          uint8_t font_slot,
                          uint32_t stroke_color,
                          float stroke_width,
                          float shadow_dx,
                          float shadow_dy,
                          uint32_t shadow_color,
                          uint32_t fill_end_color,
                          bool has_fill_end,
                          float extrude_dx,
                          float extrude_dy,
                          uint32_t extrude_color,
                          uint32_t outer_stroke_color,
                          float outer_stroke_width,
                          AuxVec4* auxs,
                          uint32_t* aux_count,
                          uint32_t max_aux) noexcept {
    if (text.empty() || size <= 0.0f) return;
    if ((shadow_color >> 24) > 0u) {
        emit_text_glyph_pass(font, text, x + shadow_dx, y + shadow_dy, size, align,
                             shadow_color, flags, xform, cmds, cmd_count, max_cmds,
                             tracking, line_height, max_width, font_slot);
    }
    // 3D chunky block extrusion
    if ((extrude_color >> 24) > 0u && (std::fabs(extrude_dx) > 0.25f || std::fabs(extrude_dy) > 0.25f)) {
        const float dist = std::hypot(extrude_dx, extrude_dy);
        const int steps = std::clamp(int(std::ceil(dist / 1.5f)), 2, 24);
        for (int s = steps; s >= 1; --s) {
            float f = float(s) / float(steps);
            emit_text_glyph_pass(font, text, x + extrude_dx * f, y + extrude_dy * f, size, align,
                                 extrude_color, flags, xform, cmds, cmd_count, max_cmds,
                                 tracking, line_height, max_width, font_slot);
        }
    }
    // Outer double-outline stroke
    if (outer_stroke_width > 0.05f && (outer_stroke_color >> 24) > 0u) {
        const float r_out = stroke_width + outer_stroke_width;
        static constexpr float kDirs12[12][2] = {
            {1.0f,0.0f},{0.866f,0.5f},{0.5f,0.866f},{0.0f,1.0f},
            {-0.5f,0.866f},{-0.866f,0.5f},{-1.0f,0.0f},{-0.866f,-0.5f},
            {-0.5f,-0.866f},{0.0f,-1.0f},{0.5f,-0.866f},{0.866f,-0.5f}
        };
        for (int d = 0; d < 12; ++d) {
            emit_text_glyph_pass(font, text, x + kDirs12[d][0] * r_out, y + kDirs12[d][1] * r_out,
                                 size, align, outer_stroke_color, flags, xform, cmds, cmd_count, max_cmds,
                                 tracking, line_height, max_width, font_slot);
        }
    }
    const bool use_sdf_stroke = (font.is_sdf && stroke_width > 0.05f && stroke_width <= size * 0.085f && (stroke_color >> 24) > 0u);
    if (!use_sdf_stroke && stroke_width > 0.0f && (stroke_color >> 24) > 0u) {
        static constexpr float kDirs[8][2] = {
            {1.0f, 0.0f}, {-1.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, -1.0f},
            {0.7071f, 0.7071f}, {-0.7071f, 0.7071f}, {0.7071f, -0.7071f}, {-0.7071f, -0.7071f}
        };
        for (int d = 0; d < 8; ++d) {
            emit_text_glyph_pass(font, text, x + kDirs[d][0] * stroke_width,
                                 y + kDirs[d][1] * stroke_width, size, align,
                                 stroke_color, flags, xform, cmds, cmd_count, max_cmds,
                                 tracking, line_height, max_width, font_slot);
        }
    }
    const uint32_t main_start = cmd_count;
    emit_text_glyph_pass(font, text, x, y, size, align, color, flags, xform,
                         cmds, cmd_count, max_cmds, tracking, line_height, max_width, font_slot);
    uint32_t grad_aux_id = 0u;
    if (has_fill_end && auxs && aux_count && (*aux_count) < max_aux) {
        AuxVec4& av = auxs[(*aux_count)++];
        av.x = float((fill_end_color >>  0) & 0xFF) / 255.0f;
        av.y = float((fill_end_color >>  8) & 0xFF) / 255.0f;
        av.z = float((fill_end_color >> 16) & 0xFF) / 255.0f;
        av.w = float((fill_end_color >> 24) & 0xFF) / 255.0f;
        grad_aux_id = *aux_count; // 1-based index
    }
    for (uint32_t k = main_start; k < cmd_count; ++k) {
        if (cmds[k].type == static_cast<uint32_t>(PrimType::Glyph)) {
            if (use_sdf_stroke) {
                cmds[k].flags       |= PRIM_HAS_STROKE;
                cmds[k].stroke_color = stroke_color;
                cmds[k].feather      = stroke_width / std::max(size, 1.0f);
            }
            if (grad_aux_id > 0u) {
                cmds[k].flags   |= PRIM_GRADIENT_V;
                cmds[k].asset_id = grad_aux_id;
            }
        }
    }
}

static void emit_text_glyph_pass(const FontAtlas& font,
                                 std::string_view text,
                                 float x, float y, float size,
                                 float align, uint32_t color, uint32_t flags,
                                 const float xform[6],
                                 DrawCmd* cmds, uint32_t& cmd_count, uint32_t max_cmds,
                                 float tracking,
                                 float line_height,
                                 float max_width,
                                 uint8_t font_slot) noexcept {
    const float lh = (line_height > 0.0f) ? line_height : 1.25f;
    if ((flags & PRIM_VALIGN_MIDDLE) != 0u && (flags & PRIM_TEXT_VERTICAL) == 0u) {
        int line_cnt = 1;
        for (char ch : text) if (ch == '\n') ++line_cnt;
        float total_h = size * (font.box_height(font_slot) + float(line_cnt - 1) * lh);
        y -= total_h * 0.5f;
    }
    if ((flags & PRIM_TEXT_VERTICAL) != 0u) {
        const float col_step = size * 1.35f;
        uint32_t col_idx = 0;
        size_t pos = 0;
        while (pos <= text.size()) {
            size_t nl = text.find('\n', pos);
            std::string_view col_str = (nl == std::string_view::npos)
                                           ? text.substr(pos)
                                           : text.substr(pos, nl - pos);
            size_t cp_cnt = 0;
            for (size_t k = 0; k < col_str.size(); ) { next_utf8_cp(col_str, k); ++cp_cnt; }
            const float col_h = float(cp_cnt) * (size * lh + tracking);
            const float sy = y - col_h * align;
            emit_vertical_col(font, col_str, x - float(col_idx) * col_step, sy,
                              size, lh, tracking, color, flags, xform, cmds, cmd_count, max_cmds, font_slot);
            ++col_idx;
            if (nl == std::string_view::npos) break;
            pos = nl + 1;
        }
        return;
    }
    uint32_t line_idx = 0;
    size_t pos = 0;

    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        std::string_view para = (nl == std::string_view::npos)
                                    ? text.substr(pos)
                                    : text.substr(pos, nl - pos);
        if (max_width <= 0.0f) {
            emit_text_line(font, para, x, y + font.ascent_of(font_slot) * size + float(line_idx) * size * lh,
                           size, align, tracking, color, flags, xform, cmds, cmd_count, max_cmds, font_slot);
            ++line_idx;
        } else {
            size_t p = 0;
            while (p < para.size()) {
                while (p < para.size() && para[p] == ' ') ++p;
                if (p >= para.size()) break;
                size_t line_start = p;
                size_t line_end   = p;
                while (p < para.size()) {
                    size_t ws = p;
                    while (ws < para.size() && para[ws] == ' ') ++ws;
                    size_t we = ws;
                    while (we < para.size() && para[we] != ' ') ++we;
                    if (we == ws) { p = we; break; }
                    std::string_view cand = para.substr(line_start, we - line_start);
                    if (line_end > line_start && measure_span(font, cand, size, tracking, font_slot) > max_width) {
                        break;
                    }
                    line_end = we;
                    p = we;
                }
                emit_text_line(font, para.substr(line_start, line_end - line_start),
                               x, y + font.ascent_of(font_slot) * size + float(line_idx) * size * lh,
                               size, align, tracking, color, flags, xform, cmds, cmd_count, max_cmds, font_slot);
                ++line_idx;
            }
            if (para.empty()) ++line_idx;
        }
        if (nl == std::string_view::npos) break;
        pos = nl + 1;
    }
}

bool VirtualMachine::eval(const CompiledProgram& prog,
                          const FontAtlas& font,
                          float time_sec,
                          FrameArena& arena,
                          FramePacket& out_packet,
                          std::string& out_error,
                          CpuLayerCache* cpu_cache) {
    arena.reset();
    std::memset(&out_packet, 0, sizeof(FramePacket));

    out_packet.width       = prog.width;
    out_packet.height      = prog.height;
    out_packet.time_sec    = std::max(0.0f, time_sec);
    out_packet.frame_index = static_cast<uint32_t>(std::floor(out_packet.time_sec * prog.fps));
    out_packet.audio_level = (out_packet.frame_index < prog.audio.level_env.size())
                                 ? prog.audio.level_env[out_packet.frame_index] : 0.0f;
    out_packet.audio_bass  = (out_packet.frame_index < prog.audio.bass_env.size())
                                 ? prog.audio.bass_env[out_packet.frame_index] : 0.0f;
    out_packet.audio_mid   = (out_packet.frame_index < prog.audio.mid_env.size())
                                 ? prog.audio.mid_env[out_packet.frame_index] : 0.0f;
    out_packet.audio_high  = (out_packet.frame_index < prog.audio.high_env.size())
                                 ? prog.audio.high_env[out_packet.frame_index] : 0.0f;
    out_packet.audio_beat  = (out_packet.frame_index < prog.audio.beat_env.size())
                                 ? prog.audio.beat_env[out_packet.frame_index] : 0.0f;
    out_packet.camera.zoom = 1.0f;
    Mat2D id = Mat2D::identity();
    std::memcpy(out_packet.camera.xform, id.m, sizeof(id.m));

    out_packet.font_atlas_pixels  = font.pixels.empty() ? nullptr : font.pixels.data();
    out_packet.font_atlas_w       = font.width;
    out_packet.font_atlas_h       = font.height;
    out_packet.font_atlas_is_sdf  = font.is_sdf ? 1u : 0u;
    out_packet.font_atlas_version = font.version;
    if (!prog.custom_shaders.empty()) {
        const char** sptrs = arena.alloc<const char*>(prog.custom_shaders.size());
        if (sptrs) {
            for (size_t si = 0; si < prog.custom_shaders.size(); ++si) {
                sptrs[si] = prog.custom_shaders[si].c_str();
            }
            out_packet.custom_shaders      = sptrs;
            out_packet.custom_shader_count = static_cast<uint32_t>(prog.custom_shaders.size());
        }
        const float** live  = arena.alloc<const float*>(prog.custom_shaders.size());
        uint32_t*     count = arena.alloc<uint32_t>(prog.custom_shaders.size());
        if (live && count) {
            for (size_t si = 0; si < prog.custom_shaders.size(); ++si) {
                const SceneExtras* scene = si < prog.shader_scenes.size() ? prog.shader_scenes[si].get() : nullptr;
                live[si]  = scene ? scene->live.data() : nullptr;
                count[si] = scene ? uint32_t(scene->live.size()) : 0u;
            }
            out_packet.shader_live       = live;
            out_packet.shader_live_count = count;
        }
    }

    constexpr uint32_t MAX_LAYERS = 128;
    constexpr uint32_t MAX_POST   = 64;
    uint32_t MAX_AUX = 8192;
    for (const auto& scene : prog.shader_scenes)
        if (scene && scene->moves()) MAX_AUX = std::min(MAX_AUX + SceneExtras::kMaxMoving, 60000u);     // gradients count with 16 bits

    LayerSlice* layers = arena.alloc<LayerSlice>(MAX_LAYERS);
    PostPass*   posts  = arena.alloc<PostPass>(MAX_POST);
    if (!layers || !posts) {
        out_error = "FrameArena capacity exceeded";
        return false;
    }

    const size_t avail   = arena.remaining();
    const size_t reserve = 32768;
    const size_t usable  = (avail > reserve) ? (avail - reserve) : 0;
    const uint32_t dyn_max_aux = std::min<uint32_t>(
        MAX_AUX, static_cast<uint32_t>((usable / 16u) / sizeof(AuxVec4)));
    const size_t rem_after_aux = usable - size_t(dyn_max_aux) * sizeof(AuxVec4);
    const uint32_t dyn_max_cmds = std::min<uint32_t>(
        MAX_CMDS, static_cast<uint32_t>((rem_after_aux * 5u) / (8u * (sizeof(DrawCmd) + sizeof(uint32_t) + sizeof(CmdPlace)))));
    const uint32_t dyn_max_segs = std::min<uint32_t>(
        MAX_SEGS, static_cast<uint32_t>((rem_after_aux * 3u) / (8u * sizeof(PathSeg))));

    AuxVec4*  auxs      = dyn_max_aux  ? arena.alloc<AuxVec4>(dyn_max_aux) : nullptr;
    DrawCmd*  cmds      = dyn_max_cmds ? arena.alloc<DrawCmd>(dyn_max_cmds) : nullptr;
    uint32_t* cmd_lines = dyn_max_cmds ? arena.alloc<uint32_t>(dyn_max_cmds) : nullptr;
    CmdPlace* cmd_places = dyn_max_cmds ? arena.alloc<CmdPlace>(dyn_max_cmds) : nullptr;
    PathSeg*  segs      = dyn_max_segs ? arena.alloc<PathSeg>(dyn_max_segs) : nullptr;

    if (!cmds || !cmd_lines || !cmd_places || !segs || !auxs) {
        out_error = "FrameArena capacity exceeded";
        return false;
    }
    std::memset(cmd_lines, 0, size_t(dyn_max_cmds) * sizeof(uint32_t));
    std::fill_n(cmd_places, dyn_max_cmds, CmdPlace{0.0f, 1.0f});

    out_packet.commands          = cmds;
    out_packet.command_lines     = cmd_lines;
    out_packet.command_places    = cmd_places;
    out_packet.path_segments     = segs;
    out_packet.aux_vec4          = auxs;
    out_packet.layers            = layers;
    out_packet.post_passes       = posts;
    out_packet.command_capacity  = dyn_max_cmds;
    out_packet.path_seg_capacity = dyn_max_segs;

    if (prog.shots.empty()) {
        return true;
    }

    size_t shot_idx = prog.shots.size() - 1;
    for (size_t i = 0; i < prog.shots.size(); ++i) {
        const auto& s = prog.shots[i];
        if (out_packet.time_sec >= s.start_sec &&
            out_packet.time_sec < (s.start_sec + s.duration_sec)) {
            shot_idx = i;
            break;
        }
    }

    uint32_t           cmd_count      = 0;
    uint32_t           seg_count      = 0;
    uint32_t           aux_count      = 0;
    uint32_t           layer_count    = 0;
    uint32_t           post_count     = 0;
    const std::string* active_cap_str = nullptr;

    const ShotDef& shot_a     = prog.shots[shot_idx];
    const float    shot_a_end = shot_a.start_sec + shot_a.duration_sec;

    if (!eval_shot_slice(prog, font, shot_a, static_cast<uint32_t>(shot_idx),
                         out_packet.time_sec, out_packet.frame_index,
                         arena, cpu_cache,
                         cmds, cmd_count, dyn_max_cmds,
                         segs, seg_count, dyn_max_segs,
                         auxs, aux_count, dyn_max_aux,
                         layers, layer_count, MAX_LAYERS,
                         posts, post_count, MAX_POST,
                         out_packet.shots[0], active_cap_str, out_error,
                         cmd_lines, cmd_places)) {
        return false;
    }

    out_packet.shot_count = 1;
    out_packet.camera     = out_packet.shots[0].camera;

    if (shot_idx + 1 < prog.shots.size() &&
        shot_a.transition.mode != TransitionMode::None &&
        shot_a.transition.duration_sec > 0.0f) {
        const float trans_dur   = shot_a.transition.duration_sec;
        const float trans_start = shot_a_end - trans_dur;
        if (out_packet.time_sec >= trans_start && out_packet.time_sec <= shot_a_end) {
            const ShotDef&     shot_b = prog.shots[shot_idx + 1];
            const std::string* cap_b  = nullptr;

            float shot_b_eval_time = shot_b.start_sec + (out_packet.time_sec - trans_start);
            if (!eval_shot_slice(prog, font, shot_b, static_cast<uint32_t>(shot_idx + 1),
                                 shot_b_eval_time, out_packet.frame_index,
                                 arena, cpu_cache,
                                 cmds, cmd_count, dyn_max_cmds,
                                 segs, seg_count, dyn_max_segs,
                                 auxs, aux_count, dyn_max_aux,
                                 layers, layer_count, MAX_LAYERS,
                                 posts, post_count, MAX_POST,
                                 out_packet.shots[1], cap_b, out_error,
                                 cmd_lines, cmd_places)) {
                return false;
            }

            float raw_p   = std::clamp((out_packet.time_sec - trans_start) / trans_dur, 0.0f, 1.0f);
            float eased_p = eval_ease(prog, shot_a.transition.ease, raw_p);

            out_packet.shot_count           = 2;
            out_packet.transition.type      = static_cast<TransitionType>(shot_a.transition.mode);
            out_packet.transition.progress  = eased_p;
            out_packet.transition.angle_rad = shot_a.transition.angle_deg * (PI / 180.0f);
            out_packet.transition.feather   = std::max(0.001f, shot_a.transition.feather);
            out_packet.transition.color     = shot_a.transition.color;
            if (eased_p >= 0.5f && cap_b) {
                active_cap_str = cap_b;
            }
        }
    }

    if (active_cap_str && !active_cap_str->empty() && cmd_count + 2 < dyn_max_cmds) {
        out_packet.active_caption    = active_cap_str->c_str();
        out_packet.has_caption_layer = true;

        LayerSlice& capL = out_packet.caption_layer;
        std::memset(&capL, 0, sizeof(LayerSlice));
        capL.name_hash  = fnv1a_hash("__caption_overlay");
        capL.blend      = BlendMode::Normal;
        capL.opacity    = 1.0f;
        capL.dissolve   = 1.0f;
        capL.cmd_offset = cmd_count;

        const float text_size  = std::max(20.0f, float(prog.height) * 0.032f) / std::max(0.1f, font.box_height());
        const float measured_w = font.measure_text(*active_cap_str, text_size);
        const float box_w      = std::min(float(prog.width) * 0.86f, measured_w + 48.0f);
        const float text_h     = text_size * font.box_height();
        const float box_h      = text_h + 26.0f;
        const float box_x      = (float(prog.width) - box_w) * 0.5f;
        const float box_y      = float(prog.height) - box_h - std::max(28.0f, float(prog.height) * 0.045f);

        DrawCmd& bg = cmds[cmd_count++];
        std::memset(&bg, 0, sizeof(DrawCmd));
        bg.type       = static_cast<uint32_t>(PrimType::RoundedRect);
        bg.flags      = PRIM_HAS_FILL | PRIM_SCREEN_SPACE;
        bg.fill_color = pack_rgba(14, 16, 20, 210);
        std::memcpy(bg.xform, id.m, sizeof(bg.xform));
        bg.geom[0]    = box_x;
        bg.geom[1]    = box_y;
        bg.geom[2]    = box_w;
        bg.geom[3]    = box_h;
        bg.params[0]  = 10.0f;
        bg.params[3]  = 10.0f;

        emit_text_glyph_cmds(font, *active_cap_str,
                             float(prog.width) * 0.5f,
                             box_y + (box_h - text_h) * 0.5f,
                             text_size, 0.5f,
                             pack_rgba(246, 243, 236, 255),
                             PRIM_SCREEN_SPACE,
                             id.m, cmds, cmd_count, dyn_max_cmds);

        capL.cmd_count = cmd_count - capL.cmd_offset;
    }

    out_packet.command_count      = cmd_count;
    out_packet.command_line_count = cmd_count;
    out_packet.path_seg_count     = seg_count;
    out_packet.aux_count          = aux_count;
    out_packet.layer_count        = layer_count;
    out_packet.post_count         = post_count;
    return true;
}

} // namespace masl

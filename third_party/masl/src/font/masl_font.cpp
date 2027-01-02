#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

#include "masl_font.hpp"
#include <atomic>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace masl {

namespace {
/// Every atlas that is made gets a number of its own: one renderer may show the frames of several engines.
uint64_t next_atlas_version() {
    static std::atomic<uint64_t> last{1};
    return ++last;
}
} // namespace

namespace {

constexpr uint8_t kFallbackFont8x8[95][8] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, {0x18,0x3C,0x3C,0x18,0x18,0x00,0x18,0x00},
    {0x6C,0x6C,0x24,0x00,0x00,0x00,0x00,0x00}, {0x6C,0xFE,0x6C,0x6C,0xFE,0x6C,0x00,0x00},
    {0x18,0x7E,0xC0,0x7C,0x06,0xFC,0x18,0x00}, {0xC6,0xCC,0x18,0x30,0x66,0xC6,0x00,0x00},
    {0x38,0x6C,0x38,0x76,0xDC,0xCC,0x76,0x00}, {0x18,0x18,0x30,0x00,0x00,0x00,0x00,0x00},
    {0x0C,0x18,0x30,0x30,0x30,0x18,0x0C,0x00}, {0x30,0x18,0x0C,0x0C,0x0C,0x18,0x30,0x00},
    {0x00,0x66,0x3C,0xFF,0x3C,0x66,0x00,0x00}, {0x00,0x18,0x18,0x7E,0x18,0x18,0x00,0x00},
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x30}, {0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00},
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00}, {0x06,0x0C,0x18,0x30,0x60,0xC0,0x00,0x00},
    {0x7C,0xC6,0xCE,0xD6,0xE6,0xC6,0x7C,0x00}, {0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0x00},
    {0x7C,0xC6,0x06,0x1C,0x70,0xC6,0xFE,0x00}, {0x7C,0xC6,0x06,0x3C,0x06,0xC6,0x7C,0x00},
    {0x1C,0x3C,0x6C,0xCC,0xFE,0x0C,0x1E,0x00}, {0xFE,0xC0,0xFC,0x06,0x06,0xC6,0x7C,0x00},
    {0x38,0x60,0xC0,0xFC,0xC6,0xC6,0x7C,0x00}, {0xFE,0xC6,0x0C,0x18,0x30,0x30,0x30,0x00},
    {0x7C,0xC6,0xC6,0x7C,0xC6,0xC6,0x7C,0x00}, {0x7C,0xC6,0xC6,0x7E,0x06,0x0C,0x78,0x00},
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x00}, {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x30},
    {0x0C,0x18,0x30,0x60,0x30,0x18,0x0C,0x00}, {0x00,0x00,0x7E,0x00,0x7E,0x00,0x00,0x00},
    {0x30,0x18,0x0C,0x06,0x0C,0x18,0x30,0x00}, {0x7C,0xC6,0x0C,0x18,0x18,0x00,0x18,0x00},
    {0x7C,0xC6,0xDE,0xDE,0xDE,0xC0,0x78,0x00}, {0x38,0x6C,0xC6,0xC6,0xFE,0xC6,0xC6,0x00},
    {0xFC,0x66,0x66,0x7C,0x66,0x66,0xFC,0x00}, {0x3C,0x66,0xC0,0xC0,0xC0,0x66,0x3C,0x00},
    {0xF8,0x6C,0x66,0x66,0x66,0x6C,0xF8,0x00}, {0xFE,0x62,0x68,0x78,0x68,0x62,0xFE,0x00},
    {0xFE,0x62,0x68,0x78,0x68,0x60,0xF0,0x00}, {0x3C,0x66,0xC0,0xC0,0xCE,0x66,0x3E,0x00},
    {0xC6,0xC6,0xC6,0xFE,0xC6,0xC6,0xC6,0x00}, {0x3C,0x18,0x18,0x18,0x18,0x18,0x3C,0x00},
    {0x1E,0x0C,0x0C,0x0C,0xCC,0xCC,0x78,0x00}, {0xE6,0x66,0x6C,0x78,0x6C,0x66,0xE6,0x00},
    {0xF0,0x60,0x60,0x60,0x62,0x66,0xFE,0x00}, {0xC6,0xEE,0xFE,0xFE,0xD6,0xC6,0xC6,0x00},
    {0xC6,0xE6,0xF6,0xDE,0xCE,0xC6,0xC6,0x00}, {0x7C,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00},
    {0xFC,0x66,0x66,0x7C,0x60,0x60,0xF0,0x00}, {0x7C,0xC6,0xC6,0xC6,0xD6,0xDE,0x7C,0x06},
    {0xFC,0x66,0x66,0x7C,0x6C,0x66,0xE6,0x00}, {0x7C,0xC6,0xE0,0x78,0x0E,0xC6,0x7C,0x00},
    {0x7E,0x5A,0x18,0x18,0x18,0x18,0x3C,0x00}, {0xC6,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00},
    {0xC6,0xC6,0xC6,0xC6,0xC6,0x6C,0x38,0x00}, {0xC6,0xC6,0xC6,0xD6,0xFE,0xEE,0xC6,0x00},
    {0xC6,0x6C,0x38,0x38,0x38,0x6C,0xC6,0x00}, {0x66,0x66,0x66,0x3C,0x18,0x18,0x3C,0x00},
    {0xFE,0xC6,0x8C,0x18,0x32,0x66,0xFE,0x00}, {0x3C,0x30,0x30,0x30,0x30,0x30,0x3C,0x00},
    {0xC0,0x60,0x30,0x18,0x0C,0x06,0x00,0x00}, {0x3C,0x0C,0x0C,0x0C,0x0C,0x0C,0x3C,0x00},
    {0x10,0x38,0x6C,0xC6,0x00,0x00,0x00,0x00}, {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF},
    {0x30,0x18,0x0C,0x00,0x00,0x00,0x00,0x00}, {0x00,0x00,0x78,0x0C,0x7C,0xCC,0x76,0x00},
    {0xE0,0x60,0x7C,0x66,0x66,0x66,0xDC,0x00}, {0x00,0x00,0x7C,0xC6,0xC0,0xC6,0x7C,0x00},
    {0x1C,0x0C,0x7C,0xCC,0xCC,0xCC,0x76,0x00}, {0x00,0x00,0x7C,0xC6,0xFE,0xC0,0x7C,0x00},
    {0x38,0x6C,0x60,0xF0,0x60,0x60,0xF0,0x00}, {0x00,0x00,0x76,0xCC,0xCC,0x7C,0x0C,0xF8},
    {0xE0,0x60,0x6C,0x76,0x66,0x66,0xE6,0x00}, {0x18,0x00,0x38,0x18,0x18,0x18,0x3C,0x00},
    {0x06,0x00,0x0E,0x06,0x06,0x66,0x66,0x3C}, {0xE0,0x60,0x66,0x6C,0x78,0x6C,0xE6,0x00},
    {0x38,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}, {0x00,0x00,0xEC,0xFE,0xD6,0xC6,0xC6,0x00},
    {0x00,0x00,0xDC,0x66,0x66,0x66,0x66,0x00}, {0x00,0x00,0x7C,0xC6,0xC6,0xC6,0x7C,0x00},
    {0x00,0x00,0xDC,0x66,0x66,0x7C,0x60,0xF0}, {0x00,0x00,0x76,0xCC,0xCC,0x7C,0x0C,0x1E},
    {0x00,0x00,0xDC,0x76,0x60,0x60,0xF0,0x00}, {0x00,0x00,0x7C,0xC0,0x7C,0x06,0xFC,0x00},
    {0x30,0x30,0x7C,0x30,0x30,0x34,0x18,0x00}, {0x00,0x00,0xCC,0xCC,0xCC,0xCC,0x76,0x00},
    {0x00,0x00,0xC6,0xC6,0xC6,0x6C,0x38,0x00}, {0x00,0x00,0xC6,0xC6,0xD6,0xFE,0x6C,0x00},
    {0x00,0x00,0xC6,0x6C,0x38,0x6C,0xC6,0x00}, {0x00,0x00,0xC6,0xC6,0xC6,0x7E,0x06,0xFC},
    {0x00,0x00,0xFE,0x8C,0x18,0x32,0xFE,0x00}, {0x0E,0x18,0x18,0x70,0x18,0x18,0x0E,0x00},
    {0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x00}, {0x70,0x18,0x18,0x0E,0x18,0x18,0x70,0x00},
    {0x76,0xDC,0x00,0x00,0x00,0x00,0x00,0x00}
};

constexpr uint32_t kExtraPunctuation[] = {
    0x2013u, 0x2014u, 0x2018u, 0x2019u, 0x201Cu, 0x201Du,
    0x2022u, 0x2026u, 0x20ACu, 0x2190u, 0x2192u
};

std::string get_env_str(const char* name) {
#if defined(_MSC_VER)
    char* buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) == 0 && buf != nullptr) {
        std::string res(buf);
        std::free(buf);
        return res;
    }
    return {};
#else
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string{};
#endif
}

std::string to_lower_ascii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

bool read_binary_file(const fs::path& path, std::vector<uint8_t>& out_bytes) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const auto sz = f.tellg();
    if (sz <= 0) return false;
    out_bytes.resize(static_cast<size_t>(sz));
    f.seekg(0, std::ios::beg);
    return f.read(reinterpret_cast<char*>(out_bytes.data()), sz).good();
}

std::vector<fs::path> collect_font_candidates(bool prefer_cjk) {
    std::vector<fs::path> candidates;

    std::string override_font = get_env_str("MASL_FONT_PATH");
    if (!override_font.empty()) {
        candidates.emplace_back(override_font);
    }

#if defined(_WIN32)
    std::string windir = get_env_str("WINDIR");
    if (windir.empty()) windir = "C:/Windows";
    fs::path win_fonts = fs::path(windir) / "Fonts";
    if (prefer_cjk) {
        candidates.push_back(win_fonts / "YuGothB.ttc");
        candidates.push_back(win_fonts / "YuGothM.ttc");
        candidates.push_back(win_fonts / "meiryo.ttc");
        candidates.push_back(win_fonts / "msgothic.ttc");
    }
    candidates.push_back(win_fonts / "segoeui.ttf");
    candidates.push_back(win_fonts / "arial.ttf");
    candidates.push_back(win_fonts / "calibri.ttf");
#elif defined(__APPLE__)
    if (prefer_cjk) {
        candidates.emplace_back("/System/Library/Fonts/Hiragino Sans GB.ttc");
        candidates.emplace_back("/System/Library/Fonts/ヒラギノ角ゴシック W6.ttc");
        candidates.emplace_back("/System/Library/Fonts/ヒラギノ角ゴシック W3.ttc");
        candidates.emplace_back("/System/Library/Fonts/Supplemental/Osaka.ttf");
    }
    candidates.emplace_back("/System/Library/Fonts/Supplemental/Arial.ttf");
    candidates.emplace_back("/Library/Fonts/Arial.ttf");
    candidates.emplace_back("/System/Library/Fonts/SFNS.ttf");
    candidates.emplace_back("/System/Library/Fonts/Helvetica.ttc");
#else
    if (prefer_cjk) {
        candidates.emplace_back("/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc");
        candidates.emplace_back("/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc");
        candidates.emplace_back("/usr/share/fonts/noto-cjk/NotoSansCJK-Bold.ttc");
        candidates.emplace_back("/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc");
        candidates.emplace_back("/usr/share/fonts/opentype/noto/NotoSerifCJK-Bold.ttc");
        candidates.emplace_back("/usr/share/fonts/opentype/noto/NotoSerifCJK-Regular.ttc");
        candidates.emplace_back("/usr/share/fonts/truetype/noto/NotoSansJP-Bold.ttf");
        candidates.emplace_back("/usr/share/fonts/truetype/noto/NotoSansJP-Regular.ttf");
        candidates.emplace_back("/usr/share/fonts/truetype/takao-gothic/TakaoPGothic.ttf");
        candidates.emplace_back("/usr/share/fonts/truetype/vlgothic/VL-Gothic-Regular.ttf");
        candidates.emplace_back("/usr/share/fonts/opentype/ipafont-gothic/ipag.ttf");
        candidates.emplace_back("/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf");
    }
    candidates.emplace_back("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf");
    candidates.emplace_back("/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf");
    candidates.emplace_back("/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf");
    candidates.emplace_back("/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf");
    candidates.emplace_back("/usr/share/fonts/TTF/DejaVuSans.ttf");
    candidates.emplace_back("/usr/share/fonts/noto/NotoSans-Regular.ttf");
#endif

    return candidates;
}

struct EdtScratch {
    std::vector<uint8_t> hi_bmp;
    std::vector<float>   grid;
    std::vector<float>   tmp;
    std::vector<float>   d2_out;
    std::vector<float>   d2_in;
    std::vector<float>   col_in;
    std::vector<float>   col_out;
    std::vector<int>     v;
    std::vector<float>   z;
    std::vector<uint8_t> sdf_out;
};

void edt_1d(const float* f, float* d, int n, int* v, float* z) {
    constexpr float INF = 1e12f;
    int k = -1;
    for (int q = 0; q < n; ++q) {
        if (f[q] >= INF * 0.5f) continue;
        if (k < 0) {
            k = 0;
            v[0] = q;
            z[0] = -1e20f;
            z[1] =  1e20f;
            continue;
        }
        float s = 0.0f;
        for (;;) {
            int vk = v[k];
            double num = (double(f[q]) + double(q) * double(q)) -
                         (double(f[vk]) + double(vk) * double(vk));
            s = static_cast<float>(num / double(2 * (q - vk)));
            if (s > z[k]) break;
            --k;
            if (k < 0) break;
        }
        ++k;
        v[k] = q;
        z[k] = (k == 0) ? -1e20f : s;
        z[k + 1] = 1e20f;
    }
    if (k < 0) {
        for (int q = 0; q < n; ++q) d[q] = INF;
        return;
    }
    int idx = 0;
    for (int q = 0; q < n; ++q) {
        while (z[idx + 1] < float(q)) ++idx;
        float diff = float(q - v[idx]);
        d[q] = diff * diff + f[v[idx]];
    }
}

void edt_2d(const float* src, float* dst, int w, int h, EdtScratch& sc) {
    const int max_dim = std::max(w, h);
    sc.tmp.resize(size_t(w) * size_t(h));
    sc.col_in.resize(size_t(h));
    sc.col_out.resize(size_t(h));
    sc.v.resize(size_t(max_dim));
    sc.z.resize(size_t(max_dim + 2));

    for (int x = 0; x < w; ++x) {
        for (int y = 0; y < h; ++y) {
            sc.col_in[size_t(y)] = src[size_t(y) * size_t(w) + size_t(x)];
        }
        edt_1d(sc.col_in.data(), sc.col_out.data(), h, sc.v.data(), sc.z.data());
        for (int y = 0; y < h; ++y) {
            sc.tmp[size_t(y) * size_t(w) + size_t(x)] = sc.col_out[size_t(y)];
        }
    }

    for (int y = 0; y < h; ++y) {
        edt_1d(sc.tmp.data() + size_t(y) * size_t(w),
               dst + size_t(y) * size_t(w),
               w, sc.v.data(), sc.z.data());
    }
}

// High-quality 4x supersampled EDT SDF for CFF/OpenType cubic fonts (stbtt_GetCodepointSDF ignores STBTT_vcubic).
bool bake_glyph_sdf_edt(const stbtt_fontinfo& font,
                        float bake_scale,
                        int cp,
                        int sdf_pad,
                        EdtScratch& sc,
                        int& out_w, int& out_h,
                        int& out_xoff, int& out_yoff) {
    int ix0 = 0, iy0 = 0, ix1 = 0, iy1 = 0;
    stbtt_GetCodepointBitmapBox(&font, cp, bake_scale, bake_scale, &ix0, &iy0, &ix1, &iy1);
    const int bw = ix1 - ix0;
    const int bh = iy1 - iy0;
    if (bw <= 0 || bh <= 0) {
        out_w = out_h = out_xoff = out_yoff = 0;
        return false;
    }

    constexpr int   OS  = 4;
    constexpr float INF = 1e12f;

    const int gw = bw + 2 * sdf_pad;
    const int gh = bh + 2 * sdf_pad;
    const int hi_w = gw * OS;
    const int hi_h = gh * OS;
    const size_t hi_n = size_t(hi_w) * size_t(hi_h);

    const float hi_scale = bake_scale * float(OS);
    int hix0 = 0, hiy0 = 0, hix1 = 0, hiy1 = 0;
    stbtt_GetCodepointBitmapBox(&font, cp, hi_scale, hi_scale, &hix0, &hiy0, &hix1, &hiy1);
    const int hbw = std::min(hix1 - hix0, hi_w);
    const int hbh = std::min(hiy1 - hiy0, hi_h);
    if (hbw <= 0 || hbh <= 0) {
        out_w = out_h = out_xoff = out_yoff = 0;
        return false;
    }

    const int dst_x = std::clamp(hix0 - (ix0 - sdf_pad) * OS, 0, hi_w - hbw);
    const int dst_y = std::clamp(hiy0 - (iy0 - sdf_pad) * OS, 0, hi_h - hbh);

    sc.hi_bmp.assign(hi_n, 0);
    stbtt_MakeCodepointBitmap(&font,
                              sc.hi_bmp.data() + size_t(dst_y) * size_t(hi_w) + size_t(dst_x),
                              hbw, hbh, hi_w,
                              hi_scale, hi_scale, cp);

    sc.grid.resize(hi_n);
    sc.d2_out.resize(hi_n);
    sc.d2_in.resize(hi_n);

    for (size_t i = 0; i < hi_n; ++i) {
        sc.grid[i] = (sc.hi_bmp[i] >= 128u) ? 0.0f : INF;
    }
    edt_2d(sc.grid.data(), sc.d2_out.data(), hi_w, hi_h, sc);

    for (size_t i = 0; i < hi_n; ++i) {
        sc.grid[i] = (sc.hi_bmp[i] >= 128u) ? INF : 0.0f;
    }
    edt_2d(sc.grid.data(), sc.d2_in.data(), hi_w, hi_h, sc);

    sc.sdf_out.resize(size_t(gw) * size_t(gh));
    const float dist_scale = 128.0f / float(sdf_pad);
    const float inv_os3    = 1.0f / float(OS * OS * OS);

    for (int oy = 0; oy < gh; ++oy) {
        for (int ox = 0; ox < gw; ++ox) {
            float sum_sd = 0.0f;
            for (int sy = 0; sy < OS; ++sy) {
                const size_t row_base = size_t(oy * OS + sy) * size_t(hi_w) + size_t(ox * OS);
                for (int sx = 0; sx < OS; ++sx) {
                    const size_t idx = row_base + size_t(sx);
                    if (sc.hi_bmp[idx] >= 128u) {
                        sum_sd += std::sqrt(sc.d2_in[idx]) - 0.5f;
                    } else {
                        sum_sd -= std::sqrt(sc.d2_out[idx]) - 0.5f;
                    }
                }
            }
            const float sd_px = sum_sd * inv_os3;
            const float val   = 128.0f + sd_px * dist_scale;
            sc.sdf_out[size_t(oy) * size_t(gw) + size_t(ox)] =
                static_cast<uint8_t>(std::clamp(std::lround(val), 0L, 255L));
        }
    }

    out_w    = gw;
    out_h    = gh;
    out_xoff = ix0 - sdf_pad;
    out_yoff = iy0 - sdf_pad;
    return true;
}

bool try_bake_ttf(const fs::path& font_path,
                  const std::vector<uint32_t>& extra_cps,
                  uint32_t probe_cp,
                  FontAtlas& out_atlas) {
    std::error_code ec;
    if (!fs::is_regular_file(font_path, ec)) return false;

    std::vector<uint8_t> ttf_data;
    if (!read_binary_file(font_path, ttf_data)) return false;

    int font_offset = stbtt_GetFontOffsetForIndex(ttf_data.data(), 0);
    if (font_offset < 0) return false;

    stbtt_fontinfo font{};
    if (!stbtt_InitFont(&font, ttf_data.data(), font_offset)) {
        return false;
    }

    if (stbtt_FindGlyphIndex(&font, 'A') == 0 || stbtt_FindGlyphIndex(&font, '0') == 0) {
        return false;
    }
    if (probe_cp != 0 && stbtt_FindGlyphIndex(&font, int(probe_cp)) == 0) {
        return false;
    }

    int asc = 0, desc = 0, lgap = 0;
    stbtt_GetFontVMetrics(&font, &asc, &desc, &lgap);
    // `size` is the em size, as in CSS, Pillow and design tools
    const float unit_scale = stbtt_ScaleForMappingEmToPixels(&font, 1.0f);
    if (unit_scale <= 0.0f) return false;

    const bool large_atlas = (extra_cps.size() > 40);
    const float    BAKE_PX = large_atlas ? 144.0f : 96.0f;
    const int      SDF_PAD = large_atlas ? 12 : 8;
    const uint32_t ATLAS_W = large_atlas ? 4096u : 2048u;
    const uint32_t ATLAS_H = large_atlas ? 4096u : 2048u;
    constexpr uint32_t GUTTER = 4;

    // Bake to a fixed ascender-to-descender height so atlas capacity does not depend on the
    // font's vertical metrics; quad metrics are then normalized by the em size this gives.
    const float bake_scale = stbtt_ScaleForPixelHeight(&font, BAKE_PX);
    const float bake_em_px = bake_scale / unit_scale;

    out_atlas.width    = ATLAS_W;
    out_atlas.height   = ATLAS_H;
    out_atlas.is_sdf   = true;
    out_atlas.ascent   = float(asc) * unit_scale;
    out_atlas.descent  = float(desc) * unit_scale;
    out_atlas.line_gap = float(lgap) * unit_scale;
    out_atlas.extra_glyphs.clear();
    out_atlas.pixels.assign(size_t(ATLAS_W) * size_t(ATLAS_H), 0);

    uint32_t pen_x = GUTTER;
    uint32_t pen_y = GUTTER;
    uint32_t row_h = 0;

    const bool is_cff_font = (font.cff.size != 0);
    EdtScratch edt_scratch;

    auto bake_glyph = [&](int cp, GlyphMetric& m) {
        int adv = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&font, cp, &adv, &lsb);
        m = GlyphMetric{};
        m.xadvance = float(adv) * unit_scale;

        int gw = 0, gh = 0, xoff = 0, yoff = 0;
        const unsigned char* bmp_src = nullptr;
        unsigned char* stb_bmp = nullptr;

        if (is_cff_font) {
            if (bake_glyph_sdf_edt(font, bake_scale, cp, SDF_PAD, edt_scratch, gw, gh, xoff, yoff)) {
                bmp_src = edt_scratch.sdf_out.data();
            }
        } else {
            stb_bmp = stbtt_GetCodepointSDF(
                &font, bake_scale, cp, SDF_PAD, 128, 128.0f / float(SDF_PAD),
                &gw, &gh, &xoff, &yoff);
            bmp_src = stb_bmp;
        }

        if (bmp_src && gw > 0 && gh > 0) {
            if (pen_x + uint32_t(gw) + GUTTER > ATLAS_W) {
                pen_x = GUTTER;
                pen_y += row_h + GUTTER;
                row_h = 0;
            }
            if (pen_y + uint32_t(gh) + GUTTER <= ATLAS_H) {
                for (int y = 0; y < gh; ++y) {
                    std::memcpy(&out_atlas.pixels[(pen_y + uint32_t(y)) * ATLAS_W + pen_x],
                                bmp_src + size_t(y) * size_t(gw),
                                size_t(gw));
                }
                m.u0      = float(pen_x) / float(ATLAS_W);
                m.v0      = float(pen_y) / float(ATLAS_H);
                m.u1      = float(pen_x + uint32_t(gw)) / float(ATLAS_W);
                m.v1      = float(pen_y + uint32_t(gh)) / float(ATLAS_H);
                m.xoff    = float(xoff) / bake_em_px;
                m.yoff    = float(yoff) / bake_em_px;
                m.w       = float(gw) / bake_em_px;
                m.h       = float(gh) / bake_em_px;
                m.visible = true;

                pen_x += uint32_t(gw) + GUTTER;
                row_h = std::max(row_h, uint32_t(gh));
            }
        }
        if (stb_bmp) {
            stbtt_FreeSDF(stb_bmp, nullptr);
        }
    };

    for (uint32_t i = 0; i < FontAtlas::CHAR_COUNT; ++i) {
        bake_glyph(int(FontAtlas::FIRST_CHAR + i), out_atlas.glyphs[i]);
    }

    std::vector<uint32_t> merged = extra_cps;
    for (uint32_t cp : kExtraPunctuation) merged.push_back(cp);
    if (extra_cps.empty()) {
        for (uint32_t cp = 160; cp <= 255; ++cp) merged.push_back(cp);
    }
    std::sort(merged.begin(), merged.end());
    merged.erase(std::unique(merged.begin(), merged.end()), merged.end());

    for (uint32_t cp : merged) {
        if (cp >= FontAtlas::FIRST_CHAR && cp < FontAtlas::FIRST_CHAR + FontAtlas::CHAR_COUNT) continue;
        if (stbtt_FindGlyphIndex(&font, int(cp)) == 0) continue;
        ExtraGlyph eg{};
        eg.cp = cp;
        bake_glyph(int(cp), eg.metric);
        out_atlas.extra_glyphs.push_back(eg);
    }

    // Drop the rows no glyph uses. Named fonts are stacked into one texture, and full-size
    // atlases for more than four of them would exceed the usual 16384 px texture limit.
    const uint32_t used_h = std::min(ATLAS_H, pen_y + row_h + GUTTER);
    if (used_h < ATLAS_H) {
        const float v_scale = float(ATLAS_H) / float(used_h);
        for (GlyphMetric& m : out_atlas.glyphs) { m.v0 *= v_scale; m.v1 *= v_scale; }
        for (ExtraGlyph& eg : out_atlas.extra_glyphs) { eg.metric.v0 *= v_scale; eg.metric.v1 *= v_scale; }
        out_atlas.height = used_h;
        out_atlas.pixels.resize(size_t(ATLAS_W) * size_t(used_h));
    }

    for (uint32_t a = 0; a < FontAtlas::CHAR_COUNT; ++a) {
        for (uint32_t b = 0; b < FontAtlas::CHAR_COUNT; ++b) {
            int k = stbtt_GetCodepointKernAdvance(
                &font,
                int(FontAtlas::FIRST_CHAR + a),
                int(FontAtlas::FIRST_CHAR + b));
            out_atlas.kerning[a * FontAtlas::CHAR_COUNT + b] = float(k) * unit_scale;
        }
    }

    return true;
}

bool try_scan_system_font_dirs(const std::vector<uint32_t>& extra_cps,
                               uint32_t probe_cp,
                               FontAtlas& out_atlas) {
    std::vector<fs::path> dirs;
#if defined(_WIN32)
    std::string windir = get_env_str("WINDIR");
    if (windir.empty()) windir = "C:/Windows";
    dirs.push_back(fs::path(windir) / "Fonts");
#elif defined(__APPLE__)
    dirs.emplace_back("/System/Library/Fonts");
    dirs.emplace_back("/Library/Fonts");
#else
    dirs.emplace_back("/usr/share/fonts");
    dirs.emplace_back("/usr/local/share/fonts");
    std::string home = get_env_str("HOME");
    if (!home.empty()) {
        dirs.push_back(fs::path(home) / ".local/share/fonts");
    }
#endif

    std::error_code ec;
    size_t scanned = 0;
    constexpr size_t MAX_SCAN = 3000;

    for (const fs::path& root : dirs) {
        if (!fs::exists(root, ec)) continue;
        fs::recursive_directory_iterator it(
            root, fs::directory_options::skip_permission_denied, ec);
        fs::recursive_directory_iterator end;
        for (; it != end && scanned < MAX_SCAN; it.increment(ec)) {
            if (ec) break;
            ++scanned;
            if (!it->is_regular_file(ec)) continue;
            std::string ext = to_lower_ascii(it->path().extension().string());
            if (ext == ".ttf" || ext == ".ttc" || ext == ".otf") {
                std::string fname = to_lower_ascii(it->path().filename().string());
                if (fname.find("emoji") != std::string::npos ||
                    fname.find("symbol") != std::string::npos) {
                    continue;
                }
                if (try_bake_ttf(it->path(), extra_cps, probe_cp, out_atlas)) {
                    return true;
                }
            }
        }
    }
    return false;
}

void build_fallback_font_atlas(FontAtlas& out_atlas) {
    constexpr uint32_t ATLAS_W = 128;
    constexpr uint32_t ATLAS_H = 48;

    out_atlas.width    = ATLAS_W;
    out_atlas.height   = ATLAS_H;
    out_atlas.is_sdf   = false;
    out_atlas.ascent   = 0.85f;
    out_atlas.descent  = -0.15f;
    out_atlas.line_gap = 0.0f;
    out_atlas.extra_glyphs.clear();
    out_atlas.pixels.assign(ATLAS_W * ATLAS_H, 0);
    std::fill(std::begin(out_atlas.kerning), std::end(out_atlas.kerning), 0.0f);

    for (uint32_t g = 0; g < FontAtlas::CHAR_COUNT; ++g) {
        uint32_t col = g % 16;
        uint32_t row = g / 16;
        uint32_t gx  = col * 8;
        uint32_t gy  = row * 8;
        for (uint32_t r = 0; r < 8; ++r) {
            uint8_t bits = kFallbackFont8x8[g][r];
            for (uint32_t c = 0; c < 8; ++c) {
                if (bits & (0x80u >> c)) {
                    out_atlas.pixels[(gy + r) * ATLAS_W + (gx + c)] = 255;
                }
            }
        }

        GlyphMetric& m = out_atlas.glyphs[g];
        m.u0       = float(col * 8) / float(ATLAS_W);
        m.v0       = float(row * 8) / float(ATLAS_H);
        m.u1       = float((col + 1) * 8) / float(ATLAS_W);
        m.v1       = float((row + 1) * 8) / float(ATLAS_H);
        m.xoff     = 0.0f;
        m.yoff     = -0.85f;
        m.w        = 0.72f;
        m.h        = 1.0f;
        m.xadvance = 0.78f;
        m.visible  = (g > 0);
    }
}

} // namespace

bool FontAtlas::has_glyph(uint32_t cp) const noexcept {
    if (cp < FIRST_CHAR) return true;
    if (cp < FIRST_CHAR + CHAR_COUNT) return true;
    auto it = std::lower_bound(
        extra_glyphs.begin(), extra_glyphs.end(), cp,
        [](const ExtraGlyph& g, uint32_t key) { return g.cp < key; });
    return (it != extra_glyphs.end() && it->cp == cp);
}

const GlyphMetric& FontAtlas::lookup_glyph(uint32_t cp) const noexcept {
    if (cp >= FIRST_CHAR && cp < FIRST_CHAR + CHAR_COUNT) {
        return glyphs[cp - FIRST_CHAR];
    }
    auto it = std::lower_bound(
        extra_glyphs.begin(), extra_glyphs.end(), cp,
        [](const ExtraGlyph& g, uint32_t key) { return g.cp < key; });
    if (it != extra_glyphs.end() && it->cp == cp) {
        return it->metric;
    }
    if (cp == 0x2013u || cp == 0x2014u) return glyphs['-' - FIRST_CHAR];
    if (cp == 0x2018u || cp == 0x2019u) return glyphs['\'' - FIRST_CHAR];
    if (cp == 0x201Cu || cp == 0x201Du) return glyphs['"' - FIRST_CHAR];
    return glyphs['?' - FIRST_CHAR];
}

float FontAtlas::get_kerning(uint32_t prev_cp, uint32_t cur_cp, float size) const noexcept {
    if (prev_cp < FIRST_CHAR || prev_cp >= FIRST_CHAR + CHAR_COUNT) return 0.0f;
    if (cur_cp < FIRST_CHAR || cur_cp >= FIRST_CHAR + CHAR_COUNT)   return 0.0f;
    const uint32_t a = prev_cp - FIRST_CHAR;
    const uint32_t b = cur_cp - FIRST_CHAR;
    return kerning[a * CHAR_COUNT + b] * size;
}

uint32_t map_vertical_punct(uint32_t cp) noexcept {
    switch (cp) {
        case 0x300Cu: return 0xFE41u; // 「 -> ﹁
        case 0x300Du: return 0xFE42u; // 」 -> ﹂
        case 0x300Eu: return 0xFE43u; // 『 -> ﹃
        case 0x300Fu: return 0xFE44u; // 』 -> ﹄
        case 0x2026u: return 0xFE19u; // … -> ︙
        case 0xFF08u: return 0xFE35u; // （ -> ︵
        case 0xFF09u: return 0xFE36u; // ） -> ︶
        case 0x3010u: return 0xFE3Bu; // 【 -> ︻
        case 0x3011u: return 0xFE3Cu; // 】 -> ︼
        default:      return cp;
    }
}

const GlyphMetric& FontAtlas::lookup_glyph_slot(uint32_t cp, uint8_t font_slot) const noexcept {
    if (font_slot > 0) {
        const uint32_t key = (uint32_t(font_slot) << 21) | (cp & 0x1FFFFFu);
        auto it = std::lower_bound(
            extra_glyphs.begin(), extra_glyphs.end(), key,
            [](const ExtraGlyph& g, uint32_t k) { return g.cp < k; });
        if (it != extra_glyphs.end() && it->cp == key) {
            return it->metric;
        }
    }
    return lookup_glyph(cp);
}

float FontAtlas::measure_text(std::string_view text, float size, uint8_t font_slot) const noexcept {
    if (text.empty() || size <= 0.0f) return 0.0f;
    float total = 0.0f;
    uint32_t prev_cp = 0;
    size_t i = 0;
    while (i < text.size()) {
        const uint32_t cp = next_utf8_cp(text, i);
        if (prev_cp != 0 && font_slot == 0) {
            total += get_kerning(prev_cp, cp, size);
        }
        total += lookup_glyph_slot(cp, font_slot).xadvance * size;
        prev_cp = cp;
    }
    return total;
}

void build_default_font_atlas(FontAtlas& out_atlas) {
    const uint64_t next_ver = next_atlas_version();
    for (const fs::path& candidate : collect_font_candidates(false)) {
        if (try_bake_ttf(candidate, {}, 0, out_atlas)) {
            out_atlas.version = next_ver;
            return;
        }
    }
    if (try_scan_system_font_dirs({}, 0, out_atlas)) {
        out_atlas.version = next_ver;
        return;
    }
    build_fallback_font_atlas(out_atlas);
    out_atlas.version = next_ver;
}

bool build_font_atlas_from_file(const std::string& path, FontAtlas& out_atlas) {
    return build_font_atlas_for_strings(path, {}, out_atlas);
}

bool build_font_atlas_for_strings(const std::string& explicit_font_path,
                                  const std::vector<std::string>& strings,
                                  FontAtlas& out_atlas) {
    std::vector<uint32_t> extra_cps;
    uint32_t cjk_probe = 0;
    for (const std::string& s : strings) {
        size_t i = 0;
        while (i < s.size()) {
            uint32_t cp = next_utf8_cp(s, i);
            if (cp >= 127u) {
                extra_cps.push_back(cp);
                uint32_t vcp = map_vertical_punct(cp);
                if (vcp != cp) extra_cps.push_back(vcp);
                if (cjk_probe == 0 && cp >= 0x2E80u) {
                    cjk_probe = cp;
                }
            }
        }
    }
    std::sort(extra_cps.begin(), extra_cps.end());
    extra_cps.erase(std::unique(extra_cps.begin(), extra_cps.end()), extra_cps.end());

    const uint64_t next_ver = next_atlas_version();

    if (!explicit_font_path.empty()) {
        if (try_bake_ttf(fs::path(explicit_font_path), extra_cps, 0, out_atlas)) {
            out_atlas.version = next_ver;
            return true;
        }
        return false;
    }

    if (cjk_probe != 0) {
        for (const fs::path& candidate : collect_font_candidates(true)) {
            if (try_bake_ttf(candidate, extra_cps, cjk_probe, out_atlas)) {
                out_atlas.version = next_ver;
                return true;
            }
        }
        if (try_scan_system_font_dirs(extra_cps, cjk_probe, out_atlas)) {
            out_atlas.version = next_ver;
            return true;
        }
        std::fprintf(stderr,
                     "[MASL Font] Warning: no CJK/Japanese system font found for U+%04X; "
                     "set MASL_FONT_PATH or add `font \"path/to/font.ttf\"`.\n",
                     cjk_probe);
    }

    for (const fs::path& candidate : collect_font_candidates(false)) {
        if (try_bake_ttf(candidate, extra_cps, 0, out_atlas)) {
            out_atlas.version = next_ver;
            return true;
        }
    }
    if (try_scan_system_font_dirs(extra_cps, 0, out_atlas)) {
        out_atlas.version = next_ver;
        return true;
    }
    build_fallback_font_atlas(out_atlas);
    out_atlas.version = next_ver;
    return true;
}

bool build_font_atlas_for_fonts(const std::vector<std::string>& font_paths,
                                const std::vector<std::string>& strings,
                                FontAtlas& out_atlas) {
    const std::string primary = font_paths.empty() ? std::string{} : font_paths[0];
    if (!build_font_atlas_for_strings(primary, strings, out_atlas)) {
        return false;
    }
    std::fill(std::begin(out_atlas.slot_loaded), std::end(out_atlas.slot_loaded), false);
    if (font_paths.size() <= 1) {
        return true;
    }

    // Bake additional named font slots [1..7] and stack them vertically into the single SDF atlas
    struct SubAtlas { uint8_t slot; FontAtlas atlas; };
    std::vector<SubAtlas> subs;
    uint32_t total_w = out_atlas.width;
    uint32_t total_h = out_atlas.height;

    for (size_t si = 1; si < font_paths.size() && si < 8; ++si) {
        if (font_paths[si].empty()) continue;
        FontAtlas tmp;
        if (!build_font_atlas_for_strings(font_paths[si], strings, tmp)) {
            return false;
        }
        if (tmp.width > total_w) total_w = tmp.width;
        total_h += tmp.height;
        subs.push_back({static_cast<uint8_t>(si), std::move(tmp)});
    }
    if (subs.empty()) return true;

    std::vector<uint8_t> combined(size_t(total_w) * size_t(total_h), 0);
    auto blit_sub = [&](const FontAtlas& src, uint32_t y_off) {
        for (uint32_t y = 0; y < src.height; ++y) {
            std::memcpy(&combined[size_t(y_off + y) * total_w],
                        &src.pixels[size_t(y) * src.width],
                        src.width);
        }
    };
    auto remap_m = [&](GlyphMetric& m, uint32_t src_w, uint32_t src_h, uint32_t y_off) {
        const float sx = float(src_w) / float(total_w);
        const float sy = float(src_h) / float(total_h);
        const float yo = float(y_off) / float(total_h);
        m.u0 *= sx; m.u1 *= sx;
        m.v0 = m.v0 * sy + yo;
        m.v1 = m.v1 * sy + yo;
    };

    const uint32_t orig_w = out_atlas.width;
    const uint32_t orig_h = out_atlas.height;
    blit_sub(out_atlas, 0);
    for (uint32_t g = 0; g < FontAtlas::CHAR_COUNT; ++g) {
        remap_m(out_atlas.glyphs[g], orig_w, orig_h, 0);
    }
    for (ExtraGlyph& eg : out_atlas.extra_glyphs) {
        remap_m(eg.metric, orig_w, orig_h, 0);
    }

    uint32_t cur_y = orig_h;
    for (auto& sub : subs) {
        blit_sub(sub.atlas, cur_y);
        out_atlas.slot_ascent[sub.slot]  = sub.atlas.ascent;
        out_atlas.slot_descent[sub.slot] = sub.atlas.descent;
        out_atlas.slot_loaded[sub.slot]  = true;
        const uint32_t slot_bits = uint32_t(sub.slot) << 21;
        for (uint32_t g = 0; g < FontAtlas::CHAR_COUNT; ++g) {
            GlyphMetric m = sub.atlas.glyphs[g];
            remap_m(m, sub.atlas.width, sub.atlas.height, cur_y);
            out_atlas.extra_glyphs.push_back({slot_bits | (FontAtlas::FIRST_CHAR + g), m});
        }
        for (const ExtraGlyph& eg : sub.atlas.extra_glyphs) {
            if (eg.cp >= 0x200000u) continue;
            GlyphMetric m = eg.metric;
            remap_m(m, sub.atlas.width, sub.atlas.height, cur_y);
            out_atlas.extra_glyphs.push_back({slot_bits | (eg.cp & 0x1FFFFFu), m});
        }
        cur_y += sub.atlas.height;
    }

    std::sort(out_atlas.extra_glyphs.begin(), out_atlas.extra_glyphs.end(),
              [](const ExtraGlyph& a, const ExtraGlyph& b) { return a.cp < b.cp; });
    out_atlas.width  = total_w;
    out_atlas.height = total_h;
    out_atlas.pixels = std::move(combined);
    out_atlas.version++;
    return true;
}

} // namespace masl

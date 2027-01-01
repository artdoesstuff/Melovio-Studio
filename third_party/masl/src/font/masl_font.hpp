#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace masl {

struct GlyphMetric {
    float u0       = 0.0f;
    float v0       = 0.0f;
    float u1       = 0.0f;
    float v1       = 0.0f;
    float xoff     = 0.0f; // Bearing X relative to cursor, normalized to a 1px em
    float yoff     = 0.0f; // Bearing Y relative to baseline, normalized to a 1px em
    float w        = 0.0f; // Quad width, normalized to a 1px em
    float h        = 0.0f; // Quad height, normalized to a 1px em
    float xadvance = 0.0f; // Horizontal advance, normalized to a 1px em
    bool  visible  = false;
};

struct ExtraGlyph {
    uint32_t    cp = 0;
    GlyphMetric metric{};
};

inline uint32_t next_utf8_cp(std::string_view text, size_t& i) noexcept {
    const unsigned char c0 = static_cast<unsigned char>(text[i]);
    if (c0 < 0x80u) {
        ++i;
        return c0;
    }
    if ((c0 & 0xE0u) == 0xC0u && i + 1 < text.size()) {
        const unsigned char c1 = static_cast<unsigned char>(text[i + 1]);
        if ((c1 & 0xC0u) == 0x80u) {
            i += 2;
            return (uint32_t(c0 & 0x1Fu) << 6) | uint32_t(c1 & 0x3Fu);
        }
    }
    if ((c0 & 0xF0u) == 0xE0u && i + 2 < text.size()) {
        const unsigned char c1 = static_cast<unsigned char>(text[i + 1]);
        const unsigned char c2 = static_cast<unsigned char>(text[i + 2]);
        if ((c1 & 0xC0u) == 0x80u && (c2 & 0xC0u) == 0x80u) {
            i += 3;
            return (uint32_t(c0 & 0x0Fu) << 12) |
                   (uint32_t(c1 & 0x3Fu) << 6)  |
                    uint32_t(c2 & 0x3Fu);
        }
    }
    if ((c0 & 0xF8u) == 0xF0u && i + 3 < text.size()) {
        const unsigned char c1 = static_cast<unsigned char>(text[i + 1]);
        const unsigned char c2 = static_cast<unsigned char>(text[i + 2]);
        const unsigned char c3 = static_cast<unsigned char>(text[i + 3]);
        if ((c1 & 0xC0u) == 0x80u && (c2 & 0xC0u) == 0x80u && (c3 & 0xC0u) == 0x80u) {
            i += 4;
            return (uint32_t(c0 & 0x07u) << 18) |
                   (uint32_t(c1 & 0x3Fu) << 12) |
                   (uint32_t(c2 & 0x3Fu) << 6)  |
                    uint32_t(c3 & 0x3Fu);
        }
    }
    ++i;
    return '?';
}

struct FontAtlas {
    static constexpr uint32_t FIRST_CHAR = 32;
    static constexpr uint32_t CHAR_COUNT = 95;

    uint32_t width    = 0;
    uint32_t height   = 0;
    uint64_t version  = 1;
    bool     is_sdf   = false;
    float    ascent   = 0.85f;
    float    descent  = -0.15f;
    float    line_gap = 0.0f;

    // Vertical metrics of named font slots [1..7], in ems like `ascent` / `descent`
    static constexpr uint32_t MAX_SLOTS = 8;
    float    slot_ascent[MAX_SLOTS]{};
    float    slot_descent[MAX_SLOTS]{};
    bool     slot_loaded[MAX_SLOTS]{};

    float ascent_of(uint8_t slot) const noexcept {
        return (slot > 0 && slot < MAX_SLOTS && slot_loaded[slot]) ? slot_ascent[slot] : ascent;
    }
    float descent_of(uint8_t slot) const noexcept {
        return (slot > 0 && slot < MAX_SLOTS && slot_loaded[slot]) ? slot_descent[slot] : descent;
    }
    // Ascender-to-descender height in ems (1.448 for Noto Sans JP)
    float box_height(uint8_t slot = 0) const noexcept { return ascent_of(slot) - descent_of(slot); }

    GlyphMetric             glyphs[CHAR_COUNT]{};
    float                   kerning[CHAR_COUNT * CHAR_COUNT]{};
    std::vector<ExtraGlyph> extra_glyphs;
    std::vector<uint8_t>    pixels;

    bool               has_glyph(uint32_t cp) const noexcept;
    const GlyphMetric& lookup_glyph(uint32_t cp) const noexcept;
    const GlyphMetric& lookup_glyph_slot(uint32_t cp, uint8_t font_slot) const noexcept;
    float              get_kerning(uint32_t prev_cp, uint32_t cur_cp, float size) const noexcept;
    float              measure_text(std::string_view text, float size, uint8_t font_slot = 0) const noexcept;
};

uint32_t map_vertical_punct(uint32_t cp) noexcept;
void build_default_font_atlas(FontAtlas& out_atlas);
bool build_font_atlas_from_file(const std::string& path, FontAtlas& out_atlas);
bool build_font_atlas_for_strings(const std::string& explicit_font_path,
                                  const std::vector<std::string>& strings,
                                  FontAtlas& out_atlas);
bool build_font_atlas_for_fonts(const std::vector<std::string>& font_paths,
                                const std::vector<std::string>& strings,
                                FontAtlas& out_atlas);

} // namespace masl

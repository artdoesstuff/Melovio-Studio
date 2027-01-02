#pragma once

#include "../font/masl_font.hpp"
#include "../ir/masl_ir.hpp"
#include "opcodes.hpp"
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace masl {

struct CpuCachedLayer {
    uint64_t             key         = 0;
    uint64_t             last_use    = 0;
    bool                 has_clear   = false;
    uint32_t             clear_color = 0;
    std::vector<DrawCmd> cmds;
    std::vector<PathSeg> segs;
    std::vector<AuxVec4> auxs;
    std::vector<PostPass> posts;
};

struct CpuLayerCache {
    static constexpr uint32_t MAX_SLOTS = 16;
    CpuCachedLayer slots[MAX_SLOTS]{};
    uint64_t       seq = 0;
    SimCache       sims;                ///< physics that ran; kept by clear(), since what has not changed need not run again
    float          live_audio = -1.0f;  ///< below 0: the levels of the audio file

    void clear() noexcept {
        for (auto& s : slots) s = CpuCachedLayer{};
        seq = 0;
    }
    const CpuCachedLayer* find(uint64_t key) noexcept {
        if (key == 0) return nullptr;
        for (auto& s : slots) {
            if (s.key == key && !s.cmds.empty()) {
                s.last_use = ++seq;
                return &s;
            }
        }
        return nullptr;
    }
    void store(uint64_t key, bool has_clear, uint32_t clear_color,
               const DrawCmd* cmds_ptr, uint32_t c_count,
               const PathSeg* segs_ptr, uint32_t s_base, uint32_t s_count,
               const AuxVec4* auxs_ptr = nullptr, uint32_t a_base = 0, uint32_t a_count = 0,
               const PostPass* posts_ptr = nullptr, uint32_t p_count = 0) {
        if (key == 0 || c_count == 0) return;
        CpuCachedLayer* target = nullptr;
        for (auto& s : slots) {
            if (s.key == key) { target = &s; break; }
            if (s.key == 0 && !target) target = &s;
        }
        if (!target) {
            target = &slots[0];
            for (auto& s : slots) {
                if (s.last_use < target->last_use) target = &s;
            }
        }
        target->key         = key;
        target->last_use    = ++seq;
        target->has_clear   = has_clear;
        target->clear_color = clear_color;
        target->cmds.assign(cmds_ptr, cmds_ptr + c_count);
        for (DrawCmd& c : target->cmds) {
            if (c.type == static_cast<uint32_t>(PrimType::Path)) {
                c.params[0] -= float(s_base);
            }
            if ((c.flags & PRIM_GRADIENT_MULTI) != 0u && a_count > 0) {
                uint32_t off = (c.asset_id & 0xFFFFu);
                uint32_t cnt = (c.asset_id >> 16u) & 0xFFFFu;
                if (off >= a_base) off -= a_base;
                c.asset_id = (off & 0xFFFFu) | ((cnt & 0xFFFFu) << 16u);
            } else if (c.type == static_cast<uint32_t>(PrimType::Glyph) && (c.flags & PRIM_GRADIENT_V) != 0u && c.asset_id > a_base && a_count > 0) {
                c.asset_id -= a_base;
            }
            if (c.type == static_cast<uint32_t>(PrimType::ShaderRect)) {
                c.stroke_color -= a_base;
            }
            uint32_t sh_idx = (c.flags >> 16u) & 0xFFFFu;
            if (sh_idx > 0u && a_count > 0 && sh_idx > a_base) {
                sh_idx -= a_base;
                c.flags = (c.flags & 0xFFFFu) | ((sh_idx & 0xFFFFu) << 16u);
            }
        }
        if (posts_ptr && p_count > 0) {
            target->posts.assign(posts_ptr, posts_ptr + p_count);
        } else {
            target->posts.clear();
        }
        target->segs.assign(segs_ptr + s_base, segs_ptr + s_base + s_count);
        if (auxs_ptr && a_count > 0) {
            target->auxs.assign(auxs_ptr + a_base, auxs_ptr + a_base + a_count);
        } else {
            target->auxs.clear();
        }
    }
};

class VirtualMachine {
public:
    static constexpr uint32_t MAX_STACK        = 1024;
    static constexpr uint32_t MAX_LOCALS       = 1024;
    static constexpr uint32_t MAX_CALL_DEPTH   = 32;
    static constexpr uint32_t MAX_XFORM_DEPTH  = 32;
    static constexpr uint32_t MAX_INSTRUCTIONS = 16000000;
    static constexpr uint32_t MAX_CMDS         = 131072;
    static constexpr uint32_t MAX_SEGS         = 131072;

    static bool eval(const CompiledProgram& prog,
                     const FontAtlas& font,
                     float time_sec,
                     FrameArena& arena,
                     FramePacket& out_packet,
                     std::string& out_error,
                     CpuLayerCache* cpu_cache = nullptr);
};

void emit_text_glyph_cmds(const FontAtlas& font,
                          std::string_view text,
                          float x, float y, float size,
                          float align, uint32_t color, uint32_t flags,
                          const float xform[6],
                          DrawCmd* cmds, uint32_t& cmd_count, uint32_t max_cmds,
                          float tracking = 0.0f,
                          float line_height = 1.25f,
                          float max_width = 0.0f,
                          uint8_t font_slot = 0,
                          uint32_t stroke_color = 0,
                          float stroke_width = 0.0f,
                          float shadow_dx = 0.0f,
                          float shadow_dy = 0.0f,
                          uint32_t shadow_color = 0,
                          uint32_t fill_end_color = 0,
                          bool has_fill_end = false,
                          float extrude_dx = 0.0f,
                          float extrude_dy = 0.0f,
                          uint32_t extrude_color = 0,
                          uint32_t outer_stroke_color = 0,
                          float outer_stroke_width = 0.0f,
                          AuxVec4* auxs = nullptr,
                          uint32_t* aux_count = nullptr,
                          uint32_t max_aux = 0) noexcept;

} // namespace masl

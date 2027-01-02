#pragma once

#include "../../ir/masl_ir.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace masl {

class OpenGLRenderer {
public:
    static constexpr uint32_t MAX_ASSETS        = 256;
    static constexpr uint32_t MAX_CACHED_LAYERS = 16;

    OpenGLRenderer(uint32_t width, uint32_t height);
    ~OpenGLRenderer();

    OpenGLRenderer(const OpenGLRenderer&) = delete;
    OpenGLRenderer& operator=(const OpenGLRenderer&) = delete;

    void resize(uint32_t width, uint32_t height);
    bool upload_image_rgba(uint32_t asset_id, uint32_t width, uint32_t height, const uint8_t* rgba);
    bool load_image_file(uint32_t asset_id, const char* file_path);

    void render(const FramePacket& packet);
    void blit_to_screen(uint32_t window_w, uint32_t window_h);
    bool readback_rgba(uint8_t* out_top_down_rgba);
    bool readback_rgba_pipelined(uint8_t* out_prev_top_down_rgba,
                                 bool start_current,
                                 bool read_previous);
    uint32_t output_texture() const noexcept { return scene_tex_; }

private:
    uint32_t width_  = 0;
    uint32_t height_ = 0;
    uint32_t bloom_w_ = 0;
    uint32_t bloom_h_ = 0;

    uint32_t empty_vao_             = 0;
    uint32_t cmd_tbo_buf_           = 0;
    uint32_t cmd_tbo_tex_           = 0;
    uint32_t seg_tbo_buf_           = 0;
    uint32_t seg_tbo_tex_           = 0;
    uint32_t aux_tbo_buf_           = 0;
    uint32_t aux_tbo_tex_           = 0;
    uint32_t font_tex_              = 0;
    uint64_t uploaded_font_version_ = 0;
    bool     font_is_sdf_           = false;
    uint32_t fallback_tex_          = 0;
    uint32_t asset_textures_[MAX_ASSETS]{};
    struct PictureFrom { std::string path; int64_t time = 0; uint64_t size = 0; bool ok = false; };
    PictureFrom picture_from_[MAX_ASSETS];      // the file that each of them shows, to read it again only when it changes

    uint32_t sdf_prog_   = 0;
    uint32_t blend_prog_ = 0;
    uint32_t post_prog_  = 0;
    uint32_t trans_prog_ = 0;
    uint32_t blur_prog_  = 0;
    uint32_t shade_prog_ = 0;
    uint32_t depth_prog_ = 0;
    uint32_t picture_prog_ = 0;
    uint32_t scene_ubo_[2]{};   // MaslLive and MaslMoving of 3D scenes

    struct SdfUniforms {
        int uCommands = -1, uFontAtlas = -1, uFontIsSdf = -1, uPathSegs = -1, uAuxBuf = -1, uBlitTex = -1;
        int uClipTex = -1, uHasClip = -1, uIsClipPass = -1;
        int uResolution = -1, uCamRow0 = -1, uCamRow1 = -1, uBaseInstance = -1;
    } sdf_u_;

    struct BlendUniforms {
        int uDst = -1, uSrc = -1, uBlendMode = -1, uShadeMode = -1;
        int uOpacity = -1, uAlphaGain = -1, uDissolve = -1, uSwayPx = -1, uFlutterTime = -1, uOffsetX = -1, uResolution = -1, uPersp = -1;
    } blend_u_;

    struct PostUniforms {
        int uTex = -1, uBloomTex = -1, uResolution = -1, uOp = -1, uFlipY = -1, uColor = -1, uParams = -1, uLayerMode = -1;
    } post_u_;

    struct TransUniforms {
        int uShotA = -1, uShotB = -1, uType = -1, uProgress = -1, uAngle = -1, uFeather = -1, uColor = -1;
    } trans_u_;

    struct BlurUniforms {
        int uTex = -1, uDir = -1, uSigma = -1;
    } blur_u_;

    struct ShadeUniforms {
        int uTex = -1, uResolution = -1, uMode = -1;
    } shade_u_;

    uint32_t layer_fbo_   = 0, layer_tex_   = 0;
    uint32_t scene_fbo_   = 0, scene_tex_   = 0;
    uint32_t shot_b_fbo_  = 0, shot_b_tex_  = 0;
    uint32_t ping_fbo_    = 0, ping_tex_    = 0;
    uint32_t temp_fbo_    = 0, temp_tex_    = 0;
    uint32_t clip_fbo_    = 0, clip_tex_    = 0;
    uint32_t bloom_a_fbo_ = 0, bloom_a_tex_ = 0;
    uint32_t bloom_b_fbo_ = 0, bloom_b_tex_ = 0;
    uint32_t trail_fbo_   = 0, trail_tex_   = 0;
    // A 3D scene with effects of its own: made when the first one is drawn
    uint32_t space_fbo_     = 0, space_tex_     = 0, space_depth_tex_ = 0;
    uint32_t space_out_fbo_ = 0, space_out_tex_ = 0;
    uint32_t pbo_[2]{};
    uint32_t pbo_write_idx_ = 0;

    struct CachedLayerSlot {
        uint64_t key      = 0;
        uint32_t fbo      = 0;
        uint32_t tex      = 0;
        uint64_t last_use = 0;
    };
    CachedLayerSlot cached_layers_[MAX_CACHED_LAYERS]{};
    uint64_t        render_seq_ = 0;
    struct CustomShaderSlot {
        std::string src;
        uint32_t    prog    = 0; // 0 when the shader failed to compile
        bool        is_draw = false;
        bool        built   = false;
    };
    std::vector<CustomShaderSlot> custom_shaders_;

    CustomShaderSlot* get_custom_shader(const FramePacket& pkt, uint32_t idx, bool is_draw);
    void draw_shader_rect(const FramePacket& pkt, const DrawCmd& cmd, const float cam_xform[6],
                          int has_clip, bool is_clip_pass, uint32_t target_fbo);
    void need_space_targets();
    // The passes that read how far away things are, for the scene that was drawn last
    void apply_depth_pass(const PostPass& pass, uint32_t& dst_fbo, uint32_t& dst_tex);
    // Runs the passes tagged for one layer (or, with layer_tag 0, for the whole shot)
    void apply_post_passes(const FramePacket& pkt, const ShotSlice& shot, uint32_t layer_tag,
                           uint32_t& dst_fbo, uint32_t& dst_tex);
    void apply_post_pass(const FramePacket& pkt, const PostPass& pass,
                         uint32_t& dst_fbo, uint32_t& dst_tex);

    void create_fallback_font_atlas();
    void sync_font_atlas_if_needed(const FramePacket& pkt);
    void cache_uniform_locations();
    void rebuild_targets();
    void destroy_targets();
    void destroy_cached_layers();
    uint32_t find_cached_layer_tex(uint64_t key);
    void store_cached_layer_tex(uint64_t key, uint32_t src_fbo, uint32_t src_tex);

    void draw_layer_cmds(const FramePacket& pkt,
                         const LayerSlice& layer,
                         const float cam_xform[6],
                         uint32_t target_fbo);
    void render_shot_to_target(const FramePacket& pkt,
                               const ShotSlice& shot,
                               uint32_t& dst_fbo,
                               uint32_t& dst_tex);
};

} // namespace masl

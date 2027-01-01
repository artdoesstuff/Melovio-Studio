#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace masl {

struct MsslParamInfo {
    std::string name;
    float       default_val = 0.0f;
    int         slot = 0; // 0..15 (draw) or 0..3 (post)
};

struct MsslColorInfo {
    std::string name;
    uint32_t    rgba_u32 = 0xFFFFFFFFu; // packed RGBA8 matching pack_rgba()
    float       rgba[4]{1.0f, 1.0f, 1.0f, 1.0f};
    int         slot = 0; // 0..7
};

struct MsslTexInfo {
    std::string name;
    int         slot = 0; // 0..3
};

struct MsslCompileResult {
    bool                       ok = false;
    bool                       is_post = false;
    std::string                shader_name;
    std::string                glsl;
    std::string                error;
    std::vector<MsslParamInfo> params;
    std::vector<MsslColorInfo> colors;
    std::vector<MsslTexInfo>   textures;
};

/// Compiles MASL-style .mssl source into GLSL 330 core fragment shader source.
/// If `force_mode` is true, `expect_draw` overrides omitted mode; if shader explicitly declares (draw) or (post), it uses that.
MsslCompileResult compile_mssl(std::string_view src, bool expect_draw = true, bool force_mode = false);

/// Returns true if the given file path ends with `.mssl` (case-insensitive).
bool is_mssl_path(std::string_view path) noexcept;

} // namespace masl

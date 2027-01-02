#pragma once

#include "../sim/scene.hpp"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace masl {

struct Sdf3DCompileResult {
    bool                     ok = false;
    std::string              name;
    std::string              glsl;
    std::string              error;
    std::vector<std::string> imported_files;
    SceneExtras              extras;
};

/// Callback for resolving `import "foo.msobj"` (e.g. from editor tabs before disk).
using Sdf3DFileResolver = std::function<bool(const std::string& rel_path,
                                             std::string& out_src,
                                             std::string& out_resolved_path)>;

/// Compiles MASL-style procedural 3D SDF `.msobj` or `.msscene` source into a GLSL 330 draw fragment shader.
/// With `live`, the numbers of the file go into SceneExtras::live and the shader stays the same when only they change. That is
/// for editing: written into the shader, they make it a little faster.
Sdf3DCompileResult compile_sdf3d(std::string_view src,
                                 bool is_scene,
                                 const std::string& base_dir = {},
                                 const Sdf3DFileResolver& resolver = {},
                                 bool live = false);

bool is_msobj_path(std::string_view path) noexcept;
bool is_msscene_path(std::string_view path) noexcept;

} // namespace masl

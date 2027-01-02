#pragma once

#include "../vm/opcodes.hpp"
#include <string>
#include <string_view>
#include <unordered_map>

namespace masl {

struct AudioOverride {
    bool        has_path   = false;
    std::string file_path;
    bool        has_offset = false;
    float       offset_sec = 0.0f;
};

bool compile_masl(std::string_view source,
                  CompiledProgram& out_program,
                  std::string& out_error,
                  std::string_view source_path = {},
                  const std::unordered_map<std::string, std::string>* cli_vars = nullptr,
                  const AudioOverride* audio_override = nullptr);

/// Files that are open in an editor, by path, with their text as it is there. compile_masl() reads .mssl, .msobj and .msscene
/// files from here first, on the thread that set them. A name without a folder stands in for a file that is not saved yet.
using OpenFiles = std::unordered_map<std::string, std::string>;
void set_open_files(const OpenFiles* files) noexcept;

/// While this is on, compile_masl() on this thread keeps the numbers of 3D scenes out of their shaders. See compile_sdf3d().
void set_live_values(bool on) noexcept;

/// Renames main() of a shader for shader_rect(), so that clip { } can run after it.
std::string wrap_draw_shader(const std::string& src);

struct Sdf3DCompileResult;
/// Puts a compiled 3D scene among the shaders of a program, and tells its index there.
uint16_t add_scene_shader(CompiledProgram& prog, Sdf3DCompileResult&& scene);

} // namespace masl

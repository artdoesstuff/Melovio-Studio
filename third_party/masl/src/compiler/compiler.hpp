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

} // namespace masl

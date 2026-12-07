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

} // namespace masl

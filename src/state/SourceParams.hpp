#pragma once

// The values written in .mssl, .msobj and .msscene files, found in the text, so that they can be changed with controls
// while the text stays as its author laid it out.

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace melovio::state {

struct SourceField {
    enum class Kind { Numbers, Color, Word, Expression };
    struct Part {
        std::size_t begin = 0u, end = 0u;   ///< where it is written
        float value = 0.0f;
        bool number = false;                ///< false: computed, such as sin(time)
    };
    std::string name;
    Kind kind = Kind::Expression;
    std::vector<Part> parts;                ///< one for a number, two or three for a vector
    std::array<float, 4> color{0.0f, 0.0f, 0.0f, 1.0f};
    std::size_t begin = 0u, end = 0u;       ///< the whole value
    std::string text;                       ///< as written
    bool ranged = false;                    ///< a comment such as "// 0..10" says what makes sense
    float low = 0.0f, high = 1.0f;
};

struct SourceBlock {
    std::string kind;                       ///< "place", "light", "material"; "param" for the values of a shader
    std::string name;
    int line = 1;
    std::size_t begin = 0u;
    std::vector<SourceField> fields;

    const SourceField* field(std::string_view wanted) const noexcept {
        for (const auto& f : fields) if (f.name == wanted) return &f;
        return nullptr;
    }
};

/// Finds `param` and `color` in shaders, and the blocks with settings in 3D files.
std::vector<SourceBlock> findSourceBlocks(std::string_view text);

/// Number and color as they are written into a file.
std::string sourceNumber(float v);
std::string sourceColor(const std::array<float, 4>& rgba);

/// Writes `value` in place of [begin, end).
inline void patchSource(std::string& text, std::size_t begin, std::size_t end, const std::string& value) {
    if (begin <= end && end <= text.size()) text.replace(begin, end - begin, value);
}

/// The pieces that readers of these files share.
namespace source_detail {
bool inWord(char c);
std::string onlyCode(std::string_view text);                                    ///< comments and strings as blanks, everything else in its place
std::size_t valueEnd(const std::string& code, std::size_t begin);
SourceField readField(std::string_view text, const std::string& code, std::string name, std::size_t begin, std::size_t end);
void readRange(std::string_view text, SourceField& f);
} // namespace source_detail

} // namespace melovio::state

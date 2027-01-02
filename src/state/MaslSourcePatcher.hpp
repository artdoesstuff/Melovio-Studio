#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace melovio::state {

struct MaslPreset {
    const char* id = "";
    const char* name = "";
    const char* category = "";
    const char* description = "";
    bool full_canvas = false;
};

struct MaslInsertResult {
    bool inserted = false;
    int inserted_line = 0; ///< 1-based line number of the inserted statement
};

struct MaslParsedArg {
    std::string key; ///< Empty for positional, identifier before ':' for named arg
    std::size_t value_start = 0u; ///< Trimmed byte start offset in source
    std::size_t value_end = 0u;   ///< Trimmed byte end offset in source (exclusive)
    std::string raw_value;

    bool is_numeric = false;
    float numeric_val = 0.0f;

    bool is_dim_ratio = false;
    char dim_axis = '\0'; ///< 'w' for width * k, 'h' for height * k
    float dim_ratio = 0.0f;

    bool is_color = false;
    bool color_uses_with_alpha = false;
    float rgba[4] = {1.0f, 1.0f, 1.0f, 1.0f};

    bool is_string = false;
    std::string string_val;
};

struct ParsedMaslCall {
    bool valid = false;
    std::string fn_name;
    int start_line = 0;
    std::size_t call_start = 0u;
    std::size_t lparen_pos = 0u;
    std::size_t rparen_pos = 0u;
    std::vector<MaslParsedArg> args;

    /// Which argument x is, with y behind it. -1 for shapes that are drawn from a list of points.
    int positionIndex() const;
    /// Whether a width and a height follow the position.
    bool hasSize() const;
    const MaslParsedArg* positional(std::size_t pos_idx) const;
    const MaslParsedArg* named(std::string_view key) const;
    const MaslParsedArg* namedOrPositional(std::string_view key, std::size_t pos_idx) const;
};

struct MaslArgPatch {
    std::size_t start = 0u;
    std::size_t end = 0u;
    std::string replacement;
};

/// Catalog of drag-and-drop / quick-insert MASL presets.
const std::vector<MaslPreset>& maslPresetCatalog();

/// Formats a catalog preset at the dropped canvas coordinates.
std::string formatMaslPreset(std::size_t preset_index,
                             float canvas_x,
                             float canvas_y,
                             float canvas_w,
                             float canvas_h);

/// Formats a `shader_rect(...)` call for a dropped `.mssl` shader file.
std::string formatMaslShaderDrop(const std::string& filename,
                                 float canvas_x,
                                 float canvas_y,
                                 float canvas_w,
                                 float canvas_h);

/// Inserts a statement into the last `layer` of `active_shot_name` (or last shot if empty/missing).
MaslInsertResult insertMaslStatementInShot(std::string& source,
                                           const std::string& statement,
                                           const std::string& active_shot_name = {});

/// Parses a recognized draw call starting on 1-based `line_1based`.
ParsedMaslCall parseMaslCallAtLine(const std::string& source, int line_1based);
/// The same when it is known where the line starts.
ParsedMaslCall parseMaslCallOnLine(const std::string& source, std::size_t line_start, int line_1based);

/// The same for any call, by where its name begins: `bloom(...)`.
ParsedMaslCall parseMaslCallAt(const std::string& source, std::size_t name_start);

/// Applies non-overlapping byte-span patches sorted descending by start offset.
bool applyMaslPatches(std::string& source, std::vector<MaslArgPatch> patches);

/// Replaces an existing named arg's value or inserts `, key: value_expr` before `)`.
bool upsertMaslNamedArg(std::string& source,
                        const ParsedMaslCall& call,
                        const std::string& key,
                        const std::string& value_expr);

/// Deletes the full line(s) occupied by the draw call starting on `line_1based`.
bool deleteMaslCallAtLine(std::string& source, int line_1based);

/// Compact numeric formatting (integers without `.0`, up to 2 decimals otherwise).
std::string formatMaslNumber(float v);

/// Formats a pixel coordinate preserving `width * k` / `height * k` ratios when present.
std::string formatMaslCoordForArg(const MaslParsedArg& arg,
                                  float new_px,
                                  float canvas_w,
                                  float canvas_h);

/// Formats an RGBA color as `#RRGGBB` or `with_alpha(#RRGGBB, a)`.
/// The color of an argument, also when it is a name from the palette { }. False if it is computed.
bool maslColorOf(const std::string& source, const MaslParsedArg& arg, float rgba[4]);

std::string formatMaslColor(const float rgba[4], bool prefer_with_alpha = false);

/// Escapes `\` and `"` inside a double-quoted MASL string literal.
std::string formatMaslStringLiteral(const std::string& s);

} // namespace melovio::state

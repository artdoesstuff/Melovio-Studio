#pragma once

// Themes: a small language (.mstyle) and the package it is shared in (.mtheme). Nothing here needs a window.

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace melovio::theme {

struct Color {
    float r = 0.0f, g = 0.0f, b = 0.0f, a = 1.0f;
    bool operator==(const Color&) const = default;
};
Color mix(Color a, Color b, float share);
float brightness(Color c) noexcept;

/// What a theme can color. The names are those of the language.
enum class Token : std::size_t {
    Background, Canvas, Window, Panel, Popup, Field, FieldHover, FieldActive, Button, ButtonHover, ButtonActive,
    Header, HeaderHover, HeaderActive, Title, TitleActive, Menu, Tab, TabHover, TabActive, Scrollbar, ScrollbarHover,
    Border, Text, TextDim, Accent, AccentBright, Primary, PrimaryHover, Violet, Amber, Rose, Blue, Good, Warn, Bad, Selection,
    CodeBackground, CodeText, CodeComment, CodeString, CodeNumber, CodeColor, CodeKeyword, CodeControl, CodeBuiltin,
    CodeFunction, CodeNote, CodeDrum, CodeParam, CodeOperator,
    Count
};
inline constexpr std::size_t kTokens = static_cast<std::size_t>(Token::Count);
const char* tokenName(Token t) noexcept;
/// One line on where it is seen.
const char* tokenHelp(Token t) noexcept;

enum class Fit { Cover, Contain, Stretch, Tile, Center };

struct Shape {
    float rounding = 6.0f;          ///< windows and menus
    float field_rounding = 4.0f;    ///< buttons and fields
    float tab_rounding = 5.0f;
    float border = 1.0f;
    float field_border = 0.0f;
    float scrollbar = 11.0f;
    std::array<float, 2> padding{9.0f, 5.0f};
    std::array<float, 2> spacing{8.0f, 6.0f};
};

struct FontUse {
    std::string asset;              ///< empty = Studio's own choice
    float size = 0.0f;              ///< 0 = Studio's own size
};

struct ImageUse {
    std::string asset;
    Fit fit = Fit::Cover;
    float opacity = 1.0f;
};

struct Theme {
    std::string name, author, version, about;
    std::array<Color, kTokens> colors{};
    Shape shape;
    FontUse ui_font, code_font, fallback_font;
    ImageUse background, logo;
    std::string shader;             ///< an .mssl file that is drawn behind everything
    float shader_opacity = 1.0f;
    float window_opacity = 1.0f;    ///< less lets the background through
    bool is_default = false;        ///< Studio's own look, with no color changed

    std::string source;                                             ///< the text it was written in
    std::map<std::string, std::vector<std::uint8_t>> assets;        ///< by the names used in the text
    std::vector<std::string> warnings;                              ///< for example names that this version doesn't know

    Color operator[](Token t) const noexcept { return colors[static_cast<std::size_t>(t)]; }
};

struct Result {
    bool ok = false;
    Theme theme;
    std::string error;      ///< "Line 12: ..."
    int line = 0;
};

/// Reads the text alone. Files it names are listed in the theme but not loaded.
Result parse(std::string_view source);
/// The names of the files that a theme uses.
std::vector<std::string> assetNames(const Theme& theme);

/// Opens an .mstyle with the files next to it, or an .mtheme.
Result load(const std::filesystem::path& file);
/// Writes the theme with all its files into one .mtheme.
bool pack(const Theme& theme, const std::filesystem::path& file, std::string& error);
/// Writes the text and the files of a theme into a folder, to work on it. Returns the path of the .mstyle.
std::filesystem::path unpack(const Theme& theme, const std::filesystem::path& folder, std::string& error);

/// The themes that come with Studio; the first is the default.
const std::vector<Theme>& builtIn();
/// A commented text to start from.
std::string starterSource(const std::string& name);

/// `source` with the color `t` set to `c`: its line in `colors` is changed, or one is added.
std::string setColor(std::string source, Token t, Color c);
/// `source` with another name for the theme.
std::string setName(std::string source, const std::string& name);

/// Takes a color that Studio's own look uses to what the theme has in its place.
Color recolor(const Theme& theme, Color c);

/// True for a TrueType or OpenType file whose tables lie inside the file.
bool looksLikeFont(const std::vector<std::uint8_t>& bytes);

} // namespace melovio::theme

#pragma once

// Pure (ImGui-free) syntax tokenizer and autocomplete/IntelliSense engine for Wauvio Score (.wscore) and the MASL 1.0 suite (.masl, .mssl, .msobj, .msscene).

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace melovio::ui {

enum class CodeLanguage { WauvioScore, Masl, Mssl, MsObj3D, MsScene3D, Theme };

inline bool isMaslFamilyLanguage(CodeLanguage lang) noexcept {
    return lang != CodeLanguage::WauvioScore;
}

inline CodeLanguage detectCodeLanguageFromPath(const std::string& path) {
    const std::size_t dot = path.find_last_of('.');
    if (dot == std::string::npos) return CodeLanguage::Masl;
    std::string ext;
    ext.reserve(path.size() - dot);
    for (std::size_t i = dot; i < path.size(); ++i) {
        ext.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(path[i]))));
    }
    if (ext == ".mssl") return CodeLanguage::Mssl;
    if (ext == ".msobj") return CodeLanguage::MsObj3D;
    if (ext == ".msscene") return CodeLanguage::MsScene3D;
    if (ext == ".mstyle") return CodeLanguage::Theme;
    if (ext == ".wscore") return CodeLanguage::WauvioScore;
    return CodeLanguage::Masl;
}

enum class TokenKind {
    Default,
    Comment,
    String,
    Color,
    Number,
    Keyword,
    Control,
    Builtin,
    Function,
    NoteChord,
    DrumHit,
    Param,
    Operator
};

struct TokenSpan {
    std::size_t start = 0u;
    std::size_t len = 0u;
    TokenKind kind = TokenKind::Default;
};

struct CompletionItem {
    std::string label;
    std::string insert_text;
    std::string kind;
    std::string detail;
};

namespace code_model_detail {

inline bool isIdentStart(char c) noexcept {
    const unsigned char u = static_cast<unsigned char>(c);
    return std::isalpha(u) != 0 || c == '_';
}

inline bool isIdentChar(char c) noexcept {
    const unsigned char u = static_cast<unsigned char>(c);
    return std::isalnum(u) != 0 || c == '_';
}

inline bool isHexDigit(char c) noexcept {
    return std::isxdigit(static_cast<unsigned char>(c)) != 0;
}

inline std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

inline bool inSet(std::string_view word, const std::unordered_set<std::string_view>& set) {
    return set.find(word) != set.end();
}

// ---- MASL 0.7.1 dictionaries ----
inline const std::unordered_set<std::string_view>& maslKeywords() {
    static const std::unordered_set<std::string_view> s = {
        "canvas", "bpm", "palette", "assets", "import", "audio", "font", "var", "rig",
        "fn", "shot", "transition", "camera", "layer", "clip", "post", "caption",
        "path", "group", "let"
    };
    return s;
}

inline const std::unordered_set<std::string_view>& maslControls() {
    static const std::unordered_set<std::string_view> s = {
        "if", "else", "while", "for", "in", "break", "continue", "return", "over", "keyframes"
    };
    return s;
}

inline const std::unordered_set<std::string_view>& maslBuiltins() {
    static const std::unordered_set<std::string_view> s = {
        "time", "global_time", "duration", "frame", "width", "height", "song_beat", "song_bar",
        "audio_level", "bass", "audio_mid", "audio_high", "mid", "high", "beat", "pi",
        "true", "false", "transparent", "nonzero", "evenodd", "round", "butt", "square",
        "normal", "multiply", "screen", "overlay", "mask", "cutout", "add", "additive",
        "none", "left", "center", "right", "top", "middle", "bottom",
        "circle", "diamond", "confetti", "petal", "tree_rim", "hill_rim", "glow", "spark",
        "rate", "burst", "every", "until", "life", "seed", "speed", "spread", "gravity", "wind", "drag",
        "bounce", "friction", "sway", "spin", "size_end", "color_end", "like", "particle",
        "linear", "sine_in", "sine_out", "sine_inout", "sine_in_out",
        "quad_in", "quad_out", "quad_inout", "quad_in_out",
        "cubic_in", "cubic_out", "cubic_inout", "cubic_in_out",
        "quint_in", "quint_out", "quint_inout", "quint_in_out",
        "back_out", "back_inout", "back_in_out", "elastic_out", "bounce_out",
        "crossfade", "dip_to_black", "dip", "wipe", "slide", "dissolve"
    };
    return s;
}

inline const std::unordered_set<std::string_view>& maslFunctions() {
    static const std::unordered_set<std::string_view> s = {
        // Drawing & patterns
        "clear", "fill", "translate", "rotate", "scale", "skew",
        "rect", "rounded_rect", "gradient_rect", "radial_gradient",
        "circle", "line", "star", "poly", "polygon", "arc", "bezier",
        "text", "blit", "particles", "emitter", "shader_rect", "scene3d", "mist",
        "physics", "ball", "box", "kick", "body_x", "body_y", "body_rot", "body_count",
        "move_to", "line_to", "quad_to", "cubic_to", "close", "trace",
        "sunburst", "stripes", "halftone", "grid_pattern", "scanlines", "rings_pattern",
        // Post-processing
        "bloom", "vignette", "grain", "contrast", "zoom_blur", "glitch",
        "grade", "halftone_post", "trail", "refract", "shader",
        "posterize", "threshold", "chromatic_shift", "blur", "letterbox",
        // Math, color, data, text
        "abs", "sin", "cos", "tan", "atan", "atan2", "deg", "rad",
        "lerp", "pingpong", "spring", "ease", "cubic_bezier", "sqrt", "pow", "exp",
        "floor", "ceil", "mod", "fract", "sign", "min", "max", "clamp", "smoothstep",
        "hash", "noise", "rand", "pulse", "since_last",
        "rgb", "rgba", "hsl", "hsla", "with_alpha", "mix_color",
        "load_csv", "load_json", "load_srt", "len",
        "asset_width", "asset_height", "measure_text", "glyph_count", "glyph_at"
    };
    return s;
}

// ---- Wauvio Score dictionaries ----
inline const std::unordered_set<std::string_view>& scoreKeywords() {
    static const std::unordered_set<std::string_view> s = {
        "title", "author", "tempo", "bpm", "meter", "key", "swing", "genre", "groove",
        "master", "master_fx", "master_gain", "smart_duck", "section", "arrange",
        "pattern", "track", "drums", "vocal", "sfx", "emoji", "scene", "use",
        "oct", "octave", "transpose", "gate", "voicing", "strum", "arp",
        "expr", "timing", "levels", "double", "doubles", "harmony", "chain",
        "persona", "phrasing", "natural", "humanize", "auto_expression",
        "vib", "novib", "porta", "orn", "say", "event", "mute", "solo",
        "on", "off", "over", "at", "bars", "bar", "guitar", "close",
        "up", "down", "alt", "ring", "step", "loose", "loose_level", "swing8", "swing16"
    };
    return s;
}

inline const std::unordered_set<std::string_view>& scoreFunctions() {
    static const std::unordered_set<std::string_view> s = {
        "reverb", "delay", "chorus", "eq", "comp", "limiter", "gate", "sat",
        "crush", "trem", "autopan", "width", "utility", "room", "softlimit",
        "tape", "vinyl", "shimmer", "deess", "transient", "E"
    };
    return s;
}

inline const std::unordered_set<std::string_view>& scoreDrumNames() {
    static const std::unordered_set<std::string_view> s = {
        "kick", "kick2", "bd", "bassdrum", "snare", "snare2", "sd", "esnare",
        "hat", "hh", "hihat", "ohat", "oh", "openhat", "pedalhat", "ph",
        "clap", "cp", "handclap", "rim", "rimshot", "sidestick",
        "crash", "cr", "crash2", "ride", "rd", "ride2", "ridebell", "bell", "china", "splash",
        "ltom", "lowtom", "mtom", "mtom2", "midtom", "htom", "hitom", "ftom", "ftom2",
        "lowfloortom", "hifloortom", "clave", "claves", "shaker", "tamb", "tambourine",
        "cowbell", "cb", "agogo", "bongo", "hbongo", "lbongo", "conga", "hconga", "lconga",
        "cabasa", "maracas", "triangle", "woodblock", "wb", "timbale"
    };
    return s;
}

inline bool isScoreNoteOrChord(std::string_view w) noexcept {
    if (w.empty()) return false;
    if (w == "r" || w == "-") return true;
    // MIDI note syntax m60
    if (w[0] == 'm' && w.size() >= 2 && std::isdigit(static_cast<unsigned char>(w[1]))) {
        bool all_d = true;
        for (std::size_t i = 1; i < w.size(); ++i)
            if (!std::isdigit(static_cast<unsigned char>(w[i]))) { all_d = false; break; }
        if (all_d) return true;
    }
    const char root = w[0];
    if (root < 'A' || root > 'G') return false;
    std::size_t i = 1u;
    if (i < w.size() && (w[i] == '#' || w[i] == 'b')) ++i;
    if (i == w.size()) return true;
    // Note with octave digit e.g. C4, F#3, G7
    if (std::isdigit(static_cast<unsigned char>(w[i]))) {
        while (i < w.size() && std::isdigit(static_cast<unsigned char>(w[i]))) ++i;
        return i == w.size();
    }
    // Chord suffix e.g. Cmaj7, Am7, Gdom7, F#m7b5, Cadd9, Dsus4
    const std::string_view rest = w.substr(i);
    static constexpr std::array<std::string_view, 19> kSuffixes = {{
        "maj", "maj7", "maj9", "min", "min7", "m", "m6", "m7", "m7b5", "m9", "madd9",
        "dom7", "dom9", "dim", "dim7", "aug", "sus", "sus2", "sus4"
    }};
    for (std::string_view suf : kSuffixes) if (rest == suf) return true;
    return rest == "add9" || rest == "halfdim" || rest == "6" || rest == "9";
}

inline void addUniqueSymbol(std::vector<std::string>& out, std::unordered_set<std::string>& seen, std::string_view sym) {
    if (sym.empty() || !isIdentStart(sym[0])) return;
    std::string s(sym);
    if (seen.insert(s).second) out.push_back(std::move(s));
}

// ---- MSSL (.mssl) dictionaries ----
inline const std::unordered_set<std::string_view>& msslKeywords() {
    static const std::unordered_set<std::string_view> s = {
        "shader", "param", "color", "tex", "pixel", "post", "fn", "let", "var", "import", "palette", "out"
    };
    return s;
}

inline const std::unordered_set<std::string_view>& msslFunctions() {
    static const std::unordered_set<std::string_view> s = {
        "sample", "mix", "clamp", "smoothstep", "step", "sin", "cos", "tan", "abs", "floor", "ceil",
        "fract", "mod", "pow", "sqrt", "exp", "log", "min", "max", "length", "dot", "cross", "normalize",
        "reflect", "refract", "vec2", "vec3", "vec4", "rgb", "rgba", "hsv", "with_alpha",
        "sdf_circle", "sdf_box", "sdf_line", "sdf_ring", "ease", "noise", "fbm", "voronoi"
    };
    return s;
}

inline const std::unordered_set<std::string_view>& msslBuiltins() {
    static const std::unordered_set<std::string_view> s = {
        "uv", "pos", "resolution", "time", "global_time", "frame", "src", "alpha",
        "float", "int", "bool", "vec2", "vec3", "vec4", "true", "false", "pi",
        "draw", "layer", "screen", "audio_level", "bass", "mid", "high", "beat"
    };
    return s;
}

// ---- 3D SDF Object (.msobj) dictionaries ----
inline const std::unordered_set<std::string_view>& msobjKeywords() {
    static const std::unordered_set<std::string_view> s = {
        "object", "material",
        "union", "smooth_union", "subtract", "smooth_subtract", "intersect", "smooth_intersect",
        "translate", "rotate", "scale", "repeat", "mirror", "twist", "bend", "displace", "extrude", "revolve"
    };
    return s;
}

inline const std::unordered_set<std::string_view>& msobjFunctions() {
    static const std::unordered_set<std::string_view> s = {
        "box", "rounded_box", "sphere", "cylinder", "torus", "cone", "capsule", "plane",
        "ellipsoid", "octahedron", "hex_prism", "tri_prism", "capped_cone", "round_cone", "link",
        "circle", "rect", "polygon", "star",
        "sin", "cos", "tan", "abs", "sqrt", "pow", "min", "max", "clamp", "mix", "smoothstep",
        "fract", "floor", "ceil", "mod", "exp", "sign", "hash", "noise"
    };
    return s;
}

inline const std::unordered_set<std::string_view>& msobjBuiltins() {
    static const std::unordered_set<std::string_view> s = {
        "time", "global_time", "audio", "bass", "mid", "high", "beat", "pi", "id",
        "color", "style", "glow", "roughness", "metallic", "mat",
        "pbr", "toon", "emissive", "glass", "matte", "metal"
    };
    return s;
}

// ---- 3D SDF Scene (.msscene) dictionaries ----
inline const std::unordered_set<std::string_view>& mssceneKeywords() {
    static const std::unordered_set<std::string_view> s = {
        "scene", "import", "object", "camera3d", "light", "sky", "fog", "place", "group", "material",
        "emitter", "physics", "spring", "kick", "post"
    };
    return s;
}

inline const std::unordered_set<std::string_view>& mssceneFunctions() {
    static const std::unordered_set<std::string_view> s = {
        "sin", "cos", "tan", "abs", "sqrt", "pow", "min", "max", "clamp", "mix", "smoothstep",
        "fract", "floor", "ceil", "mod", "exp", "sign", "hash", "noise",
        "bloom", "vignette", "grain", "contrast", "zoom_blur", "glitch", "grade", "halftone_post", "refract",
        "posterize", "threshold", "chromatic_shift", "blur", "letterbox", "dof", "depth_glow"
    };
    return s;
}

inline const std::unordered_set<std::string_view>& mssceneBuiltins() {
    static const std::unordered_set<std::string_view> s = {
        "time", "global_time", "audio", "bass", "mid", "high", "beat", "pi",
        "kind", "directional", "point", "dir", "pos", "target", "fov", "rot", "scale", "color", "intensity",
        "top", "bottom", "tonemap", "aces", "density",
        "body", "ball", "box", "id", "size", "fixed", "vel", "spin", "mass", "bounce", "friction", "drag", "gravity", "floor", "ceiling", "walls",
        "to", "length", "freq", "damping", "at", "every", "until", "on", "like", "area", "wind", "rate", "burst", "life", "speed", "spread",
        "size_end", "color_end", "glow", "seed", "shape", "disc", "blend", "add", "normal", "focus", "range", "near", "far", "strength", "radius"
    };
    return s;
}

// ---- Theme (.mstyle) dictionaries; the names of the colors come from the theme editor ----
inline const std::unordered_set<std::string_view>& themeKeywords() {
    static const std::unordered_set<std::string_view> s = {"theme", "palette", "colors", "shape", "fonts", "images"};
    return s;
}
inline const std::unordered_set<std::string_view>& themeFunctions() {
    static const std::unordered_set<std::string_view> s = {
        "mix", "lighten", "darken", "saturate", "desaturate", "turn", "alpha", "contrast", "rgb", "hsl"
    };
    return s;
}
inline const std::unordered_set<std::string_view>& themeBuiltins() {
    static const std::unordered_set<std::string_view> s = {
        "author", "version", "about", "rounding", "field_rounding", "tab_rounding", "border", "field_border", "scrollbar",
        "padding", "spacing", "window_opacity", "ui", "code", "fallback", "background", "logo", "shader", "fit", "opacity",
        "cover", "contain", "stretch", "tile", "center"
    };
    return s;
}

} // namespace code_model_detail

/// Tokenizes one line of Wauvio Score or MASL-family code (.masl, .mssl, .msobj, .msscene). `in_block_comment` carries across lines for `/* ... */`.
inline std::vector<TokenSpan> tokenizeLine(CodeLanguage lang, std::string_view line, bool& in_block_comment) {
    using namespace code_model_detail;
    std::vector<TokenSpan> out;
    const std::size_t n = line.size();
    std::size_t i = 0u;

    auto push = [&](std::size_t start, std::size_t len, TokenKind kind) {
        if (len > 0u) out.push_back({start, len, kind});
    };

    if (isMaslFamilyLanguage(lang)) {
        while (i < n) {
            if (in_block_comment) {
                const std::size_t start = i;
                while (i + 1u < n && !(line[i] == '*' && line[i + 1u] == '/')) ++i;
                if (i + 1u < n) {
                    i += 2u;
                    in_block_comment = false;
                } else {
                    i = n;
                }
                push(start, i - start, TokenKind::Comment);
                continue;
            }
            const char c = line[i];
            if (std::isspace(static_cast<unsigned char>(c))) { ++i; continue; }

            if (c == '/' && i + 1u < n && line[i + 1u] == '/') {
                push(i, n - i, TokenKind::Comment);
                break;
            }
            if (c == '/' && i + 1u < n && line[i + 1u] == '*') {
                const std::size_t start = i;
                i += 2u;
                in_block_comment = true;
                while (i + 1u < n && !(line[i] == '*' && line[i + 1u] == '/')) ++i;
                if (i + 1u < n) {
                    i += 2u;
                    in_block_comment = false;
                } else {
                    i = n;
                }
                push(start, i - start, TokenKind::Comment);
                continue;
            }
            if (c == '"') {
                const std::size_t start = i++;
                while (i < n) {
                    if (line[i] == '\\' && i + 1u < n) { i += 2u; continue; }
                    if (line[i] == '"') { ++i; break; }
                    ++i;
                }
                push(start, i - start, TokenKind::String);
                continue;
            }
            if (c == '#' && i + 1u < n && isHexDigit(line[i + 1u])) {
                const std::size_t start = i++;
                while (i < n && isHexDigit(line[i])) ++i;
                push(start, i - start, TokenKind::Color);
                continue;
            }
            if (std::isdigit(static_cast<unsigned char>(c))) {
                const std::size_t start = i++;
                while (i < n && (std::isdigit(static_cast<unsigned char>(line[i])) || line[i] == '.')) ++i;
                // Optional unit suffix: ms, fps, s, beats, beat, bars, bar, b, x (canvas 1920x1080)
                if (i < n && std::isalpha(static_cast<unsigned char>(line[i]))) {
                    const std::size_t ustart = i;
                    while (i < n && std::isalpha(static_cast<unsigned char>(line[i]))) ++i;
                    const std::string_view unit = line.substr(ustart, i - ustart);
                    if (unit != "ms" && unit != "fps" && unit != "s" &&
                        unit != "beats" && unit != "beat" && unit != "bars" && unit != "bar" && unit != "b") {
                        i = ustart;
                    }
                }
                push(start, i - start, TokenKind::Number);
                continue;
            }
            if (isIdentStart(c)) {
                const std::size_t start = i++;
                while (i < n && isIdentChar(line[i])) ++i;
                const std::string_view w = line.substr(start, i - start);
                std::size_t look = i;
                while (look < n && (line[look] == ' ' || line[look] == '\t')) ++look;
                const bool is_param = (look < n && line[look] == ':');
                const bool is_call = (look < n && line[look] == '(');
                const bool is_kw = inSet(w, maslKeywords()) ||
                    (lang == CodeLanguage::Mssl && inSet(w, msslKeywords())) ||
                    (lang == CodeLanguage::MsObj3D && inSet(w, msobjKeywords())) ||
                    (lang == CodeLanguage::MsScene3D && inSet(w, mssceneKeywords())) ||
                    (lang == CodeLanguage::Theme && inSet(w, themeKeywords()));
                const bool is_fn = inSet(w, maslFunctions()) ||
                    (lang == CodeLanguage::Mssl && inSet(w, msslFunctions())) ||
                    (lang == CodeLanguage::MsObj3D && inSet(w, msobjFunctions())) ||
                    (lang == CodeLanguage::MsScene3D && inSet(w, mssceneFunctions())) ||
                    (lang == CodeLanguage::Theme && inSet(w, themeFunctions()));
                const bool is_bi = inSet(w, maslBuiltins()) ||
                    (lang == CodeLanguage::Mssl && inSet(w, msslBuiltins())) ||
                    (lang == CodeLanguage::MsObj3D && inSet(w, msobjBuiltins())) ||
                    (lang == CodeLanguage::MsScene3D && inSet(w, mssceneBuiltins())) ||
                    (lang == CodeLanguage::Theme && inSet(w, themeBuiltins()));
                if (is_kw) push(start, i - start, TokenKind::Keyword);
                else if (inSet(w, maslControls())) push(start, i - start, TokenKind::Control);
                else if (is_fn || is_call) push(start, i - start, TokenKind::Function);
                else if (is_bi) push(start, i - start, TokenKind::Builtin);
                else if (is_param) push(start, i - start, TokenKind::Param);
                else push(start, i - start, TokenKind::Default);
                continue;
            }
            push(i, 1u, TokenKind::Operator);
            ++i;
        }
        return out;
    }

    // ---- Wauvio Score (.wscore) ----
    in_block_comment = false;
    bool line_is_drum_lane = false;
    {
        std::size_t k = 0u;
        while (k < n && (line[k] == ' ' || line[k] == '\t')) ++k;
        const std::size_t ws = k;
        while (k < n && isIdentChar(line[k])) ++k;
        if (k > ws && inSet(line.substr(ws, k - ws), scoreDrumNames())) {
            std::size_t a = k;
            while (a < n && (line[a] == ' ' || line[a] == '\t')) ++a;
            if (a < n && (line[a] == 'X' || line[a] == 'x' || line[a] == 'o' || line[a] == 'g' || line[a] == '.'))
                line_is_drum_lane = true;
        }
    }

    while (i < n) {
        const char c = line[i];
        if (std::isspace(static_cast<unsigned char>(c))) { ++i; continue; }

        if (c == '#') {
            push(i, n - i, TokenKind::Comment);
            break;
        }
        if (c == '"') {
            const std::size_t start = i++;
            while (i < n) {
                if (line[i] == '\\' && i + 1u < n) { i += 2u; continue; }
                if (line[i] == '"') { ++i; break; }
                ++i;
            }
            push(start, i - start, TokenKind::String);
            continue;
        }
        if (c == '@' || c == '!') {
            const std::size_t start = i++;
            while (i < n && isIdentChar(line[i])) ++i;
            push(start, i - start, c == '@' ? TokenKind::Builtin : TokenKind::Control);
            continue;
        }
        if (line_is_drum_lane && (c == 'X' || c == 'x' || c == 'o' || c == 'g' || c == '.')) {
            const std::size_t start = i++;
            while (i < n && (line[i] == 'X' || line[i] == 'x' || line[i] == 'o' || line[i] == 'g' || line[i] == '.')) ++i;
            push(start, i - start, TokenKind::DrumHit);
            continue;
        }
        if (c == '/' && i + 1u < n && std::isdigit(static_cast<unsigned char>(line[i + 1u]))) {
            const std::size_t start = i++;
            while (i < n && (std::isdigit(static_cast<unsigned char>(line[i])) || line[i] == '.' || line[i] == 't' || line[i] == 'b')) ++i;
            push(start, i - start, TokenKind::Number);
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(c))) {
            const std::size_t start = i++;
            while (i < n && (std::isdigit(static_cast<unsigned char>(line[i])) || line[i] == '.')) ++i;
            if (i < n && (line[i] == 's' || line[i] == 'b' || line[i] == 't' ||
                          (line[i] == 'm' && i + 1u < n && line[i + 1u] == 's'))) {
                i += (line[i] == 'm') ? 2u : 1u;
            }
            push(start, i - start, TokenKind::Number);
            continue;
        }
        if (isIdentStart(c)) {
            const std::size_t start = i++;
            while (i < n && (isIdentChar(line[i]) || line[i] == '#')) ++i;
            const std::string_view w = line.substr(start, i - start);
            std::size_t look = i;
            while (look < n && (line[look] == ' ' || line[look] == '\t')) ++look;
            const bool is_param = (look < n && line[look] == '=');
            if (is_param && !inSet(w, scoreFunctions())) {
                push(start, i - start, TokenKind::Param);
            } else if (inSet(w, scoreKeywords())) {
                push(start, i - start, TokenKind::Keyword);
            } else if (inSet(w, scoreFunctions()) && (look < n && line[look] == '(')) {
                push(start, i - start, TokenKind::Function);
            } else if (inSet(w, scoreDrumNames())) {
                push(start, i - start, TokenKind::Builtin);
            } else if (isScoreNoteOrChord(w)) {
                push(start, i - start, TokenKind::NoteChord);
            } else {
                push(start, i - start, TokenKind::Default);
            }
            continue;
        }
        if (c == '~' || c == '|' || c == ':' || c == '=' || c == '*' || c == '{' || c == '}' ||
            c == '(' || c == ')' || c == '[' || c == ']' || c == ',' || c == '-' || c == '+') {
            push(i, 1u, TokenKind::Operator);
            ++i;
            continue;
        }
        ++i;
    }
    return out;
}

/// Extracts user-defined symbol names from a script for same-file & cross-file autocomplete.
inline std::vector<std::string> extractDeclaredSymbols(CodeLanguage lang, std::string_view text) {
    using namespace code_model_detail;
    std::vector<std::string> out;
    std::unordered_set<std::string> seen;

    std::size_t pos = 0u;
    bool in_palette_or_assets = false;
    int brace_depth = 0;

    while (pos < text.size()) {
        std::size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(pos, end - pos);
        pos = (end < text.size()) ? end + 1u : end;

        std::size_t k = 0u;
        while (k < line.size() && std::isspace(static_cast<unsigned char>(line[k]))) ++k;
        if (k >= line.size()) continue;
        if (isMaslFamilyLanguage(lang) && line.substr(k, 2) == "//") continue;
        if (lang == CodeLanguage::WauvioScore && line[k] == '#') continue;

        auto readIdentAt = [&](std::size_t& idx) -> std::string_view {
            while (idx < line.size() && std::isspace(static_cast<unsigned char>(line[idx]))) ++idx;
            const std::size_t st = idx;
            while (idx < line.size() && isIdentChar(line[idx])) ++idx;
            return line.substr(st, idx - st);
        };

        std::size_t idx = k;
        const std::string_view first = readIdentAt(idx);

        if (isMaslFamilyLanguage(lang)) {
            if ((first == "palette" || first == "assets") && line.find('{', idx) != std::string_view::npos) {
                in_palette_or_assets = true;
                brace_depth = 0;
            }
            if (in_palette_or_assets) {
                for (char ch : line) {
                    if (ch == '{') ++brace_depth;
                    else if (ch == '}') --brace_depth;
                }
                std::size_t cidx = k;
                const std::string_view entry = readIdentAt(cidx);
                while (cidx < line.size() && (line[cidx] == ' ' || line[cidx] == '\t')) ++cidx;
                if (!entry.empty() && entry != "palette" && entry != "assets" && cidx < line.size() && line[cidx] == ':')
                    addUniqueSymbol(out, seen, entry);
                if (brace_depth <= 0 && line.find('}') != std::string_view::npos)
                    in_palette_or_assets = false;
            }
            if (first == "let" || first == "var" || first == "rig" || first == "emitter" || first == "fn" || first == "font" ||
                first == "param" || first == "color" || first == "tex" || first == "shader" ||
                first == "object" || first == "material" || first == "scene" || first == "light" || first == "camera3d") {
                const std::string_view sym = readIdentAt(idx);
                if (!sym.empty()) addUniqueSymbol(out, seen, sym);
            }
        } else {
            if (first == "pattern" || first == "section" || first == "groove" ||
                first == "track" || first == "drums" || first == "vocal") {
                addUniqueSymbol(out, seen, readIdentAt(idx));
            }
        }
    }
    return out;
}

/// The line, from 1, that declares `name`, or 0. Names of shots, objects and scenes may be in quotes.
inline int findDeclarationLine(CodeLanguage lang, std::string_view text, std::string_view name) {
    using namespace code_model_detail;
    if (name.empty()) return 0;
    static const std::unordered_set<std::string_view> kMasl = {
        "let", "var", "rig", "emitter", "fn", "font", "shot", "param", "color", "tex", "texture", "shader",
        "object", "material", "scene", "light", "camera3d", "theme", "for"};
    static const std::unordered_set<std::string_view> kScore = {"pattern", "section", "groove", "track", "drums", "vocal"};
    const auto& words = lang == CodeLanguage::WauvioScore ? kScore : kMasl;
    bool comment = false, entries = false;
    int line_no = 0, depth = 0;
    for (std::size_t pos = 0u; pos <= text.size();) {
        const std::size_t end = std::min(text.find('\n', pos), text.size());
        const std::string_view line = text.substr(pos, end - pos);
        pos = end + 1u;
        ++line_no;
        std::string_view before;                // the word before this one
        for (const auto& tok : tokenizeLine(lang, line, comment)) {
            std::string_view word = line.substr(tok.start, tok.len);
            if (tok.kind == TokenKind::Comment) continue;
            if (word == "{" || word == "}") { depth += word == "{" ? 1 : -1; if (depth <= 0) entries = false; }
            if (word.size() > 1u && word.front() == '"') word = word.substr(1u, word.size() - 2u);
            if (word == name && words.count(before)) return line_no;
            if (word == name && entries) {      // "mint: #48E8D2" in a palette or a list of assets
                const auto after = line.find_first_not_of(" \t", tok.start + tok.len);
                if (after != std::string_view::npos && line[after] == ':') return line_no;
            }
            if (word == "palette" || word == "assets") { entries = true; depth = 0; }
            if (!word.empty() && (isIdentStart(word.front()))) before = word;
            else if (word.find_first_not_of(" \t") != std::string_view::npos) before = {};
        }
    }
    return 0;
}

/// "#RGB", "#RRGGBB" or "#RRGGBBAA" as 0 to 1. False if it is none of them.
inline bool parseHexColor(std::string_view s, float (&rgba)[4]) noexcept {
    if (s.empty() || s[0] != '#' || (s.size() != 4u && s.size() != 7u && s.size() != 9u)) return false;
    const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    rgba[3] = 1.0f;
    const bool brief = s.size() == 4u;
    for (std::size_t i = 0u; i < (brief ? 3u : (s.size() - 1u) / 2u); ++i) {
        const int a = digit(s[brief ? i + 1u : i * 2u + 1u]), b = brief ? a : digit(s[i * 2u + 2u]);
        if (a < 0 || b < 0) return false;
        rgba[i] = static_cast<float>(a * 16 + b) / 255.0f;
    }
    return true;
}

/// Computes the identifier/token prefix right before `cursor_pos` (including leading `@` or `!` for Score).
inline std::size_t completionPrefixStart(CodeLanguage lang, std::string_view text, std::size_t cursor_pos) noexcept {
    using namespace code_model_detail;
    std::size_t s = std::min(cursor_pos, text.size());
    while (s > 0u && isIdentChar(text[s - 1u])) --s;
    if (lang == CodeLanguage::WauvioScore && s > 0u && (text[s - 1u] == '@' || text[s - 1u] == '!')) --s;
    return s;
}

/// Collects ranked context-aware autocomplete items for the current cursor position.
inline std::vector<CompletionItem> collectCompletions(CodeLanguage lang,
                                                      std::string_view text,
                                                      std::size_t cursor_pos,
                                                      const std::vector<std::string>& extra_symbols = {},
                                                      const std::vector<std::string>& instrument_names = {},
                                                      std::size_t max_items = 24u) {
    using namespace code_model_detail;
    cursor_pos = std::min(cursor_pos, text.size());
    const std::size_t pstart = completionPrefixStart(lang, text, cursor_pos);
    const std::string_view prefix = text.substr(pstart, cursor_pos - pstart);
    const std::string low_prefix = toLowerAscii(prefix);

    // Inspect text before prefix on the current line for context (e.g., `fx=`, `: `)
    const std::size_t line_start = (pstart == 0u) ? 0u : (text.rfind('\n', pstart - 1u) == std::string_view::npos ? 0u : text.rfind('\n', pstart - 1u) + 1u);
    std::string_view before = text.substr(line_start, pstart - line_start);
    while (!before.empty() && (before.back() == ' ' || before.back() == '\t')) before.remove_suffix(1u);

    std::vector<CompletionItem> candidates;
    auto add = [&](std::string label, std::string insert_text, std::string kind, std::string detail) {
        candidates.push_back({std::move(label), std::move(insert_text), std::move(kind), std::move(detail)});
    };

    if (lang == CodeLanguage::WauvioScore) {
        if (!prefix.empty() && prefix[0] == '@') {
            static constexpr std::array<const char*, 8> kDyns = {{"@ppp", "@pp", "@p", "@mp", "@mf", "@f", "@ff", "@fff"}};
            for (const char* d : kDyns) add(d, d, "dyn", "Dynamic marking");
        } else if (!prefix.empty() && prefix[0] == '!') {
            static constexpr std::array<std::pair<const char*, const char*>, 12> kArts = {{
                {"!stac", "Staccato"}, {"!staccato", "Staccato"}, {"!leg", "Legato"}, {"!legato", "Legato"},
                {"!accent", "Accent"}, {"!marc", "Marcato"}, {"!pizz", "Pizzicato"}, {"!mute", "Muted"},
                {"!whisper", "Vocal whisper"}, {"!hum", "Vocal hum"}, {"!trem", "Tremolo"}, {"!harm", "Harmonic"}
            }};
            for (const auto& [k, d] : kArts) add(k, k, "art", d);
        } else if (!before.empty() && before.back() == ':' &&
                   (before.find("track ") != std::string_view::npos || before.find("drums ") != std::string_view::npos)) {
            for (const auto& inst : instrument_names) add(inst, inst, "inst", "Instrument / drum kit");
        } else if (before.size() >= 3u && before.substr(before.size() - 3u) == "fx=") {
            for (const char* f : {"reverb(decay=2,mix=0.25)", "delay(ms=250,fb=0.3,mix=0.2)", "chorus(rate=0.6,mix=0.25)",
                                  "eq(hp=90,high=2)", "comp(th=-18,ratio=4)", "limiter(ceiling=-1)", "gate(th=-40)",
                                  "sat(drive=4)", "crush(bits=8)", "trem(rate=4,depth=0.4)", "autopan(rate=1,depth=0.5)",
                                  "width(amount=1.3)", "utility(gain=0)", "room(size=0.45,mix=0.14)", "softlimit(0.92)",
                                  "tape(wow=7,flutter=2.5,drive=8)", "vinyl(crackle=0.4,pops=0.3)",
                                  "shimmer(amount=0.5,mix=0.35)", "deess(amount=8,freq=5000)", "transient(attack=6,sustain=0)"}) {
                std::string_view sv(f);
                add(std::string(sv.substr(0, sv.find('('))), f, "fx", f);
            }
        } else {
            for (const auto& sym : extractDeclaredSymbols(lang, text)) add(sym, sym, "sym", "Declared in score");
            for (const auto& sym : extra_symbols) add(sym, sym, "sym", "Imported / project symbol");
            for (std::string_view kw : scoreKeywords()) add(std::string(kw), std::string(kw), "kw", "Score keyword");
            for (std::string_view fn : scoreFunctions()) {
                std::string name(fn);
                add(name, name + "(", "fx", "Effect / Euclidean helper");
            }
            for (std::string_view dr : scoreDrumNames()) add(std::string(dr), std::string(dr), "drum", "Drum lane");
            for (const auto& inst : instrument_names) add(inst, inst, "inst", "Instrument / kit");
        }
    } else {
        // MASL 1.0 suite (.masl, .mssl, .msobj, .msscene)
        for (const auto& sym : extractDeclaredSymbols(lang, text)) add(sym, sym, "sym", "Declared in current file");
        for (const auto& sym : extra_symbols) add(sym, sym, "mod", "Symbol from another open tab");
        for (std::string_view ct : maslControls()) add(std::string(ct), std::string(ct), "ctrl", "Control flow");

        if (lang == CodeLanguage::Mssl) {
            for (std::string_view kw : msslKeywords()) add(std::string(kw), std::string(kw), "kw", "MSSL keyword");
            for (std::string_view fn : msslFunctions()) add(std::string(fn), std::string(fn), "fn", "MSSL builtin function");
            for (std::string_view bi : msslBuiltins()) add(std::string(bi), std::string(bi), "var", "MSSL builtin / uniform");
        } else if (lang == CodeLanguage::MsObj3D) {
            for (std::string_view kw : msobjKeywords()) add(std::string(kw), std::string(kw), "kw", "3D SDF object keyword");
            for (std::string_view fn : msobjFunctions()) add(std::string(fn), std::string(fn), "fn", "3D SDF primitive / helper");
            for (std::string_view bi : msobjBuiltins()) add(std::string(bi), std::string(bi), "var", "3D SDF builtin / material");
        } else if (lang == CodeLanguage::MsScene3D) {
            for (std::string_view kw : mssceneKeywords()) add(std::string(kw), std::string(kw), "kw", "3D SDF scene keyword");
            for (std::string_view fn : mssceneFunctions()) add(std::string(fn), std::string(fn), "fn", "3D SDF camera / light helper");
            for (std::string_view bi : mssceneBuiltins()) add(std::string(bi), std::string(bi), "var", "3D SDF scene builtin");
        } else if (lang == CodeLanguage::Theme) {
            candidates.erase(std::remove_if(candidates.begin(), candidates.end(), [](const auto& c) { return c.kind == "ctrl"; }), candidates.end());
            for (std::string_view kw : themeKeywords()) add(std::string(kw), std::string(kw), "kw", "Part of a theme");
            for (std::string_view fn : themeFunctions()) add(std::string(fn), std::string(fn) + "(", "fn", "Makes a color");
            for (std::string_view bi : themeBuiltins()) add(std::string(bi), std::string(bi), "var", "Setting");
        } else {
            for (std::string_view kw : maslKeywords()) add(std::string(kw), std::string(kw), "kw", "MASL declaration keyword");
            static constexpr std::array<std::pair<const char*, const char*>, 23> kSnippets = {{
                {"rect", "rect(x, y, w, h, fill: )"},
                {"rounded_rect", "rounded_rect(x, y, w, h, r: 12, fill: )"},
                {"gradient_rect", "gradient_rect(0, 0, width, height, stops: (#000 @ 0.0, #222 @ 1.0), angle: 90)"},
                {"radial_gradient", "radial_gradient(cx, cy, r, stops: (#FFF @ 0.0, #000 @ 1.0))"},
                {"circle", "circle(cx, cy, r: 80, fill: )"},
                {"line", "line(x0, y0, x1, y1, width: 3, color: )"},
                {"text", "text(\"\", width * 0.5, height * 0.5, size: 64, align: center, valign: middle, color: )"},
                {"shader_rect", "shader_rect(0, 0, width, height, \"bg.mssl\", p0: 0, p1: global_time)"},
                {"shader", "shader(\"fx.mssl\", p0: 0.5, p1: global_time)"},
                {"spring", "spring(time, 3.0, 0.5); in physics: spring(a, b, length: 100, freq: 2, damping: 0.1)"},
                {"emitter", "emitter(x, y, rate: 60, life: (0.5, 1), speed: (100, 200), spread: 30, gravity: 400, size: 5, color: )"},
                {"physics", "physics(gravity: 1200, floor: height) { let a = ball(x, y, 30) }"},
                {"ball", "ball(x, y, r, vx: 0, vy: 0, bounce: 0.5), inside of physics"},
                {"box", "box(x, y, w, h, angle: 0), inside of physics; x and y are its middle"},
                {"kick", "kick(a, at: 1 bar, every: 1 bar, vy: -800), inside of physics"},
                {"body_x", "body_x(a), where a body of physics is now"},
                {"scene3d", "scene3d(0, 0, width, height, \"stage.msscene\")"},
                {"ease", "ease(clamp(time, 0.0, 1.0), quint_out)"},
                {"bezier", "bezier((x0, y0), (cx, cy), (x1, y1), ...) draws; ease bezier(x1, y1, x2, y2) eases"},
                {"pulse", "pulse(global_time, kicks, 0.14)"},
                {"since_last", "since_last(global_time, kicks)"},
                {"load_csv", "load_csv(\"data.csv\", col: \"t\")"},
                {"load_srt", "load_srt(\"subs.srt\", col: \"text\")"},
            }};
            std::unordered_set<std::string_view> has_snippet;
            for (const auto& [lbl, sig] : kSnippets) {
                has_snippet.insert(lbl);
                add(lbl, lbl, "fn", sig);
            }
            for (std::string_view fn : maslFunctions()) {
                if (has_snippet.find(fn) != has_snippet.end()) continue;
                add(std::string(fn), std::string(fn), "fn", "MASL 1.0 builtin function");
            }
            for (std::string_view bi : maslBuiltins()) add(std::string(bi), std::string(bi), "var", "MASL builtin / constant");
        }
    }

    // Score & deduplicate matches
    struct Ranked { int rank; CompletionItem item; };
    std::vector<Ranked> ranked;
    std::unordered_set<std::string> seen_labels;
    for (auto& c : candidates) {
        if (!seen_labels.insert(c.label).second) continue;
        if (low_prefix.empty()) {
            ranked.push_back({1, std::move(c)});
            continue;
        }
        const std::string low_lbl = toLowerAscii(c.label);
        if (low_lbl == low_prefix) continue; // exact match already typed
        if (low_lbl.rfind(low_prefix, 0) == 0) {
            ranked.push_back({0, std::move(c)});
        } else if (low_prefix.size() >= 2u && low_lbl.find(low_prefix) != std::string::npos) {
            ranked.push_back({2, std::move(c)});
        }
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const Ranked& a, const Ranked& b) {
        if (a.rank != b.rank) return a.rank < b.rank;
        return a.item.label < b.item.label;
    });

    std::vector<CompletionItem> result;
    const std::size_t count = std::min(max_items, ranked.size());
    result.reserve(count);
    for (std::size_t i = 0u; i < count; ++i) result.push_back(std::move(ranked[i].item));
    return result;
}

// ---- IDE Editing Helpers (auto-closing pairs & multi-line indent/unindent) ----

inline char matchingCloseChar(char open) noexcept {
    switch (open) {
        case '{': return '}';
        case '(': return ')';
        case '[': return ']';
        case '"': return '"';
        default:  return '\0';
    }
}

inline bool shouldAutoClose(char open, std::string_view text, std::size_t cursor_pos) noexcept {
    if (matchingCloseChar(open) == '\0') return false;
    cursor_pos = std::min(cursor_pos, text.size());
    const bool at_end = (cursor_pos >= text.size());
    const char next = at_end ? '\0' : text[cursor_pos];
    const auto isCloseBoundary = [](char c) noexcept {
        return c == '\0' || c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
               c == ')' || c == ']' || c == '}' || c == ',' || c == ';' || c == ':' || c == '|';
    };
    if (open == '"') {
        if (cursor_pos > 0u) {
            const char prev = text[cursor_pos - 1u];
            if (prev == '\\' || prev == '"' || code_model_detail::isIdentChar(prev)) return false;
        }
        // Count unescaped double quotes before cursor on the current line; don't auto-close if closing an open string.
        std::size_t line_start = text.rfind('\n', cursor_pos > 0u ? cursor_pos - 1u : 0u);
        line_start = (line_start == std::string_view::npos || cursor_pos == 0u) ? 0u : line_start + 1u;
        int quotes = 0;
        for (std::size_t i = line_start; i < cursor_pos; ++i) {
            if (text[i] == '\\') { ++i; continue; }
            if (text[i] == '"') ++quotes;
        }
        if ((quotes % 2) != 0) return false;
        if (next == '"') return false;
        return isCloseBoundary(next);
    }
    return isCloseBoundary(next);
}

struct IndentEditResult {
    std::string text;
    int sel_start = 0;
    int sel_end = 0;
    int cursor = 0;
    bool changed = false;
};

inline IndentEditResult indentLines(std::string_view text, int sel_start, int sel_end, int cursor, int spaces = 4) {
    IndentEditResult res;
    res.text.assign(text);
    res.sel_start = sel_start;
    res.sel_end = sel_end;
    res.cursor = cursor;
    if (spaces <= 0) return res;

    const int len = static_cast<int>(text.size());
    sel_start = std::clamp(sel_start, 0, len);
    sel_end = std::clamp(sel_end, 0, len);
    cursor = std::clamp(cursor, 0, len);
    const bool forward = (sel_end >= sel_start);
    const int lo = std::min(sel_start, sel_end);
    int hi = std::max(sel_start, sel_end);

    int block_start = lo;
    while (block_start > 0 && text[static_cast<std::size_t>(block_start - 1)] != '\n') --block_start;
    int block_end = hi;
    // Standard IDE rule: if selection ends at column 0 right after a newline, don't indent that trailing line.
    if (hi > lo && hi > 0 && text[static_cast<std::size_t>(hi - 1)] == '\n') {
        block_end = hi - 1;
    }

    const std::string pad(static_cast<std::size_t>(spaces), ' ');
    std::string out;
    out.reserve(text.size() + 64u);
    out.append(text.data(), static_cast<std::size_t>(block_start));

    int line_start = block_start;
    int inserted_before_lo = 0;
    int inserted_total = 0;
    while (line_start <= block_end) {
        out.append(pad);
        if (line_start <= lo) inserted_before_lo += spaces;
        inserted_total += spaces;

        const std::size_t nl = text.find('\n', static_cast<std::size_t>(line_start));
        if (nl == std::string_view::npos) {
            out.append(text.data() + line_start, text.size() - static_cast<std::size_t>(line_start));
            line_start = len + 1;
            break;
        }
        const int next_start = static_cast<int>(nl) + 1;
        out.append(text.data() + line_start, static_cast<std::size_t>(next_start - line_start));
        line_start = next_start;
        if (line_start > block_end) break;
    }
    if (line_start <= len) {
        out.append(text.data() + line_start, text.size() - static_cast<std::size_t>(line_start));
    }

    res.text = std::move(out);
    res.changed = (inserted_total > 0);
    const int new_lo = lo + inserted_before_lo;
    const int new_hi = hi + inserted_total;
    if (forward) {
        res.sel_start = new_lo;
        res.sel_end = new_hi;
        res.cursor = (cursor == lo) ? new_lo : new_hi;
    } else {
        res.sel_start = new_hi;
        res.sel_end = new_lo;
        res.cursor = (cursor == hi) ? new_hi : new_lo;
    }
    return res;
}

inline IndentEditResult unindentLines(std::string_view text, int sel_start, int sel_end, int cursor, int spaces = 4) {
    IndentEditResult res;
    res.text.assign(text);
    res.sel_start = sel_start;
    res.sel_end = sel_end;
    res.cursor = cursor;
    if (spaces <= 0) return res;

    const int len = static_cast<int>(text.size());
    sel_start = std::clamp(sel_start, 0, len);
    sel_end = std::clamp(sel_end, 0, len);
    cursor = std::clamp(cursor, 0, len);
    const bool has_sel = (sel_start != sel_end);
    const bool forward = (sel_end >= sel_start);
    const int lo = has_sel ? std::min(sel_start, sel_end) : cursor;
    const int hi = has_sel ? std::max(sel_start, sel_end) : cursor;

    int block_start = lo;
    while (block_start > 0 && text[static_cast<std::size_t>(block_start - 1)] != '\n') --block_start;
    int block_end = hi;
    if (hi > lo && hi > 0 && text[static_cast<std::size_t>(hi - 1)] == '\n') {
        block_end = hi - 1;
    }

    std::string out;
    out.reserve(text.size());
    out.append(text.data(), static_cast<std::size_t>(block_start));

    int line_start = block_start;
    int removed_before_lo = 0;
    int removed_before_hi = 0;
    int removed_before_cur = 0;
    bool any_changed = false;

    while (line_start <= block_end) {
        int remove_n = 0;
        if (line_start < len && text[static_cast<std::size_t>(line_start)] == '\t') {
            remove_n = 1;
        } else {
            while (remove_n < spaces && line_start + remove_n < len &&
                   text[static_cast<std::size_t>(line_start + remove_n)] == ' ') {
                ++remove_n;
            }
        }
        if (remove_n > 0) {
            any_changed = true;
            const auto overlap = [&](int pos) {
                if (pos <= line_start) return 0;
                return std::min(remove_n, pos - line_start);
            };
            removed_before_lo += overlap(lo);
            removed_before_hi += overlap(hi);
            removed_before_cur += overlap(cursor);
        }

        const std::size_t nl = text.find('\n', static_cast<std::size_t>(line_start));
        if (nl == std::string_view::npos) {
            out.append(text.data() + line_start + remove_n,
                       text.size() - static_cast<std::size_t>(line_start + remove_n));
            line_start = len + 1;
            break;
        }
        const int next_start = static_cast<int>(nl) + 1;
        out.append(text.data() + line_start + remove_n,
                   static_cast<std::size_t>(next_start - (line_start + remove_n)));
        line_start = next_start;
        if (line_start > block_end) break;
    }
    if (line_start <= len) {
        out.append(text.data() + line_start, text.size() - static_cast<std::size_t>(line_start));
    }

    if (!any_changed) return res;
    res.text = std::move(out);
    res.changed = true;
    const int new_lo = std::max(0, lo - removed_before_lo);
    const int new_hi = std::max(new_lo, hi - removed_before_hi);
    res.cursor = std::max(0, cursor - removed_before_cur);
    if (!has_sel) {
        res.sel_start = res.cursor;
        res.sel_end = res.cursor;
    } else if (forward) {
        res.sel_start = new_lo;
        res.sel_end = new_hi;
    } else {
        res.sel_start = new_hi;
        res.sel_end = new_lo;
    }
    return res;
}

} // namespace melovio::ui

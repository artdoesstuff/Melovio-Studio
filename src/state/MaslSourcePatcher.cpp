#include "MaslSourcePatcher.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace melovio::state {

namespace {

bool isIdentStart(char c) noexcept {
    return std::isalpha(static_cast<unsigned char>(c)) != 0 || c == '_';
}

bool isIdentChar(char c) noexcept {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

bool isSpace(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

bool isHorizSpace(char c) noexcept {
    return c == ' ' || c == '\t';
}

bool isRecognizedDrawFn(std::string_view name) noexcept {
    static constexpr std::array<std::string_view, 24> kDrawFns = {
        "rect", "rounded_rect", "circle", "line", "text", "gradient_rect", "shader_rect", "scene3d",
        "star", "poly", "arc", "radial_gradient", "blit", "mist", "sunburst", "stripes", "halftone", "grid_pattern", "scanlines",
        "rings_pattern", "polygon", "bezier", "particles", "emitter"
    };
    for (std::string_view fn : kDrawFns) {
        if (name == fn) return true;
    }
    return false;
}

std::string trimCopy(std::string_view sv) {
    while (!sv.empty() && isSpace(sv.front())) sv.remove_prefix(1);
    while (!sv.empty() && isSpace(sv.back())) sv.remove_suffix(1);
    return std::string(sv);
}

void trimSpan(const std::string& src, std::size_t& s, std::size_t& e) {
    while (s < e && isSpace(src[s])) ++s;
    while (e > s && isSpace(src[e - 1])) --e;
}

int countLinesUpTo(const std::string& src, std::size_t pos) {
    int line = 1;
    const std::size_t lim = std::min(pos, src.size());
    for (std::size_t i = 0u; i < lim; ++i) {
        if (src[i] == '\n') ++line;
    }
    return line;
}

std::size_t lineStartOffset(const std::string& src, std::size_t pos) {
    std::size_t i = std::min(pos, src.size());
    while (i > 0u && src[i - 1] != '\n') --i;
    return i;
}

std::string leadingIndentAt(const std::string& src, std::size_t pos) {
    const std::size_t ls = lineStartOffset(src, pos);
    std::size_t i = ls;
    while (i < src.size() && isHorizSpace(src[i])) ++i;
    return src.substr(ls, i - ls);
}

std::size_t findLineOffset(const std::string& src, int line_1based) {
    if (line_1based <= 1) return 0u;
    std::size_t at = 0u;
    for (int line = 1; line < line_1based; ++line) {
        at = src.find('\n', at);
        if (at == std::string::npos) return src.size();
        ++at;
    }
    return at;
}

// Advances past a string literal starting at src[i] == '"'. Returns index after closing quote (or src.size()).
std::size_t skipString(const std::string& src, std::size_t i) {
    ++i;
    while (i < src.size()) {
        if (src[i] == '\\' && i + 1u < src.size()) {
            i += 2u;
            continue;
        }
        if (src[i] == '"') return i + 1u;
        ++i;
    }
    return i;
}

// Advances past line or block comment if present at i. Returns true if skipped.
bool skipComment(const std::string& src, std::size_t& i) {
    if (i + 1u >= src.size()) return false;
    if (src[i] == '/' && src[i + 1u] == '/') {
        i += 2u;
        while (i < src.size() && src[i] != '\n') ++i;
        return true;
    }
    if (src[i] == '/' && src[i + 1u] == '*') {
        i += 2u;
        while (i + 1u < src.size() && !(src[i] == '*' && src[i + 1u] == '/')) ++i;
        i = (i + 1u < src.size()) ? i + 2u : src.size();
        return true;
    }
    return false;
}

std::size_t findMatchingDelim(const std::string& src, std::size_t open_pos, char open_ch, char close_ch) {
    if (open_pos >= src.size() || src[open_pos] != open_ch) return std::string::npos;
    int depth = 1;
    std::size_t i = open_pos + 1u;
    while (i < src.size()) {
        if (skipComment(src, i)) continue;
        if (src[i] == '"') {
            i = skipString(src, i);
            continue;
        }
        if (src[i] == open_ch) ++depth;
        else if (src[i] == close_ch) {
            --depth;
            if (depth == 0) return i;
        }
        ++i;
    }
    return std::string::npos;
}

bool parseFloatExact(std::string_view sv, float& out) {
    const std::string s = trimCopy(sv);
    if (s.empty()) return false;
    char* end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    if (end != s.c_str() + s.size() || !std::isfinite(v)) return false;
    out = v;
    return true;
}

bool parseHexColor(std::string_view sv, float rgba[4]) {
    const std::string s = trimCopy(sv);
    if (s.size() < 4u || s[0] != '#') return false;
    const std::string_view hex(s.data() + 1, s.size() - 1u);
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    for (char c : hex) {
        if (hexVal(c) < 0) return false;
    }
    if (hex.size() == 3u) {
        for (int i = 0; i < 3; ++i) {
            const int d = hexVal(hex[static_cast<std::size_t>(i)]);
            rgba[i] = static_cast<float>(d * 17) / 255.0f;
        }
        rgba[3] = 1.0f;
        return true;
    }
    if (hex.size() == 6u || hex.size() == 8u) {
        const int comps = static_cast<int>(hex.size() / 2u);
        for (int i = 0; i < comps; ++i) {
            const int hi = hexVal(hex[static_cast<std::size_t>(i * 2)]);
            const int lo = hexVal(hex[static_cast<std::size_t>(i * 2 + 1)]);
            rgba[i] = static_cast<float>(hi * 16 + lo) / 255.0f;
        }
        if (comps == 3) rgba[3] = 1.0f;
        return true;
    }
    return false;
}

bool parseStringLiteral(std::string_view sv, std::string& out) {
    const std::string s = trimCopy(sv);
    if (s.size() < 2u || s.front() != '"' || s.back() != '"') return false;
    out.clear();
    out.reserve(s.size() - 2u);
    for (std::size_t i = 1u; i + 1u < s.size(); ++i) {
        if (s[i] == '\\' && i + 2u < s.size()) {
            const char next = s[i + 1u];
            if (next == '"') out.push_back('"');
            else if (next == '\\') out.push_back('\\');
            else if (next == 'n') out.push_back('\n');
            else if (next == 't') out.push_back('\t');
            else out.push_back(next);
            ++i;
            continue;
        }
        if (s[i] == '"') return false;
        out.push_back(s[i]);
    }
    return true;
}

bool parseDimRatio(std::string_view sv, char& axis, float& ratio) {
    const std::string s = trimCopy(sv);
    if (s == "width") {
        axis = 'w';
        ratio = 1.0f;
        return true;
    }
    if (s == "height") {
        axis = 'h';
        ratio = 1.0f;
        return true;
    }
    const std::size_t star = s.find('*');
    if (star == std::string::npos || s.find('*', star + 1u) != std::string::npos) return false;
    const std::string lhs = trimCopy(std::string_view(s).substr(0u, star));
    const std::string rhs = trimCopy(std::string_view(s).substr(star + 1u));
    float k = 0.0f;
    if (lhs == "width" && parseFloatExact(rhs, k)) {
        axis = 'w';
        ratio = k;
        return true;
    }
    if (rhs == "width" && parseFloatExact(lhs, k)) {
        axis = 'w';
        ratio = k;
        return true;
    }
    if (lhs == "height" && parseFloatExact(rhs, k)) {
        axis = 'h';
        ratio = k;
        return true;
    }
    if (rhs == "height" && parseFloatExact(lhs, k)) {
        axis = 'h';
        ratio = k;
        return true;
    }
    return false;
}

bool parseWithAlphaHex(std::string_view sv, float rgba[4]) {
    const std::string s = trimCopy(sv);
    constexpr std::string_view kPrefix = "with_alpha";
    if (s.rfind(kPrefix, 0) != 0) return false;
    std::size_t p = kPrefix.size();
    while (p < s.size() && isSpace(s[p])) ++p;
    if (p >= s.size() || s[p] != '(' || s.back() != ')') return false;
    const std::string inner = s.substr(p + 1u, s.size() - p - 2u);
    const std::size_t comma = inner.find(',');
    if (comma == std::string::npos || inner.find(',', comma + 1u) != std::string::npos) return false;
    const std::string col_part = trimCopy(std::string_view(inner).substr(0u, comma));
    const std::string a_part = trimCopy(std::string_view(inner).substr(comma + 1u));
    float a = 1.0f;
    if (!parseHexColor(col_part, rgba) || !parseFloatExact(a_part, a)) return false;
    rgba[3] = std::clamp(a, 0.0f, 1.0f);
    return true;
}

void classifyArgValue(MaslParsedArg& arg) {
    float f = 0.0f;
    if (parseFloatExact(arg.raw_value, f)) {
        arg.is_numeric = true;
        arg.numeric_val = f;
        return;
    }
    char axis = '\0';
    float ratio = 0.0f;
    if (parseDimRatio(arg.raw_value, axis, ratio)) {
        arg.is_dim_ratio = true;
        arg.dim_axis = axis;
        arg.dim_ratio = ratio;
        return;
    }
    if (parseHexColor(arg.raw_value, arg.rgba)) {
        arg.is_color = true;
        arg.color_uses_with_alpha = false;
        return;
    }
    if (parseWithAlphaHex(arg.raw_value, arg.rgba)) {
        arg.is_color = true;
        arg.color_uses_with_alpha = true;
        return;
    }
    std::string str;
    if (parseStringLiteral(arg.raw_value, str)) {
        arg.is_string = true;
        arg.string_val = std::move(str);
    }
}

std::string formatFloatFixedTrim(float v, int decimals) {
    if (std::fabs(v) < 1e-6f) return "0";
    char fmt[16];
    std::snprintf(fmt, sizeof(fmt), "%%.%df", std::clamp(decimals, 0, 6));
    char buf[64];
    std::snprintf(buf, sizeof(buf), fmt, v);
    std::string s(buf);
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    if (s == "-0") s = "0";
    return s;
}

} // namespace

int ParsedMaslCall::positionIndex() const {
    if (fn_name == "text" || fn_name == "blit") return 1;
    if (fn_name == "polygon" || fn_name == "bezier" || fn_name == "particles") return -1;
    return 0;
}

bool ParsedMaslCall::hasSize() const {
    const int at = positionIndex();
    if (at < 0 || fn_name == "emitter" || fn_name == "circle" || fn_name == "line" || fn_name == "text" || fn_name == "star" || fn_name == "poly" || fn_name == "arc" ||
        fn_name == "radial_gradient") return false;
    return positional(static_cast<std::size_t>(at) + 3u) != nullptr;
}

const MaslParsedArg* ParsedMaslCall::positional(std::size_t pos_idx) const {
    std::size_t cur = 0u;
    for (const auto& a : args) {
        if (a.key.empty()) {
            if (cur == pos_idx) return &a;
            ++cur;
        }
    }
    return nullptr;
}

const MaslParsedArg* ParsedMaslCall::named(std::string_view key) const {
    for (const auto& a : args) {
        if (a.key == key) return &a;
    }
    return nullptr;
}

const MaslParsedArg* ParsedMaslCall::namedOrPositional(std::string_view key, std::size_t pos_idx) const {
    if (const auto* n = named(key)) return n;
    return positional(pos_idx);
}

const std::vector<MaslPreset>& maslPresetCatalog() {
    static const std::vector<MaslPreset> kCatalog = {
        {"pulse_circle",      "Pulse Circle",           "Shapes",     "Centered glowing circle with mint-cyan stroke", false},
        {"accent_card",       "Accent Card",            "Shapes",     "Rounded dark slate card with soft violet border", false},
        {"solid_rect",        "Solid Rect",             "Shapes",     "Solid mint-cyan rectangle", false},
        {"accent_line",       "Accent Line",            "Shapes",     "Horizontal amber-gold rule", false},
        {"star",              "Star",                   "Shapes",     "Yellow star", false},
        {"beat_ring",         "Ring on the Beat",       "Shapes",     "A ring that jumps with every beat of the song", false},
        {"level_bars",        "Bars of the Song",       "Shapes",     "Three bars for the low, middle and high sounds", false},
        {"title_block",       "Title Block",            "Typography", "Centered display heading text", false},
        {"backdrop_gradient", "Backdrop Gradient",      "Background", "Full-canvas diagonal studio gradient", true},
        {"sunburst",          "Sunburst",               "Background", "Rays that turn slowly", true},
        {"grid",              "Grid",                   "Background", "Fine lines over the whole picture", true},
        {"sparks",            "Floating Lights",        "Background", "Small lights that rise", true},
        {"confetti",          "Confetti",               "Background", "Paper that falls and turns", true},
        {"fountain",          "Fountain",               "Particles",  "Drops that shoot up and fall back", false},
        {"embers",            "Embers",                 "Particles",  "Glowing dots that rise", false},
        {"snow",              "Snow",                   "Particles",  "Falls over the whole picture", true},
        {"burst",             "Burst on the Beat",      "Particles",  "Sparks fly out with every beat", false},
        {"paper_cannon",      "Paper Cannon",           "Particles",  "Confetti shoots up with every bar and falls to the ground", false},
        {"falling_balls",     "Falling Balls",          "Physics",    "Balls that fall, bounce and push each other", true},
        {"ball_on_spring",    "Ball on a Spring",       "Physics",    "Swings, and gets a push with every bar", false},
        {"box_tower",         "Tower That Falls",       "Physics",    "A ball knocks over a stack of boxes", true},
        {"shader_layer",      "Shader Layer (.mssl)",   "Shaders",    "Embedded MSSL custom shader panel", false},
        {"scene3d_layer",     "3D Scene (.msscene)",    "3D",         "Full-canvas procedural SDF 3D scene", true},
    };
    return kCatalog;
}

std::string formatMaslPreset(std::size_t preset_index,
                             float canvas_x,
                             float canvas_y,
                             float canvas_w,
                             float canvas_h) {
    const float cw = std::max(1.0f, canvas_w);
    const float ch = std::max(1.0f, canvas_h);
    const float cx = std::round(std::clamp(canvas_x, 0.0f, cw));
    const float cy = std::round(std::clamp(canvas_y, 0.0f, ch));

    auto boxTopLeft = [&](float w, float h, float& ox, float& oy) {
        ox = std::round(std::clamp(cx - w * 0.5f, 0.0f, std::max(0.0f, cw - w)));
        oy = std::round(std::clamp(cy - h * 0.5f, 0.0f, std::max(0.0f, ch - h)));
    };

    const auto& cat = maslPresetCatalog();
    if (preset_index >= cat.size()) return {};
    const std::string_view id = cat[preset_index].id;

    if (id == "pulse_circle") {
        return "circle(" + formatMaslNumber(cx) + ", " + formatMaslNumber(cy) +
               ", r: 120, fill: with_alpha(#38D9C8, 0.35), stroke: #38D9C8, stroke_width: 3)";
    }
    if (id == "accent_card") {
        float x = 0.0f, y = 0.0f;
        boxTopLeft(280.0f, 140.0f, x, y);
        return "rounded_rect(" + formatMaslNumber(x) + ", " + formatMaslNumber(y) +
               ", 280, 140, r: 16, fill: with_alpha(#1A1C22, 0.90), stroke: #9678FF, stroke_width: 2.5)";
    }
    if (id == "solid_rect") {
        float x = 0.0f, y = 0.0f;
        boxTopLeft(220.0f, 120.0f, x, y);
        return "rect(" + formatMaslNumber(x) + ", " + formatMaslNumber(y) + ", 220, 120, fill: #38D9C8)";
    }
    if (id == "title_block") {
        return "text(\"TITLE\", " + formatMaslNumber(cx) + ", " + formatMaslNumber(cy) +
               ", size: 72, align: center, valign: middle, color: #ECEFF5)";
    }
    if (id == "accent_line") {
        const float x0 = std::round(std::clamp(cx - 120.0f, 0.0f, cw));
        const float x1 = std::round(std::clamp(cx + 120.0f, 0.0f, cw));
        return "line(" + formatMaslNumber(x0) + ", " + formatMaslNumber(cy) + ", " +
               formatMaslNumber(x1) + ", " + formatMaslNumber(cy) + ", width: 4, color: #F2B84B)";
    }
    if (id == "backdrop_gradient") {
        return "gradient_rect(0, 0, width, height, stops: (#0B0C0F @ 0.0, #1A1C22 @ 1.0), angle: 135)";
    }
    const std::string at = formatMaslNumber(cx) + ", " + formatMaslNumber(cy);
    if (id == "star") return "star(" + at + ", 90, 40, points: 5, fill: #FFD93D)";
    if (id == "beat_ring") return "circle(" + at + ", 120 + 40 * beat, stroke: #38D9C8, stroke_width: 6)";
    if (id == "level_bars") {
        float x = 0.0f, y = 0.0f;
        boxTopLeft(260.0f, 240.0f, x, y);
        const std::string bottom = formatMaslNumber(y + 240.0f);
        return "for i in 0..3 { let level = i == 0 ? bass : i == 1 ? audio_mid : audio_high  rounded_rect(" + formatMaslNumber(x) +
               " + i * 90, " + bottom + " - 20 - 220 * level, 80, 20 + 220 * level, r: 10, fill: #38D9C8) }";
    }
    if (id == "sunburst") return "sunburst(0, 0, width, height, cx: " + formatMaslNumber(cw * 0.5f) + ", cy: " + formatMaslNumber(ch * 0.5f) +
                                 ", rays: 16, rot: time * 10, color_a: #2A3350, color_b: #1B2138)";
    if (id == "grid") return "grid_pattern(0, 0, width, height, cell: 80, color: #FFFFFF18, major_color: #FFFFFF30)";
    if (id == "sparks") return "particles(90, seed: 4, x: 0, y: 0, w: width, h: height, vx: 0, vy: -60, size: 5, t: time, color: #FFD9A0, shape: circle)";
    if (id == "confetti") return "particles(120, seed: 7, x: 0, y: 0, w: width, h: height, vx: 20, vy: 140, size: 9, t: time, color: #FF6B6B, color_b: #4D96FF, shape: confetti)";
    if (id == "fountain") return "emitter(" + at + ", rate: 120, life: (0.9, 1.5), speed: (500, 760), spread: 9, gravity: 1100, size: (4, 9), size_end: 2, color: #7FE7FF, color_end: #3D7BFF)";
    if (id == "embers") return "emitter(" + at + ", rate: 60, w: 240, life: (1, 2.4), speed: (60, 240), spread: 20, gravity: -60, sway: 22, size: (8, 22), size_end: 0, shape: glow, color: #FFB347, color_end: #FF4D2E)";
    if (id == "snow") return "emitter(width / 2, -20, at: -8s, rate: 50, w: width * 1.2, life: (6, 9), angle: 90, speed: (140, 260), spread: 8, sway: 30, size: (3, 8), shape: circle, color: #FFFFFF, color_end: #FFFFFF60)";
    if (id == "burst") return "emitter(" + at + ", burst: 48, every: 1 beat, life: (0.4, 0.9), speed: (300, 1000), spread: 180, drag: 3, size: (4, 9), shape: spark, color: #FFF1B8, color_end: #FF6B9D)";
    if (id == "paper_cannon") return "emitter(" + at + ", burst: 90, every: 1 bar, life: (2.2, 3.4), speed: (700, 1250), spread: 16, gravity: 900, drag: 0.8, sway: 20, spin: (-360, 360), size: (7, 13), shape: confetti, floor: height - 20, color: hsl(particle * 47, 0.85, 0.62))";
    if (id == "falling_balls") return "group { let first = body_count()  physics(gravity: 1400, floor: height, left: 0, right: width, bounce: 0.6) { for i in 0..14 { ball(width * (0.15 + 0.7 * rand(i + 3)), -60 - i * 110, 34) } }  "
                                      "for i in 0..14 { circle(body_x(first + i), body_y(first + i), r: 34, fill: hsl(i * 26, 0.75, 0.62)) } }";
    if (id == "ball_on_spring") {
        const std::string x = formatMaslNumber(cx), y = formatMaslNumber(cy), top = formatMaslNumber(std::max(0.0f, cy - 200.0f));
        return "group { let first = body_count()  physics(gravity: 900) { let b = ball(" + x + " + 90, " + y + ", 36)  spring(b, x: " + x + ", y: " + top + ", length: 160, freq: 1.4, damping: 0.08)  kick(b, at: 1 bar, every: 1 bar, vx: 700) }  "
               "line(" + x + ", " + top + ", body_x(first), body_y(first), width: 3, color: #ECEFF5)  circle(body_x(first), body_y(first), r: 36, fill: #9678FF) }";
    }
    if (id == "box_tower") return "group { let first = body_count()  physics(gravity: 1400, floor: height - 40, bounce: 0.1, friction: 0.6) { ball(-80, height - 260, 46, vx: 1100, vy: -160, mass: 6)  for i in 0..7 { box(width * 0.6, height - 75 - i * 70, 110, 70) } }  "
                                  "circle(body_x(first), body_y(first), r: 46, fill: #FF6B9D)  for i in 1..8 { group { translate(body_x(first + i), body_y(first + i)) rotate(body_rot(first + i)) rounded_rect(-55, -35, 110, 70, r: 6, fill: #38D9C8) } } }";
    if (id == "shader_layer") {
        float x = 0.0f, y = 0.0f;
        boxTopLeft(400.0f, 260.0f, x, y);
        return "shader_rect(" + formatMaslNumber(x) + ", " + formatMaslNumber(y) +
               ", 400, 260, \"waves.mssl\", p0: 1.5, p1: global_time)";
    }
    if (id == "scene3d_layer") {
        return "scene3d(0, 0, width, height, \"stage_01.msscene\")";
    }
    return {};
}

std::string formatMaslShaderDrop(const std::string& filename,
                                 float canvas_x,
                                 float canvas_y,
                                 float canvas_w,
                                 float canvas_h) {
    const float cw = std::max(1.0f, canvas_w);
    const float ch = std::max(1.0f, canvas_h);
    const float x = std::round(std::clamp(canvas_x - 200.0f, 0.0f, std::max(0.0f, cw - 400.0f)));
    const float y = std::round(std::clamp(canvas_y - 130.0f, 0.0f, std::max(0.0f, ch - 260.0f)));
    return "shader_rect(" + formatMaslNumber(x) + ", " + formatMaslNumber(y) +
           ", 400, 260, " + formatMaslStringLiteral(filename) + ")";
}

MaslInsertResult insertMaslStatementInShot(std::string& source,
                                           const std::string& statement,
                                           const std::string& active_shot_name) {
    MaslInsertResult res{};
    if (statement.empty()) return res;

    struct BlockRange {
        std::string name;
        std::size_t keyword_pos = 0u;
        std::size_t lbrace = 0u;
        std::size_t rbrace = 0u;
    };

    auto scanBlocks = [&](std::size_t begin, std::size_t end, const char* kw, bool read_quoted_name) {
        std::vector<BlockRange> out;
        int depth = 0;
        std::size_t i = begin;
        while (i < end) {
            if (skipComment(source, i)) continue;
            if (source[i] == '"') {
                i = skipString(source, i);
                continue;
            }
            if (source[i] == '{') {
                ++depth;
                ++i;
                continue;
            }
            if (source[i] == '}') {
                if (depth > 0) --depth;
                ++i;
                continue;
            }
            if (depth == 0 && isIdentStart(source[i])) {
                const std::size_t start = i;
                while (i < end && isIdentChar(source[i])) ++i;
                const std::string_view word(source.data() + start, i - start);
                if (word == kw) {
                    std::size_t j = i;
                    std::string bname;
                    if (read_quoted_name) {
                        while (j < end && isSpace(source[j])) ++j;
                        if (j < end && source[j] == '"') {
                            const std::size_t se = skipString(source, j);
                            if (se > j + 1u) parseStringLiteral(std::string_view(source.data() + j, se - j), bname);
                            j = se;
                        }
                    }
                    // Scan forward to opening '{' skipping comments, strings, and paren groups
                    while (j < end) {
                        if (skipComment(source, j)) continue;
                        if (source[j] == '"') {
                            j = skipString(source, j);
                            continue;
                        }
                        if (source[j] == '(') {
                            const std::size_t cp = findMatchingDelim(source, j, '(', ')');
                            if (cp == std::string::npos) { j = end; break; }
                            j = cp + 1u;
                            continue;
                        }
                        if (source[j] == '{') {
                            const std::size_t rb = findMatchingDelim(source, j, '{', '}');
                            if (rb != std::string::npos && rb < end) {
                                out.push_back(BlockRange{std::move(bname), start, j, rb});
                                i = rb + 1u;
                            } else {
                                i = end;
                            }
                            break;
                        }
                        if (source[j] == ';') break;
                        ++j;
                    }
                }
                continue;
            }
            ++i;
        }
        return out;
    };

    const auto shots = scanBlocks(0u, source.size(), "shot", true);
    if (shots.empty()) {
        std::string prefix;
        if (!source.empty() && source.back() != '\n') prefix = "\n";
        const std::size_t stmt_pos = source.size() + prefix.size();
        source += prefix + statement + "\n";
        res.inserted = true;
        res.inserted_line = countLinesUpTo(source, stmt_pos);
        return res;
    }

    const BlockRange* target = &shots.back();
    if (!active_shot_name.empty()) {
        for (const auto& s : shots) {
            if (s.name == active_shot_name) {
                target = &s;
                break;
            }
        }
    }

    const auto layers = scanBlocks(target->lbrace + 1u, target->rbrace, "layer", false);
    if (!layers.empty()) target = &layers.back();

    // Determine indentation matching existing statements inside target block (or block indent + 2 spaces)
    const std::string block_indent = leadingIndentAt(source, target->keyword_pos);
    std::string inner_indent = block_indent + "  ";
    std::size_t scan = target->lbrace + 1u;
    while (scan < target->rbrace) {
        while (scan < target->rbrace && isHorizSpace(source[scan])) ++scan;
        if (scan < target->rbrace && (source[scan] == '\n' || source[scan] == '\r')) {
            ++scan;
            continue;
        }
        if (scan < target->rbrace && source[scan] != '}') {
            const std::size_t line_beg = lineStartOffset(source, scan);
            if (line_beg > target->lbrace) {
                inner_indent = leadingIndentAt(source, scan);
            }
            break;
        }
        break;
    }

    // Insert right before the closing brace's line indentation so brace stays cleanly aligned
    const std::size_t close_line_start = lineStartOffset(source, target->rbrace);
    std::size_t insert_at = close_line_start;
    bool only_ws_before_brace = true;
    for (std::size_t k = close_line_start; k < target->rbrace; ++k) {
        if (!isHorizSpace(source[k])) {
            only_ws_before_brace = false;
            break;
        }
    }

    std::string chunk;
    std::size_t stmt_offset = 0u;
    if (only_ws_before_brace && insert_at > target->lbrace) {
        // Ensure there's a newline right before our inserted line
        const bool need_lead_nl = (insert_at > 0u && source[insert_at - 1u] != '\n');
        chunk = (need_lead_nl ? "\n" : "") + inner_indent + statement + "\n";
        stmt_offset = insert_at + (need_lead_nl ? 1u : 0u) + inner_indent.size();
    } else {
        insert_at = target->rbrace;
        chunk = "\n" + inner_indent + statement + "\n" + block_indent;
        stmt_offset = insert_at + 1u + inner_indent.size();
    }

    source.insert(insert_at, chunk);
    res.inserted = true;
    res.inserted_line = countLinesUpTo(source, stmt_offset);
    return res;
}

namespace {
/// Reads what stands between the brackets of a call.
void splitArgs(const std::string& source, ParsedMaslCall& out) {
    // Split top-level comma-separated arguments inside (...)
    std::size_t arg_start = out.lparen_pos + 1u;
    int depth_paren = 0;
    int depth_brack = 0;
    int depth_brace = 0;

    auto pushArg = [&](std::size_t s, std::size_t e) {
        trimSpan(source, s, e);
        if (s >= e) return;

        MaslParsedArg arg{};
        // Detect leading `ident : value` at top level
        std::size_t k = s;
        if (isIdentStart(source[k])) {
            while (k < e && isIdentChar(source[k])) ++k;
            const std::size_t key_end = k;
            while (k < e && isSpace(source[k])) ++k;
            if (k < e && source[k] == ':') {
                arg.key = source.substr(s, key_end - s);
                s = k + 1u;
                trimSpan(source, s, e);
            }
        }
        arg.value_start = s;
        arg.value_end = e;
        arg.raw_value = source.substr(s, e - s);
        classifyArgValue(arg);
        out.args.push_back(std::move(arg));
    };

    std::size_t j = out.lparen_pos + 1u;
    while (j < out.rparen_pos) {
        if (skipComment(source, j)) continue;
        if (source[j] == '"') {
            j = skipString(source, j);
            continue;
        }
        const char c = source[j];
        if (c == '(') ++depth_paren;
        else if (c == ')' && depth_paren > 0) --depth_paren;
        else if (c == '[') ++depth_brack;
        else if (c == ']' && depth_brack > 0) --depth_brack;
        else if (c == '{') ++depth_brace;
        else if (c == '}' && depth_brace > 0) --depth_brace;
        else if (c == ',' && depth_paren == 0 && depth_brack == 0 && depth_brace == 0) {
            pushArg(arg_start, j);
            arg_start = j + 1u;
        }
        ++j;
    }
    pushArg(arg_start, out.rparen_pos);
    out.valid = true;
}
} // namespace

ParsedMaslCall parseMaslCallAtLine(const std::string& source, int line_1based) {
    ParsedMaslCall out{};
    if (line_1based <= 0 || source.empty()) return out;

    return parseMaslCallOnLine(source, findLineOffset(source, line_1based), line_1based);
}

ParsedMaslCall parseMaslCallOnLine(const std::string& source, std::size_t ls, int line_1based) {
    ParsedMaslCall out{};
    if (ls >= source.size()) return out;
    std::size_t le = source.find('\n', ls);
    if (le == std::string::npos) le = source.size();

    // Locate recognized draw call on this line
    std::size_t i = ls;
    bool found = false;
    while (i < le) {
        if (skipComment(source, i)) continue;
        if (source[i] == '"') {
            i = skipString(source, i);
            continue;
        }
        if (isIdentStart(source[i])) {
            const std::size_t id_s = i;
            while (i < le && isIdentChar(source[i])) ++i;
            const std::string_view word(source.data() + id_s, i - id_s);
            if (isRecognizedDrawFn(word)) {
                std::size_t p = i;
                while (p < le && isHorizSpace(source[p])) ++p;
                if (p < le && source[p] == '(') {
                    const std::size_t rp = findMatchingDelim(source, p, '(', ')');
                    if (rp != std::string::npos) {
                        out.fn_name = std::string(word);
                        out.start_line = line_1based;
                        out.call_start = id_s;
                        out.lparen_pos = p;
                        out.rparen_pos = rp;
                        found = true;
                        break;
                    }
                }
            }
            continue;
        }
        ++i;
    }
    if (!found) return out;

    splitArgs(source, out);
    return out;
}

ParsedMaslCall parseMaslCallAt(const std::string& source, std::size_t name_start) {
    ParsedMaslCall out{};
    std::size_t p = name_start;
    while (p < source.size() && isIdentChar(source[p])) ++p;
    out.fn_name = source.substr(name_start, p - name_start);
    while (p < source.size() && isHorizSpace(source[p])) ++p;
    if (out.fn_name.empty() || p >= source.size() || source[p] != '(') return out;
    const std::size_t rp = findMatchingDelim(source, p, '(', ')');
    if (rp == std::string::npos) return out;
    out.start_line = countLinesUpTo(source, name_start);
    out.call_start = name_start;
    out.lparen_pos = p;
    out.rparen_pos = rp;
    splitArgs(source, out);
    return out;
}

bool applyMaslPatches(std::string& source, std::vector<MaslArgPatch> patches) {
    if (patches.empty()) return false;
    std::sort(patches.begin(), patches.end(), [](const MaslArgPatch& a, const MaslArgPatch& b) {
        if (a.start != b.start) return a.start > b.start;
        return a.end > b.end;
    });

    for (std::size_t i = 0u; i < patches.size(); ++i) {
        const auto& p = patches[i];
        if (p.start > p.end || p.end > source.size()) return false;
        if (i > 0u && p.end > patches[i - 1u].start) return false;
    }

    for (const auto& p : patches) {
        source.replace(p.start, p.end - p.start, p.replacement);
    }
    return true;
}

bool upsertMaslNamedArg(std::string& source,
                        const ParsedMaslCall& call,
                        const std::string& key,
                        const std::string& value_expr) {
    if (!call.valid || call.rparen_pos > source.size()) return false;
    if (const auto* existing = call.named(key)) {
        return applyMaslPatches(source, {{existing->value_start, existing->value_end, value_expr}});
    }
    const std::string ins = (call.args.empty() ? "" : ", ") + key + ": " + value_expr;
    return applyMaslPatches(source, {{call.rparen_pos, call.rparen_pos, ins}});
}

bool deleteMaslCallAtLine(std::string& source, int line_1based) {
    const ParsedMaslCall call = parseMaslCallAtLine(source, line_1based);
    if (!call.valid) return false;
    const std::size_t start = lineStartOffset(source, call.call_start);
    std::size_t end = source.find('\n', call.rparen_pos);
    if (end == std::string::npos) {
        end = source.size();
    } else {
        ++end; // remove trailing newline too
    }
    if (start >= end || end > source.size()) return false;
    source.erase(start, end - start);
    return true;
}

std::string formatMaslNumber(float v) {
    if (!std::isfinite(v)) return "0";
    if (std::fabs(v - std::round(v)) < 0.005f) {
        const float r = std::round(v);
        return formatFloatFixedTrim(r, 0);
    }
    return formatFloatFixedTrim(v, 2);
}

std::string formatMaslCoordForArg(const MaslParsedArg& arg,
                                  float new_px,
                                  float canvas_w,
                                  float canvas_h) {
    if (arg.is_dim_ratio) {
        const float dim = (arg.dim_axis == 'h') ? std::max(1.0f, canvas_h) : std::max(1.0f, canvas_w);
        const char* axis_name = (arg.dim_axis == 'h') ? "height" : "width";
        const float ratio = new_px / dim;
        return std::string(axis_name) + " * " + formatFloatFixedTrim(ratio, 4);
    }
    return formatMaslNumber(new_px);
}

bool maslColorOf(const std::string& source, const MaslParsedArg& arg, float rgba[4]) {
    if (arg.is_color) { std::copy(arg.rgba, arg.rgba + 4, rgba); return true; }
    std::string name = arg.raw_value;
    float alpha = 1.0f;
    if (name.rfind("with_alpha(", 0) == 0 && name.back() == ')') {
        const auto comma = name.find(',');
        if (comma == std::string::npos) return false;
        std::string a = name.substr(comma + 1u, name.size() - comma - 2u);
        a.erase(0, std::min(a.find_first_not_of(" \t"), a.size()));
        if (!parseFloatExact(a, alpha)) return false;
        name = name.substr(11u, comma - 11u);
    }
    const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    name.erase(0, std::min(name.find_first_not_of(" \t"), name.size()));
    while (!name.empty() && !word(name.back())) name.pop_back();
    if (name.empty() || !std::all_of(name.begin(), name.end(), word)) return false;
    const auto palette = source.find("palette");
    const auto end = palette == std::string::npos ? palette : source.find('}', palette);
    if (end == std::string::npos) return false;
    for (auto at = source.find(name, palette); at < end; at = source.find(name, at + 1u)) {
        if (word(source[at - 1u])) continue;
        auto k = source.find_first_not_of(" \t", at + name.size());
        if (k >= end || source[k] != ':') continue;
        k = source.find_first_not_of(" \t", k + 1u);
        if (k >= end || source[k] != '#') return false;
        auto stop = k + 1u;
        while (stop < end && std::isxdigit(static_cast<unsigned char>(source[stop]))) ++stop;
        if (!parseHexColor(std::string_view(source).substr(k, stop - k), rgba)) return false;
        rgba[3] *= alpha;
        return true;
    }
    return false;
}

std::string formatMaslColor(const float rgba[4], bool prefer_with_alpha) {
    auto byteOf = [](float f) -> unsigned {
        return static_cast<unsigned>(std::lround(std::clamp(f, 0.0f, 1.0f) * 255.0f));
    };
    char hex[16];
    std::snprintf(hex, sizeof(hex), "#%02X%02X%02X", byteOf(rgba[0]), byteOf(rgba[1]), byteOf(rgba[2]));
    if (rgba[3] >= 0.995f && !prefer_with_alpha) {
        return std::string(hex);
    }
    return "with_alpha(" + std::string(hex) + ", " + formatFloatFixedTrim(std::clamp(rgba[3], 0.0f, 1.0f), 2) + ")";
}

std::string formatMaslStringLiteral(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 2u);
    out.push_back('"');
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else out.push_back(c);
    }
    out.push_back('"');
    return out;
}

} // namespace melovio::state

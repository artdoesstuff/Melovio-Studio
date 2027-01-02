#include "ThemeSpec.hpp"

#include "VisualGraph.hpp"      // MSVSM_CASK_STRUCT: names in the file that don't depend on those in the code

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <stdexcept>

// ---- The package ----
namespace melovio::theme::packed {
struct Asset {
    std::string name;
    std::vector<std::uint8_t> bytes;
};
/// Room for what later versions add: older ones skip it.
struct Extra {
    std::string key;
    std::string value;
};
struct Package {
    std::uint32_t version = 1u;
    std::string name;
    std::string source;
    std::vector<Asset> assets;
    std::vector<Extra> extras;
};
} // namespace melovio::theme::packed

MSVSM_CASK_STRUCT(melovio::theme::packed::Asset,   "mtheme.Asset",   name, bytes)
MSVSM_CASK_STRUCT(melovio::theme::packed::Extra,   "mtheme.Extra",   key, value)
MSVSM_CASK_STRUCT(melovio::theme::packed::Package, "mtheme.Package", version, name, source, assets, extras)

namespace melovio::theme {

namespace {
namespace fs = std::filesystem;

constexpr std::size_t kMaxSource = 1024u * 1024u;
constexpr std::size_t kMaxAsset = 48u * 1024u * 1024u;
constexpr std::size_t kMaxAll = 160u * 1024u * 1024u;

constexpr Color hex(std::uint32_t rgb, float a = 1.0f) {
    return {static_cast<float>(rgb >> 16u & 255u) / 255.0f, static_cast<float>(rgb >> 8u & 255u) / 255.0f, static_cast<float>(rgb & 255u) / 255.0f, a};
}

struct TokenInfo {
    const char* name;
    Color standard;
    const char* help;
};
constexpr std::array<TokenInfo, kTokens> kInfo{{
    {"background", hex(0x0B0C0F), "Behind all windows"},
    {"canvas", hex(0x0F1116), "Drawing areas: timeline, piano roll, graphs"},
    {"window", hex(0x131418), "Windows"},
    {"panel", hex(0x1A1C22), "Boxes inside windows"},
    {"popup", hex(0x1C1E26, 0.98f), "Menus and tooltips"},
    {"field", hex(0x23262F), "Text fields, sliders, checkboxes"},
    {"field_hover", hex(0x2D313D), "A field under the mouse"},
    {"field_active", hex(0x363C4B), "A field in use"},
    {"button", hex(0x23262F), "Buttons"},
    {"button_hover", hex(0x2E3340), "A button under the mouse"},
    {"button_active", hex(0x384052), "A pressed button"},
    {"header", hex(0x232733), "Section headers and chosen rows"},
    {"header_hover", hex(0x2D3344), "A header under the mouse"},
    {"header_active", hex(0x353D54), "A pressed header"},
    {"title", hex(0x0E0F13), "Title bars"},
    {"title_active", hex(0x181A21), "The title bar of the window in use"},
    {"menu", hex(0x0F1014), "The menu bar"},
    {"tab", hex(0x14161B), "Tabs of windows"},
    {"tab_hover", hex(0x2A2F3D), "A tab under the mouse"},
    {"tab_active", hex(0x222734), "The tab in front"},
    {"scrollbar", hex(0x333846), "Scroll bars"},
    {"scrollbar_hover", hex(0x444B5E), "A scroll bar under the mouse"},
    {"border", hex(0x2A2E39, 0.85f), "Lines around and between things"},
    {"text", hex(0xECEFF5), "Text"},
    {"text_dim", hex(0x8A92A6), "Less important text"},
    {"accent", hex(0x38D9C8), "Checkmarks, sliders, the playhead, what is chosen"},
    {"accent_bright", hex(0x5CEAE0), "A slider in use"},
    {"primary", hex(0x1F6E6A), "The main button of a dialog"},
    {"primary_hover", hex(0x288984), "The main button under the mouse"},
    {"violet", hex(0x9678FF), "The Animate tab and second accents"},
    {"amber", hex(0xF2B84B), "Keyframes and bars"},
    {"rose", hex(0xF25F82), "Voices and errors in code"},
    {"blue", hex(0x5AA8FF), "Audio and links"},
    {"good", hex(0x6BDBAD), "Messages when something went well"},
    {"warn", hex(0xF2C252), "Warnings"},
    {"bad", hex(0xF56B66), "Errors, clipping, delete buttons"},
    {"selection", hex(0x3D7AB8, 0.45f), "Selected text"},
    {"code_background", hex(0x0E1015), "The code editors"},
    {"code_text", hex(0xE2E8F4), "Code"},
    {"code_comment", hex(0x6A7892), "Comments"},
    {"code_string", hex(0x9ED692), "Strings"},
    {"code_number", hex(0xF6C076), "Numbers"},
    {"code_color", hex(0xFFA8D4), "#colors"},
    {"code_keyword", hex(0xC68AF8), "Keywords"},
    {"code_control", hex(0xF47CA2), "if, for, return"},
    {"code_builtin", hex(0x66CEF4), "Built-in names"},
    {"code_function", hex(0x72DAE4), "Functions"},
    {"code_note", hex(0xFFDC82), "Notes and chords"},
    {"code_drum", hex(0x80E8B6), "Drum hits"},
    {"code_param", hex(0xECAE8C), "Parameters"},
    {"code_operator", hex(0xA8B6CC), "Operators"},
}};

constexpr std::size_t at(Token t) { return static_cast<std::size_t>(t); }
Color standard(Token t) { return kInfo[at(t)].standard; }

/// Grays that follow from the background and the text when a theme doesn't name them.
bool isGray(std::size_t i) {
    return i < at(Token::Accent) || i == at(Token::CodeBackground) || i == at(Token::CodeText);
}

struct Hsl { float h = 0.0f, s = 0.0f, l = 0.0f; };
Hsl toHsl(Color c) {
    const float hi = std::max({c.r, c.g, c.b}), lo = std::min({c.r, c.g, c.b}), d = hi - lo;
    Hsl o;
    o.l = (hi + lo) * 0.5f;
    if (d < 1e-5f) return o;
    o.s = d / (1.0f - std::fabs(2.0f * o.l - 1.0f) + 1e-6f);
    if (hi == c.r) o.h = (c.g - c.b) / d + (c.g < c.b ? 6.0f : 0.0f);
    else if (hi == c.g) o.h = (c.b - c.r) / d + 2.0f;
    else o.h = (c.r - c.g) / d + 4.0f;
    o.h *= 60.0f;
    return o;
}
Color fromHsl(Hsl v, float a) {
    v.h = std::fmod(std::fmod(v.h, 360.0f) + 360.0f, 360.0f) / 60.0f;
    v.s = std::clamp(v.s, 0.0f, 1.0f);
    v.l = std::clamp(v.l, 0.0f, 1.0f);
    const float c = (1.0f - std::fabs(2.0f * v.l - 1.0f)) * v.s, x = c * (1.0f - std::fabs(std::fmod(v.h, 2.0f) - 1.0f)), m = v.l - c * 0.5f;
    std::array<float, 3> p{};
    switch (static_cast<int>(v.h)) {
        case 0: p = {c, x, 0}; break;
        case 1: p = {x, c, 0}; break;
        case 2: p = {0, c, x}; break;
        case 3: p = {0, x, c}; break;
        case 4: p = {x, 0, c}; break;
        default: p = {c, 0, x}; break;
    }
    return {p[0] + m, p[1] + m, p[2] + m, a};
}

/// What a theme leaves open follows from what it says.
void complete(Theme& t, const std::array<bool, kTokens>& given) {
    const auto set = [&](Token k, Color c) { if (!given[at(k)]) t.colors[at(k)] = c; };
    if (!given[at(Token::Background)] && given[at(Token::Window)]) t.colors[at(Token::Background)] = mix(t[Token::Window], {0, 0, 0, 1}, 0.25f);
    const Color bg = t[Token::Background], text = t[Token::Text];
    const float b0 = brightness(standard(Token::Background)), b1 = brightness(standard(Token::Text));
    for (std::size_t i = 0u; i < kTokens; ++i) {
        if (given[i] || !isGray(i) || i == at(Token::Background) || i == at(Token::Text)) continue;
        // Studio's own grays as steps between its background and its text.
        Color c = mix(bg, text, (brightness(kInfo[i].standard) - b0) / (b1 - b0));
        c.a = kInfo[i].standard.a;
        t.colors[i] = c;
    }
    const Color accent = t[Token::Accent];
    set(Token::AccentBright, mix(accent, text, 0.25f));
    // The text on it has to stay readable, so it lies between the accent and what is behind.
    set(Token::Primary, mix(accent, bg, 0.5f));
    set(Token::PrimaryHover, mix(accent, bg, 0.36f));
    Color sel = accent;
    sel.a = 0.35f;
    set(Token::Selection, sel);
    // On a light background, the colors of Studio's dark look would be too pale.
    if (brightness(bg) > 0.5f) {
        for (std::size_t i = at(Token::Violet); i < kTokens; ++i) {
            if (given[i] || isGray(i) || i == at(Token::Selection)) continue;
            Hsl h = toHsl(kInfo[i].standard);
            h.l = std::min(h.l, 0.38f);
            h.s = std::min(1.0f, h.s * 1.05f);
            t.colors[i] = fromHsl(h, 1.0f);
        }
        if (!given[at(Token::CodeBackground)]) t.colors[at(Token::CodeBackground)] = mix(bg, {1, 1, 1, 1}, 0.6f);
        if (!given[at(Token::Canvas)]) t.colors[at(Token::Canvas)] = mix(bg, {1, 1, 1, 1}, 0.4f);
        set(Token::Primary, mix(accent, {1, 1, 1, 1}, 0.55f));
        set(Token::PrimaryHover, mix(accent, {1, 1, 1, 1}, 0.4f));
    }
}

// ---- The language ----
struct Problem : std::runtime_error {
    Problem(int l, const std::string& what) : std::runtime_error("Line " + std::to_string(l) + ": " + what), line(l) {}
    int line;
};

struct Word {
    enum Kind { End, Name, Number, Percent, Hex, Text, Sign } kind = End;
    std::string text;
    float number = 0.0f;
    int line = 1;
};

std::vector<Word> split(std::string_view s) {
    std::vector<Word> out;
    int line = 1;
    const auto letter = [](char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; };
    const auto digit = [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; };
    for (std::size_t i = 0u; i < s.size();) {
        const char c = s[i];
        if (c == '\n') { ++line; ++i; continue; }
        if (std::isspace(static_cast<unsigned char>(c)) || c == ';') { ++i; continue; }
        if (c == '/' && i + 1u < s.size() && s[i + 1u] == '/') { while (i < s.size() && s[i] != '\n') ++i; continue; }
        if (c == '/' && i + 1u < s.size() && s[i + 1u] == '*') {
            const int from = line;
            for (i += 2u;; ++i) {
                if (i + 1u >= s.size()) throw Problem(from, "This comment has no */.");
                if (s[i] == '\n') ++line;
                if (s[i] == '*' && s[i + 1u] == '/') { i += 2u; break; }
            }
            continue;
        }
        Word w;
        w.line = line;
        const std::size_t from = i;
        if (letter(c)) {
            while (i < s.size() && (letter(s[i]) || digit(s[i]) || s[i] == '-')) ++i;
            w.kind = Word::Name;
            w.text = s.substr(from, i - from);
            std::replace(w.text.begin(), w.text.end(), '-', '_');
        } else if (c == '#') {
            for (++i; i < s.size() && std::isalnum(static_cast<unsigned char>(s[i]));) ++i;
            w.kind = Word::Hex;
            w.text = s.substr(from + 1u, i - from - 1u);
            const bool right = (w.text.size() == 3u || w.text.size() == 4u || w.text.size() == 6u || w.text.size() == 8u) &&
                               std::all_of(w.text.begin(), w.text.end(), [](unsigned char x) { return std::isxdigit(x); });
            if (!right) throw Problem(line, "#" + w.text + " is no color. Write #RGB, #RRGGBB or #RRGGBBAA.");
        } else if (digit(c) || ((c == '-' || c == '.') && i + 1u < s.size() && (digit(s[i + 1u]) || s[i + 1u] == '.'))) {
            for (++i; i < s.size() && (digit(s[i]) || s[i] == '.');) ++i;
            w.kind = Word::Number;
            w.text = s.substr(from, i - from);
            w.number = std::strtof(w.text.c_str(), nullptr);
            if (i < s.size() && s[i] == '%') { ++i; w.kind = Word::Percent; w.number /= 100.0f; }
            else if (s.substr(i, 2u) == "px") i += 2u;
            else if (s.substr(i, 3u) == "deg") i += 3u;
        } else if (c == '"') {
            w.kind = Word::Text;
            for (++i; i < s.size() && s[i] != '"' && s[i] != '\n'; ++i) {
                if (s[i] == '\\' && i + 1u < s.size() && (s[i + 1u] == '"' || s[i + 1u] == '\\')) ++i;
                w.text += s[i];
            }
            if (i >= s.size() || s[i] != '"') throw Problem(line, "This text has no closing \".");
            ++i;
        } else if (std::string_view("{}(),=:").find(c) != std::string_view::npos) {
            w.kind = Word::Sign;
            w.text = c;
            ++i;
        } else {
            throw Problem(line, std::string("'") + c + "' has no meaning here.");
        }
        out.push_back(std::move(w));
    }
    out.push_back({Word::End, "", 0.0f, line});
    return out;
}

std::string closest(const std::string& word, const std::vector<std::string>& known) {
    std::string best;
    std::size_t least = std::max<std::size_t>(2u, word.size() / 3u) + 1u;
    for (const auto& k : known) {
        std::vector<std::size_t> row(k.size() + 1u);
        for (std::size_t j = 0u; j <= k.size(); ++j) row[j] = j;
        for (std::size_t i = 1u; i <= word.size(); ++i) {
            std::size_t corner = row[0];
            row[0] = i;
            for (std::size_t j = 1u; j <= k.size(); ++j) {
                const std::size_t above = row[j];
                row[j] = std::min({above + 1u, row[j - 1u] + 1u, corner + (word[i - 1u] == k[j - 1u] ? 0u : 1u)});
                corner = above;
            }
        }
        if (row.back() < least) { least = row.back(); best = k; }
    }
    return best;
}

class Reader {
public:
    explicit Reader(std::string_view source) : words_(split(source)) {
        for (std::size_t i = 0u; i < kTokens; ++i) theme.colors[i] = kInfo[i].standard;
    }

    void run() {
        while (peek().kind != Word::End) {
            const Word head = take(Word::Name, "a block such as colors { }");
            if (head.text == "theme") {
                if (peek().kind == Word::Text) theme.name = next().text;
                block([&](const Word& k) { themeLine(k); });
            } else if (head.text == "palette") block([&](const Word& k) { sign("="); palette_[k.text] = color(); });
            else if (head.text == "colors") block([&](const Word& k) { colorLine(k); });
            else if (head.text == "shape") block([&](const Word& k) { shapeLine(k); });
            else if (head.text == "fonts") block([&](const Word& k) { fontLine(k); });
            else if (head.text == "images") block([&](const Word& k) { imageLine(k); });
            else {
                unknown("block", head, {"theme", "palette", "colors", "shape", "fonts", "images"});
                skipBlock();
            }
        }
        if (theme.name.empty()) throw Problem(1, "The theme has no name. Begin with: theme \"My theme\" { }");
        complete(theme, given_);
    }

    Theme theme;

private:
    const Word& peek() const { return words_[i_]; }
    const Word& next() { return words_[i_ + 1u < words_.size() ? i_++ : i_]; }
    bool isSign(const char* s) const { return peek().kind == Word::Sign && peek().text == s; }
    static std::string shown(const Word& w) {
        return w.kind == Word::End ? "the end" : w.kind == Word::Text ? "\"" + w.text + "\"" : (w.kind == Word::Hex ? "#" : "") + w.text;
    }
    [[noreturn]] void wrong(const std::string& wanted) const { throw Problem(peek().line, "Expected " + wanted + ", but found " + shown(peek()) + "."); }
    Word take(Word::Kind k, const char* what) {
        if (peek().kind != k) wrong(what);
        return next();
    }
    void sign(const char* s) {
        if (!isSign(s)) wrong(s);
        next();
    }
    template <typename Line>
    void block(Line&& line) {
        const int from = peek().line;
        sign("{");
        while (!isSign("}")) {
            if (peek().kind == Word::End) throw Problem(from, "This { is never closed.");
            const Word key = take(Word::Name, "a name or }");
            if (isSign("{")) throw Problem(from, "This { is never closed: \"" + key.text + "\" begins another block inside it.");
            line(key);
        }
        next();
    }
    void skipBlock() {
        while (peek().kind != Word::End && !isSign("{")) next();
        int depth = 0;
        while (peek().kind != Word::End) {
            if (isSign("{")) ++depth;
            if (isSign("}") && --depth == 0) { next(); return; }
            next();
        }
    }
    /// Newer themes may say more than this version knows, so that is no error.
    void unknown(const char* what, const Word& w, const std::vector<std::string>& known) {
        const std::string near = closest(w.text, known);
        theme.warnings.push_back("Line " + std::to_string(w.line) + ": Studio knows no " + what + " \"" + w.text + "\"" + (near.empty() ? "." : ". Did you mean " + near + "?"));
    }
    void skipValue(const Word& key) {
        int depth = 0;
        while (peek().kind != Word::End) {
            if (isSign("(")) ++depth;
            if (isSign(")")) --depth;
            if (depth == 0 && (isSign("}") || (peek().line != key.line && peek().line != words_[i_ - 1u].line))) return;
            next();
        }
    }

    float number(float lo, float hi) {
        if (peek().kind != Word::Number && peek().kind != Word::Percent) wrong("a number");
        return std::clamp(next().number, lo, hi);
    }
    float share() {     // 20% or 0.2
        return number(0.0f, 1.0f);
    }
    std::string text() { return take(Word::Text, "a text in \"quotes\"").text; }

    Color color(int depth = 0) {
        if (depth > 40) throw Problem(peek().line, "These colors are nested too deeply.");
        const Word w = next();
        if (w.kind == Word::Hex) {
            const auto v = [&](std::size_t from, std::size_t n) {
                const auto part = static_cast<float>(std::strtoul(w.text.substr(from, n).c_str(), nullptr, 16));
                return n == 1u ? part / 15.0f : part / 255.0f;
            };
            const std::size_t n = w.text.size() < 6u ? 1u : 2u;
            return {v(0u, n), v(n, n), v(2u * n, n), w.text.size() == 4u * n ? v(3u * n, n) : 1.0f};
        }
        if (w.kind != Word::Name) { --i_; wrong("a color"); }
        if (!isSign("(")) {
            if (const auto it = palette_.find(w.text); it != palette_.end()) return it->second;
            for (std::size_t i = 0u; i < kTokens; ++i) if (w.text == kInfo[i].name) {
                if (!given_[i]) throw Problem(w.line, w.text + " has no value yet. Set it further up.");
                return theme.colors[i];
            }
            std::vector<std::string> known;
            for (const auto& [name, c] : palette_) known.push_back(name);
            const std::string near = closest(w.text, known);
            throw Problem(w.line, "There is no color \"" + w.text + "\" in the palette" + (near.empty() ? "." : ". Did you mean " + near + "?"));
        }
        sign("(");
        Color out;
        if (w.text == "rgb" || w.text == "hsl") {
            std::array<float, 3> v{};
            for (std::size_t i = 0u; i < 3u; ++i) {
                if (i) sign(",");
                const bool percent = peek().kind == Word::Percent;
                v[i] = number(-720.0f, 720.0f);
                if (w.text == "rgb" && !percent) v[i] /= 255.0f;
                if (w.text == "hsl" && i > 0u && !percent && v[i] > 1.0f) v[i] /= 100.0f;
            }
            float a = 1.0f;
            if (isSign(",")) { next(); a = share(); }
            for (float& x : v) if (w.text == "rgb") x = std::clamp(x, 0.0f, 1.0f);
            out = w.text == "rgb" ? Color{v[0], v[1], v[2], a} : fromHsl({v[0], v[1], v[2]}, a);
        } else if (w.text == "mix") {
            const Color a = color(depth + 1);
            sign(",");
            const Color b = color(depth + 1);
            float s = 0.5f;
            if (isSign(",")) { next(); s = share(); }
            out = mix(a, b, s);
        } else {
            const Color c = color(depth + 1);
            const auto amount = [&](float lo, float hi) { sign(","); return number(lo, hi); };
            Hsl h = toHsl(c);
            if (w.text == "lighten") { h.l += amount(0.0f, 1.0f); out = fromHsl(h, c.a); }
            else if (w.text == "darken") { h.l -= amount(0.0f, 1.0f); out = fromHsl(h, c.a); }
            else if (w.text == "saturate") { h.s += amount(0.0f, 1.0f); out = fromHsl(h, c.a); }
            else if (w.text == "desaturate") { h.s -= amount(0.0f, 1.0f); out = fromHsl(h, c.a); }
            else if (w.text == "turn") { h.h += amount(-720.0f, 720.0f); out = fromHsl(h, c.a); }
            else if (w.text == "alpha") { out = c; out.a = amount(0.0f, 1.0f); }
            else if (w.text == "contrast") out = brightness(c) > 0.5f ? Color{0.05f, 0.05f, 0.06f, 1.0f} : Color{1.0f, 1.0f, 1.0f, 1.0f};
            else throw Problem(w.line, "Studio knows no " + w.text + "(). There are rgb, hsl, mix, lighten, darken, saturate, desaturate, turn, alpha and contrast.");
        }
        sign(")");
        return out;
    }

    void themeLine(const Word& k) {
        const bool known = k.text == "author" || k.text == "version" || k.text == "about";
        if (!known) { unknown("entry", k, {"author", "version", "about"}); skipValue(k); return; }
        sign("=");
        (k.text == "author" ? theme.author : k.text == "version" ? theme.version : theme.about) = text();
    }
    void colorLine(const Word& k) {
        for (std::size_t i = 0u; i < kTokens; ++i) {
            if (k.text != kInfo[i].name) continue;
            sign("=");
            theme.colors[i] = color();
            given_[i] = true;
            return;
        }
        std::vector<std::string> known;
        for (const auto& info : kInfo) known.emplace_back(info.name);
        unknown("color", k, known);
        skipValue(k);
    }
    void shapeLine(const Word& k) {
        Shape& s = theme.shape;
        const std::vector<std::pair<std::string, std::pair<float*, float>>> one = {
            {"rounding", {&s.rounding, 24.0f}}, {"field_rounding", {&s.field_rounding, 16.0f}}, {"tab_rounding", {&s.tab_rounding, 16.0f}},
            {"border", {&s.border, 3.0f}}, {"field_border", {&s.field_border, 3.0f}}, {"scrollbar", {&s.scrollbar, 24.0f}},
            {"window_opacity", {&theme.window_opacity, 1.0f}}};
        for (const auto& [name, to] : one) if (k.text == name) {
            sign("=");
            *to.first = number(name == "scrollbar" ? 6.0f : name == "window_opacity" ? 0.3f : 0.0f, to.second);
            return;
        }
        if (k.text == "padding" || k.text == "spacing") {
            sign("=");
            auto& v = k.text == "padding" ? s.padding : s.spacing;
            v[0] = v[1] = number(0.0f, 24.0f);
            if (isSign(",")) { next(); v[1] = number(0.0f, 24.0f); }
            return;
        }
        std::vector<std::string> known{"padding", "spacing"};
        for (const auto& o : one) known.push_back(o.first);
        unknown("shape", k, known);
        skipValue(k);
    }
    void fontLine(const Word& k) {
        FontUse* f = k.text == "ui" ? &theme.ui_font : k.text == "code" ? &theme.code_font : k.text == "fallback" ? &theme.fallback_font : nullptr;
        if (!f) { unknown("font", k, {"ui", "code", "fallback"}); skipValue(k); return; }
        sign("=");
        if (peek().kind == Word::Text) {
            f->asset = text();
            if (!isSign(",")) return;
            next();
        }
        f->size = number(8.0f, 32.0f);
    }
    void imageLine(const Word& k) {
        const bool shader = k.text == "shader";
        ImageUse* im = k.text == "background" ? &theme.background : k.text == "logo" ? &theme.logo : nullptr;
        if (!im && !shader) { unknown("image", k, {"background", "logo", "shader"}); skipValue(k); return; }
        sign("=");
        (shader ? theme.shader : im->asset) = text();
        while (isSign(",")) {
            next();
            const Word opt = take(Word::Name, "fit or opacity");
            sign(":");
            if (opt.text == "opacity") (shader ? theme.shader_opacity : im->opacity) = share();
            else if (opt.text == "fit" && im) {
                const Word f = take(Word::Name, "cover, contain, stretch, tile or center");
                const std::array<const char*, 5> names = {"cover", "contain", "stretch", "tile", "center"};
                const auto it = std::find(names.begin(), names.end(), f.text);
                if (it == names.end()) throw Problem(f.line, "A picture can be cover, contain, stretch, tile or center, not " + f.text + ".");
                im->fit = static_cast<Fit>(it - names.begin());
            } else {
                unknown("option", opt, {"fit", "opacity"});
                next();
            }
        }
    }

    std::vector<Word> words_;
    std::size_t i_ = 0u;
    std::map<std::string, Color> palette_;
    std::array<bool, kTokens> given_{};
};

// ---- Files ----
std::string ending(const std::string& name) {
    std::string e = fs::path(name).extension().string();
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return e;
}

/// A theme may only use files in its own folder.
bool isPlain(const std::string& name) {
    if (name.empty() || name.size() > 200u || name.find('\\') != std::string::npos || name.find(':') != std::string::npos || name.front() == '/') return false;
    for (std::size_t from = 0u; from <= name.size();) {
        const std::size_t to = std::min(name.find('/', from), name.size());
        const std::string part = name.substr(from, to - from);
        if (part.empty() || part == "." || part == "..") return false;
        from = to + 1u;
    }
    return std::none_of(name.begin(), name.end(), [](unsigned char c) { return c < 32u; });
}

bool startsWith(const std::vector<std::uint8_t>& b, std::initializer_list<int> head) {
    if (b.size() < head.size()) return false;
    std::size_t i = 0u;
    for (const int h : head) if (b[i++] != h) return false;
    return true;
}
bool looksLikeImage(const std::vector<std::uint8_t>& b) {
    return startsWith(b, {0x89, 'P', 'N', 'G'}) || startsWith(b, {0xFF, 0xD8, 0xFF}) || startsWith(b, {'B', 'M'});
}

/// What is wrong with the files, or nothing.
std::string checkAssets(const Theme& t) {
    std::size_t all = 0u;
    for (const auto& [name, bytes] : t.assets) all += bytes.size();
    if (all > kMaxAll) return "The files of this theme are larger than 160 MB together.";
    for (const auto* f : {&t.ui_font, &t.code_font, &t.fallback_font}) {
        if (f->asset.empty()) continue;
        const auto it = t.assets.find(f->asset);
        if (it == t.assets.end()) return f->asset + " is missing.";
        if (!looksLikeFont(it->second)) return f->asset + " is no TrueType or OpenType font, or it is damaged.";
    }
    for (const auto* im : {&t.background, &t.logo}) {
        if (im->asset.empty()) continue;
        const auto it = t.assets.find(im->asset);
        if (it == t.assets.end()) return im->asset + " is missing.";
        if (!looksLikeImage(it->second)) return im->asset + " is no PNG, JPEG or BMP picture.";
    }
    if (!t.shader.empty() && !t.assets.count(t.shader)) return t.shader + " is missing.";
    return {};
}

bool readFile(const fs::path& p, std::size_t most, std::vector<std::uint8_t>& out, std::string& error) {
    std::error_code ec;
    const auto size = fs::file_size(p, ec);
    if (ec || !fs::is_regular_file(p, ec)) { error = "There is no file " + p.filename().string() + "."; return false; }
    if (size > most) { error = p.filename().string() + " is too large (" + std::to_string(size / 1048576u) + " MB; up to " + std::to_string(most / 1048576u) + " MB are possible)."; return false; }
    std::ifstream in(p, std::ios::binary);
    out.resize(static_cast<std::size_t>(size));
    if (!in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(size))) { error = "Could not read " + p.filename().string() + "."; return false; }
    return true;
}

Result failed(std::string error) {
    Result r;
    r.error = std::move(error);
    return r;
}
} // namespace

Color mix(Color a, Color b, float s) {
    const auto m = [s](float x, float y) { return std::clamp(x + (y - x) * s, 0.0f, 1.0f); };
    return {m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), m(a.a, b.a)};
}
float brightness(Color c) noexcept { return 0.299f * c.r + 0.587f * c.g + 0.114f * c.b; }
const char* tokenName(Token t) noexcept { return kInfo[at(t)].name; }
const char* tokenHelp(Token t) noexcept { return kInfo[at(t)].help; }

bool looksLikeFont(const std::vector<std::uint8_t>& b) {
    const auto u16 = [&](std::size_t i) { return i + 2u <= b.size() ? std::size_t{b[i]} << 8u | b[i + 1u] : std::size_t{0}; };
    const auto u32 = [&](std::size_t i) { return u16(i) << 16u | u16(i + 2u); };
    const auto one = [&](std::size_t base) {
        if (base + 12u > b.size()) return false;
        const std::size_t kind = u32(base);
        if (kind != 0x00010000u && kind != 0x4F54544Fu && kind != 0x74727565u) return false;       // 1.0, OTTO, true
        const std::size_t n = u16(base + 4u);
        if (n == 0u || n > 200u || base + 12u + n * 16u > b.size()) return false;
        std::map<std::string, std::pair<std::size_t, std::size_t>> tables;
        for (std::size_t i = 0u; i < n; ++i) {
            const std::size_t r = base + 12u + i * 16u, off = u32(r + 8u), len = u32(r + 12u);
            if (off > b.size() || len > b.size() - off) return false;
            tables[std::string(reinterpret_cast<const char*>(b.data() + r), 4u)] = {off, len};
        }
        for (const char* need : {"cmap", "head", "hhea", "hmtx", "maxp"}) if (!tables.count(need)) return false;
        if (tables["head"].second < 54u || tables["hhea"].second < 36u || tables["maxp"].second < 6u) return false;
        const std::size_t glyphs = u16(tables["maxp"].first + 4u), metrics = u16(tables["hhea"].first + 34u);
        if (glyphs == 0u || metrics == 0u || metrics > glyphs || tables["hmtx"].second < metrics * 4u + (glyphs - metrics) * 2u) return false;
        if (kind == 0x4F54544Fu) return tables.count("CFF ") > 0u || tables.count("CFF2") > 0u;
        if (!tables.count("loca") || !tables.count("glyf")) return false;
        const bool wide = u16(tables["head"].first + 50u) != 0u;
        const auto [loca, loca_size] = tables["loca"];
        if (loca_size < (glyphs + 1u) * (wide ? 4u : 2u)) return false;
        for (std::size_t g = 0u; g <= glyphs; ++g)
            if ((wide ? u32(loca + g * 4u) : u16(loca + g * 2u) * 2u) > tables["glyf"].second) return false;
        return true;
    };
    if (b.size() > 16u && u32(0u) == 0x74746366u) {      // ttcf: several fonts in one file, of which the first is used
        return u32(8u) >= 1u && one(u32(12u));
    }
    return one(0u);
}

Result parse(std::string_view source) {
    Result r;
    if (source.size() > kMaxSource) return failed("The text of the theme is larger than 1 MB.");
    try {
        Reader reader(source);
        reader.run();
        r.theme = std::move(reader.theme);
        r.theme.source = source;
        for (const auto& name : assetNames(r.theme))
            if (!isPlain(name)) return failed("\"" + name + "\" is not in the theme's folder. Put the file next to the theme and write its name with / between folders.");
        r.ok = true;
    } catch (const Problem& p) {
        r.error = p.what();
        r.line = p.line;
    }
    return r;
}

std::vector<std::string> assetNames(const Theme& t) {
    std::vector<std::string> names;
    for (const auto* s : {&t.ui_font.asset, &t.code_font.asset, &t.fallback_font.asset, &t.background.asset, &t.logo.asset, &t.shader})
        if (!s->empty() && std::find(names.begin(), names.end(), *s) == names.end()) names.push_back(*s);
    return names;
}

Result load(const fs::path& file) {
    std::string error;
    if (ending(file.filename().string()) == ".mtheme") {
        std::error_code ec;
        if (fs::file_size(file, ec) > kMaxAll + kMaxSource || ec) return failed(ec ? "The file could not be read." : "The file is too large for a theme.");
        auto loaded = cask::try_load<packed::Package>(file);
        if (!loaded.ok()) return failed("This is no Melovio theme, or it is damaged: " + loaded.error());
        packed::Package p = std::move(loaded.value());
        Result r = parse(p.source);
        if (!r.ok) return r;
        const auto used = assetNames(r.theme);
        for (auto& a : p.assets)
            if (std::find(used.begin(), used.end(), a.name) != used.end()) r.theme.assets[a.name] = std::move(a.bytes);
        if (const std::string wrong = checkAssets(r.theme); !wrong.empty()) return failed(wrong);
        return r;
    }
    std::vector<std::uint8_t> text;
    if (!readFile(file, kMaxSource, text, error)) return failed(error);
    Result r = parse({reinterpret_cast<const char*>(text.data()), text.size()});
    if (!r.ok) return r;
    std::error_code ec;
    const fs::path folder = fs::weakly_canonical(file, ec).parent_path();
    for (const auto& name : assetNames(r.theme)) {
        const fs::path real = fs::weakly_canonical(folder / fs::path(reinterpret_cast<const char8_t*>(name.c_str())), ec);
        const auto inside = real.lexically_relative(folder);
        // A link could lead out of the folder.
        if (ec || inside.empty() || *inside.begin() == "..") return failed(name + " is not in the theme's folder.");
        if (!readFile(real, kMaxAsset, r.theme.assets[name], error)) return failed(error);
    }
    if (const std::string wrong = checkAssets(r.theme); !wrong.empty()) return failed(wrong);
    return r;
}

bool pack(const Theme& t, const fs::path& file, std::string& error) {
    error = checkAssets(t);
    if (!error.empty()) return false;
    packed::Package p;
    p.name = t.name;
    p.source = t.source;
    for (const auto& [name, bytes] : t.assets) p.assets.push_back({name, bytes});
    const auto saved = cask::try_save(file, p, cask::SaveOptions{true, false});
    if (!saved.ok()) error = saved.error();
    return saved.ok();
}

fs::path unpack(const Theme& t, const fs::path& folder, std::string& error) {
    std::string name;
    for (const char c : t.name) name += std::isalnum(static_cast<unsigned char>(c)) ? static_cast<char>(std::tolower(static_cast<unsigned char>(c))) : '-';
    const fs::path file = folder / (name + ".mstyle");
    std::error_code ec;
    const auto write = [&](const fs::path& to, const char* data, std::size_t size) {
        if (fs::exists(to, ec)) { error = to.filename().string() + " exists already in this folder."; return false; }
        fs::create_directories(to.parent_path(), ec);
        std::ofstream out(to, std::ios::binary);
        if (!out.write(data, static_cast<std::streamsize>(size)) || !out.flush()) { error = "Could not write " + to.string() + "."; return false; }
        return true;
    };
    if (!write(file, t.source.data(), t.source.size())) return {};
    for (const auto& [asset, bytes] : t.assets)
        if (!isPlain(asset) || !write(folder / fs::path(reinterpret_cast<const char8_t*>(asset.c_str())), reinterpret_cast<const char*>(bytes.data()), bytes.size())) return {};
    return file;
}

Color recolor(const Theme& t, Color c) {
    if (t.is_default) return c;
    const float hi = std::max({c.r, c.g, c.b}), lo = std::min({c.r, c.g, c.b});
    Color out;
    if (hi - lo < 0.16f && (hi < 0.01f || (hi - lo) / hi < 0.42f)) {
        if (hi < 0.01f) return c;                       // shadows stay black
        // A gray: find its place among Studio's grays, and take the theme's.
        static constexpr std::array<Token, 9> kSteps = {Token::Background, Token::Canvas, Token::Window, Token::Panel, Token::Field,
                                                        Token::FieldHover, Token::FieldActive, Token::TextDim, Token::Text};
        const float b = brightness(c);
        const float first = brightness(standard(kSteps.front()));
        if (b <= first) {
            out = mix(t[Token::Background], t[Token::Canvas], 0.3f);
        } else {
            out = t[Token::Text];
            for (std::size_t i = 1u; i < kSteps.size(); ++i) {
                const float from = brightness(standard(kSteps[i - 1u])), to = brightness(standard(kSteps[i]));
                if (b > to) continue;
                out = mix(t[kSteps[i - 1u]], t[kSteps[i]], (b - from) / std::max(1e-4f, to - from));
                break;
            }
        }
    } else {
        // A color: take the theme's color of that hue, as strong as this one is beside Studio's.
        static constexpr std::array<Token, 7> kHues = {Token::Accent, Token::Violet, Token::Amber, Token::Rose, Token::Blue, Token::Good, Token::Bad};
        const Hsl h = toHsl(c);
        Token best = Token::Accent;
        float least = 1e9f;
        for (const Token k : kHues) {
            float d = std::fabs(toHsl(standard(k)).h - h.h);
            d = std::min(d, 360.0f - d);
            if (d < least) { least = d; best = k; }
        }
        const Color mine = standard(best);
        const float strength = hi / std::max({mine.r, mine.g, mine.b});
        const float pale = std::clamp(lo / std::max(0.01f, hi) - std::min({mine.r, mine.g, mine.b}) / std::max({mine.r, mine.g, mine.b}), 0.0f, 1.0f);
        out = strength < 0.92f ? mix(t[Token::Background], t[best], std::clamp(strength, 0.0f, 1.0f)) : mix(t[best], t[Token::Text], pale);
    }
    out.a = c.a;
    return out;
}

const std::vector<Theme>& builtIn() {
    static const std::vector<Theme> themes = [] {
        std::vector<Theme> out;
        for (const char* source : {
R"(theme "Obsidian" {
    author = "Melovio"
    about = "Studio's own look"
}
)",
R"(theme "Classic Navy" {
    author = "Melovio"
    about = "The look of Studio 1.2"
}
colors {
    background = #11121A   canvas = #10131B   window = #13151B   panel = #191C23   popup = #1C1F29FA
    field = #222632   field_hover = #2F3749   field_active = #384763
    button = #282E3D   button_hover = #394967   button_active = #4275B3
    header = #293042   header_hover = #38527A   header_active = #4270A8
    title = #101116   title_active = #1B1F29   menu = #111319
    tab = #181C26   tab_hover = #385C8F   tab_active = #305285
    scrollbar = #384057   scrollbar_hover = #4D5C7A   border = #333B4FCC
    text = #EDF2FA   text_dim = #808CA3
    accent = #52CCD6   accent_bright = #7AEBF2   violet = #8C9BFF
}
shape { rounding = 7  field_rounding = 5  tab_rounding = 6  field_border = 1 }
)",
R"(theme "Sakura Night" {
    author = "Melovio"
    about = "Plum and cherry blossom"
}
palette { plum = #1B1018  petal = #FF8FBF  leaf = #9BD8A4 }
colors {
    background = plum   text = #FBEAF2   accent = petal   violet = #C79BFF   amber = #FFC98A
    rose = #FF6F91   blue = #8FC1FF   good = leaf
}
shape { rounding = 12  field_rounding = 9  tab_rounding = 9  padding = 10, 6 }
)",
R"(theme "Deep Sea" {
    author = "Melovio"
    about = "Blue-green depths"
}
colors {
    background = #04141B   text = #E2F4F5   accent = #3FE0B0   violet = #6FA8FF   amber = #FFD166
    rose = #FF7A85   blue = #4CC2FF
}
shape { rounding = 8  field_rounding = 6 }
)",
R"(theme "Ember" {
    author = "Melovio"
    about = "Warm charcoal"
}
colors {
    background = #120D0A   text = #F7EDE4   accent = #FF9B54   violet = #D58BFF   amber = #FFD06B
    rose = #FF5D5D   blue = #7FB8E6   good = #A6D672
}
shape { rounding = 4  field_rounding = 3  tab_rounding = 3 }
)",
R"(theme "Paper" {
    author = "Melovio"
    about = "A light look for bright rooms"
}
colors {
    background = #E4E2DC   window = #F3F1EC   panel = #FBFAF7   popup = #FFFFFF   text = #23252B   text_dim = #6A6E78
    field = #E3E1DA   field_hover = #D8D6CE   field_active = #CBC9C0   button = #DFDDD5   button_hover = #D2D0C7   button_active = #C3C1B7
    border = #C9C6BD   accent = #0F8F82   violet = #6747D6   amber = #B0730A   rose = #C93A5E   blue = #1F6FC4
    good = #1C8757   warn = #A26A00   bad = #C7362F
}
shape { rounding = 6  field_rounding = 5 }
)",
R"(theme "High Contrast" {
    author = "Melovio"
    about = "For tired or weak eyes"
}
colors {
    background = #000000   window = #000000   canvas = #000000   panel = #0C0C0C   popup = #101010
    text = #FFFFFF   text_dim = #D0D0D0   border = #8C8C8C   accent = #FFE34D   violet = #C9A8FF   amber = #FFB000
    rose = #FF7D9C   blue = #6FC3FF   good = #6DFF9E   warn = #FFD000   bad = #FF6B6B
    primary = #6B5C00   primary_hover = #857200
}
shape { border = 1  field_border = 1  scrollbar = 14 }
)"}) {
            Result r = parse(source);
            if (!r.ok) throw std::logic_error("built-in theme: " + r.error);
            out.push_back(std::move(r.theme));
        }
        out.front().is_default = true;
        return out;
    }();
    return themes;
}

std::string starterSource(const std::string& name) {
    std::string quoted;
    for (const char c : name) { if (c == '"' || c == '\\') quoted += '\\'; quoted += c; }
    std::string s = "// A theme for Melovio Studio. Saving this file changes the window at once while the theme is chosen.\n"
                    "theme \"" + quoted + "\" {\n"
R"(    author = ""
    version = "1.0"
    about = ""
}

// Names of your own, to use below.
palette {
    night = #10121C
    glow  = #7AA2FF
}

// background, text and accent are enough: the rest follows from them.
// Colors can be computed: mix(a, b, 30%)  lighten(a, 10%)  darken  saturate  desaturate  turn(a, 40)  alpha(a, 50%)
//                         contrast(a)  rgb(20, 30, 40)  hsl(210, 50%, 40%)
colors {
    background = night
    text       = #EEF1FA
    accent     = glow
)";
    s += "\n    // All others, with Studio's own values:\n";
    for (std::size_t i = 0u; i < kTokens; ++i) {
        if (i == at(Token::Background) || i == at(Token::Text) || i == at(Token::Accent)) continue;
        const Color c = kInfo[i].standard;
        char line[160];
        char alpha[4] = "";
        if (c.a < 1.0f) std::snprintf(alpha, sizeof(alpha), "%02X", static_cast<unsigned>(std::lround(c.a * 255.0f)));
        std::snprintf(line, sizeof(line), "    // %-15s = #%02X%02X%02X%-2s   // %s\n", kInfo[i].name, static_cast<unsigned>(std::lround(c.r * 255.0f)),
                      static_cast<unsigned>(std::lround(c.g * 255.0f)), static_cast<unsigned>(std::lround(c.b * 255.0f)), alpha, kInfo[i].help);
        s += line;
    }
    return s + R"(}

shape {
    rounding       = 8      // windows
    field_rounding = 6      // buttons and fields
    tab_rounding   = 6
    border         = 1
    field_border   = 0
    scrollbar      = 11
    padding        = 9, 5
    spacing        = 8, 6
    window_opacity = 100%   // less lets the background picture through
}

// Files stand next to this one. They become part of the .mtheme when you export it.
fonts {
    // ui       = "fonts/MyFont-Regular.ttf", 16
    // code     = "fonts/MyMono-Regular.ttf", 15
    // fallback = "fonts/Japanese.ttf"          // for letters that the first font doesn't have
}

images {
    // background = "background.png", fit: cover, opacity: 35%     // cover, contain, stretch, tile or center
    // logo       = "logo.png"                                     // on the welcome screen
    // shader     = "stars.mssl", opacity: 50%                     // a moving background
}
)";
}

namespace {
/// The text with comments and strings blanked out, so that looking for a word finds only code. Same length as the text.
std::string codeOnly(const std::string& s) {
    std::string out = s;
    const auto blank = [&](std::size_t from, std::size_t to) { for (std::size_t k = from; k < to && k < out.size(); ++k) if (out[k] != '\n') out[k] = ' '; };
    for (std::size_t i = 0u; i < s.size();) {
        std::size_t end = i + 1u;
        if (s[i] == '"') {
            while (end < s.size() && s[end] != '"' && s[end] != '\n') end += s[end] == '\\' ? 2u : 1u;
            ++end;
        } else if (s.compare(i, 2u, "//") == 0) {
            end = std::min(s.find('\n', i), s.size());
        } else if (s.compare(i, 2u, "/*") == 0) {
            const auto close = s.find("*/", i + 2u);
            end = close == std::string::npos ? s.size() : close + 2u;
        } else { ++i; continue; }
        blank(i, end);
        i = end;
    }
    return out;
}
bool isWord(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
/// Where `word` stands on its own, from `from` up to `to`.
std::size_t findWord(const std::string& code, std::string_view word, std::size_t from, std::size_t to) {
    for (auto at = code.find(word, from); at != std::string::npos && at + word.size() <= to; at = code.find(word, at + 1u))
        if ((at == 0u || !isWord(code[at - 1u])) && (at + word.size() == code.size() || !isWord(code[at + word.size()]))) return at;
    return std::string::npos;
}
} // namespace

std::string setColor(std::string source, Token t, Color c) {
    char value[16];
    const auto byte = [](float v) { return static_cast<unsigned>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
    if (byte(c.a) == 255u) std::snprintf(value, sizeof(value), "#%02X%02X%02X", byte(c.r), byte(c.g), byte(c.b));
    else std::snprintf(value, sizeof(value), "#%02X%02X%02X%02X", byte(c.r), byte(c.g), byte(c.b), byte(c.a));
    const std::string name = tokenName(t);
    const std::string code = codeOnly(source);
    const auto block = findWord(code, "colors", 0u, code.size());
    const auto open = block == std::string::npos ? block : code.find('{', block);
    if (open == std::string::npos) return source + "\ncolors {\n    " + name + " = " + value + "\n}\n";
    const auto close = std::min(code.find('}', open), code.size());
    for (auto at = findWord(code, name, open + 1u, close); at != std::string::npos; at = findWord(code, name, at + 1u, close)) {
        auto eq = at + name.size();
        while (eq < close && (code[eq] == ' ' || code[eq] == '\t')) ++eq;
        if (eq >= close || code[eq] != '=') continue;         // used in the value of another color
        auto from = eq + 1u;
        while (from < close && (code[from] == ' ' || code[from] == '\t')) ++from;
        auto to = std::min(code.find('\n', from), close);
        while (to > from && std::isspace(static_cast<unsigned char>(code[to - 1u]))) --to;
        return source.replace(from, to - from, (from == eq + 1u ? " " : "") + std::string(value));
    }
    // At the end of the block, on a line of its own.
    auto at = close;
    while (at > open + 1u && (source[at - 1u] == ' ' || source[at - 1u] == '\t')) --at;
    return source.insert(at, (source[at - 1u] == '\n' ? "    " : "\n    ") + name + " = " + value + "\n");
}

std::string setName(std::string source, const std::string& name) {
    const std::string code = codeOnly(source);
    const auto word = findWord(code, "theme", 0u, code.size());
    const auto open = word == std::string::npos ? word : source.find('"', word);
    std::string quoted = "\"";
    for (const char c : name) { if (c == '"' || c == '\\') quoted += '\\'; if (c != '\n' && c != '\r') quoted += c; }
    quoted += '"';
    if (open == std::string::npos || open > std::min(source.find('\n', word), source.size())) return source;
    auto end = open + 1u;
    while (end < source.size() && source[end] != '"' && source[end] != '\n') end += source[end] == '\\' ? 2u : 1u;
    return source.replace(open, std::min(end + 1u, source.size()) - open, quoted);
}

} // namespace melovio::theme

#include "SourceParams.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace melovio::state {

namespace source_detail {
namespace {
bool letter(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
bool digit(char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }
} // namespace
bool inWord(char c) { return letter(c) || digit(c); }

/// Comments and strings as blanks; everything else stays where it is.
std::string onlyCode(std::string_view s) {
    std::string out(s);
    for (std::size_t i = 0u; i < s.size();) {
        std::size_t end = i;
        if (s[i] == '"') {
            end = i + 1u;
            while (end < s.size() && s[end] != '"' && s[end] != '\n') end += s[end] == '\\' && end + 1u < s.size() && s[end + 1u] != '\n' ? 2u : 1u;
            end = std::min(end + 1u, s.size());
        } else if (s.substr(i, 2u) == "//") {
            end = std::min(s.find('\n', i), s.size());
        } else if (s.substr(i, 2u) == "/*") {
            const auto close = s.find("*/", i + 2u);
            end = close == std::string_view::npos ? s.size() : close + 2u;
        } else { ++i; continue; }
        for (; i < end; ++i) if (out[i] != '\n') out[i] = ' ';
    }
    return out;
}

namespace {
bool readNumber(std::string_view s, float& out) {
    if (s.empty()) return false;
    std::size_t i = s[0] == '-' || s[0] == '+' ? 1u : 0u, digits = 0u, points = 0u;
    for (; i < s.size(); ++i) {
        if (digit(s[i])) ++digits;
        else if (s[i] == '.') ++points;
        else return false;
    }
    if (digits == 0u || points > 1u) return false;
    out = std::strtof(std::string(s).c_str(), nullptr);
    return true;
}

bool readColor(std::string_view s, std::array<float, 4>& out) {
    if (s.size() < 4u || s[0] != '#') return false;
    std::string hex;
    for (const char c : s.substr(1u)) { if (!std::isxdigit(static_cast<unsigned char>(c))) return false; hex += c; }
    if (hex.size() == 3u || hex.size() == 4u) { std::string wide; for (const char c : hex) { wide += c; wide += c; } hex = wide; }
    if (hex.size() != 6u && hex.size() != 8u) return false;
    for (std::size_t i = 0u; i * 2u < hex.size(); ++i) out[i] = static_cast<float>(std::strtol(hex.substr(i * 2u, 2u).c_str(), nullptr, 16)) / 255.0f;
    return true;
}

void trim(const std::string& s, std::size_t& begin, std::size_t& end) {
    while (begin < end && std::isspace(static_cast<unsigned char>(s[begin]))) ++begin;
    while (end > begin && std::isspace(static_cast<unsigned char>(s[end - 1u]))) --end;
}

} // namespace

/// The end of a value that starts at `i`: a comma, line end or brace outside of parentheses, or the next "name:".
std::size_t valueEnd(const std::string& code, std::size_t i) {
    int depth = 0;
    const std::size_t from = i;
    for (; i < code.size(); ++i) {
        const char c = code[i];
        if (c == '(' || c == '[') ++depth;
        else if (c == ')' || c == ']') { if (--depth < 0) return i; if (depth == 0) {
                // Does the value go on behind the parenthesis?
                std::size_t k = i + 1u;
                while (k < code.size() && (code[k] == ' ' || code[k] == '\t')) ++k;
                if (k >= code.size() || std::string_view("+-*/%").find(code[k]) == std::string_view::npos) return i + 1u;
            } }
        else if (depth == 0 && (c == ',' || c == ';' || c == '\n' || c == '}' || c == '{')) return i;
        else if (depth == 0 && i > from && letter(c) && !inWord(code[i - 1u]) && std::isspace(static_cast<unsigned char>(code[i - 1u]))) {
            std::size_t k = i;
            while (k < code.size() && inWord(code[k])) ++k;
            while (k < code.size() && (code[k] == ' ' || code[k] == '\t')) ++k;
            if (k < code.size() && code[k] == ':') return i;
        }
    }
    return i;
}

SourceField readField(std::string_view text, const std::string& code, std::string name, std::size_t begin, std::size_t end) {
    trim(code, begin, end);
    SourceField f;
    f.name = std::move(name);
    f.begin = begin;
    f.end = end;
    f.text = std::string(text.substr(begin, end - begin));
    const std::string_view v(code.data() + begin, end - begin);
    const auto part = [&](std::size_t from, std::size_t to) {
        trim(code, from, to);
        SourceField::Part p;
        p.begin = from;
        p.end = to;
        p.number = readNumber(std::string_view(code).substr(from, to - from), p.value);
        f.parts.push_back(p);
    };
    if (readColor(v, f.color)) { f.kind = SourceField::Kind::Color; return f; }
    if (v.size() > 2u && v.front() == '(' && v.back() == ')') {
        int depth = 0;
        std::size_t from = begin + 1u;
        for (std::size_t i = begin; i < end; ++i) {
            if (code[i] == '(') ++depth;
            if (code[i] == ')') --depth;
            if ((code[i] == ',' && depth == 1) || (i + 1u == end && depth == 0)) { part(from, i); from = i + 1u; }
            else if (depth == 0) { f.parts.clear(); return f; }       // "(a) + (b)"
        }
        if (f.parts.size() >= 2u && f.parts.size() <= 4u) f.kind = SourceField::Kind::Numbers;
        return f;
    }
    part(begin, end);
    if (f.parts[0].number) f.kind = SourceField::Kind::Numbers;
    else if (!v.empty() && std::all_of(v.begin(), v.end(), inWord)) f.kind = SourceField::Kind::Word;
    return f;
}

/// "// 0..10" behind a value.
void readRange(std::string_view text, SourceField& f) {
    const auto line_end = std::min(text.find('\n', f.end), text.size());
    const auto comment = text.find("//", f.end);
    if (comment == std::string_view::npos || comment >= line_end) return;
    const std::string note(text.substr(comment + 2u, line_end - comment - 2u));
    const auto dots = note.find("..");
    if (dots == std::string::npos) return;
    std::size_t a0 = 0u, a1 = dots, b0 = dots + 2u, b1 = note.size();
    trim(note, a0, a1);
    trim(note, b0, b1);
    std::size_t stop = b0;
    while (stop < b1 && (digit(note[stop]) || note[stop] == '.' || note[stop] == '-')) ++stop;
    f.ranged = readNumber(std::string_view(note).substr(a0, a1 - a0), f.low) && readNumber(std::string_view(note).substr(b0, stop - b0), f.high) && f.high > f.low;
}
} // namespace source_detail
using namespace source_detail;

std::string sourceNumber(float v) {
    if (!std::isfinite(v)) return "0";
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%.3f", static_cast<double>(v));
    std::string s(buf);
    while (s.back() == '0' && s[s.size() - 2u] != '.') s.pop_back();
    return s == "-0.0" ? "0.0" : s;
}

std::string sourceColor(const std::array<float, 4>& c) {
    const auto byte = [](float f) { return static_cast<unsigned>(std::lround(std::clamp(f, 0.0f, 1.0f) * 255.0f)); };
    char buf[16];
    if (byte(c[3]) == 255u) std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", byte(c[0]), byte(c[1]), byte(c[2]));
    else std::snprintf(buf, sizeof(buf), "#%02X%02X%02X%02X", byte(c[0]), byte(c[1]), byte(c[2]), byte(c[3]));
    return buf;
}

std::vector<SourceBlock> findSourceBlocks(std::string_view text) {
    std::vector<SourceBlock> out;
    const std::string code = onlyCode(text);
    static constexpr std::array<std::string_view, 6> kBlocks = {"camera3d", "light", "sky", "fog", "place", "material"};
    SourceBlock params;
    params.kind = "param";
    for (std::size_t i = 0u; i < code.size();) {
        if (!letter(code[i]) || (i > 0u && inWord(code[i - 1u]))) { ++i; continue; }
        std::size_t end = i;
        while (end < code.size() && inWord(code[end])) ++end;
        const std::string_view word(code.data() + i, end - i);
        const auto skip = [&](std::size_t k) { while (k < code.size() && std::isspace(static_cast<unsigned char>(code[k]))) ++k; return k; };
        const auto nameAt = [&](std::size_t& k) {
            k = skip(k);
            const std::size_t from = k;
            while (k < code.size() && inWord(code[k])) ++k;
            return code.substr(from, k - from);
        };

        if (word == "param" || word == "color") {
            std::size_t k = end;
            const std::string name = k < code.size() && std::isspace(static_cast<unsigned char>(code[k])) ? nameAt(k) : "";
            k = skip(k);
            if (!name.empty() && k < code.size() && code[k] == ':') {
                const std::size_t stop = valueEnd(code, skip(k + 1u));
                auto f = readField(text, code, name, k + 1u, stop);
                readRange(text, f);
                if (params.fields.empty()) { params.begin = i; params.line = 1 + static_cast<int>(std::count(code.begin(), code.begin() + static_cast<std::ptrdiff_t>(i), '\n')); }
                params.fields.push_back(std::move(f));
                i = stop;
                continue;
            }
        } else if (std::find(kBlocks.begin(), kBlocks.end(), word) != kBlocks.end()) {
            SourceBlock b;
            b.kind = std::string(word);
            b.begin = i;
            b.line = 1 + static_cast<int>(std::count(code.begin(), code.begin() + static_cast<std::ptrdiff_t>(i), '\n'));
            std::size_t k = end;
            b.name = nameAt(k);
            k = skip(k);
            if (k < code.size() && code[k] == '{') {
                ++k;
                while (k < code.size() && code[k] != '}') {
                    if (!letter(code[k])) { ++k; continue; }
                    const std::string name = nameAt(k);
                    const std::size_t colon = skip(k);
                    if (colon >= code.size() || code[colon] != ':') continue;
                    const std::size_t stop = valueEnd(code, skip(colon + 1u));
                    auto f = readField(text, code, name, colon + 1u, stop);
                    readRange(text, f);
                    b.fields.push_back(std::move(f));
                    k = std::max(stop, k + 1u);
                }
                out.push_back(std::move(b));
                i = k;
                continue;
            }
        }
        i = end;
    }
    if (!params.fields.empty()) out.insert(out.begin(), std::move(params));
    return out;
}

} // namespace melovio::state

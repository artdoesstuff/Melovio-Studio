#include "mssl.hpp"

#include "../ir/masl_ir.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace masl {

bool is_mssl_path(std::string_view path) noexcept {
    const size_t dot = path.find_last_of('.');
    if (dot == std::string_view::npos) return false;
    const std::string_view ext = path.substr(dot);
    if (ext.size() != 5) return false;
    auto eq = [](char a, char b) noexcept {
        return std::tolower(static_cast<unsigned char>(a)) == static_cast<unsigned char>(b);
    };
    return eq(ext[0], '.') && eq(ext[1], 'm') && eq(ext[2], 's') && eq(ext[3], 's') && eq(ext[4], 'l');
}

namespace {

enum class MsslType { Float, Vec2, Vec3, Vec4, Int, Bool, Unknown };

std::string glsl_type_name(MsslType t) {
    switch (t) {
        case MsslType::Vec2:  return "vec2";
        case MsslType::Vec3:  return "vec3";
        case MsslType::Vec4:  return "vec4";
        case MsslType::Int:   return "int";
        case MsslType::Bool:  return "bool";
        case MsslType::Float:
        default:              return "float";
    }
}

MsslType parse_type_name(std::string_view s) noexcept {
    if (s == "vec2") return MsslType::Vec2;
    if (s == "vec3") return MsslType::Vec3;
    if (s == "vec4" || s == "color") return MsslType::Vec4;
    if (s == "int") return MsslType::Int;
    if (s == "bool") return MsslType::Bool;
    if (s == "float") return MsslType::Float;
    return MsslType::Unknown;
}

bool is_ident_start(char c) noexcept {
    const unsigned char u = static_cast<unsigned char>(c);
    return std::isalpha(u) != 0 || c == '_';
}

bool is_ident_char(char c) noexcept {
    const unsigned char u = static_cast<unsigned char>(c);
    return std::isalnum(u) != 0 || c == '_';
}

bool is_hex(char c) noexcept {
    return std::isxdigit(static_cast<unsigned char>(c)) != 0;
}

int hex_val(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return 0;
}

std::string trim(std::string_view s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return std::string(s.substr(a, b - a));
}

bool parse_hex_color(std::string_view tok, uint32_t& out_u32, float out_rgba[4]) {
    if (tok.size() < 2 || tok[0] != '#') return false;
    const std::string_view h = tok.substr(1);
    for (char c : h) if (!is_hex(c)) return false;
    int r = 255, g = 255, b = 255, a = 255;
    if (h.size() == 3 || h.size() == 4) {
        r = hex_val(h[0]) * 17;
        g = hex_val(h[1]) * 17;
        b = hex_val(h[2]) * 17;
        if (h.size() == 4) a = hex_val(h[3]) * 17;
    } else if (h.size() == 6 || h.size() == 8) {
        r = hex_val(h[0]) * 16 + hex_val(h[1]);
        g = hex_val(h[2]) * 16 + hex_val(h[3]);
        b = hex_val(h[4]) * 16 + hex_val(h[5]);
        if (h.size() == 8) a = hex_val(h[6]) * 16 + hex_val(h[7]);
    } else {
        return false;
    }
    out_u32 = pack_rgba(static_cast<uint8_t>(r), static_cast<uint8_t>(g),
                        static_cast<uint8_t>(b), static_cast<uint8_t>(a));
    out_rgba[0] = float(r) / 255.0f;
    out_rgba[1] = float(g) / 255.0f;
    out_rgba[2] = float(b) / 255.0f;
    out_rgba[3] = float(a) / 255.0f;
    return true;
}

std::string fmt_float(float v) {
    if (!std::isfinite(v)) return "0.0";
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%.6g", double(v));
    std::string s(buf);
    if (s.find('.') == std::string::npos && s.find('e') == std::string::npos && s.find('E') == std::string::npos) {
        s += ".0";
    }
    return s;
}

std::string format_vec4(const float rgba[4]) {
    return "vec4(" + fmt_float(rgba[0]) + ", " + fmt_float(rgba[1]) + ", " +
           fmt_float(rgba[2]) + ", " + fmt_float(rgba[3]) + ")";
}

/// Strips `//` and `/* ... */` comments while preserving newlines and string literals.
std::string strip_comments(std::string_view src) {
    std::string out;
    out.reserve(src.size());
    bool in_str = false;
    for (size_t i = 0; i < src.size(); ++i) {
        const char c = src[i];
        if (in_str) {
            out.push_back(c);
            if (c == '\\' && i + 1 < src.size()) {
                out.push_back(src[++i]);
            } else if (c == '"') {
                in_str = false;
            }
            continue;
        }
        if (c == '"') {
            in_str = true;
            out.push_back(c);
            continue;
        }
        if (c == '/' && i + 1 < src.size() && src[i + 1] == '/') {
            i += 2;
            while (i < src.size() && src[i] != '\n') ++i;
            if (i < src.size()) out.push_back('\n');
            continue;
        }
        if (c == '/' && i + 1 < src.size() && src[i + 1] == '*') {
            i += 2;
            while (i + 1 < src.size() && !(src[i] == '*' && src[i + 1] == '/')) {
                if (src[i] == '\n') out.push_back('\n');
                ++i;
            }
            if (i + 1 < src.size()) ++i;
            continue;
        }
        out.push_back(c);
    }
    return out;
}

/// Finds matching '}' for the '{' at `open_pos`. Returns npos if unbalanced.
size_t find_matching_brace(std::string_view s, size_t open_pos) {
    int depth = 0;
    bool in_str = false;
    for (size_t i = open_pos; i < s.size(); ++i) {
        const char c = s[i];
        if (in_str) {
            if (c == '\\' && i + 1 < s.size()) { ++i; continue; }
            if (c == '"') in_str = false;
            continue;
        }
        if (c == '"') { in_str = true; continue; }
        if (c == '{') ++depth;
        else if (c == '}') {
            --depth;
            if (depth == 0) return i;
        }
    }
    return std::string_view::npos;
}

/// Finds matching ')' for the '(' at `open_pos`. Returns npos if unbalanced.
size_t find_matching_paren(std::string_view s, size_t open_pos) {
    int depth = 0;
    bool in_str = false;
    for (size_t i = open_pos; i < s.size(); ++i) {
        const char c = s[i];
        if (in_str) {
            if (c == '\\' && i + 1 < s.size()) { ++i; continue; }
            if (c == '"') in_str = false;
            continue;
        }
        if (c == '"') { in_str = true; continue; }
        if (c == '(') ++depth;
        else if (c == ')') {
            --depth;
            if (depth == 0) return i;
        }
    }
    return std::string_view::npos;
}

/// Translates MASL-style expressions into valid GLSL 330 expressions:
///  - `#RGB/#RRGGBB/#RRGGBBAA` -> `vec4(r, g, b, a)`
///  - strips MASL named-argument labels (`ident:`) inside call parens, leaving ternary `cond ? a : b` untouched
///  - replaces `mod`? No, GLSL already has `mod()`.
std::string translate_expr(std::string_view expr,
                           const std::unordered_map<std::string, uint32_t>& palette_u32,
                           const std::unordered_map<std::string, std::array<float, 4>>& palette_rgba) {
    struct ParenFrame {
        int ternary_depth = 0;
        bool at_arg_start = true;
    };
    std::vector<ParenFrame> stack;
    std::string out;
    out.reserve(expr.size() + 32);

    const size_t n = expr.size();
    for (size_t i = 0; i < n;) {
        const char c = expr[i];

        if (c == '#' && i + 1 < n && is_hex(expr[i + 1])) {
            size_t j = i + 1;
            while (j < n && is_hex(expr[j])) ++j;
            uint32_t u32 = 0;
            float rgba[4]{};
            if (parse_hex_color(expr.substr(i, j - i), u32, rgba)) {
                out += format_vec4(rgba);
                if (!stack.empty()) stack.back().at_arg_start = false;
                i = j;
                continue;
            }
        }

        if (c == '(') {
            stack.push_back({0, true});
            out.push_back('(');
            ++i;
            continue;
        }
        if (c == ')') {
            if (!stack.empty()) stack.pop_back();
            out.push_back(')');
            if (!stack.empty()) stack.back().at_arg_start = false;
            ++i;
            continue;
        }
        if (c == ',') {
            if (!stack.empty()) {
                stack.back().at_arg_start = true;
                stack.back().ternary_depth = 0;
            }
            out.push_back(',');
            ++i;
            continue;
        }
        if (c == '?') {
            if (!stack.empty()) {
                ++stack.back().ternary_depth;
                stack.back().at_arg_start = false;
            }
            out.push_back('?');
            ++i;
            continue;
        }
        if (c == ':') {
            if (!stack.empty() && stack.back().ternary_depth > 0) {
                --stack.back().ternary_depth;
            }
            out.push_back(':');
            ++i;
            continue;
        }

        if (is_ident_start(c)) {
            size_t j = i + 1;
            while (j < n && is_ident_char(expr[j])) ++j;
            const std::string_view ident = expr.substr(i, j - i);

            // Strip named argument labels (`ident: expr`) inside function calls when not in a ternary branch.
            if (!stack.empty() && stack.back().at_arg_start && stack.back().ternary_depth == 0) {
                size_t k = j;
                while (k < n && (expr[k] == ' ' || expr[k] == '\t')) ++k;
                if (k < n && expr[k] == ':' && !(k + 1 < n && expr[k + 1] == ':')) {
                    ++k;
                    while (k < n && (expr[k] == ' ' || expr[k] == '\t')) ++k;
                    stack.back().at_arg_start = false;
                    i = k;
                    continue;
                }
            }

            if (auto pit = palette_rgba.find(std::string(ident)); pit != palette_rgba.end() && palette_u32.count(std::string(ident))) {
                const float* p = pit->second.data();
                out += format_vec4(p);
            } else if (ident == "sample") {
                size_t k = j;
                while (k < n && (expr[k] == ' ' || expr[k] == '\t')) ++k;
                if (k < n && expr[k] == '(') out += "mssl_sample";
                else out.append(ident);
            } else {
                out.append(ident);
            }
            if (!stack.empty()) stack.back().at_arg_start = false;
            i = j;
            continue;
        }

        if (!std::isspace(static_cast<unsigned char>(c)) && !stack.empty()) {
            stack.back().at_arg_start = false;
        }
        out.push_back(c);
        ++i;
    }
    return out;
}

/// Checks if a swizzle suffix after `.` indicates a vector dimension.
MsslType infer_swizzle_type(std::string_view expr) {
    size_t dot = expr.find_last_of('.');
    if (dot == std::string_view::npos || dot + 1 >= expr.size()) return MsslType::Unknown;
    size_t end = dot + 1;
    while (end < expr.size() && std::isalpha(static_cast<unsigned char>(expr[end]))) ++end;
    if (end != expr.size()) return MsslType::Unknown;
    const std::string_view sw = expr.substr(dot + 1);
    if (sw.empty() || sw.size() > 4) return MsslType::Unknown;
    for (char c : sw) {
        if (c != 'x' && c != 'y' && c != 'z' && c != 'w' &&
            c != 'r' && c != 'g' && c != 'b' && c != 'a' &&
            c != 's' && c != 't' && c != 'p' && c != 'q') {
            return MsslType::Unknown;
        }
    }
    if (sw.size() == 4) return MsslType::Vec4;
    if (sw.size() == 3) return MsslType::Vec3;
    if (sw.size() == 2) return MsslType::Vec2;
    return MsslType::Float;
}

/// Infers GLSL type for an unannotated `let x = <expr>` or function return expression.
MsslType infer_expr_type(std::string_view raw_expr,
                         const std::unordered_map<std::string, MsslType>& scope,
                         const std::unordered_map<std::string, MsslType>& fn_rets) {
    std::string e = trim(raw_expr);
    if (e.empty()) return MsslType::Float;
    if (e[0] == '#') return MsslType::Vec4;
    if (e == "true" || e == "false") return MsslType::Bool;

    // Strip outer balanced parens
    while (e.size() >= 2 && e.front() == '(' && find_matching_paren(e, 0) == e.size() - 1) {
        e = trim(std::string_view(e).substr(1, e.size() - 2));
    }

    // Direct identifier
    bool all_ident = is_ident_start(e[0]);
    for (size_t i = 1; i < e.size() && all_ident; ++i) all_ident = is_ident_char(e[i]);
    if (all_ident) {
        if (auto it = scope.find(e); it != scope.end()) return it->second;
        return MsslType::Float;
    }

    // Function call at start spanning the full expression
    if (is_ident_start(e[0])) {
        size_t j = 1;
        while (j < e.size() && is_ident_char(e[j])) ++j;
        const std::string fname = e.substr(0, j);
        size_t k = j;
        while (k < e.size() && std::isspace(static_cast<unsigned char>(e[k]))) ++k;
        if (k < e.size() && e[k] == '(' && find_matching_paren(e, k) == e.size() - 1) {
            if (fname == "vec4" || fname == "rgb" || fname == "rgba" ||
                fname == "hsv" || fname == "with_alpha" || fname == "sample" ||
                fname == "texture") {
                return MsslType::Vec4;
            }
            if (fname == "vec3") return MsslType::Vec3;
            if (fname == "vec2") return MsslType::Vec2;
            if (fname == "int" || fname == "ivec2") return MsslType::Int;
            if (fname == "bool") return MsslType::Bool;
            if (fname == "length" || fname == "dot" || fname == "distance" ||
                fname == "sdf_circle" || fname == "sdf_box" || fname == "sdf_ring" || fname == "sdf_line" ||
                fname == "hash" || fname == "noise" || fname == "fbm" || fname == "voronoi" ||
                fname == "sin" || fname == "cos" || fname == "tan" || fname == "abs" ||
                fname == "floor" || fname == "ceil" || fname == "fract" || fname == "sqrt" ||
                fname == "pow" || fname == "exp" || fname == "log" || fname == "smoothstep" || fname == "step") {
                return MsslType::Float;
            }
            if (auto fit = fn_rets.find(fname); fit != fn_rets.end() && fit->second != MsslType::Unknown) {
                return fit->second;
            }
            if (fname == "mix" || fname == "clamp" || fname == "min" || fname == "max" ||
                fname == "normalize" || fname == "reflect" || fname == "refract") {
                const size_t close_p = e.size() - 1;
                std::string_view args = std::string_view(e).substr(k + 1, close_p - k - 1);
                // Check first argument type
                int depth = 0;
                size_t comma = args.size();
                for (size_t i = 0; i < args.size(); ++i) {
                    if (args[i] == '(') ++depth;
                    else if (args[i] == ')') --depth;
                    else if (args[i] == ',' && depth == 0) { comma = i; break; }
                }
                const std::string_view first_arg = args.substr(0, comma);
                return infer_expr_type(first_arg, scope, fn_rets);
            }
        }
    }

    // Swizzle suffix check
    if (MsslType sw = infer_swizzle_type(e); sw != MsslType::Unknown) return sw;

    // Heuristic: binary arithmetic containing a known vec2/vec3/vec4 identifier promotes to widest vector
    MsslType best = MsslType::Float;
    auto bump = [&](MsslType t) {
        auto rank = [](MsslType x) {
            switch (x) {
                case MsslType::Vec4: return 4;
                case MsslType::Vec3: return 3;
                case MsslType::Vec2: return 2;
                default: return 1;
            }
        };
        if (rank(t) > rank(best)) best = t;
    };
    int depth = 0;
    for (size_t i = 0; i < e.size();) {
        const char c = e[i];
        if (c == '(') { ++depth; ++i; continue; }
        if (c == ')') { --depth; ++i; continue; }
        if (c == '?' || c == ':') {
            // Check branch operands roughly
            ++i;
            continue;
        }
        if (depth == 0 && c == '#') {
            bump(MsslType::Vec4);
            ++i;
            while (i < e.size() && is_hex(e[i])) ++i;
            continue;
        }
        if (depth == 0 && is_ident_start(c)) {
            size_t j = i + 1;
            while (j < e.size() && is_ident_char(e[j])) ++j;
            const std::string id = e.substr(i, j - i);
            size_t k = j;
            while (k < e.size() && std::isspace(static_cast<unsigned char>(e[k]))) ++k;
            if (k < e.size() && e[k] == '(') {
                // Skip call args and infer call return type
                const size_t cp = find_matching_paren(e, k);
                if (cp != std::string::npos) {
                    bump(infer_expr_type(std::string_view(e).substr(i, cp - i + 1), scope, fn_rets));
                    i = cp + 1;
                    continue;
                }
            }
            if (auto it = scope.find(id); it != scope.end()) bump(it->second);
            i = j;
            continue;
        }
        ++i;
    }
    return best;
}

std::string ensure_if_parens(std::string_view header) {
    std::string h = trim(header);
    // e.g. `if x > 0` -> `if (x > 0)`
    auto wrap_after = [&](const std::string& kw) -> bool {
        if (h.rfind(kw, 0) != 0) return false;
        size_t after = kw.size();
        if (after < h.size() && is_ident_char(h[after])) return false;
        std::string cond = trim(std::string_view(h).substr(after));
        if (cond.empty()) return false;
        if (cond.front() == '(' && find_matching_paren(cond, 0) == cond.size() - 1) return true;
        h = kw + " (" + cond + ")";
        return true;
    };
    if (!wrap_after("else if")) {
        if (!wrap_after("if")) {
            wrap_after("while");
        }
    }
    return h;
}

struct TranspileCtx {
    bool is_post = false;
    bool in_pixel = false;
    std::unordered_map<std::string, uint32_t> palette_u32;
    std::unordered_map<std::string, std::array<float, 4>> palette_rgba;
    std::unordered_map<std::string, MsslType> fn_rets;
    MsslType inferred_fn_ret = MsslType::Unknown;
    std::string error;

    bool translate_block(std::string_view body,
                         std::unordered_map<std::string, MsslType>& scope,
                         std::string& out_glsl,
                         int indent_lvl) {
        auto indent = [&]() { return std::string(static_cast<size_t>(indent_lvl) * 4u, ' '); };
        size_t pos = 0;
        const size_t n = body.size();

        while (pos < n) {
            while (pos < n && (std::isspace(static_cast<unsigned char>(body[pos])) || body[pos] == ';')) ++pos;
            if (pos >= n) break;

            // Scan to next newline, '{', or ';' at paren depth 0
            size_t start = pos;
            int pdepth = 0;
            bool in_str = false;
            size_t end = start;
            char term = '\0';
            while (end < n) {
                const char c = body[end];
                if (in_str) {
                    if (c == '\\' && end + 1 < n) { end += 2; continue; }
                    if (c == '"') in_str = false;
                    ++end;
                    continue;
                }
                if (c == '"') { in_str = true; ++end; continue; }
                if (c == '(') { ++pdepth; ++end; continue; }
                if (c == ')') { --pdepth; ++end; continue; }
                if (pdepth == 0 && (c == '\n' || c == ';' || c == '{' || c == '}')) {
                    term = c;
                    break;
                }
                ++end;
            }

            std::string stmt = trim(body.substr(start, end - start));
            if (term == '{') {
                const size_t close_b = find_matching_brace(body, end);
                if (close_b == std::string_view::npos) {
                    error = "Unclosed '{' inside MSSL block";
                    return false;
                }
                std::string_view inner = body.substr(end + 1, close_b - end - 1);
                std::string hdr = ensure_if_parens(translate_expr(stmt, palette_u32, palette_rgba));
                // Handle `} else {`
                if (hdr.empty()) {
                    out_glsl += indent() + "{\n";
                } else {
                    out_glsl += indent() + hdr + " {\n";
                }
                auto child_scope = scope;
                if (!translate_block(inner, child_scope, out_glsl, indent_lvl + 1)) return false;
                out_glsl += indent() + "}\n";
                pos = close_b + 1;
                continue;
            }

            pos = (end < n) ? end + 1 : n;
            if (stmt.empty()) continue;

            // `let name [: type] = expr`
            if (stmt.rfind("let", 0) == 0 && stmt.size() > 3 && std::isspace(static_cast<unsigned char>(stmt[3]))) {
                std::string rest = trim(std::string_view(stmt).substr(3));
                const size_t eq = rest.find('=');
                if (eq == std::string::npos) {
                    error = "Expected '=' in MSSL let statement: " + stmt;
                    return false;
                }
                std::string lhs = trim(std::string_view(rest).substr(0, eq));
                std::string rhs = trim(std::string_view(rest).substr(eq + 1));
                std::string var_name = lhs;
                MsslType vtype = MsslType::Unknown;
                if (const size_t colon = lhs.find(':'); colon != std::string::npos) {
                    var_name = trim(std::string_view(lhs).substr(0, colon));
                    vtype = parse_type_name(trim(std::string_view(lhs).substr(colon + 1)));
                }
                if (vtype == MsslType::Unknown) {
                    vtype = infer_expr_type(rhs, scope, fn_rets);
                }
                scope[var_name] = vtype;
                out_glsl += indent() + glsl_type_name(vtype) + " " + var_name + " = " +
                            translate_expr(rhs, palette_u32, palette_rgba) + ";\n";
                continue;
            }

            // `out <expr>` inside pixel block
            if (in_pixel && stmt.rfind("out", 0) == 0 && stmt.size() > 3 && std::isspace(static_cast<unsigned char>(stmt[3]))) {
                std::string rhs = trim(std::string_view(stmt).substr(3));
                out_glsl += indent() + "oColor = mssl_to_rgba(" + translate_expr(rhs, palette_u32, palette_rgba) + ");\n";
                continue;
            }

            // `return <expr>`
            if (stmt.rfind("return", 0) == 0 && (stmt.size() == 6 || std::isspace(static_cast<unsigned char>(stmt[6])))) {
                std::string rhs = (stmt.size() > 6) ? trim(std::string_view(stmt).substr(6)) : std::string{};
                if (in_pixel) {
                    if (!rhs.empty()) {
                        out_glsl += indent() + "oColor = mssl_to_rgba(" + translate_expr(rhs, palette_u32, palette_rgba) + ");\n";
                    }
                    out_glsl += indent() + "return;\n";
                } else {
                    if (!rhs.empty() && inferred_fn_ret == MsslType::Unknown) {
                        inferred_fn_ret = infer_expr_type(rhs, scope, fn_rets);
                    }
                    out_glsl += indent() + (rhs.empty() ? "return;\n" : ("return " + translate_expr(rhs, palette_u32, palette_rgba) + ";\n"));
                }
                continue;
            }

            // Regular statement (assignment / expression / break / continue)
            out_glsl += indent() + translate_expr(stmt, palette_u32, palette_rgba) + ";\n";
        }
        return true;
    }
};

struct Cursor {
    std::string_view src;
    size_t pos = 0;

    void skip_ws() {
        while (pos < src.size() && (std::isspace(static_cast<unsigned char>(src[pos])) || src[pos] == ';')) ++pos;
    }
    bool eof() { skip_ws(); return pos >= src.size(); }
    std::string read_ident() {
        skip_ws();
        if (pos >= src.size() || !is_ident_start(src[pos])) return {};
        const size_t st = pos++;
        while (pos < src.size() && is_ident_char(src[pos])) ++pos;
        return std::string(src.substr(st, pos - st));
    }
    bool read_string(std::string& out) {
        skip_ws();
        if (pos >= src.size() || src[pos] != '"') return false;
        ++pos;
        out.clear();
        while (pos < src.size() && src[pos] != '"') {
            if (src[pos] == '\\' && pos + 1 < src.size()) {
                ++pos;
            }
            out.push_back(src[pos++]);
        }
        if (pos >= src.size()) return false;
        ++pos;
        return true;
    }
    bool read_number(float& out) {
        skip_ws();
        size_t st = pos;
        if (pos < src.size() && (src[pos] == '-' || src[pos] == '+')) ++pos;
        size_t d0 = pos;
        while (pos < src.size() && (std::isdigit(static_cast<unsigned char>(src[pos])) || src[pos] == '.')) ++pos;
        if (pos == d0) { pos = st; return false; }
        std::string tmp(src.substr(st, pos - st));
        out = std::strtof(tmp.c_str(), nullptr);
        return true;
    }
    bool consume(char ch) {
        skip_ws();
        if (pos < src.size() && src[pos] == ch) { ++pos; return true; }
        return false;
    }
    bool peek(char ch) {
        skip_ws();
        return pos < src.size() && src[pos] == ch;
    }
    std::string read_hex_token() {
        skip_ws();
        if (pos >= src.size() || src[pos] != '#') return {};
        const size_t st = pos++;
        while (pos < src.size() && is_hex(src[pos])) ++pos;
        return std::string(src.substr(st, pos - st));
    }
};

void parse_palette_block(std::string_view block, TranspileCtx& ctx) {
    Cursor cur{block, 0};
    while (!cur.eof()) {
        std::string name = cur.read_ident();
        if (name.empty()) { ++cur.pos; continue; }
        if (!cur.consume(':') && !cur.consume('=')) continue;
        std::string hex = cur.read_hex_token();
        uint32_t u32 = 0;
        float rgba[4]{};
        if (parse_hex_color(hex, u32, rgba)) {
            ctx.palette_u32[name] = u32;
            ctx.palette_rgba[name] = {rgba[0], rgba[1], rgba[2], rgba[3]};
        }
        cur.consume(',');
    }
}

const char* xyzw_comp(int i) noexcept {
    static constexpr const char* k[4] = {"x", "y", "z", "w"};
    return k[i & 3];
}

} // namespace

MsslCompileResult compile_mssl(std::string_view src, bool expect_draw, bool force_mode) {
    MsslCompileResult res;
    res.is_post = !expect_draw;

    const std::string clean = strip_comments(src);
    TranspileCtx ctx;
    ctx.is_post = res.is_post;

    Cursor cur{clean, 0};
    std::string_view shader_body;
    bool found_shader = false;

    while (!cur.eof()) {
        std::string kw = cur.read_ident();
        if (kw == "palette") {
            if (!cur.peek('{')) {
                res.error = "Expected '{' after palette";
                return res;
            }
            const size_t close_b = find_matching_brace(cur.src, cur.pos);
            if (close_b == std::string_view::npos) {
                res.error = "Unclosed '{' in palette block";
                return res;
            }
            parse_palette_block(cur.src.substr(cur.pos + 1, close_b - cur.pos - 1), ctx);
            cur.pos = close_b + 1;
            continue;
        }
        if (kw == "shader") {
            if (!cur.read_string(res.shader_name)) {
                res.error = "Expected quoted shader name after 'shader'";
                return res;
            }
            if (cur.consume('(')) {
                std::string mode = cur.read_ident();
                if (!cur.consume(')')) {
                    res.error = "Expected ')' after shader mode";
                    return res;
                }
                if (mode == "post") {
                    res.is_post = true;
                } else if (mode == "draw") {
                    res.is_post = false;
                } else {
                    res.error = "Unknown shader mode '" + mode + "' (expected 'draw' or 'post')";
                    return res;
                }
                if (force_mode) {
                    ctx.is_post = res.is_post;
                } else {
                    ctx.is_post = res.is_post;
                }
            }
            if (!cur.peek('{')) {
                res.error = "Expected '{' to begin shader body";
                return res;
            }
            const size_t close_b = find_matching_brace(cur.src, cur.pos);
            if (close_b == std::string_view::npos) {
                res.error = "Unclosed '{' in shader body";
                return res;
            }
            shader_body = cur.src.substr(cur.pos + 1, close_b - cur.pos - 1);
            cur.pos = close_b + 1;
            found_shader = true;
            continue;
        }
        res.error = "Unexpected top-level token '" + kw + "' in .mssl (expected 'shader' or 'palette')";
        return res;
    }

    if (!found_shader) {
        res.error = "Missing shader \"name\" (draw|post) { ... } declaration";
        return res;
    }

    // Parse shader body
    struct FnDecl {
        std::string name;
        std::vector<std::pair<std::string, MsslType>> args;
        MsslType ret_type = MsslType::Unknown;
        std::string_view body;
    };
    std::vector<FnDecl> fns;
    std::string_view pixel_body;
    bool has_pixel = false;

    Cursor sc{shader_body, 0};
    while (!sc.eof()) {
        std::string kw = sc.read_ident();
        if (kw == "palette") {
            if (!sc.peek('{')) { res.error = "Expected '{' after palette"; return res; }
            const size_t close_b = find_matching_brace(sc.src, sc.pos);
            if (close_b == std::string_view::npos) { res.error = "Unclosed '{' in palette"; return res; }
            parse_palette_block(sc.src.substr(sc.pos + 1, close_b - sc.pos - 1), ctx);
            sc.pos = close_b + 1;
            continue;
        }
        if (kw == "param") {
            MsslParamInfo p;
            p.name = sc.read_ident();
            if (p.name.empty()) { res.error = "Expected parameter name after 'param'"; return res; }
            const int max_params = res.is_post ? 4 : 16;
            if (static_cast<int>(res.params.size()) >= max_params) {
                res.error = "Too many 'param' declarations (max " + std::to_string(max_params) +
                            (res.is_post ? " in post mode)" : " in draw mode)");
                return res;
            }
            p.slot = static_cast<int>(res.params.size());
            if (sc.consume(':') || sc.consume('=')) {
                sc.read_number(p.default_val);
            }
            res.params.push_back(std::move(p));
            continue;
        }
        if (kw == "color") {
            MsslColorInfo col;
            col.name = sc.read_ident();
            if (col.name.empty()) { res.error = "Expected color name after 'color'"; return res; }
            if (static_cast<int>(res.colors.size()) >= 8) {
                res.error = "Too many 'color' declarations (max 8)";
                return res;
            }
            col.slot = static_cast<int>(res.colors.size());
            if (sc.consume(':') || sc.consume('=')) {
                std::string hex = sc.read_hex_token();
                if (!parse_hex_color(hex, col.rgba_u32, col.rgba)) {
                    res.error = "Expected hex color (#RGB/#RRGGBB/#RRGGBBAA) for color '" + col.name + "'";
                    return res;
                }
            }
            res.colors.push_back(std::move(col));
            continue;
        }
        if (kw == "tex") {
            MsslTexInfo tx;
            tx.name = sc.read_ident();
            if (tx.name.empty()) { res.error = "Expected texture name after 'tex'"; return res; }
            if (static_cast<int>(res.textures.size()) >= 4) {
                res.error = "Too many 'tex' declarations (max 4)";
                return res;
            }
            tx.slot = static_cast<int>(res.textures.size());
            res.textures.push_back(std::move(tx));
            continue;
        }
        if (kw == "fn") {
            FnDecl fn;
            fn.name = sc.read_ident();
            if (fn.name.empty()) { res.error = "Expected function name after 'fn'"; return res; }
            if (sc.consume('(')) {
                while (!sc.eof() && !sc.peek(')')) {
                    std::string aname = sc.read_ident();
                    if (aname.empty()) break;
                    MsslType atype = MsslType::Float;
                    if (sc.consume(':')) {
                        atype = parse_type_name(sc.read_ident());
                        if (atype == MsslType::Unknown) atype = MsslType::Float;
                    }
                    fn.args.emplace_back(std::move(aname), atype);
                    sc.consume(',');
                }
                if (!sc.consume(')')) { res.error = "Expected ')' closing fn parameter list"; return res; }
            }
            sc.skip_ws();
            if (sc.pos + 1 < sc.src.size() && sc.src[sc.pos] == '-' && sc.src[sc.pos + 1] == '>') {
                sc.pos += 2;
                fn.ret_type = parse_type_name(sc.read_ident());
            }
            if (!sc.peek('{')) { res.error = "Expected '{' starting body of fn '" + fn.name + "'"; return res; }
            const size_t close_b = find_matching_brace(sc.src, sc.pos);
            if (close_b == std::string_view::npos) { res.error = "Unclosed '{' in fn '" + fn.name + "'"; return res; }
            fn.body = sc.src.substr(sc.pos + 1, close_b - sc.pos - 1);
            sc.pos = close_b + 1;
            fns.push_back(std::move(fn));
            continue;
        }
        if (kw == "pixel") {
            if (sc.consume('(')) {
                const size_t cp = find_matching_paren(sc.src, sc.pos - 1);
                if (cp == std::string_view::npos) { res.error = "Unclosed '(' after pixel"; return res; }
                sc.pos = cp + 1;
            }
            if (!sc.peek('{')) { res.error = "Expected '{' starting pixel block"; return res; }
            const size_t close_b = find_matching_brace(sc.src, sc.pos);
            if (close_b == std::string_view::npos) { res.error = "Unclosed '{' in pixel block"; return res; }
            pixel_body = sc.src.substr(sc.pos + 1, close_b - sc.pos - 1);
            sc.pos = close_b + 1;
            has_pixel = true;
            continue;
        }
        res.error = "Unexpected declaration '" + kw + "' inside shader block";
        return res;
    }

    if (!has_pixel) {
        res.error = "Shader '" + res.shader_name + "' is missing a pixel { ... } block";
        return res;
    }

    // Build base builtin scope
    std::unordered_map<std::string, MsslType> base_scope;
    base_scope["uv"] = MsslType::Vec2;
    base_scope["pos"] = MsslType::Vec2;
    base_scope["resolution"] = MsslType::Vec2;
    base_scope["time"] = MsslType::Float;
    base_scope["global_time"] = MsslType::Float;
    base_scope["frame"] = MsslType::Float;
    base_scope["audio_level"] = MsslType::Float;
    base_scope["bass"] = MsslType::Float;
    base_scope["mid"] = MsslType::Float;
    base_scope["high"] = MsslType::Float;
    base_scope["beat"] = MsslType::Float;
    base_scope["pi"] = MsslType::Float;
    for (const auto& p : res.params) base_scope[p.name] = MsslType::Float;
    for (const auto& c : res.colors) base_scope[c.name] = MsslType::Vec4;
    for (const auto& kv : ctx.palette_rgba) base_scope[kv.first] = MsslType::Vec4;

    // Emit GLSL 330 prelude
    std::ostringstream glsl;
    glsl << "#version 330 core\n";
    glsl << "// Generated from MSSL shader \"" << res.shader_name << "\" (" << (res.is_post ? "post" : "draw") << ")\n";
    if (res.is_post) {
        glsl << "in vec2 vUV;\n"
             << "out vec4 oColor;\n"
             << "uniform sampler2D uTex;\n"
             << "uniform vec2 uResolution;\n"
             << "uniform float uTime;\n"
             << "uniform vec4 uParams;\n"
             << "uniform vec4 uAudio;\n"
             << "uniform float uBeat;\n";
    } else {
        glsl << "in vec2 vUV;\n"
             << "in vec2 vPos;\n"
             << "out vec4 oColor;\n"
             << "uniform vec2 uResolution;\n"
             << "uniform float uTime;\n"
             << "uniform vec4 uRect;\n"
             << "uniform vec4 uParams[4];\n"
             << "uniform vec4 uColors[8];\n"
             << "uniform sampler2D uTex0;\n"
             << "uniform sampler2D uTex1;\n"
             << "uniform sampler2D uTex2;\n"
             << "uniform sampler2D uTex3;\n"
             << "uniform vec4 uAudio;\n"
             << "uniform float uBeat;\n";
    }

    glsl << R"GLSL(
const float pi = 3.14159265359;
vec4 mssl_to_rgba(vec4 c) { return c; }
vec4 mssl_to_rgba(vec3 c) { return vec4(c, 1.0); }
vec4 mssl_to_rgba(float v) { return vec4(v, v, v, 1.0); }
vec4 rgb(float r, float g, float b) { return vec4(r, g, b, 1.0); }
vec4 rgba(float r, float g, float b, float a) { return vec4(r, g, b, a); }
vec4 with_alpha(vec4 c, float a) { return vec4(c.rgb, a); }
vec4 hsv(float h, float s, float v) {
    vec3 k = clamp(abs(mod(h * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
    return vec4(v * mix(vec3(1.0), k, s), 1.0);
}
float sdf_circle(vec2 p, float r) { return length(p) - r; }
float sdf_box(vec2 p, vec2 b) { vec2 d = abs(p) - b; return length(max(d, 0.0)) + min(max(d.x, d.y), 0.0); }
float sdf_ring(vec2 p, float r, float w) { return abs(length(p) - r) - w * 0.5; }
float sdf_line(vec2 p, vec2 a, vec2 b, float w) {
    vec2 pa = p - a, ba = b - a;
    float h = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-6), 0.0, 1.0);
    return length(pa - ba * h) - w * 0.5;
}
float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453123); }
float noise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash(i), b = hash(i + vec2(1.0, 0.0));
    float c = hash(i + vec2(0.0, 1.0)), d = hash(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}
float fbm(vec2 p) {
    float v = 0.0, a = 0.5;
    for (int i = 0; i < 4; ++i) { v += a * noise(p); p *= 2.02; a *= 0.5; }
    return v;
}
float voronoi(vec2 p) {
    vec2 n = floor(p), f = fract(p);
    float md = 8.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec2 g = vec2(float(x), float(y));
            vec2 o = vec2(hash(n + g), hash(n + g + vec2(17.1, 31.7)));
            vec2 r = g + o - f;
            md = min(md, dot(r, r));
        }
    }
    return sqrt(md);
}
)GLSL";

    if (res.is_post) {
        glsl << "vec4 mssl_sample(vec2 p) { return texture(uTex, p); }\n";
    } else {
        glsl << "vec4 mssl_sample(vec2 p) { return texture(uTex0, p); }\n";
    }
    glsl << "vec4 mssl_sample(sampler2D t, vec2 p) { return texture(t, p); }\n";

    // Texture name aliases
    for (const auto& tx : res.textures) {
        glsl << "#define " << tx.name << " uTex" << tx.slot << "\n";
    }
    glsl << "\n";

    // Emit user helper functions
    for (const auto& fn : fns) {
        std::unordered_map<std::string, MsslType> fn_scope = base_scope;
        for (const auto& [an, at] : fn.args) fn_scope[an] = at;
        ctx.in_pixel = false;
        ctx.inferred_fn_ret = fn.ret_type;
        std::string fbody;
        if (!ctx.translate_block(fn.body, fn_scope, fbody, 1)) {
            res.error = ctx.error;
            return res;
        }
        const MsslType final_ret = (ctx.inferred_fn_ret != MsslType::Unknown) ? ctx.inferred_fn_ret : MsslType::Float;
        ctx.fn_rets[fn.name] = final_ret;
        glsl << glsl_type_name(final_ret) << " " << fn.name << "(";
        for (size_t i = 0; i < fn.args.size(); ++i) {
            if (i > 0) glsl << ", ";
            glsl << glsl_type_name(fn.args[i].second) << " " << fn.args[i].first;
        }
        glsl << ") {\n" << fbody << "}\n\n";
    }

    // Translate pixel block -> void main()
    ctx.in_pixel = true;
    std::unordered_map<std::string, MsslType> pixel_scope = base_scope;
    std::string main_body;
    if (!ctx.translate_block(pixel_body, pixel_scope, main_body, 1)) {
        res.error = ctx.error;
        return res;
    }

    glsl << "void main() {\n"
         << "    vec2 uv = vUV;\n"
         << "    vec2 pos = " << (res.is_post ? "vUV * uResolution" : "vPos") << ";\n"
         << "    vec2 resolution = uResolution;\n"
         << "    float time = uTime;\n"
         << "    float global_time = uTime;\n"
         << "    float frame = floor(uTime * 60.0);\n"
         << "    float audio_level = uAudio.x;\n"
         << "    float bass = uAudio.y;\n"
         << "    float mid = uAudio.z;\n"
         << "    float high = uAudio.w;\n"
         << "    float beat = uBeat;\n";

    for (const auto& p : res.params) {
        if (res.is_post) {
            glsl << "    float " << p.name << " = uParams." << xyzw_comp(p.slot) << ";\n";
        } else {
            glsl << "    float " << p.name << " = uParams[" << (p.slot / 4) << "]." << xyzw_comp(p.slot % 4) << ";\n";
        }
    }
    for (const auto& c : res.colors) {
        if (res.is_post) {
            glsl << "    const vec4 " << c.name << " = " << format_vec4(c.rgba) << ";\n";
        } else {
            glsl << "    vec4 " << c.name << " = (uColors[" << c.slot << "].a > 0.0001 || dot(uColors[" << c.slot
                 << "].rgb, uColors[" << c.slot << "].rgb) > 0.0001) ? uColors[" << c.slot << "] : "
                 << format_vec4(c.rgba) << ";\n";
        }
    }
    glsl << "    oColor = vec4(0.0, 0.0, 0.0, 1.0);\n"
         << main_body
         << "}\n";

    res.glsl = glsl.str();
    res.ok = true;
    return res;
}

} // namespace masl

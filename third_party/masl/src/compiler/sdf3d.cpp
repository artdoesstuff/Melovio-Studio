#include "sdf3d.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace fs = std::filesystem;

namespace masl {

namespace {

std::string to_lower(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

bool ends_with_ci(std::string_view path, std::string_view suffix) noexcept {
    if (path.size() < suffix.size()) return false;
    const size_t off = path.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(path[off + i])) !=
            std::tolower(static_cast<unsigned char>(suffix[i]))) {
            return false;
        }
    }
    return true;
}

std::string fmt_f(double v) {
    if (!std::isfinite(v)) return "0.0";
    if (std::fabs(v) < 1e-7) return "0.0";
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.5f", v);
    std::string s(buf);
    while (s.size() > 1u && s.back() == '0' && s[s.size() - 2u] != '.') s.pop_back();
    if (s.find('.') == std::string::npos) s += ".0";
    if (s == "-0.0") s = "0.0";
    return s;
}

std::string ensure_float_lit(const std::string& num_text) {
    if (num_text.find('.') != std::string::npos ||
        num_text.find('e') != std::string::npos ||
        num_text.find('E') != std::string::npos) {
        return num_text;
    }
    return num_text + ".0";
}

bool parse_hex_color(std::string_view s, float rgba[4]) {
    if (s.size() < 4u || s[0] != '#') return false;
    auto hv = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    const std::string_view h = s.substr(1u);
    for (char c : h) if (hv(c) < 0) return false;
    if (h.size() == 3u) {
        for (int i = 0; i < 3; ++i) rgba[i] = float(hv(h[size_t(i)]) * 17) / 255.0f;
        rgba[3] = 1.0f;
        return true;
    }
    if (h.size() == 6u || h.size() == 8u) {
        const int n = int(h.size() / 2u);
        for (int i = 0; i < n; ++i) rgba[i] = float(hv(h[size_t(i * 2)]) * 16 + hv(h[size_t(i * 2 + 1)])) / 255.0f;
        if (n == 3) rgba[3] = 1.0f;
        return true;
    }
    return false;
}

std::string vec3_lit(const float v[3]) {
    return "vec3(" + fmt_f(v[0]) + ", " + fmt_f(v[1]) + ", " + fmt_f(v[2]) + ")";
}

enum class Tok {
    End, Ident, Number, String, Color,
    LBrace, RBrace, LParen, RParen, Comma, Colon, Semicolon,
    Plus, Minus, Star, Slash, Percent, Dot
};

struct Token {
    Tok         kind = Tok::End;
    std::string text;
    int         line = 1;
};

struct SdfError : std::runtime_error {
    explicit SdfError(const std::string& msg) : std::runtime_error(msg) {}
};

std::vector<Token> tokenize(std::string_view src) {
    std::vector<Token> out;
    size_t i = 0;
    int line = 1;
    while (i < src.size()) {
        const char c = src[i];
        if (c == ' ' || c == '\t' || c == '\r') { ++i; continue; }
        if (c == '\n') { ++line; ++i; continue; }
        if (c == '/' && i + 1 < src.size() && src[i + 1] == '/') {
            i += 2;
            while (i < src.size() && src[i] != '\n') ++i;
            continue;
        }
        if (c == '/' && i + 1 < src.size() && src[i + 1] == '*') {
            i += 2;
            while (i + 1 < src.size() && !(src[i] == '*' && src[i + 1] == '/')) {
                if (src[i] == '\n') ++line;
                ++i;
            }
            i = (i + 1 < src.size()) ? i + 2 : src.size();
            continue;
        }
        if (c == '"') {
            const int sline = line;
            ++i;
            std::string val;
            while (i < src.size() && src[i] != '"') {
                if (src[i] == '\\' && i + 1 < src.size()) {
                    const char nx = src[i + 1];
                    if (nx == 'n') val.push_back('\n');
                    else if (nx == 't') val.push_back('\t');
                    else val.push_back(nx);
                    i += 2;
                    continue;
                }
                if (src[i] == '\n') ++line;
                val.push_back(src[i++]);
            }
            if (i >= src.size()) throw SdfError("Line " + std::to_string(sline) + ": Unterminated string literal");
            ++i;
            out.push_back({Tok::String, std::move(val), sline});
            continue;
        }
        if (c == '#') {
            const size_t s = i++;
            while (i < src.size() && std::isxdigit(static_cast<unsigned char>(src[i]))) ++i;
            out.push_back({Tok::Color, std::string(src.substr(s, i - s)), line});
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(c)) ||
            (c == '.' && i + 1 < src.size() && std::isdigit(static_cast<unsigned char>(src[i + 1])))) {
            const size_t s = i;
            while (i < src.size() && (std::isdigit(static_cast<unsigned char>(src[i])) || src[i] == '.')) ++i;
            out.push_back({Tok::Number, std::string(src.substr(s, i - s)), line});
            continue;
        }
        if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
            const size_t s = i;
            while (i < src.size() && (std::isalnum(static_cast<unsigned char>(src[i])) || src[i] == '_')) ++i;
            out.push_back({Tok::Ident, std::string(src.substr(s, i - s)), line});
            continue;
        }
        switch (c) {
            case '{': out.push_back({Tok::LBrace, "{", line}); break;
            case '}': out.push_back({Tok::RBrace, "}", line}); break;
            case '(': out.push_back({Tok::LParen, "(", line}); break;
            case ')': out.push_back({Tok::RParen, ")", line}); break;
            case ',': out.push_back({Tok::Comma, ",", line}); break;
            case ':': out.push_back({Tok::Colon, ":", line}); break;
            case ';': out.push_back({Tok::Semicolon, ";", line}); break;
            case '+': out.push_back({Tok::Plus, "+", line}); break;
            case '-': out.push_back({Tok::Minus, "-", line}); break;
            case '*': out.push_back({Tok::Star, "*", line}); break;
            case '/': out.push_back({Tok::Slash, "/", line}); break;
            case '.': out.push_back({Tok::Dot, ".", line}); break;
            case '%': out.push_back({Tok::Percent, "%", line}); break;
            default:
                throw SdfError("Line " + std::to_string(line) + ": Unexpected character '" + std::string(1, c) + "'");
        }
        ++i;
    }
    out.push_back({Tok::End, "", line});
    return out;
}

struct MaterialDef {
    std::string name;
    float       color[3]{0.78f, 0.82f, 0.90f};
    int         style = 0; // 0=pbr, 1=toon, 2=emissive, 3=glass, 4=matte, 5=metal
    float       glow = 0.0f;
    float       roughness = 0.42f;
    float       metallic = 0.15f;
};

struct LightDef {
    bool        is_point = false;
    float       vec[3]{-0.5f, 0.8f, 0.4f}; // dir or pos
    float       color[3]{0.95f, 0.96f, 0.98f};
    float       intensity = 1.0f;
};

struct SdfNode {
    std::string kind;
    int         mat_id = 0;
    std::unordered_map<std::string, std::string> args;
    std::vector<std::unique_ptr<SdfNode>> children;
};

struct ObjectDef {
    // Without these, MSVC's std::vector tries to copy the nodes when it grows: its unordered_map may throw on a move.
    ObjectDef() = default;
    ObjectDef(ObjectDef&&) = default;
    ObjectDef& operator=(ObjectDef&&) = default;
    ObjectDef(const ObjectDef&) = delete;
    ObjectDef& operator=(const ObjectDef&) = delete;

    std::string name;
    int         default_mat = 0;
    std::unordered_map<std::string, int> local_mats;
    std::vector<std::unique_ptr<SdfNode>> roots;
};

struct TransformDef {
    std::string pos[3] = {"0.0", "0.0", "0.0"};
    std::string rot[3] = {"0.0", "0.0", "0.0"}; // degrees
    std::string scale[3] = {"1.0", "1.0", "1.0"};
    bool        has_pos = false;
    bool        has_rot = false;
    bool        has_scale = false;
};

struct PlaceDef {
    std::string               object_name;
    std::vector<TransformDef> transforms; // from the outermost group to the place itself
    int                       mat_override = -1;
};

struct SceneData {
    std::string name;
    float sky_top[3]{0.0010f, 0.0012f, 0.0020f};     // colors are linear: #0B0C0F
    float sky_bottom[3]{0.0066f, 0.0078f, 0.0118f};  // #1A1C22
    float fog_color[3]{0.0034f, 0.0037f, 0.0055f};   // #131418
    float fog_density = 0.045f;
    bool  has_camera = false;
    std::string cam_pos[3] = {"0.0", "1.5", "4.4"};
    std::string cam_target[3] = {"0.0", "0.35", "0.0"};
    std::string cam_fov = "50.0";
    bool  aces = false;
    std::vector<MaterialDef> materials;
    std::vector<LightDef>    lights;
    std::vector<ObjectDef>   objects;
    std::unordered_map<std::string, size_t> obj_index;
    std::vector<PlaceDef>    places;
    std::vector<std::unique_ptr<SdfNode>> inline_nodes;
    std::vector<std::string> imported_files;
    std::unordered_set<std::string> visited_imports;
};

int parse_mat_style(const std::string& s) {
    const std::string l = to_lower(s);
    if (l == "toon")     return 1;
    if (l == "emissive") return 2;
    if (l == "glass")    return 3;
    if (l == "matte")    return 4;
    if (l == "metal")    return 5;
    return 0; // pbr
}

class Parser {
public:
    Parser(std::vector<Token> toks, SceneData& data, const std::string& base_dir, const Sdf3DFileResolver& resolver)
        : toks_(std::move(toks)), data_(data), base_dir_(base_dir), resolver_(resolver) {}

    void parse_file(bool is_scene) {
        if (!is_scene) {
            bool saw_obj = false;
            ObjectDef implicit{};
            implicit.name = "object";
            while (!check(Tok::End)) {
                if (check(Tok::Ident) && peek().text == "object") {
                    saw_obj = true;
                    parse_object();
                } else if (check(Tok::Ident) && peek().text == "material") {
                    const int mid = parse_material(nullptr);
                    if (implicit.default_mat == 0) implicit.default_mat = mid;
                } else if (check(Tok::Ident)) {
                    implicit.roots.push_back(parse_sdf_node(implicit));
                } else {
                    throw error_at("Expected 'object', 'material', or SDF primitive");
                }
            }
            if (!saw_obj && !implicit.roots.empty()) {
                data_.name = implicit.name;
                register_object(std::move(implicit));
            }
            if (data_.name.empty() && !data_.objects.empty()) data_.name = data_.objects.front().name;
            if (data_.places.empty() && !data_.objects.empty()) {
                PlaceDef pl{};
                pl.object_name = data_.objects.front().name;
                data_.places.push_back(std::move(pl));
            }
            return;
        }

        while (!check(Tok::End)) {
            if (check(Tok::Ident) && peek().text == "import") {
                advance();
                const Token& path_tok = expect(Tok::String, "Expected quoted .msobj path after import");
                match(Tok::Semicolon);
                load_import(path_tok.text);
            } else if (check(Tok::Ident) && peek().text == "object") {
                parse_object();
            } else if (check(Tok::Ident) && peek().text == "scene") {
                parse_scene();
            } else {
                throw error_at("Expected 'import', 'object', or 'scene'");
            }
        }
        if (data_.places.empty() && data_.inline_nodes.empty() && !data_.objects.empty()) {
            PlaceDef pl{};                      // a scene that places nothing shows its first object
            pl.object_name = data_.objects.front().name;
            data_.places.push_back(std::move(pl));
        }
    }

private:
    const Token& peek(size_t off = 0) const {
        const size_t i = idx_ + off;
        return i < toks_.size() ? toks_[i] : toks_.back();
    }
    bool check(Tok k) const { return peek().kind == k; }
    const Token& advance() { return toks_[idx_ < toks_.size() ? idx_++ : toks_.size() - 1]; }
    bool match(Tok k) { if (check(k)) { advance(); return true; } return false; }
    const Token& expect(Tok k, const char* msg) {
        if (!check(k)) throw error_at(msg);
        return advance();
    }
    SdfError error_at(const std::string& msg) const {
        return SdfError("Line " + std::to_string(peek().line) + ": " + msg);
    }

    int register_material(MaterialDef m) {
        const int id = int(data_.materials.size());
        data_.materials.push_back(std::move(m));
        return id;
    }

    void register_object(ObjectDef obj) {
        const size_t idx = data_.objects.size();
        data_.obj_index[obj.name] = idx;
        data_.objects.push_back(std::move(obj));
    }

    void load_import(const std::string& rel_path) {
        std::string content;
        std::string resolved;
        bool loaded = false;
        if (resolver_) {
            loaded = resolver_(rel_path, content, resolved);
        }
        if (!loaded) {
            fs::path p = base_dir_.empty() ? fs::path(rel_path) : (fs::path(base_dir_) / rel_path);
            std::ifstream ifs(p);
            if (!ifs) {
                throw error_at("Cannot open imported 3D object '" + rel_path + "' (looked in " + p.string() + ")");
            }
            std::ostringstream oss;
            oss << ifs.rdbuf();
            content = oss.str();
            resolved = p.lexically_normal().string();
        }
        if (data_.visited_imports.count(resolved)) return;
        data_.visited_imports.insert(resolved);
        if (!resolved.empty()) data_.imported_files.push_back(resolved);

        std::string sub_dir = base_dir_;
        if (!resolved.empty() && fs::path(resolved).has_parent_path()) {
            sub_dir = fs::path(resolved).parent_path().string();
        }
        try {
            Parser sub(tokenize(content), data_, sub_dir, resolver_);
            const size_t placed = data_.places.size();
            sub.parse_file(false);
            data_.places.resize(placed);        // the scene says where its objects go
        } catch (const SdfError& e) {
            // "Line 12: ..." becomes "tree.msobj:12: ..."; errors from files further in already name their own.
            const std::string what = e.what();
            if (what.rfind("Line ", 0) != 0) throw;
            throw SdfError(fs::path(resolved.empty() ? rel_path : resolved).filename().string() + ":" + what.substr(5));
        }
    }

    // Files may come from anywhere, so nesting has an end before the stack does.
    struct DepthGuard {
        explicit DepthGuard(Parser& p) : parser(p) {
            if (++parser.depth_ > 100) throw parser.error_at("Nested too deeply");
        }
        ~DepthGuard() { --parser.depth_; }
        Parser& parser;
    };

    // Parses float expression -> valid GLSL float expression string
    std::string parse_expr_glsl() { return parse_add(); }
    std::string parse_add() {
        std::string lhs = parse_mul();
        while (check(Tok::Plus) || check(Tok::Minus)) {
            const std::string op = advance().text;
            lhs = "(" + lhs + " " + op + " " + parse_mul() + ")";
        }
        return lhs;
    }
    std::string parse_mul() {
        std::string lhs = parse_unary();
        while (check(Tok::Star) || check(Tok::Slash) || check(Tok::Percent)) {
            const Token t = advance();
            std::string rhs = parse_unary();
            if (t.kind == Tok::Percent) lhs = "mod(" + lhs + ", " + rhs + ")";
            else lhs = "(" + lhs + " " + t.text + " " + rhs + ")";
        }
        return lhs;
    }
    std::string parse_unary() {
        const DepthGuard guard(*this);
        if (match(Tok::Minus)) return "(-" + parse_unary() + ")";
        if (match(Tok::Plus)) return parse_unary();
        return parse_primary();
    }
    std::string parse_primary() {
        if (check(Tok::Number)) return ensure_float_lit(advance().text);
        if (match(Tok::LParen)) {
            std::string e = parse_expr_glsl();
            expect(Tok::RParen, "Expected ')'");
            return "(" + e + ")";
        }
        if (check(Tok::Ident)) {
            const std::string id = advance().text;
            if (match(Tok::LParen)) {
                static const std::unordered_set<std::string> kAllowed = {
                    "sin", "cos", "tan", "abs", "sqrt", "pow", "min", "max",
                    "clamp", "mix", "smoothstep", "fract", "floor", "ceil", "mod", "exp", "sign",
                    "hash", "noise"
                };
                if (!kAllowed.count(id)) {
                    throw error_at("Unsupported function '" + id + "' in 3D SDF expression");
                }
                // hash(x) is a fixed random number for x; noise(x) runs smoothly through such numbers.
                std::string call = (id == "hash" ? "sdfHash" : id == "noise" ? "sdfNoise1" : id) + "(";
                if (!check(Tok::RParen)) {
                    call += parse_expr_glsl();
                    while (match(Tok::Comma)) call += ", " + parse_expr_glsl();
                }
                expect(Tok::RParen, "Expected ')' closing function call");
                return call + ")";
            }
            if (id == "time" || id == "global_time") return "uTime";
            if (id == "beat")  return "uBeat";
            if (id == "audio") return "uAudio.x";
            if (id == "bass")  return "uAudio.y";
            if (id == "mid")   return "uAudio.z";
            if (id == "high")  return "uAudio.w";
            if (id == "pi")    return "3.14159265";
            if (id == "id") { // the cell of the repeat { } around this
                expect(Tok::Dot, "Expected id.x, id.y or id.z");
                const std::string c = expect(Tok::Ident, "Expected id.x, id.y or id.z").text;
                if (c != "x" && c != "y" && c != "z") throw error_at("Expected id.x, id.y or id.z");
                return "gCell." + c;
            }
            throw error_at("Unknown identifier '" + id + "' in 3D SDF expression");
        }
        throw error_at("Expected numeric expression");
    }

    float parse_const_float() {
        bool neg = false;
        if (match(Tok::Minus)) neg = true;
        else match(Tok::Plus);
        const Token& n = expect(Tok::Number, "Expected constant number");
        const float v = std::strtof(n.text.c_str(), nullptr);
        return neg ? -v : v;
    }

    void parse_const_vec3(float out[3]) {
        expect(Tok::LParen, "Expected '(' for vec3");
        out[0] = parse_const_float(); expect(Tok::Comma, "Expected ','");
        out[1] = parse_const_float(); expect(Tok::Comma, "Expected ','");
        out[2] = parse_const_float(); expect(Tok::RParen, "Expected ')'");
    }

    void parse_expr_vec3(std::string out[3]) {
        if (match(Tok::LParen)) {
            out[0] = parse_expr_glsl();
            if (match(Tok::Comma)) {
                out[1] = parse_expr_glsl();
                expect(Tok::Comma, "Expected ',' in vec3");
                out[2] = parse_expr_glsl();
                expect(Tok::RParen, "Expected ')' closing vec3");
            } else {
                expect(Tok::RParen, "Expected ')' closing scalar");
                out[1] = out[0];
                out[2] = out[0];
            }
        } else {
            out[0] = out[1] = out[2] = parse_expr_glsl();
        }
    }

    void parse_color_rgb(float rgb[3]) {
        const Token& tok = expect(Tok::Color, "Expected #hex color");
        float rgba[4]{1, 1, 1, 1};
        if (!parse_hex_color(tok.text, rgba)) throw error_at("Invalid hex color '" + tok.text + "'");
        // #hex is sRGB. The shader adds light linearly and encodes at the end, so that the color looks as written.
        for (int c = 0; c < 3; ++c) rgb[c] = std::pow(rgba[c], 2.2f);
    }

    int parse_material(ObjectDef* obj) {
        expect(Tok::Ident, "Expected 'material'");
        const std::string mname = expect(Tok::Ident, "Expected material name").text;
        expect(Tok::LBrace, "Expected '{' starting material block");
        MaterialDef m{};
        m.name = mname;
        while (!check(Tok::RBrace) && !check(Tok::End)) {
            const std::string key = expect(Tok::Ident, "Expected material property").text;
            expect(Tok::Colon, "Expected ':'");
            if (key == "color") parse_color_rgb(m.color);
            else if (key == "style") m.style = parse_mat_style(expect(Tok::Ident, "Expected material style").text);
            else if (key == "glow") m.glow = parse_const_float();
            else if (key == "roughness") m.roughness = std::clamp(parse_const_float(), 0.04f, 1.0f);
            else if (key == "metallic") m.metallic = std::clamp(parse_const_float(), 0.0f, 1.0f);
            else throw error_at("Unknown material property '" + key + "'");
            match(Tok::Comma);
            match(Tok::Semicolon);
        }
        expect(Tok::RBrace, "Expected '}' closing material block");
        const int id = register_material(std::move(m));
        if (obj) obj->local_mats[mname] = id;
        return id;
    }

    void parse_object() {
        expect(Tok::Ident, "Expected 'object'");
        ObjectDef obj{};
        if (check(Tok::String)) obj.name = advance().text;
        else obj.name = expect(Tok::Ident, "Expected object name").text;
        expect(Tok::LBrace, "Expected '{' starting object block");

        bool has_mat = false;
        while (!check(Tok::RBrace) && !check(Tok::End)) {
            if (check(Tok::Ident) && peek().text == "material") {
                const int mid = parse_material(&obj);
                if (!has_mat) { obj.default_mat = mid; has_mat = true; }
            } else {
                obj.roots.push_back(parse_sdf_node(obj));
            }
        }
        expect(Tok::RBrace, "Expected '}' closing object block");
        if (obj.roots.empty()) throw error_at("Object '" + obj.name + "' has no SDF primitives");
        if (data_.name.empty()) data_.name = obj.name;
        register_object(std::move(obj));
    }

    /// Whether "(1, 2, 3)" comes next, and not a calculation that begins with a parenthesis.
    bool vector_ahead() const {
        if (!check(Tok::LParen)) return false;
        int level = 0;
        for (size_t i = idx_; i < toks_.size(); ++i) {
            const Tok k = toks_[i].kind;
            if (k == Tok::LParen) ++level;
            else if (k == Tok::RParen && --level == 0) return false;
            else if (k == Tok::Comma && level == 1) return true;
        }
        return false;
    }

    std::unique_ptr<SdfNode> parse_sdf_node(ObjectDef& obj) {
        const DepthGuard guard(*this);
        const std::string kind = expect(Tok::Ident, "Expected SDF primitive or CSG op").text;
        auto node = std::make_unique<SdfNode>();
        node->kind = kind;
        node->mat_id = obj.default_mat;

        if (match(Tok::LParen)) {
            int pos_idx = 0;
            while (!check(Tok::RParen) && !check(Tok::End)) {
                std::string key;
                if (check(Tok::Ident) && peek(1).kind == Tok::Colon) {
                    key = advance().text;
                    advance(); // ':'
                } else {
                    key = "_" + std::to_string(pos_idx);
                }
                if (key == "mat") {
                    const std::string mn = expect(Tok::Ident, "Expected material name").text;
                    auto it = obj.local_mats.find(mn);
                    if (it == obj.local_mats.end()) throw error_at("Unknown material '" + mn + "'");
                    node->mat_id = it->second;
                } else if (key == "color") {
                    MaterialDef cm{};
                    cm.name = "_inline";
                    parse_color_rgb(cm.color);
                    node->mat_id = register_material(std::move(cm));
                } else if (vector_ahead()) {
                    std::string v[3];
                    parse_expr_vec3(v);
                    node->args[key + ".x"] = v[0];
                    node->args[key + ".y"] = v[1];
                    node->args[key + ".z"] = v[2];
                } else {
                    node->args[key] = parse_expr_glsl();
                }
                ++pos_idx;
                if (!match(Tok::Comma)) break;
            }
            expect(Tok::RParen, "Expected ')' closing SDF args");
        }

        if (match(Tok::LBrace)) {
            while (!check(Tok::RBrace) && !check(Tok::End)) {
                node->children.push_back(parse_sdf_node(obj));
            }
            expect(Tok::RBrace, "Expected '}' closing SDF block");
        }
        match(Tok::Comma);
        match(Tok::Semicolon);
        return node;
    }

    void parse_scene() {
        expect(Tok::Ident, "Expected 'scene'");
        if (check(Tok::String)) data_.name = advance().text;
        else if (check(Tok::Ident)) data_.name = advance().text;
        expect(Tok::LBrace, "Expected '{' starting scene block");

        ObjectDef inline_owner{};
        inline_owner.name = "_scene_inline";
        inline_owner.default_mat = 0;

        while (!check(Tok::RBrace) && !check(Tok::End)) {
            const std::string kw = peek().text;
            if (kw == "sky") {
                advance();
                expect(Tok::LBrace, "Expected '{'");
                while (!check(Tok::RBrace) && !check(Tok::End)) {
                    const std::string k = expect(Tok::Ident, "Expected sky property").text;
                    expect(Tok::Colon, "Expected ':'");
                    if (k == "top") parse_color_rgb(data_.sky_top);
                    else if (k == "bottom") parse_color_rgb(data_.sky_bottom);
                    else if (k == "tonemap") {
                        const std::string tm = to_lower(expect(Tok::Ident, "Expected none or aces").text);
                        if (tm != "none" && tm != "aces") throw error_at("Unknown tonemap '" + tm + "' (none or aces)");
                        data_.aces = tm == "aces";
                    }
                    else throw error_at("Unknown sky property '" + k + "'");
                    match(Tok::Comma); match(Tok::Semicolon);
                }
                expect(Tok::RBrace, "Expected '}'");
            } else if (kw == "fog") {
                advance();
                expect(Tok::LBrace, "Expected '{'");
                while (!check(Tok::RBrace) && !check(Tok::End)) {
                    const std::string k = expect(Tok::Ident, "Expected fog property").text;
                    expect(Tok::Colon, "Expected ':'");
                    if (k == "color") parse_color_rgb(data_.fog_color);
                    else if (k == "density") data_.fog_density = std::max(0.0f, parse_const_float());
                    else throw error_at("Unknown fog property '" + k + "'");
                    match(Tok::Comma); match(Tok::Semicolon);
                }
                expect(Tok::RBrace, "Expected '}'");
            } else if (kw == "camera3d") {
                advance();
                if (check(Tok::Ident) || check(Tok::String)) advance(); // optional camera name
                expect(Tok::LBrace, "Expected '{'");
                data_.has_camera = true;
                while (!check(Tok::RBrace) && !check(Tok::End)) {
                    const std::string k = expect(Tok::Ident, "Expected camera3d property").text;
                    expect(Tok::Colon, "Expected ':'");
                    if (k == "pos") parse_expr_vec3(data_.cam_pos);
                    else if (k == "target") parse_expr_vec3(data_.cam_target);
                    else if (k == "fov") data_.cam_fov = parse_expr_glsl();
                    else throw error_at("Unknown camera3d property '" + k + "'");
                    match(Tok::Comma); match(Tok::Semicolon);
                }
                expect(Tok::RBrace, "Expected '}'");
            } else if (kw == "light") {
                advance();
                if (check(Tok::Ident) || check(Tok::String)) advance();
                expect(Tok::LBrace, "Expected '{'");
                LightDef l{};
                while (!check(Tok::RBrace) && !check(Tok::End)) {
                    const std::string k = expect(Tok::Ident, "Expected light property").text;
                    expect(Tok::Colon, "Expected ':'");
                    if (k == "kind") l.is_point = (to_lower(expect(Tok::Ident, "Expected light kind").text) == "point");
                    else if (k == "dir") { parse_const_vec3(l.vec); l.is_point = false; }
                    else if (k == "pos") { parse_const_vec3(l.vec); l.is_point = true; }
                    else if (k == "color") parse_color_rgb(l.color);
                    else if (k == "intensity") l.intensity = std::max(0.0f, parse_const_float());
                    else throw error_at("Unknown light property '" + k + "'");
                    match(Tok::Comma); match(Tok::Semicolon);
                }
                expect(Tok::RBrace, "Expected '}'");
                if (data_.lights.size() < 8u) data_.lights.push_back(l);
            } else if (kw == "material") {
                parse_material(&inline_owner);
            } else if (kw == "place") {
                parse_place(nullptr);
            } else if (kw == "group") {
                parse_group(nullptr);
            } else if (kw == "object") {
                parse_object();
            } else {
                data_.inline_nodes.push_back(parse_sdf_node(inline_owner));
            }
        }
        expect(Tok::RBrace, "Expected '}' closing scene block");
    }

    bool parse_transform_property(const std::string& k, TransformDef& t) {
        if (k == "pos") { parse_expr_vec3(t.pos); t.has_pos = true; }
        else if (k == "rot") { parse_expr_vec3(t.rot); t.has_rot = true; }
        else if (k == "scale") { parse_expr_vec3(t.scale); t.has_scale = true; }
        else return false;
        return true;
    }

    void parse_place(const std::vector<TransformDef>* groups) {
        expect(Tok::Ident, "Expected 'place'");
        PlaceDef pl{};
        if (groups) pl.transforms = *groups;
        TransformDef own{};
        if (check(Tok::String)) pl.object_name = advance().text;
        else pl.object_name = expect(Tok::Ident, "Expected object name in place").text;
        if (!data_.obj_index.count(pl.object_name)) {
            throw error_at("Object '" + pl.object_name + "' is not defined or imported");
        }
        if (match(Tok::LBrace)) {
            while (!check(Tok::RBrace) && !check(Tok::End)) {
                const std::string k = expect(Tok::Ident, "Expected place property").text;
                expect(Tok::Colon, "Expected ':'");
                if (k == "color") {
                    MaterialDef cm{};
                    cm.name = "_place_col";
                    parse_color_rgb(cm.color);
                    pl.mat_override = register_material(std::move(cm));
                } else if (!parse_transform_property(k, own)) {
                    throw error_at("Unknown place property '" + k + "'");
                }
                match(Tok::Comma); match(Tok::Semicolon);
            }
            expect(Tok::RBrace, "Expected '}' closing place block");
        }
        pl.transforms.push_back(std::move(own));
        data_.places.push_back(std::move(pl));
    }

    // What is inside a group moves, turns and grows with it. The group's own properties count for everything in it,
    // also for what stands above them.
    void parse_group(const std::vector<TransformDef>* groups) {
        const DepthGuard guard(*this);
        expect(Tok::Ident, "Expected 'group'");
        if (check(Tok::Ident) || check(Tok::String)) advance();
        expect(Tok::LBrace, "Expected '{' starting group block");
        std::vector<TransformDef> chain;
        if (groups) chain = *groups;
        chain.emplace_back();
        const size_t level = chain.size() - 1;
        const size_t first_place = data_.places.size();
        while (!check(Tok::RBrace) && !check(Tok::End)) {
            const std::string k = peek().text;
            if (k == "place") {
                parse_place(&chain);
            } else if (k == "group") {
                parse_group(&chain);
            } else {
                advance();
                expect(Tok::Colon, "Expected ':', 'place' or 'group' inside group block");
                if (!parse_transform_property(k, chain[level])) throw error_at("Unexpected '" + k + "' inside group block");
                match(Tok::Comma); match(Tok::Semicolon);
            }
        }
        expect(Tok::RBrace, "Expected '}' closing group block");
        for (size_t i = first_place; i < data_.places.size(); ++i) data_.places[i].transforms[level] = chain[level];
    }

    std::vector<Token>       toks_;
    size_t                   idx_ = 0;
    SceneData&               data_;
    std::string              base_dir_;
    const Sdf3DFileResolver& resolver_;
    int                      depth_ = 0;
};

// ==================== GLSL Codegen ====================

std::string arg_or(const SdfNode& n, const char* k, const char* pos_k, const std::string& def) {
    if (auto it = n.args.find(k); it != n.args.end()) return it->second;
    if (pos_k) {
        if (auto it = n.args.find(pos_k); it != n.args.end()) return it->second;
    }
    return def;
}

std::string vec3_arg(const SdfNode& n, const char* k, const char* def_x, const char* def_y, const char* def_z,
                     bool allow_pos_scalars = false) {
    const std::string kx = std::string(k) + ".x";
    if (n.args.count(kx)) {
        return "vec3(" + n.args.at(kx) + ", " + n.args.at(std::string(k) + ".y") + ", " +
               n.args.at(std::string(k) + ".z") + ")";
    }
    if (auto it = n.args.find(k); it != n.args.end()) {
        return "vec3(" + it->second + ")";
    }
    if (allow_pos_scalars && n.args.count("_0")) {
        const std::string x = n.args.at("_0");
        const std::string y = n.args.count("_1") ? n.args.at("_1") : x;
        const std::string z = n.args.count("_2") ? n.args.at("_2") : x;
        return "vec3(" + x + ", " + y + ", " + z + ")";
    }
    return "vec3(" + std::string(def_x) + ", " + def_y + ", " + def_z + ")";
}

void emit_node_glsl(std::ostringstream& os, const SdfNode& n, const std::string& pvar,
                    const std::string& out_var, int& id_gen) {
    const std::string& k = n.kind;
    const std::string mid = fmt_f(double(n.mat_id));

    auto emit_children_union = [&](const std::string& cpvar, const std::string& res_var) {
        if (n.children.empty()) {
            os << "    vec2 " << res_var << " = vec2(1e5, 0.0);\n";
            return;
        }
        const std::string first_v = "n" + std::to_string(id_gen++);
        emit_node_glsl(os, *n.children[0], cpvar, first_v, id_gen);
        os << "    vec2 " << res_var << " = " << first_v << ";\n";
        for (size_t i = 1; i < n.children.size(); ++i) {
            const std::string cv = "n" + std::to_string(id_gen++);
            emit_node_glsl(os, *n.children[i], cpvar, cv, id_gen);
            os << "    " << res_var << " = opU(" << res_var << ", " << cv << ");\n";
        }
    };

    // Primitives
    if (k == "sphere") {
        const std::string r = arg_or(n, "r", "_0", "0.5");
        os << "    vec2 " << out_var << " = vec2(sdSphere(" << pvar << ", " << r << "), " << mid << ");\n";
    } else if (k == "box" || k == "rounded_box") {
        const std::string sz = vec3_arg(n, "size", "0.8", "0.8", "0.8", true);
        const std::string rd = arg_or(n, "round", "r", k == "rounded_box" ? "0.08" : "0.0");
        os << "    vec2 " << out_var << " = vec2(sdBox(" << pvar << ", (" << sz << ") * 0.5 - vec3(" << rd << ")) - (" << rd << "), " << mid << ");\n";
    } else if (k == "cylinder") {
        const std::string r = arg_or(n, "r", "_0", "0.4");
        const std::string h = arg_or(n, "h", "_1", "1.0");
        os << "    vec2 " << out_var << " = vec2(sdCylinder(" << pvar << ", " << r << ", (" << h << ") * 0.5), " << mid << ");\n";
    } else if (k == "torus") {
        const std::string maj = arg_or(n, "major", "_0", "0.9");
        const std::string mn  = arg_or(n, "minor", "_1", "0.22");
        os << "    vec2 " << out_var << " = vec2(sdTorus(" << pvar << ", vec2(" << maj << ", " << mn << ")), " << mid << ");\n";
    } else if (k == "cone") {
        const std::string r = arg_or(n, "r", "_0", "0.5");
        const std::string h = arg_or(n, "h", "_1", "1.0");
        os << "    vec2 " << out_var << " = vec2(sdCone(" << pvar << ", " << r << ", " << h << "), " << mid << ");\n";
    } else if (k == "capsule") {
        const std::string h = arg_or(n, "h", "_0", "1.0");
        const std::string r = arg_or(n, "r", "_1", "0.25");
        os << "    vec2 " << out_var << " = vec2(sdCapsule(" << pvar << ", (" << h << ") * 0.5, " << r << "), " << mid << ");\n";
    } else if (k == "plane") {
        const std::string y = arg_or(n, "y", "_0", "0.0");
        os << "    vec2 " << out_var << " = vec2(" << pvar << ".y - (" << y << "), " << mid << ");\n";
    } else if (k == "ellipsoid") {
        const std::string sz = vec3_arg(n, "size", "0.6", "1.0", "0.5", true);
        os << "    vec2 " << out_var << " = vec2(sdEllipsoid(" << pvar << ", (" << sz << ") * 0.5), " << mid << ");\n";
    } else if (k == "octahedron") {
        const std::string r = arg_or(n, "r", "_0", "0.6");
        os << "    vec2 " << out_var << " = vec2(sdOctahedron(" << pvar << ", " << r << "), " << mid << ");\n";
    }
    else if (k == "hex_prism" || k == "tri_prism") {
        const std::string r = arg_or(n, "r", "_0", "0.5");
        const std::string h = arg_or(n, "h", "_1", "0.6");
        os << "    vec2 " << out_var << " = vec2(" << (k == "hex_prism" ? "sdHexPrism" : "sdTriPrism") << "(" << pvar << ", " << r << ", (" << h << ") * 0.5), " << mid << ");\n";
    } else if (k == "capped_cone" || k == "round_cone") {
        const std::string r1 = arg_or(n, "r1", "_0", "0.5");
        const std::string r2 = arg_or(n, "r2", "_1", "0.25");
        const std::string h  = arg_or(n, "h", "_2", "1.0");
        os << "    vec2 " << out_var << " = vec2(" << (k == "capped_cone" ? "sdCappedCone" : "sdRoundCone") << "(" << pvar << ", " << r1 << ", " << r2 << ", " << h << "), " << mid << ");\n";
    } else if (k == "link") {
        const std::string len = arg_or(n, "length", "_0", "0.5");
        const std::string maj = arg_or(n, "major", "_1", "0.35");
        const std::string mn  = arg_or(n, "minor", "_2", "0.1");
        os << "    vec2 " << out_var << " = vec2(sdLink(" << pvar << ", (" << len << ") * 0.5, " << maj << ", " << mn << "), " << mid << ");\n";
    }
    // Flat shapes for extrude { } and revolve { }
    else if (k == "circle") {
        os << "    vec2 " << out_var << " = vec2(length(" << pvar << ".xy) - (" << arg_or(n, "r", "_0", "0.5") << "), " << mid << ");\n";
    } else if (k == "rect") {
        const std::string w = arg_or(n, "w", "_0", "0.8"), h = arg_or(n, "h", "_1", "0.5"), rd = arg_or(n, "round", "r", "0.0");
        os << "    vec2 " << out_var << " = vec2(sdRect2(" << pvar << ".xy, vec2(" << w << ", " << h << ") * 0.5 - vec2(" << rd << ")) - (" << rd << "), " << mid << ");\n";
    } else if (k == "polygon" || k == "star") {
        const std::string r = arg_or(n, "r", "_0", "0.5"), sides = arg_or(n, k == "star" ? "points" : "sides", "_1", k == "star" ? "5.0" : "6.0");
        const std::string in = k == "star" ? arg_or(n, "inner", "_2", "0.45") : std::string("-1.0");
        os << "    vec2 " << out_var << " = vec2(sdStar2(" << pvar << ".xy, " << r << ", " << sides << ", " << in << "), " << mid << ");\n";
    } else if (k == "extrude") {
        const std::string rv = "r" + std::to_string(id_gen++);
        const std::string wv = "w" + std::to_string(id_gen++);
        emit_children_union(pvar, rv);
        os << "    vec2 " << wv << " = vec2(" << rv << ".x, abs(" << pvar << ".z) - (" << arg_or(n, "h", "_0", "0.4") << ") * 0.5);\n";
        os << "    vec2 " << out_var << " = vec2(min(max(" << wv << ".x, " << wv << ".y), 0.0) + length(max(" << wv << ", vec2(0.0))), " << rv << ".y);\n";
    } else if (k == "revolve") {
        const std::string np = "p" + std::to_string(id_gen++);
        os << "    vec3 " << np << " = vec3(length(" << pvar << ".xz) - (" << arg_or(n, "offset", "_0", "0.8") << "), " << pvar << ".y, 0.0);\n";
        emit_children_union(np, out_var);
    }
    // CSG Boolean blocks
    else if (k == "union" || k == "smooth_union" || k == "subtract" ||
             k == "smooth_subtract" || k == "intersect" || k == "smooth_intersect") {
        if (n.children.empty()) {
            os << "    vec2 " << out_var << " = vec2(1e5, 0.0);\n";
            return;
        }
        const std::string kv = arg_or(n, "k", "_0", "0.18");
        const std::string first_v = "n" + std::to_string(id_gen++);
        emit_node_glsl(os, *n.children[0], pvar, first_v, id_gen);
        os << "    vec2 " << out_var << " = " << first_v << ";\n";
        for (size_t i = 1; i < n.children.size(); ++i) {
            const std::string cv = "n" + std::to_string(id_gen++);
            emit_node_glsl(os, *n.children[i], pvar, cv, id_gen);
            if (k == "union")                os << "    " << out_var << " = opU(" << out_var << ", " << cv << ");\n";
            else if (k == "smooth_union")    os << "    " << out_var << " = opSmoothU(" << out_var << ", " << cv << ", " << kv << ");\n";
            else if (k == "subtract")        os << "    " << out_var << " = opSub(" << out_var << ", " << cv << ");\n";
            else if (k == "smooth_subtract") os << "    " << out_var << " = opSmoothSub(" << out_var << ", " << cv << ", " << kv << ");\n";
            else if (k == "intersect")       os << "    " << out_var << " = opInt(" << out_var << ", " << cv << ");\n";
            else                             os << "    " << out_var << " = opSmoothInt(" << out_var << ", " << cv << ", " << kv << ");\n";
        }
    }
    // Transform & domain ops
    else if (k == "translate") {
        const std::string off = vec3_arg(n, "pos", "0.0", "0.0", "0.0", true);
        const std::string np = "p" + std::to_string(id_gen++);
        os << "    vec3 " << np << " = " << pvar << " - (" << off << ");\n";
        emit_children_union(np, out_var);
    } else if (k == "rotate") {
        const std::string rot = vec3_arg(n, "rot", "0.0", "0.0", "0.0", true);
        const std::string np = "p" + std::to_string(id_gen++);
        os << "    vec3 " << np << " = invRotEuler(" << pvar << ", radians(" << rot << "));\n";
        emit_children_union(np, out_var);
    } else if (k == "scale") {
        const std::string sc = vec3_arg(n, "s", "1.0", "1.0", "1.0", true);
        const std::string sv = "s" + std::to_string(id_gen++);
        const std::string np = "p" + std::to_string(id_gen++);
        const std::string rv = "r" + std::to_string(id_gen++);
        os << "    vec3 " << sv << " = max(abs(" << sc << "), vec3(0.001));\n";
        os << "    vec3 " << np << " = " << pvar << " / " << sv << ";\n";
        emit_children_union(np, rv);
        os << "    vec2 " << out_var << " = vec2(" << rv << ".x * min(" << sv << ".x, min(" << sv << ".y, " << sv << ".z)), " << rv << ".y);\n";
    } else if (k == "repeat") {
        const std::string rep = vec3_arg(n, "period", "2.0", "0.0", "2.0", true);
        const std::string rv = "c" + std::to_string(id_gen++);
        const std::string np = "p" + std::to_string(id_gen++);
        os << "    vec3 " << rv << " = " << rep << ";\n";
        os << "    vec3 " << np << " = " << pvar << ";\n";
        os << "    if (" << rv << ".x > 0.001) " << np << ".x = mod(" << np << ".x + 0.5 * " << rv << ".x, " << rv << ".x) - 0.5 * " << rv << ".x;\n";
        os << "    if (" << rv << ".y > 0.001) " << np << ".y = mod(" << np << ".y + 0.5 * " << rv << ".y, " << rv << ".y) - 0.5 * " << rv << ".y;\n";
        os << "    if (" << rv << ".z > 0.001) " << np << ".z = mod(" << np << ".z + 0.5 * " << rv << ".z, " << rv << ".z) - 0.5 * " << rv << ".z;\n";
        const std::string ov = "o" + std::to_string(id_gen++);
        os << "    vec3 " << ov << " = gCell;\n";
        os << "    gCell = vec3(" << rv << ".x > 0.001 ? floor(" << pvar << ".x / " << rv << ".x + 0.5) : 0.0, "
           << rv << ".y > 0.001 ? floor(" << pvar << ".y / " << rv << ".y + 0.5) : 0.0, "
           << rv << ".z > 0.001 ? floor(" << pvar << ".z / " << rv << ".z + 0.5) : 0.0);\n";
        emit_children_union(np, out_var);
        // Neighbours may be larger than this cell's copy, so no step goes further than to the edge of the cell.
        os << "    " << out_var << ".x = min(" << out_var << ".x, max(0.04, 0.5 * min("
           << rv << ".x > 0.001 ? " << rv << ".x : 1e5, min(" << rv << ".y > 0.001 ? " << rv << ".y : 1e5, " << rv << ".z > 0.001 ? " << rv << ".z : 1e5))));\n";
        os << "    gCell = " << ov << ";\n";
    } else if (k == "mirror") {
        const std::string mv = vec3_arg(n, "axis", "1.0", "0.0", "0.0", true);
        const std::string av = "m" + std::to_string(id_gen++);
        const std::string np = "p" + std::to_string(id_gen++);
        os << "    vec3 " << av << " = " << mv << ";\n";
        os << "    vec3 " << np << " = vec3("
           << av << ".x > 0.5 ? abs(" << pvar << ".x) : " << pvar << ".x, "
           << av << ".y > 0.5 ? abs(" << pvar << ".y) : " << pvar << ".y, "
           << av << ".z > 0.5 ? abs(" << pvar << ".z) : " << pvar << ".z);\n";
        emit_children_union(np, out_var);
    } else if (k == "twist") {
        const std::string tw = arg_or(n, "k", "_0", "0.5");
        const std::string np = "p" + std::to_string(id_gen++);
        os << "    vec3 " << np << " = opTwist(" << pvar << ", " << tw << ");\n";
        emit_children_union(np, out_var);
    } else if (k == "bend") {
        const std::string bk = arg_or(n, "k", "_0", "0.3");
        const std::string np = "p" + std::to_string(id_gen++);
        os << "    vec3 " << np << " = opBend(" << pvar << ", " << bk << ");\n";
        emit_children_union(np, out_var);
    } else if (k == "displace" || k == "noise") {
        const std::string amp = arg_or(n, "amp", "_0", "0.08");
        const std::string frq = arg_or(n, "freq", "_1", "6.0");
        const std::string rv = "r" + std::to_string(id_gen++);
        emit_children_union(pvar, rv);
        const std::string wave = "w" + std::to_string(id_gen++);
        if (k == "noise") os << "    float " << wave << " = (" << amp << ") * sdfNoise3(" << pvar << " * (" << frq << "));\n";
        else os << "    float " << wave << " = (" << amp << ") * sin((" << frq << ") * " << pvar << ".x) * sin((" << frq << ") * " << pvar << ".y) * sin((" << frq << ") * " << pvar << ".z);\n";
        os << "    vec2 " << out_var << " = vec2(" << rv << ".x + " << wave << ", " << rv << ".y);\n";
    } else {
        throw SdfError("Unknown SDF primitive/op '" + k + "'");
    }
}

std::string build_glsl(const SceneData& data) {
    std::ostringstream os;
    os << R"GLSL(#version 330 core
in vec2 vUV;
out vec4 oColor;

uniform float uTime;
uniform vec2  uResolution;
uniform vec4  uParams[4];
uniform vec4  uColors[8];
uniform vec4  uAudio;
uniform float uBeat;

mat2 rot2(float a) {
    float c = cos(a), s = sin(a);
    return mat2(c, -s, s, c);
}
vec3 invRotEuler(vec3 p, vec3 rad) {
    p.xz = rot2(rad.y) * p.xz;
    p.yz = rot2(rad.x) * p.yz;
    p.xy = rot2(rad.z) * p.xy;
    return p;
}
vec3 opTwist(vec3 p, float k) {
    float c = cos(k * p.y), s = sin(k * p.y);
    return vec3(c * p.x - s * p.z, p.y, s * p.x + c * p.z);
}
vec3 opBend(vec3 p, float k) {
    float c = cos(k * p.x), s = sin(k * p.x);
    return vec3(c * p.x - s * p.y, s * p.x + c * p.y, p.z);
}
float sdSphere(vec3 p, float r) { return length(p) - r; }
float sdBox(vec3 p, vec3 b) {
    vec3 q = abs(p) - b;
    return length(max(q, vec3(0.0))) + min(max(q.x, max(q.y, q.z)), 0.0);
}
float sdCylinder(vec3 p, float r, float h) {
    vec2 d = abs(vec2(length(p.xz), p.y)) - vec2(r, h);
    return min(max(d.x, d.y), 0.0) + length(max(d, vec2(0.0)));
}
float sdTorus(vec3 p, vec2 t) {
    vec2 q = vec2(length(p.xz) - t.x, p.y);
    return length(q) - t.y;
}
float sdCapsule(vec3 p, float h, float r) {
    p.y -= clamp(p.y, -h, h);
    return length(p) - r;
}
float sdCone(vec3 p, float r, float h) {
    vec2 q = vec2(length(p.xz), p.y + h * 0.5);
    vec2 tip = vec2(0.0, h);
    vec2 base = vec2(r, 0.0);
    vec2 e = base - tip;
    vec2 w = q - tip;
    vec2 d1 = w - e * clamp(dot(w, e) / max(dot(e, e), 1e-5), 0.0, 1.0);
    vec2 d2 = vec2(q.x - clamp(q.x, 0.0, r), q.y);
    float s = (w.x * e.y - w.y * e.x >= 0.0 && q.y >= 0.0 && q.y <= h) ? -1.0 : 1.0;
    return s * min(length(d1), length(d2));
}
float sdEllipsoid(vec3 p, vec3 r) {
    vec3 rr = max(r, vec3(0.001));
    float k0 = length(p / rr);
    float k1 = length(p / (rr * rr));
    return k0 * (k0 - 1.0) / max(k1, 1e-5);
}
float sdOctahedron(vec3 p, float s) {
    p = abs(p);
    return (p.x + p.y + p.z - s) * 0.57735027;
}
float sdHexPrism(vec3 p, float r, float h) {
    const vec3 k = vec3(-0.8660254, 0.5, 0.57735);
    vec3 q = abs(p.xzy);
    q.xy -= 2.0 * min(dot(k.xy, q.xy), 0.0) * k.xy;
    vec2 d = vec2(length(q.xy - vec2(clamp(q.x, -k.z * r, k.z * r), r)) * sign(q.y - r), q.z - h);
    return min(max(d.x, d.y), 0.0) + length(max(d, vec2(0.0)));
}
float sdTriPrism(vec3 p, float r, float h) {
    vec3 q = abs(p);
    return max(q.y - h, max(q.x * 0.8660254 + p.z * 0.5, -p.z) - r * 0.5);
}
float sdCappedCone(vec3 p, float r1, float r2, float hh) {
    float h = max(hh * 0.5, 1e-3);
    vec2 q = vec2(length(p.xz), p.y);
    vec2 k1 = vec2(r2, h);
    vec2 k2 = vec2(r2 - r1, 2.0 * h);
    vec2 ca = vec2(q.x - min(q.x, q.y < 0.0 ? r1 : r2), abs(q.y) - h);
    vec2 cb = q - k1 + k2 * clamp(dot(k1 - q, k2) / dot(k2, k2), 0.0, 1.0);
    float s = (cb.x < 0.0 && ca.y < 0.0) ? -1.0 : 1.0;
    return s * sqrt(min(dot(ca, ca), dot(cb, cb)));
}
float sdRoundCone(vec3 p, float r1, float r2, float hh) {
    float h = max(hh, 1e-3);
    vec2 q = vec2(length(p.xz), p.y + h * 0.5);
    float b = clamp((r1 - r2) / h, -0.999, 0.999);
    float a = sqrt(1.0 - b * b);
    float k = dot(q, vec2(-b, a));
    if (k < 0.0) return length(q) - r1;
    if (k > a * h) return length(q - vec2(0.0, h)) - r2;
    return dot(q, vec2(a, b)) - r1;
}
float sdLink(vec3 p, float le, float r1, float r2) {
    vec3 q = vec3(p.x, max(abs(p.y) - le, 0.0), p.z);
    return length(vec2(length(q.xy) - r1, q.z)) - r2;
}
float sdRect2(vec2 p, vec2 b) {
    vec2 q = abs(p) - b;
    return length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0);
}
// A star with its inner radius as a share of the outer one. A negative share gives a regular polygon.
float sdStar2(vec2 p, float r, float n, float inner) {
    float seg = 3.14159265 / max(floor(n + 0.5), 3.0);
    float ang = mod(atan(p.x, p.y) + seg, 2.0 * seg) - seg;
    vec2 q = length(p) * vec2(abs(sin(ang)), cos(ang));
    vec2 tip = vec2(0.0, r);
    float ri = inner < 0.0 ? r * cos(seg) : r * clamp(inner, 0.05, 1.0);
    vec2 dent = ri * vec2(sin(seg), cos(seg));
    vec2 e = dent - tip, w = q - tip;
    float d = length(w - e * clamp(dot(w, e) / dot(e, e), 0.0, 1.0));
    return (e.x * w.y - e.y * w.x) > 0.0 ? d : -d;
}
vec3 gCell = vec3(0.0);
float sdfHash(float n) { return fract(sin(n * 127.1 + 11.7) * 43758.5453); }
float sdfNoise1(float x) {
    float i = floor(x), f = fract(x);
    return mix(sdfHash(i), sdfHash(i + 1.0), f * f * (3.0 - 2.0 * f));
}
float sdfHash3(vec3 p) { return fract(sin(dot(p, vec3(127.1, 311.7, 74.7))) * 43758.5453) * 2.0 - 1.0; }
float sdfNoise3(vec3 x) {
    vec3 i = floor(x), f = fract(x);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(sdfHash3(i), sdfHash3(i + vec3(1.0, 0.0, 0.0)), f.x),
                   mix(sdfHash3(i + vec3(0.0, 1.0, 0.0)), sdfHash3(i + vec3(1.0, 1.0, 0.0)), f.x), f.y),
               mix(mix(sdfHash3(i + vec3(0.0, 0.0, 1.0)), sdfHash3(i + vec3(1.0, 0.0, 1.0)), f.x),
                   mix(sdfHash3(i + vec3(0.0, 1.0, 1.0)), sdfHash3(i + vec3(1.0, 1.0, 1.0)), f.x), f.y), f.z);
}
vec2 opU(vec2 a, vec2 b) { return a.x < b.x ? a : b; }
vec2 opSub(vec2 a, vec2 b) { return a.x > -b.x ? a : vec2(-b.x, b.y); }
vec2 opInt(vec2 a, vec2 b) { return a.x > b.x ? a : b; }
vec2 opSmoothU(vec2 a, vec2 b, float k) {
    float kk = max(k, 1e-4);
    float h = clamp(0.5 + 0.5 * (b.x - a.x) / kk, 0.0, 1.0);
    return vec2(mix(b.x, a.x, h) - kk * h * (1.0 - h), h > 0.5 ? a.y : b.y);
}
vec2 opSmoothSub(vec2 a, vec2 b, float k) {
    float kk = max(k, 1e-4);
    float h = clamp(0.5 - 0.5 * (a.x + b.x) / kk, 0.0, 1.0);
    return vec2(mix(a.x, -b.x, h) + kk * h * (1.0 - h), a.y);
}
vec2 opSmoothInt(vec2 a, vec2 b, float k) {
    float kk = max(k, 1e-4);
    float h = clamp(0.5 - 0.5 * (b.x - a.x) / kk, 0.0, 1.0);
    return vec2(mix(b.x, a.x, h) + kk * h * (1.0 - h), h > 0.5 ? a.y : b.y);
}
)GLSL";

    // Emit object SDF functions
    int id_gen = 0;
    for (size_t oi = 0; oi < data.objects.size(); ++oi) {
        const auto& obj = data.objects[oi];
        os << "vec2 sdf_obj_" << oi << "(vec3 p) {\n";
        const std::string first_v = "n" + std::to_string(id_gen++);
        emit_node_glsl(os, *obj.roots[0], "p", first_v, id_gen);
        os << "    vec2 res = " << first_v << ";\n";
        for (size_t ri = 1; ri < obj.roots.size(); ++ri) {
            const std::string rv = "n" + std::to_string(id_gen++);
            emit_node_glsl(os, *obj.roots[ri], "p", rv, id_gen);
            os << "    res = opU(res, " << rv << ");\n";
        }
        os << "    return res;\n}\n";
    }

    // Emit map_scene(vec3 p). It also notes which place is nearest (from 1), and how far the chosen one is.
    os << "float gWho = 0.0;\nfloat gChosen = 1e5;\n";
    os << "vec2 map_scene(vec3 p) {\n";
    os << "    vec2 res = vec2(1e5, 0.0);\n    gWho = 0.0;\n";
    for (size_t pi = 0; pi < data.places.size(); ++pi) {
        const auto& pl = data.places[pi];
        const size_t oi = data.obj_index.at(pl.object_name);
        const std::string pv = "q" + std::to_string(pi);
        const std::string dv = "d" + std::to_string(pi);
        os << "    vec3 " << pv << " = p;\n";
        std::string shrink; // distances inside a scaled space have to be scaled back
        for (size_t ti = 0; ti < pl.transforms.size(); ++ti) {
            const auto& t = pl.transforms[ti];
            if (t.has_pos) {
                os << "    " << pv << " -= vec3(" << t.pos[0] << ", " << t.pos[1] << ", " << t.pos[2] << ");\n";
            }
            if (t.has_rot) {
                os << "    " << pv << " = invRotEuler(" << pv << ", radians(vec3("
                   << t.rot[0] << ", " << t.rot[1] << ", " << t.rot[2] << ")));\n";
            }
            if (t.has_scale) {
                const std::string sv = "sc" + std::to_string(pi) + "_" + std::to_string(ti);
                os << "    vec3 " << sv << " = max(abs(vec3(" << t.scale[0] << ", " << t.scale[1] << ", " << t.scale[2] << ")), vec3(0.001));\n";
                os << "    " << pv << " /= " << sv << ";\n";
                shrink += " * min(" + sv + ".x, min(" + sv + ".y, " + sv + ".z))";
            }
        }
        os << "    vec2 " << dv << " = sdf_obj_" << oi << "(" << pv << ");\n";
        if (!shrink.empty()) os << "    " << dv << ".x = " << dv << ".x" << shrink << ";\n";
        if (pl.mat_override >= 0) {
            os << "    " << dv << ".y = " << fmt_f(double(pl.mat_override)) << ";\n";
        }
        os << "    if (" << dv << ".x <= res.x) gWho = " << fmt_f(double(pi + 1)) << ";\n";
        os << "    if (uParams[2].z == " << fmt_f(double(pi + 1)) << ") gChosen = " << dv << ".x;\n";
        os << "    res = opU(res, " << dv << ");\n";
    }
    for (size_t ii = 0; ii < data.inline_nodes.size(); ++ii) {
        const std::string iv = "inl" + std::to_string(ii);
        emit_node_glsl(os, *data.inline_nodes[ii], "p", iv, id_gen);
        os << "    if (" << iv << ".x < res.x) gWho = 0.0;\n";
        os << "    res = opU(res, " << iv << ");\n";
    }
    os << "    return res;\n}\n";

    // Material lookup function
    os << "void get_material(int id, out vec3 col, out int style, out float glow, out float rough, out float metal) {\n";
    os << "    col = vec3(0.78, 0.82, 0.90); style = 0; glow = 0.0; rough = 0.42; metal = 0.15;\n";
    for (size_t mi = 0; mi < data.materials.size(); ++mi) {
        const auto& m = data.materials[mi];
        os << "    " << (mi == 0 ? "if" : "else if") << " (id == " << mi << ") { "
           << "col = " << vec3_lit(m.color) << "; style = " << m.style
           << "; glow = " << fmt_f(m.glow) << "; rough = " << fmt_f(m.roughness)
           << "; metal = " << fmt_f(m.metallic) << "; }\n";
    }
    os << "}\n";

    // Normal, shadow, AO helpers
    os << R"GLSL(
vec3 calcNormal(vec3 p) {
    vec2 e = vec2(1.0, -1.0) * 0.0015;
    return normalize(
        e.xyy * map_scene(p + e.xyy).x +
        e.yyx * map_scene(p + e.yyx).x +
        e.yxy * map_scene(p + e.yxy).x +
        e.xxx * map_scene(p + e.xxx).x
    );
}
float calcShadow(vec3 ro, vec3 rd) {
    float res = 1.0;
    float t = 0.03;
    for (int i = 0; i < 20; ++i) {
        float h = map_scene(ro + rd * t).x;
        res = min(res, clamp(10.0 * h / max(t, 0.001), 0.0, 1.0));
        if (res < 0.02 || t > 14.0) break;
        t += clamp(h, 0.02, 0.45);
    }
    return clamp(res, 0.12, 1.0);
}
float calcAO(vec3 p, vec3 n) {
    float occ = 0.0;
    float sca = 1.0;
    for (int i = 1; i <= 3; ++i) {
        float h = 0.08 * float(i);
        float d = map_scene(p + n * h).x;
        occ += (h - d) * sca;
        sca *= 0.65;
    }
    return clamp(1.0 - 1.6 * occ, 0.15, 1.0);
}
vec3 evalLight(vec3 n, vec3 v, vec3 baseCol, int style, float rough, float metal, vec3 ldir, vec3 lcol, float lint, float sh) {
    float ndl = max(dot(n, ldir), 0.0);
    if (style == 1) {
        float band = ndl > 0.65 ? 1.0 : (ndl > 0.25 ? 0.58 : 0.24);
        return baseCol * lcol * (band * lint * mix(0.45, 1.0, sh));
    }
    vec3 h = normalize(ldir + v);
    float shin = mix(96.0, 8.0, rough * rough);
    float spec = pow(max(dot(n, h), 0.0), shin) * mix(0.25, 0.95, metal);
    vec3 diff = baseCol * (1.0 - metal * 0.65) * ndl;
    return (diff + lcol * spec) * lcol * lint * sh;
}
void main() {
    // MASL draw_shader_rect uses top-left vUV=(0,0); flip Y so +Y is world up.
    vec2 ndc = vec2(vUV.x * 2.0 - 1.0, 1.0 - vUV.y * 2.0);
    ndc.x *= uResolution.x / max(uResolution.y, 1.0);

    vec3 ro = vec3()GLSL" << data.cam_pos[0] << ", " << data.cam_pos[1] << ", " << data.cam_pos[2] << R"GLSL();
    vec3 ta = vec3()GLSL" << data.cam_target[0] << ", " << data.cam_target[1] << ", " << data.cam_target[2] << R"GLSL();
    float fov = clamp()GLSL" << data.cam_fov << R"GLSL(, 15.0, 120.0);
    if (uParams[0].w > 0.5) {
        ro = uParams[0].xyz;
        ta = uParams[1].xyz;
        fov = clamp(uParams[1].w, 15.0, 120.0);
    }
    bool showGrid = (uParams[2].x > 0.5);
    int shadingMode = int(floor(uParams[2].y + 0.5));

    vec3 fwd = normalize(ta - ro);
    // Looking straight down has no "right" of its own.
    vec3 rgt = normalize(cross(fwd, abs(fwd.y) > 0.999 ? vec3(0.0, 0.0, -1.0) : vec3(0.0, 1.0, 0.0)));
    vec3 upv = cross(rgt, fwd);
    float focal = 1.0 / tan(radians(fov) * 0.5);
    vec3 rd = normalize(fwd * focal + rgt * ndc.x + upv * ndc.y);

    float skyT = clamp(rd.y * 0.5 + 0.5, 0.0, 1.0);
    vec3 skyCol = mix()GLSL" << vec3_lit(data.sky_bottom) << ", " << vec3_lit(data.sky_top) << R"GLSL(, skyT);
    vec3 fogCol = )GLSL" << vec3_lit(data.fog_color) << R"GLSL(;
    float fogDens = )GLSL" << fmt_f(data.fog_density) << R"GLSL(;

    float t = 0.0;
    float hitMat = 0.0;
    float hitWho = 0.0;
    float beside = 1e5;     // how closely the ray passes the chosen object
    bool hit = false;
    for (int i = 0; i < 96; ++i) {
        vec2 h = map_scene(ro + rd * t);
        beside = min(beside, gChosen / max(t, 0.01));
        if (h.x < 0.0015) {
            hit = true;
            hitMat = h.y;
            hitWho = gWho;
            break;
        }
        t += h.x;
        if (t > 60.0) break;
    }
    if (shadingMode == 3) {     // not for looking at: the number of the place, in steps that survive rounding
        oColor = vec4((vec3(floor(hitWho / 256.0), floor(mod(hitWho / 16.0, 16.0)), mod(hitWho, 16.0)) * 16.0 + 8.0) / 255.0, 1.0);
        return;
    }

    vec3 col = skyCol;
    if (hit) {
        vec3 p = ro + rd * t;
        vec3 n = calcNormal(p);
        vec3 v = -rd;
        if (shadingMode == 1) {
            col = pow(n * 0.5 + 0.5, vec3(2.2));
        } else {
            vec3 baseCol; int style; float glow; float rough; float metal;
            get_material(int(floor(hitMat + 0.5)), baseCol, style, glow, rough, metal);
            if (shadingMode == 2) {
                baseCol = vec3(0.76, 0.78, 0.82);
                style = 4; glow = 0.0; rough = 0.78; metal = 0.02;
            }
            float ao = calcAO(p, n);
            vec3 acc = baseCol * (0.18 * ao);
            if (style == 2) {
                acc = baseCol * (1.2 + glow);
            } else {
)GLSL";

    // Emit scene lights (or default key + cyan rim)
    std::vector<LightDef> lights = data.lights;
    if (lights.empty()) {
        LightDef key{};
        key.is_point = false; key.vec[0] = -0.5f; key.vec[1] = 0.8f; key.vec[2] = 0.45f;
        key.color[0] = 0.96f; key.color[1] = 0.97f; key.color[2] = 1.0f; key.intensity = 1.15f;
        LightDef rim{};
        rim.is_point = true; rim.vec[0] = 2.4f; rim.vec[1] = 1.6f; rim.vec[2] = -2.0f;
        rim.color[0] = 0.22f; rim.color[1] = 0.85f; rim.color[2] = 0.78f; rim.intensity = 0.85f;
        lights.push_back(key);
        lights.push_back(rim);
    }
    for (size_t li = 0; li < lights.size(); ++li) {
        const auto& l = lights[li];
        const std::string ldv = "ld" + std::to_string(li);
        if (l.is_point) {
            os << "                vec3 " << ldv << " = normalize(" << vec3_lit(l.vec) << " - p);\n";
        } else {
            os << "                vec3 " << ldv << " = normalize(" << vec3_lit(l.vec) << ");\n";
        }
        const std::string shv = (li == 0) ? "calcShadow(p + n * 0.015, " + ldv + ")" : "1.0";
        os << "                acc += evalLight(n, v, baseCol, style, rough, metal, "
           << ldv << ", " << vec3_lit(l.color) << ", " << fmt_f(l.intensity) << ", " << shv << ");\n";
    }

    os << R"GLSL(
                float fres = pow(1.0 - max(dot(n, v), 0.0), 3.0);
                if (style == 1) acc += vec3(0.22, 0.85, 0.78) * fres * 0.45;
                if (style == 3) acc = mix(acc, skyCol * 1.15, 0.35 + fres * 0.55);
                if (glow > 0.001) acc += baseCol * glow * 0.65;
            }
            float fogF = 1.0 - exp(-t * fogDens);
            col = mix(acc, fogCol, clamp(fogF, 0.0, 0.92));
        }
    }

)GLSL";
    if (data.aces) os << "    col = (col * (2.51 * col + 0.03)) / (col * (2.43 * col + 0.59) + 0.14);\n";
    os << R"GLSL(
    // Optional XZ reference grid (for interactive 3D viewport)
    if (showGrid && abs(rd.y) > 1e-4) {
        float tg = -ro.y / rd.y;
        if (tg > 0.0 && (!hit || tg < t)) {
            vec3 gp = ro + rd * tg;
            vec2 g = abs(fract(gp.xz - 0.5) - 0.5) / max(fwidth(gp.xz), vec2(0.001));
            float line = 1.0 - min(min(g.x, g.y), 1.0);
            float fade = exp(-tg * 0.085);
            vec3 gcol = vec3(0.28, 0.31, 0.38);
            float axisX = 1.0 - smoothstep(0.0, max(fwidth(gp.z) * 1.5, 0.015), abs(gp.z));
            float axisZ = 1.0 - smoothstep(0.0, max(fwidth(gp.x) * 1.5, 0.015), abs(gp.x));
            gcol = mix(gcol, vec3(0.95, 0.37, 0.51), axisX);
            gcol = mix(gcol, vec3(0.35, 0.66, 1.00), axisZ);
            float alpha = max(line * 0.42, max(axisX, axisZ) * 0.85) * fade;
            col = mix(col, gcol, clamp(alpha, 0.0, 1.0));
        }
    }

    col = pow(clamp(col, 0.0, 1.0), vec3(0.454545));
    if (uParams[2].z > 0.5 && hitWho != uParams[2].z) {
        float pixel = 2.0 / (focal * max(uResolution.y, 1.0));
        col = mix(col, uParams[3].xyz, 1.0 - smoothstep(1.6 * pixel, 2.8 * pixel, beside));
    }
    oColor = vec4(col, 1.0);
}
)GLSL";
    return os.str();
}

} // namespace

bool is_msobj_path(std::string_view path) noexcept {
    return ends_with_ci(path, ".msobj");
}

bool is_msscene_path(std::string_view path) noexcept {
    return ends_with_ci(path, ".msscene");
}

Sdf3DCompileResult compile_sdf3d(std::string_view src,
                                 bool is_scene,
                                 const std::string& base_dir,
                                 const Sdf3DFileResolver& resolver) {
    Sdf3DCompileResult res{};
    try {
        SceneData data{};
        // Default material slot 0 so unstyled primitives always shade nicely
        MaterialDef def_mat{};
        def_mat.name = "_default";
        def_mat.color[0] = 0.036f; def_mat.color[1] = 0.70f; def_mat.color[2] = 0.58f;
        data.materials.push_back(std::move(def_mat));

        Parser parser(tokenize(src), data, base_dir, resolver);
        parser.parse_file(is_scene);

        if (data.places.empty() && data.inline_nodes.empty()) {
            throw SdfError("3D SDF scene/object contains nothing to render");
        }
        res.name = data.name.empty() ? (is_scene ? "scene" : "object") : data.name;
        res.glsl = build_glsl(data);
        res.imported_files = std::move(data.imported_files);
        res.ok = true;
    } catch (const std::exception& e) {
        res.ok = false;
        res.error = e.what();
    }
    return res;
}

} // namespace masl

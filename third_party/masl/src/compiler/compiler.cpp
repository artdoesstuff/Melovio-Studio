#include "compiler.hpp"
#include "post_ops.hpp"
#include "mssl.hpp"
#include "pack.hpp"
#include "sdf3d.hpp"
#include "../audio/masl_audio.hpp"
#include "../ir/masl_ir.hpp"
#include "stb_image.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <unordered_set>

namespace fs = std::filesystem;

namespace masl {

static thread_local const OpenFiles* t_open_files = nullptr;
void set_open_files(const OpenFiles* files) noexcept { t_open_files = files; }

std::string wrap_draw_shader(const std::string& src) {
    std::string head = "#version 330 core\n";
    std::string body = src;
    int         line = 1;
    const size_t vpos = src.find("#version");
    if (vpos != std::string::npos) {
        size_t eol = src.find('\n', vpos);
        if (eol == std::string::npos) eol = src.size() - 1;
        head = src.substr(vpos, eol - vpos + 1);
        body = src.substr(eol + 1);
        line = 1 + int(std::count(src.begin(), src.begin() + std::ptrdiff_t(eol) + 1, '\n'));
    }
    return head + "#define main masl_user_main\n#line " + std::to_string(line) + "\n" + body + R"GLSL(
#undef main
uniform sampler2D uMaslClipTex;
uniform int       uMaslHasClip;
uniform int       uMaslIsClipPass;
uniform vec2      uMaslTarget;
void main() {
    masl_user_main();
    if (uMaslIsClipPass != 0) {
        oColor = vec4(1.0, 1.0, 1.0, oColor.a);
    } else if (uMaslHasClip != 0) {
        float m = texture(uMaslClipTex, gl_FragCoord.xy / max(uMaslTarget, vec2(1.0))).r;
        oColor.a *= (uMaslHasClip == 2) ? (1.0 - m) : m;
    }
    if (oColor.a <= 0.001) discard;
}
)GLSL";
}

uint16_t add_scene_shader(CompiledProgram& prog, Sdf3DCompileResult&& scene) {
    if (prog.custom_shaders.size() >= 65535u) throw std::runtime_error("Custom shader pool overflow (max 65535)");
    const auto index = static_cast<uint16_t>(prog.custom_shaders.size());
    prog.custom_shaders.push_back(wrap_draw_shader(scene.glsl));
    if (!scene.extras.empty()) {
        prog.shader_scenes.resize(size_t(index) + 1u);
        prog.shader_scenes[index] = std::make_shared<const SceneExtras>(std::move(scene.extras));
    }
    return index;
}

static thread_local bool t_live_values = false;
void set_live_values(bool on) noexcept { t_live_values = on; }

static bool read_asset_source(const std::filesystem::path& path, std::string& out) {
    const auto open = [&](const std::filesystem::path& name) {
        if (!t_open_files) return false;
        const auto it = t_open_files->find(name.lexically_normal().generic_string());
        if (it == t_open_files->end()) return false;
        out = it->second;
        return true;
    };
    if (open(path)) return true;
    if (std::ifstream f(path); f) {
        std::stringstream all;
        all << f.rdbuf();
        out = all.str();
        return true;
    }
    return open(path.filename());
}


namespace {

std::atomic<uint64_t> g_compile_seq{1};

enum class TokKind {
    End, Ident, Number, String, Color,
    LParen, RParen, LBrace, RBrace, LBracket, RBracket,
    Colon, Comma, At, Question,
    Arrow, DotDot,
    Plus, Minus, Star, Slash, Percent,
    Eq, EqEq, BangEq, Lt, Le, Gt, Ge,
    Bang, AmpAmp, PipePipe,
    KwCanvas, KwBpm, KwPalette, KwAssets, KwImport, KwAudio, KwFont, KwVar, KwRig, KwFn, KwReturn, KwShot, KwTransition, KwCamera,
    KwLayer, KwClip, KwPost, KwCaption, KwPath, KwKeyframes,
    KwLet, KwIf, KwElse, KwWhile, KwFor, KwIn, KwBreak, KwContinue, KwGroup,
    KwOver, KwEase
};

struct Token {
    TokKind     kind;
    std::string text;
    double      num_val   = 0.0;
    uint32_t    color_val = 0;
    int         line      = 1;
    uint8_t     time_unit = 0; // 0=none/sec, 1=beats, 2=bars
};

class Lexer {
public:
    explicit Lexer(std::string_view src) : src_(src) {}

    std::vector<Token> tokenize() {
        std::vector<Token> out;
        while (pos_ < src_.size()) {
            skip_ws_and_comments();
            if (pos_ >= src_.size()) break;

            char c = src_[pos_];
            int start_line = line_;

            if (c == '"') {
                ++pos_;
                std::string str;
                bool closed = false;
                while (pos_ < src_.size()) {
                    char ch = src_[pos_++];
                    if (ch == '"') {
                        closed = true;
                        break;
                    }
                    if (ch == '\n') {
                        ++line_;
                        str.push_back(ch);
                    } else if (ch == '\\') {
                        if (pos_ >= src_.size()) {
                            throw std::runtime_error("Unterminated escape in string literal on line " +
                                                     std::to_string(start_line));
                        }
                        char esc = src_[pos_++];
                        switch (esc) {
                            case '"':  str.push_back('"');  break;
                            case '\\': str.push_back('\\'); break;
                            case 'n':  str.push_back('\n'); break;
                            case 'r':  str.push_back('\r'); break;
                            case 't':  str.push_back('\t'); break;
                            default:
                                str.push_back('\\');
                                str.push_back(esc);
                                break;
                        }
                    } else {
                        str.push_back(ch);
                    }
                }
                if (!closed) {
                    throw std::runtime_error("Unterminated string literal on line " +
                                             std::to_string(start_line));
                }
                out.push_back({TokKind::String, std::move(str), 0.0, 0, start_line});
                continue;
            }

            if (c == '#') {
                size_t start = ++pos_;
                while (pos_ < src_.size() &&
                       (std::isalnum(static_cast<unsigned char>(src_[pos_])) || src_[pos_] == '_')) {
                    ++pos_;
                }
                std::string_view hex = src_.substr(start, pos_ - start);
                uint32_t rgba = parse_hex_color(hex, start_line);
                out.push_back({TokKind::Color, std::string(hex), 0.0, rgba, start_line});
                continue;
            }

            if (std::isdigit(static_cast<unsigned char>(c))) {
                size_t start = pos_;
                while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) ++pos_;
                if (pos_ + 1 < src_.size() && src_[pos_] == '.' &&
                    std::isdigit(static_cast<unsigned char>(src_[pos_ + 1]))) {
                    ++pos_;
                    while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) ++pos_;
                }
                std::string num_str(src_.substr(start, pos_ - start));
                double val = std::strtod(num_str.c_str(), nullptr);

                auto is_ident_tail = [&](size_t idx) -> bool {
                    if (idx >= src_.size()) return false;
                    unsigned char uc = static_cast<unsigned char>(src_[idx]);
                    return std::isalnum(uc) || uc == '_';
                };

                // "1 beat" is the same as "1beat", as long as the word isn't the start of something else.
                for (size_t word = pos_; word < src_.size() && src_[pos_] == ' ';) {
                    while (word < src_.size() && src_[word] == ' ') ++word;
                    size_t end = word;
                    while (is_ident_tail(end)) ++end;
                    const auto unit = src_.substr(word, end - word);
                    while (end < src_.size() && src_[end] == ' ') ++end;
                    const bool other = end < src_.size() && (src_[end] == '(' || src_[end] == '=' || src_[end] == ':');
                    if (!other && (unit == "beat" || unit == "beats" || unit == "bar" || unit == "bars")) pos_ = word;
                    break;
                }

                uint8_t tunit = 0;
                if (pos_ + 1 < src_.size() && src_[pos_] == 'm' && src_[pos_ + 1] == 's' &&
                    !is_ident_tail(pos_ + 2)) {
                    val *= 0.001;
                    pos_ += 2;
                } else if (pos_ + 4 < src_.size() && src_.substr(pos_, 5) == "beats" &&
                           !is_ident_tail(pos_ + 5)) {
                    tunit = 1; pos_ += 5;
                } else if (pos_ + 3 < src_.size() && src_.substr(pos_, 4) == "beat" &&
                           !is_ident_tail(pos_ + 4)) {
                    tunit = 1; pos_ += 4;
                } else if (pos_ + 3 < src_.size() && src_.substr(pos_, 4) == "bars" &&
                           !is_ident_tail(pos_ + 4)) {
                    tunit = 2; pos_ += 4;
                } else if (pos_ + 2 < src_.size() && src_.substr(pos_, 3) == "bar" &&
                           !is_ident_tail(pos_ + 3)) {
                    tunit = 2; pos_ += 3;
                } else if (pos_ + 2 < src_.size() && src_.substr(pos_, 3) == "fps" &&
                           !is_ident_tail(pos_ + 3)) {
                    pos_ += 3;
                } else if (pos_ < src_.size() && src_[pos_] == 'b' && !is_ident_tail(pos_ + 1)) {
                    tunit = 1; ++pos_;
                } else if (pos_ < src_.size() && src_[pos_] == 's' && !is_ident_tail(pos_ + 1)) {
                    ++pos_;
                }

                out.push_back({TokKind::Number, std::string(src_.substr(start, pos_ - start)), val, 0, start_line, tunit});
                continue;
            }

            if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
                size_t start = pos_;
                while (pos_ < src_.size() &&
                       (std::isalnum(static_cast<unsigned char>(src_[pos_])) || src_[pos_] == '_')) {
                    ++pos_;
                }
                std::string_view id = src_.substr(start, pos_ - start);
                out.push_back({classify_ident(id), std::string(id), 0.0, 0, start_line});
                continue;
            }

            if (pos_ + 1 < src_.size()) {
                std::string_view two = src_.substr(pos_, 2);
                if (two == "->") { pos_ += 2; out.push_back({TokKind::Arrow, "->", 0, 0, start_line}); continue; }
                if (two == "..") { pos_ += 2; out.push_back({TokKind::DotDot, "..", 0, 0, start_line}); continue; }
                if (two == "==") { pos_ += 2; out.push_back({TokKind::EqEq, "==", 0, 0, start_line}); continue; }
                if (two == "!=") { pos_ += 2; out.push_back({TokKind::BangEq, "!=", 0, 0, start_line}); continue; }
                if (two == "<=") { pos_ += 2; out.push_back({TokKind::Le, "<=", 0, 0, start_line}); continue; }
                if (two == ">=") { pos_ += 2; out.push_back({TokKind::Ge, ">=", 0, 0, start_line}); continue; }
                if (two == "&&") { pos_ += 2; out.push_back({TokKind::AmpAmp, "&&", 0, 0, start_line}); continue; }
                if (two == "||") { pos_ += 2; out.push_back({TokKind::PipePipe, "||", 0, 0, start_line}); continue; }
            }

            ++pos_;
            TokKind single = TokKind::End;
            switch (c) {
                case '(': single = TokKind::LParen; break;
                case ')': single = TokKind::RParen; break;
                case '{': single = TokKind::LBrace; break;
                case '}': single = TokKind::RBrace; break;
                case '[': single = TokKind::LBracket; break;
                case ']': single = TokKind::RBracket; break;
                case ':': single = TokKind::Colon; break;
                case ',': single = TokKind::Comma; break;
                case '@': single = TokKind::At; break;
                case '?': single = TokKind::Question; break;
                case '+': single = TokKind::Plus; break;
                case '-': single = TokKind::Minus; break;
                case '*': single = TokKind::Star; break;
                case '/': single = TokKind::Slash; break;
                case '%': single = TokKind::Percent; break;
                case '=': single = TokKind::Eq; break;
                case '<': single = TokKind::Lt; break;
                case '>': single = TokKind::Gt; break;
                case '!': single = TokKind::Bang; break;
                default:
                    throw std::runtime_error("Unexpected character '" + std::string(1, c) +
                                             "' on line " + std::to_string(start_line));
            }
            out.push_back({single, std::string(1, c), 0, 0, start_line});
        }
        out.push_back({TokKind::End, "", 0, 0, line_});
        return out;
    }

private:
    std::string_view src_;
    size_t pos_ = 0;
    int line_ = 1;

    void skip_ws_and_comments() {
        while (pos_ < src_.size()) {
            char c = src_[pos_];
            if (std::isspace(static_cast<unsigned char>(c))) {
                if (c == '\n') ++line_;
                ++pos_;
            } else if (pos_ + 1 < src_.size() && src_[pos_] == '/' && src_[pos_ + 1] == '/') {
                while (pos_ < src_.size() && src_[pos_] != '\n') ++pos_;
            } else if (pos_ + 1 < src_.size() && src_[pos_] == '/' && src_[pos_ + 1] == '*') {
                int comment_line = line_;
                pos_ += 2;
                bool closed = false;
                while (pos_ + 1 < src_.size()) {
                    if (src_[pos_] == '*' && src_[pos_ + 1] == '/') {
                        pos_ += 2;
                        closed = true;
                        break;
                    }
                    if (src_[pos_] == '\n') ++line_;
                    ++pos_;
                }
                if (!closed) {
                    throw std::runtime_error("Unterminated block comment starting on line " +
                                             std::to_string(comment_line));
                }
            } else {
                break;
            }
        }
    }

    static uint8_t hex_nibble(char c, int line_num) {
        if (c >= '0' && c <= '9') return uint8_t(c - '0');
        if (c >= 'a' && c <= 'f') return uint8_t(10 + (c - 'a'));
        if (c >= 'A' && c <= 'F') return uint8_t(10 + (c - 'A'));
        throw std::runtime_error("Invalid hex digit '" + std::string(1, c) +
                                 "' in color literal on line " + std::to_string(line_num));
    }

    static uint32_t parse_hex_color(std::string_view hex, int line_num) {
        const size_t len = hex.size();
        if (len != 3 && len != 4 && len != 6 && len != 8) {
            throw std::runtime_error("Invalid hex color '#" + std::string(hex) +
                                     "' on line " + std::to_string(line_num) +
                                     " (expected #RGB, #RGBA, #RRGGBB, or #RRGGBBAA)");
        }
        auto byte_at = [&](size_t idx) -> uint8_t {
            return uint8_t((hex_nibble(hex[idx], line_num) << 4) | hex_nibble(hex[idx + 1], line_num));
        };
        auto nib2_at = [&](size_t idx) -> uint8_t {
            uint8_t n = hex_nibble(hex[idx], line_num);
            return uint8_t((n << 4) | n);
        };
        if (len == 3) {
            return pack_rgba(nib2_at(0), nib2_at(1), nib2_at(2), 255);
        }
        if (len == 4) {
            return pack_rgba(nib2_at(0), nib2_at(1), nib2_at(2), nib2_at(3));
        }
        if (len == 6) {
            return pack_rgba(byte_at(0), byte_at(2), byte_at(4), 255);
        }
        return pack_rgba(byte_at(0), byte_at(2), byte_at(4), byte_at(6));
    }

    static TokKind classify_ident(std::string_view id) {
        if (id == "canvas")     return TokKind::KwCanvas;
        if (id == "bpm")        return TokKind::KwBpm;
        if (id == "palette")    return TokKind::KwPalette;
        if (id == "assets")     return TokKind::KwAssets;
        if (id == "import")     return TokKind::KwImport;
        if (id == "audio")      return TokKind::KwAudio;
        if (id == "font")       return TokKind::KwFont;
        if (id == "var")        return TokKind::KwVar;
        if (id == "rig")        return TokKind::KwRig;
        if (id == "fn")         return TokKind::KwFn;
        if (id == "return")     return TokKind::KwReturn;
        if (id == "shot")       return TokKind::KwShot;
        if (id == "transition") return TokKind::KwTransition;
        if (id == "camera")     return TokKind::KwCamera;
        if (id == "layer")      return TokKind::KwLayer;
        if (id == "clip")       return TokKind::KwClip;
        if (id == "post")       return TokKind::KwPost;
        if (id == "caption")    return TokKind::KwCaption;
        if (id == "path")       return TokKind::KwPath;
        if (id == "keyframes")  return TokKind::KwKeyframes;
        if (id == "let")        return TokKind::KwLet;
        if (id == "if")         return TokKind::KwIf;
        if (id == "else")       return TokKind::KwElse;
        if (id == "while")      return TokKind::KwWhile;
        if (id == "for")        return TokKind::KwFor;
        if (id == "in")         return TokKind::KwIn;
        if (id == "break")      return TokKind::KwBreak;
        if (id == "continue")   return TokKind::KwContinue;
        if (id == "group")      return TokKind::KwGroup;
        if (id == "over")       return TokKind::KwOver;
        if (id == "ease")       return TokKind::KwEase;
        return TokKind::Ident;
    }
};

std::string_view trim_view(std::string_view sv) {
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1);
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) sv.remove_suffix(1);
    return sv;
}

bool try_parse_float(std::string_view sv, float& out_val) {
    sv = trim_view(sv);
    if (sv.empty()) return false;
    std::string tmp(sv);
    char* endp = nullptr;
    double d = std::strtod(tmp.c_str(), &endp);
    if (endp == tmp.c_str() || *endp != '\0' || !std::isfinite(d)) return false;
    out_val = static_cast<float>(d);
    return true;
}

bool is_builtin_var(std::string_view name) {
    return name == "time" || name == "global_time" || name == "duration" ||
           name == "frame" || name == "width" || name == "height" ||
           name == "audio_level" || name == "bass" || name == "audio_mid" ||
           name == "audio_high" || name == "beat" || name == "pi" ||
               name == "bpm" || name == "song_beat" || name == "song_bar";
}

std::vector<std::string> split_csv_row(std::string_view line) {
    std::vector<std::string> fields;
    std::string cur;
    bool in_quotes = false;
    for (size_t i = 0; i < line.size(); ++i) {
        char c = line[i];
        if (c == '"') {
            if (in_quotes && i + 1 < line.size() && line[i + 1] == '"') {
                cur.push_back('"');
                ++i;
            } else {
                in_quotes = !in_quotes;
            }
        } else if (c == ',' && !in_quotes) {
            fields.push_back(std::string(trim_view(cur)));
            cur.clear();
        } else if (c != '\r') {
            cur.push_back(c);
        }
    }
    fields.push_back(std::string(trim_view(cur)));
    return fields;
}

std::vector<float> extract_json_array_values(const std::string& json, const std::string& target_key) {
    size_t pos = 0;
    auto skip_ws = [&]() {
        while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
    };
    auto parse_str = [&]() -> std::string {
        std::string s;
        if (pos < json.size() && json[pos] == '"') ++pos;
        while (pos < json.size() && json[pos] != '"') {
            if (json[pos] == '\\' && pos + 1 < json.size()) ++pos;
            s.push_back(json[pos++]);
        }
        if (pos < json.size() && json[pos] == '"') ++pos;
        return s;
    };
    auto parse_num_arr = [&]() -> std::vector<float> {
        std::vector<float> out;
        if (pos >= json.size() || json[pos] != '[') return out;
        ++pos;
        for (;;) {
            skip_ws();
            if (pos >= json.size() || json[pos] == ']') { if (pos < json.size()) ++pos; break; }
            size_t start = pos;
            while (pos < json.size() && json[pos] != ',' && json[pos] != ']' &&
                   !std::isspace(static_cast<unsigned char>(json[pos]))) {
                ++pos;
            }
            float v = 0.0f;
            if (try_parse_float(std::string_view(json.data() + start, pos - start), v)) {
                out.push_back(v);
            }
            skip_ws();
            if (pos < json.size() && json[pos] == ',') ++pos;
        }
        return out;
    };

    skip_ws();
    if (target_key.empty() && pos < json.size() && json[pos] == '[') {
        return parse_num_arr();
    }

    while (pos < json.size()) {
        skip_ws();
        if (pos >= json.size()) break;
        if (json[pos] == '"') {
            std::string key = parse_str();
            skip_ws();
            if (pos < json.size() && json[pos] == ':') {
                ++pos;
                skip_ws();
                if ((target_key.empty() || key == target_key) && pos < json.size() && json[pos] == '[') {
                    return parse_num_arr();
                }
            }
        } else {
            ++pos;
        }
    }
    throw std::runtime_error("JSON numeric array not found" +
                             (target_key.empty() ? "" : (" for key '" + target_key + "'")));
}

class Compiler {
public:
    Compiler(std::vector<Token> tokens,
             CompiledProgram& prog,
             std::string_view source_path,
             const std::unordered_map<std::string, std::string>* cli_vars,
             const AudioOverride* audio_override)
        : toks_(std::move(tokens)), prog_(prog), audio_override_(audio_override) {
        std::error_code ec;
        if (!source_path.empty()) {
            fs::path p(source_path);
            fs::path abs = fs::weakly_canonical(p, ec);
            if (ec) abs = fs::absolute(p, ec);
            current_file_ = abs.empty() ? p : abs;
            current_dir_  = current_file_.has_parent_path() ? current_file_.parent_path() : fs::current_path(ec);
            std::string key = current_file_.lexically_normal().string();
            active_imports_.push_back(key);
            imported_once_.insert(key);
        } else {
            current_dir_ = fs::current_path(ec);
        }

        if (cli_vars) {
            for (const auto& kv : *cli_vars) {
                cli_vars_[kv.first] = kv.second;
                string_vars_[kv.first] = kv.second;
                float nv = 0.0f;
                if (try_parse_float(kv.second, nv)) {
                    num_vars_[kv.first] = nv;
                }
            }
        }
    }

    void parse_program() {
        float timeline_cursor = 0.0f;
        in_pack_ = is_msprt_path(current_file_.string());
        parse_top_level(timeline_cursor);
        if (in_pack_) show_pack(timeline_cursor);

        if (audio_override_) {
            if (audio_override_->has_path) {
                std::error_code ec;
                fs::path ap(audio_override_->file_path);
                fs::path abs = ap.is_absolute() ? ap : (fs::current_path(ec) / ap);
                fs::path can = fs::weakly_canonical(abs, ec);
                prog_.audio = AudioTrackDef{};
                prog_.audio.file_path = (ec ? abs.lexically_normal() : can).string();
            }
            if (audio_override_->has_offset) {
                prog_.audio.offset_sec = audio_override_->offset_sec;
            }
        }

        if (!prog_.audio.file_path.empty()) {
            std::string audio_err;
            if (!analyze_audio_file(prog_.audio.file_path,
                                    prog_.audio.offset_sec,
                                    prog_.fps,
                                    prog_.total_duration(),
                                    prog_.audio,
                                    audio_err)) {
                throw std::runtime_error(audio_err);
            }
        }
    }

private:
    std::vector<Token> toks_;
    CompiledProgram& prog_;
    const AudioOverride* audio_override_ = nullptr;
    size_t idx_ = 0;

    fs::path current_dir_;
    fs::path current_file_;
    std::vector<std::string> active_imports_;
    std::unordered_set<std::string> imported_once_;

    std::unordered_map<std::string, std::string> cli_vars_;
    std::unordered_map<std::string, std::string> string_vars_;
    std::unordered_set<std::string>              string_preferred_vars_;
    std::unordered_map<std::string, float>       num_vars_;
    std::unordered_map<std::string, uint16_t>    arrays_;

    std::unordered_map<std::string, uint32_t> palette_;
    std::unordered_map<std::string, uint32_t> assets_;
    std::unordered_map<std::string, uint16_t> shader_ids_;
    std::unordered_map<uint16_t, MsslCompileResult> mssl_meta_;
    std::unordered_map<std::string, std::pair<uint32_t, uint32_t>> asset_dims_;
    struct LoopContext {
        bool                is_for        = false;
        size_t              loop_start    = 0;
        uint32_t            xform_depth   = 0;
        uint32_t            barrier_depth = 0;
        std::vector<size_t> break_jumps;
        std::vector<size_t> continue_jumps;
    };
    std::vector<LoopContext> loop_stack_;
    uint32_t                 xform_depth_   = 0;
    uint32_t                 barrier_depth_ = 0;
    bool                     in_fn_         = false;
    bool                     in_path_       = false;
    bool                     in_physics_    = false;
    bool                     each_particle_ = false;    // what is read now is read for each particle
    uint32_t                 emitters_      = 0;
    bool                     in_pack_       = false;    // reading a .msprt
    size_t                   pack_pictures_ = 0;
    int                      deep_          = 0;        // of blocks and parentheses
    std::unordered_map<std::string, uint16_t> str_arrays_;
    std::unordered_map<std::string, uint8_t>  font_slots_;

    float resolve_num(const Token& tok) const {
        if (tok.time_unit == 1) return static_cast<float>(tok.num_val * (60.0 / double(prog_.bpm)));
        if (tok.time_unit == 2) return static_cast<float>(tok.num_val * (240.0 / double(prog_.bpm)));
        return static_cast<float>(tok.num_val);
    }

    std::unordered_map<std::string, uint8_t>  locals_;
    uint8_t next_local_ = 0;
    uint8_t max_local_  = 0;

    /// A pack alone has nothing to show, so that it can be looked at it gets a shot with everything in it.
    void show_pack(float& timeline_cursor) {
        in_pack_ = false;
        std::vector<std::pair<std::string, std::string>> shown;
        for (const auto& [name, pattern] : patterns_) shown.emplace_back(name, "emitter(x, y, like: " + name + ")");
        for (const RigDef& r : prog_.rigs) if (!r.is_fn && r.param_count == 2) shown.emplace_back(r.name, r.name + "(x, y)");
        std::sort(shown.begin(), shown.end());
        const size_t across = shown.size() < 2u ? 1u : shown.size() < 5u ? 2u : shown.size() < 10u ? 3u : 5u;
        const size_t down   = std::max<size_t>((shown.size() + across - 1u) / across, 1u);
        prog_.width  = 1280;
        prog_.height = 720;
        std::string text = "shot \"pack\" (12.0) { fill(#14161C) ";
        for (size_t i = 0; i < shown.size(); ++i) {
            const std::string x = std::to_string((i % across * 2u + 1u) * 1280u / (across * 2u)), y = std::to_string((i / across * 2u + 1u) * 720u / (down * 2u));
            text += "if 1 > 0 { let x = " + x + " let y = " + y + " " + shown[i].second + " text(\"" + shown[i].first + "\", " + x + ", " +
                    std::to_string((i / across + 1u) * 720u / down - 36u) + ", size: 20, align: center, color: #A0A8B8) } ";
        }
        toks_ = Lexer(text + "}").tokenize();
        idx_  = 0;
        parse_top_level(timeline_cursor);
    }

    /// What someone else's pack must not do.
    void not_in_pack(const char* what) {
        if (in_pack_) error(std::string("A particle pack (.msprt) can't use ") + what + ". It holds emitters, rigs, colors and pictures");
    }

    void parse_top_level(float& timeline_cursor) {
        while (!check(TokKind::End)) {
            if (in_pack_ && !check(TokKind::KwPalette) && !check(TokKind::KwAssets) && !check(TokKind::KwVar) && !check(TokKind::KwLet) &&
                !check(TokKind::KwRig) && !check(TokKind::KwFn) && !check(TokKind::Ident)) {
                not_in_pack(peek().text.empty() ? "this" : peek().text.c_str());
            }
            if (match(TokKind::KwCanvas))       parse_canvas();
            else if (match(TokKind::KwBpm))     parse_bpm();
            else if (match(TokKind::KwPalette)) parse_palette();
            else if (match(TokKind::KwAssets))  parse_assets();
            else if (match(TokKind::KwImport))  parse_import(timeline_cursor);
            else if (match(TokKind::KwAudio))   parse_audio();
            else if (match(TokKind::KwFont))    parse_font();
            else if (match(TokKind::KwVar))     parse_var();
            else if (match(TokKind::KwLet))     parse_top_level_let();
            else if (match(TokKind::KwRig))     parse_rig(false);
            else if (match(TokKind::KwFn))      parse_rig(true);
            else if (match(TokKind::KwShot))    parse_shot(timeline_cursor);
            else if (check(TokKind::Ident) && peek().text == "emitter") parse_emitter_pattern();
            else error("Expected top-level declaration (canvas, palette, assets, import, audio, font, var, let, rig, emitter, or shot)");
        }
    }

    const Token& peek() const { return toks_[idx_]; }
    bool check(TokKind k) const { return peek().kind == k; }
    const Token& advance() { return toks_[idx_++]; }

    bool match(TokKind k) {
        if (check(k)) { advance(); return true; }
        return false;
    }

    const Token& expect(TokKind k, const char* msg) {
        if (!check(k)) error(msg);
        return advance();
    }

    [[noreturn]] void error(const std::string& msg) const {
        if (!current_file_.empty()) {
            throw std::runtime_error(current_file_.filename().string() + ":" +
                                     std::to_string(peek().line) + ": " + msg);
        }
        throw std::runtime_error("Line " + std::to_string(peek().line) + ": " + msg);
    }

    uint8_t alloc_temp_local() {
        if (next_local_ >= 250) {
            error("Too many local variables in single shot/rig");
        }
        uint8_t slot = next_local_++;
        if (next_local_ > max_local_) {
            max_local_ = next_local_;
        }
        return slot;
    }

    struct TempScope {
        Compiler& c;
        uint8_t   mark;
        explicit TempScope(Compiler& comp) : c(comp), mark(comp.next_local_) {}
        ~TempScope() { c.next_local_ = mark; }
    };

    struct LexicalScope {
        Compiler&                                c;
        std::unordered_map<std::string, uint8_t> saved_locals;
        uint8_t                                  saved_next;
        explicit LexicalScope(Compiler& comp)
            : c(comp), saved_locals(comp.locals_), saved_next(comp.next_local_) {}
        ~LexicalScope() {
            c.locals_     = std::move(saved_locals);
            c.next_local_ = saved_next;
        }
    };

    // Where a constant already is. Long scripts have thousands of them.
    std::unordered_map<float, uint16_t>       f32_at_;
    std::unordered_map<uint32_t, uint16_t>    u32_at_;
    std::unordered_map<std::string, uint16_t> str_at_;

    uint16_t add_f32(float v) {
        if (const auto it = f32_at_.find(v); it != f32_at_.end()) return it->second;
        if (prog_.f32_pool.size() >= 65535u) error("Float constant pool overflow (max 65535)");
        prog_.f32_pool.push_back(v);
        return f32_at_[v] = static_cast<uint16_t>(prog_.f32_pool.size() - 1);
    }

    uint16_t add_u32(uint32_t v) {
        if (const auto it = u32_at_.find(v); it != u32_at_.end()) return it->second;
        if (prog_.u32_pool.size() >= 65535u) error("Color/U32 constant pool overflow (max 65535)");
        prog_.u32_pool.push_back(v);
        return u32_at_[v] = static_cast<uint16_t>(prog_.u32_pool.size() - 1);
    }

    uint16_t add_str(std::string_view sv) {
        std::string s(sv);
        if (const auto it = str_at_.find(s); it != str_at_.end()) return it->second;
        if (prog_.str_pool.size() >= 65535u) error("String constant pool overflow (max 65535)");
        prog_.str_pool.push_back(s);
        return str_at_[std::move(s)] = static_cast<uint16_t>(prog_.str_pool.size() - 1);
    }

    void emit_op(OpCode op) { prog_.code.push_back(static_cast<uint8_t>(op)); }
    void emit_u8(uint8_t v) { prog_.code.push_back(v); }
    void emit_u16(uint16_t v) {
        prog_.code.push_back(uint8_t(v & 0xFF));
        prog_.code.push_back(uint8_t((v >> 8) & 0xFF));
    }
    void emit_u32_raw(uint32_t v) {
        prog_.code.push_back(uint8_t((v >>  0) & 0xFF));
        prog_.code.push_back(uint8_t((v >>  8) & 0xFF));
        prog_.code.push_back(uint8_t((v >> 16) & 0xFF));
        prog_.code.push_back(uint8_t((v >> 24) & 0xFF));
    }

    size_t emit_jump(OpCode op) {
        emit_op(op);
        size_t patch_pos = prog_.code.size();
        emit_u16(0xFFFF);
        return patch_pos;
    }

    void patch_jump(size_t patch_pos) {
        int64_t delta = int64_t(prog_.code.size()) - int64_t(patch_pos + 2);
        if (delta < -32768 || delta > 32767) {
            error("Control-flow block exceeds 16-bit bytecode jump limit (+/-32KB)");
        }
        uint16_t u = static_cast<uint16_t>(static_cast<int16_t>(delta));
        prog_.code[patch_pos]     = uint8_t(u & 0xFF);
        prog_.code[patch_pos + 1] = uint8_t((u >> 8) & 0xFF);
    }

    void emit_back_loop(size_t loop_start) {
        emit_op(OpCode::LOOP);
        int64_t back = int64_t(loop_start) - int64_t(prog_.code.size() + 2);
        if (back < -32768 || back > 32767) {
            error("Loop body exceeds 16-bit bytecode jump limit (+/-32KB)");
        }
        emit_u16(static_cast<uint16_t>(static_cast<int16_t>(back)));
    }

    void emit_f32(float v) { emit_op(OpCode::CONST_F32); emit_u16(add_f32(v)); }
    void emit_u32(uint32_t v) { emit_op(OpCode::CONST_U32); emit_u16(add_u32(v)); }

    fs::path resolve_script_rel_path(std::string_view rel_sv) {
        fs::path rel_path(rel_sv);
        if (in_pack_) {
            const bool up = std::any_of(rel_path.begin(), rel_path.end(), [](const fs::path& p) { return p == ".."; });
            if (rel_path.is_absolute() || rel_path.has_root_name() || rel_path.has_root_directory() || up) error("A particle pack can only use pictures in its own folder");
        }
        fs::path resolved = rel_path.is_absolute() ? rel_path : (current_dir_ / rel_path);
        std::error_code ec;
        fs::path canonical = fs::weakly_canonical(resolved, ec);
        if (in_pack_) {         // a link could still lead out of it
            const fs::path home = fs::weakly_canonical(current_dir_, ec);
            const fs::path rest = canonical.lexically_relative(home);
            if (ec || rest.empty() || *rest.begin() == "..") error("A particle pack can only use pictures in its own folder");
        }
        return ec ? resolved.lexically_normal() : canonical;
    }

    void track_external_file(const fs::path& p) {
        std::string s = p.lexically_normal().string();
        if (std::find(prog_.imported_files.begin(), prog_.imported_files.end(), s) ==
            prog_.imported_files.end()) {
            prog_.imported_files.push_back(std::move(s));
        }
    }

    void parse_var() {
        const Token& name = expect(TokKind::Ident, "Expected variable name after 'var'");
        if (is_builtin_var(name.text)) {
            error("Cannot override read-only built-in variable: " + name.text);
        }
        expect(TokKind::Eq, "Expected '=' after var name");
        std::string key = name.text;

        if (check(TokKind::String)) {
            const Token& def_s = advance();
            string_preferred_vars_.insert(key);
            if (cli_vars_.find(key) == cli_vars_.end()) {
                string_vars_[key] = def_s.text;
                float nv = 0.0f;
                if (try_parse_float(def_s.text, nv)) {
                    num_vars_[key] = nv;
                }
            }
        } else {
            bool neg = match(TokKind::Minus);
            const Token& def_n = expect(TokKind::Number, "Expected default string or number in 'var'");
            float val = static_cast<float>(neg ? -def_n.num_val : def_n.num_val);
            if (cli_vars_.find(key) == cli_vars_.end()) {
                num_vars_[key] = val;
                std::ostringstream ss;
                ss << val;
                string_vars_[key] = ss.str();
            }
        }
    }

    uint16_t parse_array_initializer() {
        if (check(TokKind::Ident)) not_in_pack("data files");
        std::vector<float> vals;
        if (match(TokKind::LBracket)) {
            if (!check(TokKind::RBracket)) {
                do {
                    bool neg = match(TokKind::Minus);
                    const Token& n = expect(TokKind::Number, "Expected numeric literal in array");
                    vals.push_back(static_cast<float>(neg ? -n.num_val : n.num_val));
                } while (match(TokKind::Comma));
            }
            expect(TokKind::RBracket, "Expected ']' closing array");
        } else if (check(TokKind::Ident) &&
                   (peek().text == "load_csv" || peek().text == "load_json")) {
            const Token& fn = advance();
            expect(TokKind::LParen, "Expected '('");
            const Token& path_tok = expect(TokKind::String, "Expected file path string");
            fs::path file_path = resolve_script_rel_path(path_tok.text);

            std::error_code ec;
            if (!fs::is_regular_file(file_path, ec)) {
                error("Data file not found: " + file_path.string());
            }
            track_external_file(file_path);

            std::ifstream f(file_path);
            if (!f) error("Failed to open data file: " + file_path.string());
            std::ostringstream ss;
            ss << f.rdbuf();
            std::string content = ss.str();

            if (fn.text == "load_csv") {
                int col_idx = 0;
                std::string col_name;
                while (match(TokKind::Comma)) {
                    const Token& k = expect(TokKind::Ident, "Expected 'col'");
                    expect(TokKind::Colon, "Expected ':'");
                    if (k.text == "col") {
                        if (check(TokKind::Number)) {
                            col_idx = static_cast<int>(advance().num_val);
                        } else if (check(TokKind::String)) {
                            col_name = advance().text;
                        } else {
                            error("Expected column index or header name");
                        }
                    } else {
                        error("Unknown load_csv option: " + k.text);
                    }
                }
                expect(TokKind::RParen, "Expected ')' closing load_csv()");

                std::istringstream lines(content);
                std::string line;
                bool first_row = true;
                while (std::getline(lines, line)) {
                    if (trim_view(line).empty()) continue;
                    auto cells = split_csv_row(line);
                    if (first_row) {
                        first_row = false;
                        if (!col_name.empty()) {
                            bool found = false;
                            for (size_t c = 0; c < cells.size(); ++c) {
                                if (cells[c] == col_name) { col_idx = static_cast<int>(c); found = true; break; }
                            }
                            if (!found) error("CSV column not found: " + col_name);
                            continue;
                        }
                        if (col_idx >= 0 && static_cast<size_t>(col_idx) < cells.size()) {
                            float v = 0.0f;
                            if (!try_parse_float(cells[size_t(col_idx)], v)) {
                                continue;
                            }
                        }
                    }
                    if (col_idx >= 0 && static_cast<size_t>(col_idx) < cells.size()) {
                        float v = 0.0f;
                        if (try_parse_float(cells[size_t(col_idx)], v)) {
                            vals.push_back(v);
                        }
                    }
                }
            } else {
                std::string key_name;
                while (match(TokKind::Comma)) {
                    const Token& k = expect(TokKind::Ident, "Expected 'key'");
                    expect(TokKind::Colon, "Expected ':'");
                    if (k.text == "key") {
                        key_name = expect(TokKind::String, "Expected key string").text;
                    } else {
                        error("Unknown load_json option: " + k.text);
                    }
                }
                expect(TokKind::RParen, "Expected ')' closing load_json()");
                vals = extract_json_array_values(content, key_name);
            }
        } else {
            error("Expected array literal '[...]', load_csv(...), or load_json(...)");
        }

        if (prog_.arrays.size() >= 65535u) error("Array pool overflow (max 65535)");
        prog_.arrays.push_back(std::move(vals));
        return static_cast<uint16_t>(prog_.arrays.size() - 1);
    }

    static bool parse_srt_timestamp(std::string_view sv, float& out_sec) {
        // HH:MM:SS,mmm or HH:MM:SS.mmm
        int h = 0, m = 0, s_ = 0, ms = 0;
        std::string tmp(sv);
        if (std::sscanf(tmp.c_str(), "%d:%d:%d,%d", &h, &m, &s_, &ms) == 4 ||
            std::sscanf(tmp.c_str(), "%d:%d:%d.%d", &h, &m, &s_, &ms) == 4) {
            out_sec = float(h * 3600 + m * 60 + s_) + float(ms) * 0.001f;
            return true;
        }
        return false;
    }

    void parse_srt_loader(const std::string& key) {
        advance(); // consume 'load_srt'
        expect(TokKind::LParen, "Expected '('");
        const Token& path_tok = expect(TokKind::String, "Expected SRT file path string");
        fs::path file_path = resolve_script_rel_path(path_tok.text);
        std::error_code ec;
        if (!fs::is_regular_file(file_path, ec)) {
            error("SRT file not found: " + file_path.string());
        }
        track_external_file(file_path);

        std::string col = "text";
        while (match(TokKind::Comma)) {
            const Token& k = expect(TokKind::Ident, "Expected 'col'");
            expect(TokKind::Colon, "Expected ':'");
            if (k.text == "col") {
                col = expect(TokKind::String, "Expected 'start', 'end', or 'text'").text;
            } else {
                error("Unknown load_srt option: " + k.text);
            }
        }
        expect(TokKind::RParen, "Expected ')' closing load_srt()");

        std::ifstream f(file_path);
        if (!f) error("Failed to open SRT file: " + file_path.string());

        std::vector<float> starts, ends;
        std::vector<uint16_t> texts;
        std::string line;
        while (std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            auto arrow = line.find("-->");
            if (arrow == std::string::npos) continue;
            float t0 = 0.0f, t1 = 0.0f;
            std::string_view left = trim_view(std::string_view(line).substr(0, arrow));
            std::string_view right = trim_view(std::string_view(line).substr(arrow + 3));
            if (!parse_srt_timestamp(left, t0) || !parse_srt_timestamp(right, t1)) continue;
            std::string txt;
            while (std::getline(f, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (trim_view(line).empty()) break;
                if (!txt.empty()) txt.push_back('\n');
                txt += line;
            }
            starts.push_back(t0);
            ends.push_back(t1);
            texts.push_back(add_str(txt));
        }

        if (col == "start") {
            prog_.arrays.push_back(std::move(starts));
            arrays_[key] = static_cast<uint16_t>(prog_.arrays.size() - 1);
        } else if (col == "end") {
            prog_.arrays.push_back(std::move(ends));
            arrays_[key] = static_cast<uint16_t>(prog_.arrays.size() - 1);
        } else if (col == "text") {
            prog_.str_arrays.push_back(std::move(texts));
            str_arrays_[key] = static_cast<uint16_t>(prog_.str_arrays.size() - 1);
        } else {
            error("Unknown load_srt col '" + col + "' (expected 'start', 'end', or 'text')");
        }
    }

    void parse_csv_smart(const std::string& key) {
        advance(); // consume 'load_csv'
        expect(TokKind::LParen, "Expected '('");
        const Token& path_tok = expect(TokKind::String, "Expected CSV file path string");
        fs::path file_path = resolve_script_rel_path(path_tok.text);
        std::error_code ec;
        if (!fs::is_regular_file(file_path, ec)) {
            error("Data file not found: " + file_path.string());
        }
        track_external_file(file_path);

        int col_idx = 0;
        std::string col_name;
        bool force_str = false;
        while (match(TokKind::Comma)) {
            const Token& k = expect(TokKind::Ident, "Expected 'col' or 'type'");
            expect(TokKind::Colon, "Expected ':'");
            if (k.text == "col") {
                if (check(TokKind::Number)) col_idx = static_cast<int>(advance().num_val);
                else if (check(TokKind::String)) col_name = advance().text;
                else error("Expected column index or header name");
            } else if (k.text == "type") {
                const Token& t = expect(TokKind::Ident, "Expected 'string' or 'number'");
                if (t.text == "string") force_str = true;
            } else {
                error("Unknown load_csv option: " + k.text);
            }
        }
        expect(TokKind::RParen, "Expected ')' closing load_csv()");

        std::ifstream f(file_path);
        if (!f) error("Failed to open data file: " + file_path.string());
        std::vector<std::string> raw_vals;
        std::string line;
        bool first_row = true;
        while (std::getline(f, line)) {
            if (trim_view(line).empty()) continue;
            auto cells = split_csv_row(line);
            if (first_row) {
                first_row = false;
                if (!col_name.empty()) {
                    bool found = false;
                    for (size_t c = 0; c < cells.size(); ++c) {
                        if (cells[c] == col_name) { col_idx = static_cast<int>(c); found = true; break; }
                    }
                    if (!found) error("CSV column not found: " + col_name);
                    continue;
                }
                if (!force_str && col_idx >= 0 && static_cast<size_t>(col_idx) < cells.size()) {
                    float v = 0.0f;
                    if (!try_parse_float(cells[size_t(col_idx)], v)) continue;
                }
            }
            if (col_idx >= 0 && static_cast<size_t>(col_idx) < cells.size()) {
                raw_vals.push_back(cells[size_t(col_idx)]);
            }
        }
        bool is_numeric = !force_str && !raw_vals.empty();
        std::vector<float> num_vals;
        if (is_numeric) {
            for (const auto& rv : raw_vals) {
                float v = 0.0f;
                if (!try_parse_float(rv, v)) { is_numeric = false; break; }
                num_vals.push_back(v);
            }
        }
        if (is_numeric) {
            prog_.arrays.push_back(std::move(num_vals));
            arrays_[key] = static_cast<uint16_t>(prog_.arrays.size() - 1);
        } else {
            std::vector<uint16_t> svals;
            svals.reserve(raw_vals.size());
            for (const auto& rv : raw_vals) svals.push_back(add_str(rv));
            prog_.str_arrays.push_back(std::move(svals));
            str_arrays_[key] = static_cast<uint16_t>(prog_.str_arrays.size() - 1);
        }
    }

    void parse_top_level_let() {
        const Token& name = expect(TokKind::Ident, "Expected variable name");
        if (is_builtin_var(name.text)) {
            error("Cannot assign read-only built-in variable: " + name.text);
        }
        expect(TokKind::Eq, "Expected '=' in let binding");
        std::string key = name.text;

        if (check(TokKind::Ident) && peek().text.rfind("load_", 0) == 0) not_in_pack("data files");
        if (check(TokKind::Ident) && peek().text == "load_srt") {
            parse_srt_loader(key);
            return;
        }
        if (check(TokKind::Ident) && peek().text == "load_csv") {
            parse_csv_smart(key);
            return;
        }
        if (check(TokKind::LBracket) && idx_ + 1 < toks_.size() && toks_[idx_ + 1].kind == TokKind::String) {
            advance(); // '['
            std::vector<uint16_t> svals;
            if (!check(TokKind::RBracket)) {
                do {
                    const Token& st = expect(TokKind::String, "Expected string literal in string array");
                    svals.push_back(add_str(st.text));
                } while (match(TokKind::Comma));
            }
            expect(TokKind::RBracket, "Expected ']' closing string array");
            prog_.str_arrays.push_back(std::move(svals));
            str_arrays_[key] = static_cast<uint16_t>(prog_.str_arrays.size() - 1);
            return;
        }
        if (check(TokKind::LBracket) ||
            (check(TokKind::Ident) && peek().text == "load_json")) {
            arrays_[key] = parse_array_initializer();
            return;
        }
        if (check(TokKind::String)) {
            string_vars_[key] = advance().text;
            string_preferred_vars_.insert(key);
            return;
        }
        bool neg = match(TokKind::Minus);
        const Token& n = expect(TokKind::Number, "Expected constant number, string, array, or load_csv/load_json/load_srt at top level");
        float v = resolve_num(n);
        num_vars_[key] = neg ? -v : v;
    }

    void parse_import(float& timeline_cursor) {
        const Token& path_tok = expect(TokKind::String, "Expected relative path string after 'import'");
        fs::path canonical = resolve_script_rel_path(path_tok.text);

        std::string key = canonical.lexically_normal().string();
        for (const std::string& active : active_imports_) {
            if (active == key) {
                error("Circular import detected: " + path_tok.text);
            }
        }
        if (imported_once_.find(key) != imported_once_.end()) {
            return;
        }

        const bool      is_pack = is_msprt_path(canonical.string());
        std::error_code ec;
        if (const auto size = fs::file_size(canonical, ec); is_pack && !ec && size > PackLimits::kFile) error("This particle pack is too large: " + path_tok.text);
        std::string imp_src;
        if (!read_asset_source(canonical, imp_src)) error("Imported file not found: " + canonical.string());

        track_external_file(canonical);
        imported_once_.insert(key);
        active_imports_.push_back(key);

        Lexer sub_lexer(imp_src);
        std::vector<Token> sub_toks = sub_lexer.tokenize();

        auto saved_toks = std::move(toks_);
        size_t saved_idx = idx_;
        fs::path saved_dir = current_dir_;
        fs::path saved_file = current_file_;

        toks_ = std::move(sub_toks);
        idx_ = 0;
        current_file_ = canonical;
        current_dir_ = canonical.has_parent_path() ? canonical.parent_path() : saved_dir;

        try {
            in_pack_ = is_pack;
            parse_top_level(timeline_cursor);
            in_pack_ = false;
        } catch (...) {
            toks_ = std::move(saved_toks);
            idx_ = saved_idx;
            current_dir_ = saved_dir;
            current_file_ = saved_file;
            active_imports_.pop_back();
            throw;
        }

        toks_ = std::move(saved_toks);
        idx_ = saved_idx;
        current_dir_ = saved_dir;
        current_file_ = saved_file;
        active_imports_.pop_back();
    }

    void parse_bpm() {
        const Token& b = expect(TokKind::Number, "Expected positive BPM value after 'bpm'");
        if (b.num_val <= 0.0) error("BPM must be positive");
        prog_.bpm = static_cast<float>(b.num_val);
    }

    void parse_font() {
        std::string slot_name;
        if (check(TokKind::Ident)) {
            slot_name = advance().text;
        }
        const Token& path_tok = expect(TokKind::String, "Expected font file path string after 'font'");
        fs::path canonical = resolve_script_rel_path(path_tok.text);
        std::error_code ec;
        if (!fs::is_regular_file(canonical, ec)) {
            error("Font file not found: " + canonical.string());
        }
        track_external_file(canonical);
        if (prog_.font_paths.empty()) prog_.font_paths.push_back(prog_.font_path);
        if (slot_name.empty()) {
            prog_.font_path = canonical.string();
            prog_.font_paths[0] = canonical.string();
        } else {
            auto it = font_slots_.find(slot_name);
            if (it != font_slots_.end()) {
                prog_.font_paths[it->second] = canonical.string();
            } else {
                if (prog_.font_paths.size() >= 8) error("Maximum 8 font slots supported");
                uint8_t slot = static_cast<uint8_t>(prog_.font_paths.size());
                prog_.font_paths.push_back(canonical.string());
                font_slots_[slot_name] = slot;
            }
        }
    }

    void parse_audio() {
        const Token& path_tok = expect(TokKind::String, "Expected audio file path string after 'audio'");
        fs::path canonical = resolve_script_rel_path(path_tok.text);

        prog_.audio = AudioTrackDef{};
        prog_.audio.file_path  = canonical.string();
        prog_.audio.offset_sec = 0.0f;

        auto parse_opts = [&]() {
            while (check(TokKind::Ident) &&
                   idx_ + 1 < toks_.size() &&
                   toks_[idx_ + 1].kind == TokKind::Colon) {
                const Token& key = advance();
                advance();
                if (key.text == "offset") {
                    bool neg = match(TokKind::Minus);
                    const Token& num = expect(TokKind::Number, "Expected numeric offset in seconds");
                    prog_.audio.offset_sec = static_cast<float>(neg ? -num.num_val : num.num_val);
                } else {
                    error("Unknown audio option: " + key.text);
                }
                match(TokKind::Comma);
            }
        };

        if (match(TokKind::LParen)) {
            parse_opts();
            expect(TokKind::RParen, "Expected ')' closing audio options");
        } else {
            match(TokKind::Comma);
            parse_opts();
        }
    }

    void parse_canvas() {
        const Token& w_tok = expect(TokKind::Number, "Expected canvas width");
        uint32_t w = static_cast<uint32_t>(w_tok.num_val);
        uint32_t h = 0;

        const Token& xh = expect(TokKind::Ident, "Expected 'x<height>' after width");
        if (xh.text.empty() || (xh.text[0] != 'x' && xh.text[0] != 'X')) {
            error("Expected 'x<height>' (e.g. 1920x1080)");
        }
        if (xh.text.size() == 1) {
            const Token& h_tok = expect(TokKind::Number, "Expected canvas height after 'x'");
            h = static_cast<uint32_t>(h_tok.num_val);
        } else {
            for (size_t i = 1; i < xh.text.size(); ++i) {
                if (!std::isdigit(static_cast<unsigned char>(xh.text[i]))) {
                    error("Invalid canvas height in '" + xh.text + "' (expected e.g. 1920x1080)");
                }
            }
            h = static_cast<uint32_t>(std::strtoul(xh.text.substr(1).c_str(), nullptr, 10));
        }

        if (w == 0 || h == 0) {
            error("Canvas width and height must be greater than zero");
        }
        prog_.width  = w;
        prog_.height = h;

        if (match(TokKind::At)) {
            const Token& fps_tok = expect(TokKind::Number, "Expected fps value");
            if (fps_tok.num_val <= 0.0) error("Canvas fps must be positive");
            prog_.fps = static_cast<float>(fps_tok.num_val);
        }
    }

    void parse_palette() {
        expect(TokKind::LBrace, "Expected '{' after palette");
        while (!check(TokKind::RBrace) && !check(TokKind::End)) {
            const Token& name = expect(TokKind::Ident, "Expected palette color name");
            expect(TokKind::Colon, "Expected ':' after color name");
            const Token& col = expect(TokKind::Color, "Expected hex color (#RRGGBB)");
            palette_[name.text] = col.color_val;
            match(TokKind::Comma);
        }
        expect(TokKind::RBrace, "Expected '}' closing palette");
    }

    void parse_assets() {
        expect(TokKind::LBrace, "Expected '{' after assets");
        while (!check(TokKind::RBrace) && !check(TokKind::End)) {
            const Token& name = expect(TokKind::Ident, "Expected asset identifier");
            expect(TokKind::Colon, "Expected ':' after asset name");
            std::string key = name.text;
            if (check(TokKind::String)) {
                const Token& path_tok = advance();
                const bool  inside = is_picture_data(path_tok.text);
                std::string file   = inside ? path_tok.text : resolve_script_rel_path(path_tok.text).string();
                uint32_t slot = static_cast<uint32_t>(prog_.assets.size() + 1);
                int aw = 0, ah = 0, acomp = 0;
                uint32_t uw = 0, uh = 0;
                bool known = false;
                if (inside) {
                    std::vector<uint8_t> bytes;
                    if (!picture_bytes(file, bytes)) error("The picture '" + key + "' that is written here is broken. It has to be data:image/png;base64,... or jpeg");
                    known = stbi_info_from_memory(bytes.data(), int(bytes.size()), &aw, &ah, &acomp) != 0;
                    if (!known) error("The picture '" + key + "' that is written here is broken");
                } else {
                    known = stbi_info(file.c_str(), &aw, &ah, &acomp) != 0;
                }
                if (in_pack_) {
                    if (++pack_pictures_ > PackLimits::kPictures) error("A script can use at most " + std::to_string(PackLimits::kPictures) + " pictures of particle packs");
                    if (known && (aw > PackLimits::kSide || ah > PackLimits::kSide)) {
                        error("The picture '" + key + "' is too large: a particle pack can have pictures of up to " + std::to_string(PackLimits::kSide) + " pixels a side");
                    }
                }
                if (known && aw > 0 && ah > 0) {
                    uw = static_cast<uint32_t>(aw);
                    uh = static_cast<uint32_t>(ah);
                }
                assets_[key] = slot;
                asset_dims_[key] = {uw, uh};
                prog_.assets.push_back({key, slot, std::move(file), uw, uh});
            } else if (check(TokKind::Number)) {
                const Token& slot_tok = advance();
                uint32_t slot = static_cast<uint32_t>(slot_tok.num_val);
                assets_[key] = slot;
                prog_.assets.push_back({key, slot, ""});
            } else {
                error("Expected file path string or numeric asset slot ID");
            }
            match(TokKind::Comma);
        }
        expect(TokKind::RBrace, "Expected '}' closing assets");
    }

    void parse_rig(bool is_fn) {
        const Token& name = expect(TokKind::Ident, is_fn ? "Expected fn name" : "Expected rig name");
        expect(TokKind::LParen, is_fn ? "Expected '(' after fn name" : "Expected '(' after rig name");

        locals_.clear();
        loop_stack_.clear();
        xform_depth_   = 0;
        barrier_depth_ = 0;
        next_local_ = 0;
        max_local_  = 0;

        uint8_t param_count = 0;
        if (!check(TokKind::RParen)) {
            do {
                const Token& p = expect(TokKind::Ident, "Expected parameter name");
                if (is_builtin_var(p.text)) {
                    error("Cannot shadow read-only built-in variable: " + p.text);
                }
                if (locals_.find(p.text) != locals_.end()) {
                    error("Duplicate rig parameter name: " + p.text);
                }
                locals_[p.text] = alloc_temp_local();
                ++param_count;
            } while (match(TokKind::Comma));
        }
        expect(TokKind::RParen, "Expected ')' after rig parameters");

        auto saved_loops   = std::move(loop_stack_);
        uint32_t saved_xf  = xform_depth_;
        uint32_t saved_bar = barrier_depth_;
        loop_stack_.clear();
        xform_depth_   = 0;
        barrier_depth_ = 0;

        bool saved_in_fn = in_fn_;
        in_fn_ = is_fn;

        uint32_t entry = static_cast<uint32_t>(prog_.code.size());
        size_t rig_slot = prog_.rigs.size();
        prog_.rigs.push_back({name.text, entry, param_count, param_count, is_fn});

        parse_block();
        if (is_fn) {
            emit_f32(0.0f);
            emit_op(OpCode::RET_VAL);
        } else {
            emit_op(OpCode::RET_RIG);
        }

        in_fn_         = saved_in_fn;
        loop_stack_    = std::move(saved_loops);
        xform_depth_   = saved_xf;
        barrier_depth_ = saved_bar;

        prog_.rigs[rig_slot].local_count = max_local_;
    }

    void parse_shot(float& timeline_cursor) {
        const Token& name = expect(TokKind::String, "Expected shot name string");
        bool has_anchor = false;
        float anchor_sec = 0.0f;
        if (check(TokKind::Ident) && peek().text == "at") {
            advance();
            const Token& at_tok = expect(TokKind::Number, "Expected timestamp or beat/bar after 'at'");
            anchor_sec = resolve_num(at_tok);
            has_anchor = true;
        }
        expect(TokKind::LParen, "Expected '(' before shot duration");
        const Token& dur = expect(TokKind::Number, "Expected shot duration");
        expect(TokKind::RParen, "Expected ')' after shot duration");

        float d = resolve_num(dur);
        if (d <= 0.0f) error("Shot duration must be positive");

        TransitionSpec trans{};
        if (match(TokKind::KwTransition)) {
            trans = parse_transition_spec();
        }
        if (trans.pad && trans.mode != TransitionMode::None && trans.duration_sec > 0.0f) {
            // Sync-safe transition: extend outgoing shot by trans.duration_sec so next shot starts at exact bar boundary!
            d += trans.duration_sec;
        }
        if (trans.duration_sec > d * 0.9f) {
            trans.duration_sec = d * 0.9f;
        }

        float start_sec = has_anchor ? anchor_sec : timeline_cursor;
        if (!has_anchor && !prog_.shots.empty()) {
            ShotDef& prev = prog_.shots.back();
            if (prev.transition.mode != TransitionMode::None && prev.transition.duration_sec > 0.0f) {
                if (prev.transition.duration_sec > d * 0.9f) {
                    prev.transition.duration_sec = d * 0.9f;
                }
                start_sec = std::max(prev.start_sec,
                                     prev.start_sec + prev.duration_sec - prev.transition.duration_sec);
            }
        }

        locals_.clear();
        next_local_ = 0;
        max_local_  = 0;
        emitters_   = 0;

        uint32_t entry = static_cast<uint32_t>(prog_.code.size());
        parse_block();
        emit_op(OpCode::HALT);

        prog_.shots.push_back({name.text, start_sec, d, entry, max_local_, trans});
        timeline_cursor = start_sec + d;
    }

    TransitionSpec parse_transition_spec() {
        TransitionSpec spec{};
        const Token& mode_tok = expect(TokKind::Ident, "Expected transition mode (crossfade, dip_to_black, wipe, slide)");
        if (mode_tok.text == "crossfade")                                    spec.mode = TransitionMode::Crossfade;
        else if (mode_tok.text == "dip_to_black" || mode_tok.text == "dip")  spec.mode = TransitionMode::DipToColor;
        else if (mode_tok.text == "wipe")                                    spec.mode = TransitionMode::Wipe;
        else if (mode_tok.text == "slide")                                   spec.mode = TransitionMode::Slide;
        else error("Unknown transition mode: " + mode_tok.text);

        expect(TokKind::LParen, "Expected '(' after transition mode");
        const Token& dur_tok = expect(TokKind::Number, "Expected transition duration");
        spec.duration_sec = std::max(0.0f, resolve_num(dur_tok));

        while (match(TokKind::Comma)) {
            if (!check(TokKind::Ident) && !check(TokKind::KwEase)) {
                error("Expected transition option (ease, angle, feather, color)");
            }
            const Token& key = advance();
            expect(TokKind::Colon, "Expected ':'");
            if (key.text == "ease") {
                spec.ease = parse_ease_name();
            } else if (key.text == "angle") {
                bool neg = match(TokKind::Minus);
                const Token& a = expect(TokKind::Number, "Expected angle in degrees");
                spec.angle_deg = static_cast<float>(neg ? -a.num_val : a.num_val);
            } else if (key.text == "feather") {
                const Token& f = expect(TokKind::Number, "Expected feather amount");
                spec.feather = static_cast<float>(f.num_val);
            } else if (key.text == "color") {
                if (check(TokKind::Color)) {
                    spec.color = advance().color_val;
                } else {
                    const Token& c = expect(TokKind::Ident, "Expected color");
                    auto it = palette_.find(c.text);
                    if (it == palette_.end()) error("Unknown palette color: " + c.text);
                    spec.color = it->second;
                }
            } else if (key.text == "pad") {
                const Token& b = expect(TokKind::Ident, "Expected true or false");
                spec.pad = (b.text == "true");
            } else {
                error("Unknown transition option: " + key.text);
            }
        }
        expect(TokKind::RParen, "Expected ')' closing transition");
        return spec;
    }

    void parse_block() {
        LexicalScope block_scope(*this);
        expect(TokKind::LBrace, "Expected '{'");
        while (!check(TokKind::RBrace) && !check(TokKind::End)) {
            parse_statement();
        }
        expect(TokKind::RBrace, "Expected '}'");
    }

    struct DepthGuard {
        Compiler& c;
        explicit DepthGuard(Compiler& comp) : c(comp) { if (++c.deep_ > 120) { c.deep_ = 0; c.error("Nested too deeply"); } }
        ~DepthGuard() { --c.deep_; }
    };

    void parse_statement() {
        const DepthGuard guard(*this);
        if (match(TokKind::KwReturn)) {
            if (!in_fn_) error("'return' is only allowed inside 'fn'");
            parse_expr();
            emit_op(OpCode::RET_VAL);
            return;
        }
        if (in_fn_ && (check(TokKind::KwCamera) || check(TokKind::KwLayer) ||
                       check(TokKind::KwClip)   || check(TokKind::KwPost) ||
                       check(TokKind::KwCaption)|| check(TokKind::KwPath))) {
            error("Scene/draw blocks are not allowed inside value-returning 'fn'");
        }
        if (in_physics_ && (check(TokKind::KwCamera) || check(TokKind::KwLayer) || check(TokKind::KwClip) || check(TokKind::KwPost) ||
                            check(TokKind::KwCaption) || check(TokKind::KwPath) || check(TokKind::KwGroup))) {
            error("Only ball(), box(), spring() and kick() can stand in physics { }, and let, if and loops");
        }
        if (match(TokKind::KwCamera))       parse_camera();
        else if (match(TokKind::KwLayer))   parse_layer();
        else if (match(TokKind::KwClip))    parse_clip();
        else if (match(TokKind::KwPost))    parse_post();
        else if (match(TokKind::KwCaption)) parse_caption();
        else if (check(TokKind::KwPath)) {
            const int line = advance().line;
            emit_op(OpCode::SET_SOURCE_LINE);       // as for the other shapes, so that it can be found on the stage
            emit_u16(static_cast<uint16_t>(std::clamp(line, 0, 65535)));
            parse_path_block();
        }
        else if (match(TokKind::KwLet)) {
            const Token& var = expect(TokKind::Ident, "Expected variable name");
            if (is_builtin_var(var.text)) {
                error("Cannot assign read-only built-in variable: " + var.text);
            }
            expect(TokKind::Eq, "Expected '=' in let binding");
            if (check(TokKind::LBracket) ||
                (check(TokKind::Ident) && (peek().text == "load_csv" || peek().text == "load_json"))) {
                arrays_[var.text] = parse_array_initializer();
            } else {
                parse_expr();
                uint8_t slot = alloc_temp_local();
                locals_[var.text] = slot;
                emit_op(OpCode::STORE_LOCAL);
                emit_u8(slot);
            }
        } else if (match(TokKind::KwIf))      parse_if();
        else if (match(TokKind::KwWhile))     parse_while();
        else if (match(TokKind::KwFor))       parse_for();
        else if (match(TokKind::KwBreak))     parse_break();
        else if (match(TokKind::KwContinue))  parse_continue();
        else if (match(TokKind::KwGroup)) {
            emit_op(OpCode::PUSH_XFORM);
            ++xform_depth_;
            parse_block();
            --xform_depth_;
            emit_op(OpCode::POP_XFORM);
        }
        else if (check(TokKind::Ident))     parse_ident_statement();
        else error("Unexpected token in block");
    }

    void parse_camera() {
        TempScope temp_scope(*this);
        expect(TokKind::LBrace, "Expected '{' after camera");
        uint8_t tmp_zoom  = alloc_temp_local();
        uint8_t tmp_px    = alloc_temp_local();
        uint8_t tmp_py    = alloc_temp_local();
        uint8_t tmp_rot   = alloc_temp_local();
        uint8_t tmp_shk_a = alloc_temp_local();
        uint8_t tmp_shk_f = alloc_temp_local();
        emit_f32(1.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(tmp_zoom);
        emit_f32(0.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(tmp_px);
        emit_f32(0.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(tmp_py);
        emit_f32(0.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(tmp_rot);
        emit_f32(0.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(tmp_shk_a);
        emit_f32(12.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(tmp_shk_f);

        while (!check(TokKind::RBrace) && !check(TokKind::End)) {
            const Token& prop = expect(TokKind::Ident, "Expected camera property");
            expect(TokKind::Colon, "Expected ':'");
            if (prop.text == "zoom") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(tmp_zoom);
            } else if (prop.text == "pan") {
                parse_vec2_expr(tmp_px, tmp_py);
            } else if (prop.text == "rotate" || prop.text == "rotation") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(tmp_rot);
            } else if (prop.text == "shake") {
                if (match(TokKind::LParen)) {
                    parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(tmp_shk_a);
                    if (match(TokKind::Comma)) {
                        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(tmp_shk_f);
                    }
                    expect(TokKind::RParen, "Expected ')'");
                } else {
                    parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(tmp_shk_a);
                }
            } else {
                error("Unknown camera property: " + prop.text);
            }
            match(TokKind::Comma);
        }
        expect(TokKind::RBrace, "Expected '}' closing camera");

        emit_op(OpCode::LOAD_LOCAL); emit_u8(tmp_zoom);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(tmp_px);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(tmp_py);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(tmp_rot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(tmp_shk_a);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(tmp_shk_f);
        emit_op(OpCode::SET_CAMERA);
    }

    void parse_vec2_expr(uint8_t out_x, uint8_t out_y) {
        TempScope temp_scope(*this);
        expect(TokKind::LParen, "Expected '(' for 2D vector");
        uint8_t x0 = alloc_temp_local(), y0 = alloc_temp_local();
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(x0);
        expect(TokKind::Comma, "Expected ',' in 2D vector");
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(y0);
        expect(TokKind::RParen, "Expected ')' after 2D vector");

        if (match(TokKind::Arrow)) {
            expect(TokKind::LParen, "Expected '(' for target 2D vector");
            uint8_t x1 = alloc_temp_local(), y1 = alloc_temp_local();
            parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(x1);
            expect(TokKind::Comma, "Expected ',' in target 2D vector");
            parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(y1);
            expect(TokKind::RParen, "Expected ')' after target 2D vector");

            expect(TokKind::KwOver, "Expected 'over' in vector tween");
            uint8_t t0 = alloc_temp_local(), t1 = alloc_temp_local();
            parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(t0);
            expect(TokKind::DotDot, "Expected '..' in tween range");
            parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(t1);

            EaseType ease = EaseType::Linear;
            if (match(TokKind::KwEase)) ease = parse_ease_name();

            emit_op(OpCode::LOAD_LOCAL); emit_u8(x0);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(x1);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(t0);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(t1);
            emit_op(OpCode::TWEEN); emit_u8(static_cast<uint8_t>(ease));
            emit_op(OpCode::STORE_LOCAL); emit_u8(out_x);

            emit_op(OpCode::LOAD_LOCAL); emit_u8(y0);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(y1);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(t0);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(t1);
            emit_op(OpCode::TWEEN); emit_u8(static_cast<uint8_t>(ease));
            emit_op(OpCode::STORE_LOCAL); emit_u8(out_y);
        } else {
            emit_op(OpCode::LOAD_LOCAL); emit_u8(x0);
            emit_op(OpCode::STORE_LOCAL); emit_u8(out_x);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(y0);
            emit_op(OpCode::STORE_LOCAL); emit_u8(out_y);
        }
    }

    void parse_layer() {
        const Token& name = expect(TokKind::Ident, "Expected layer name");
        BlendMode      blend = BlendMode::Normal;
        LayerShadeMode shade = LayerShadeMode::None;
        uint8_t        cache_flag = 0;

        uint8_t opacity_slot = alloc_temp_local();
        uint8_t blur_slot    = alloc_temp_local();
        uint8_t diss_slot    = alloc_temp_local();
        uint8_t sway_slot    = alloc_temp_local();
        uint8_t flut_slot    = alloc_temp_local();
        uint8_t offx_slot    = alloc_temp_local();
        uint8_t gain_slot    = alloc_temp_local();
        uint8_t px_slot      = alloc_temp_local();
        uint8_t py_slot      = alloc_temp_local();
        uint8_t pfov_slot    = alloc_temp_local();

        emit_f32(1.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(opacity_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(blur_slot);
        emit_f32(1.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(diss_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sway_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(flut_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(offx_slot);
        emit_f32(1.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(gain_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(px_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(py_slot);
        emit_f32(1.8f); emit_op(OpCode::STORE_LOCAL); emit_u8(pfov_slot);

        if (match(TokKind::LParen)) {
            while (!check(TokKind::RParen) && !check(TokKind::End)) {
                const Token& k = expect(TokKind::Ident, "Expected layer option");
                expect(TokKind::Colon, "Expected ':'");
                if (k.text == "blend") {
                    const Token& b = expect(TokKind::Ident, "Expected blend mode");
                    if (b.text == "multiply")                         blend = BlendMode::Multiply;
                    else if (b.text == "screen")                      blend = BlendMode::Screen;
                    else if (b.text == "overlay")                     blend = BlendMode::Overlay;
                    else if (b.text == "mask")                        blend = BlendMode::Mask;
                    else if (b.text == "cutout")                      blend = BlendMode::Cutout;
                    else if (b.text == "add" || b.text == "additive") blend = BlendMode::Additive;
                    else                                              blend = BlendMode::Normal;
                } else if (k.text == "shade") {
                    const Token& s = expect(TokKind::Ident, "Expected shade mode (none, tree_rim, hill_rim)");
                    if (s.text == "tree_rim")      shade = LayerShadeMode::TreeRim;
                    else if (s.text == "hill_rim") shade = LayerShadeMode::HillRim;
                    else                           shade = LayerShadeMode::None;
                } else if (k.text == "opacity") {
                    parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(opacity_slot);
                } else if (k.text == "blur") {
                    parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(blur_slot);
                } else if (k.text == "dissolve") {
                    parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(diss_slot);
                } else if (k.text == "persp_x") {
                    parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(px_slot);
                } else if (k.text == "persp_y") {
                    parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(py_slot);
                } else if (k.text == "fov" || k.text == "persp_fov") {
                    parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(pfov_slot);
                } else if (k.text == "sway") {
                    parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(sway_slot);
                } else if (k.text == "flutter") {
                    parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(flut_slot);
                } else if (k.text == "offset_x") {
                    parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(offx_slot);
                } else if (k.text == "gain") {
                    parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(gain_slot);
                } else if (k.text == "cache") {
                    const Token& b = expect(TokKind::Ident, "Expected true or false");
                    cache_flag = (b.text == "true") ? 1 : 0;
                } else {
                    error("Unknown layer option: " + k.text);
                }
                match(TokKind::Comma);
            }
            expect(TokKind::RParen, "Expected ')'");
        }

        emit_op(OpCode::LOAD_LOCAL); emit_u8(opacity_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(blur_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(diss_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(sway_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(flut_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(offx_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(gain_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(px_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(py_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(pfov_slot);
        emit_op(OpCode::BEGIN_LAYER);
        emit_u16(add_str(name.text));
        emit_u8(static_cast<uint8_t>(blend));
        emit_u8(static_cast<uint8_t>(shade));
        emit_u8(cache_flag);
        size_t end_ip_pos = prog_.code.size();
        emit_u32_raw(0xFFFFFFFFu);
        next_local_ = opacity_slot;

        ++barrier_depth_;
        parse_block();
        --barrier_depth_;

        uint32_t end_ip = static_cast<uint32_t>(prog_.code.size());
        prog_.code[end_ip_pos + 0] = uint8_t((end_ip >>  0) & 0xFF);
        prog_.code[end_ip_pos + 1] = uint8_t((end_ip >>  8) & 0xFF);
        prog_.code[end_ip_pos + 2] = uint8_t((end_ip >> 16) & 0xFF);
        prog_.code[end_ip_pos + 3] = uint8_t((end_ip >> 24) & 0xFF);
        emit_op(OpCode::END_LAYER);
    }

    void parse_clip() {
        uint8_t invert_flag = 0;
        if (match(TokKind::LParen)) {
            while (!check(TokKind::RParen) && !check(TokKind::End)) {
                const Token& k = expect(TokKind::Ident, "Expected clip option");
                expect(TokKind::Colon, "Expected ':'");
                if (k.text == "invert") {
                    const Token& b = expect(TokKind::Ident, "Expected true or false");
                    if (b.text == "true") invert_flag = 1;
                } else {
                    error("Unknown clip option: " + k.text);
                }
                match(TokKind::Comma);
            }
            expect(TokKind::RParen, "Expected ')'");
        }
        emit_op(OpCode::BEGIN_CLIP);
        ++barrier_depth_;
        parse_block();
        emit_op(OpCode::END_CLIP_SHAPE);
        emit_u8(invert_flag);
        parse_block();
        --barrier_depth_;
        emit_op(OpCode::END_CLIP);
    }

    bool try_parse_stroke_fx_key(std::string_view key,
                                 uint16_t& flags,
                                 uint8_t t0_slot, uint8_t t1_slot,
                                 uint8_t dash_slot, uint8_t gap_slot, uint8_t doff_slot) {
        if (key == "trim") {
            flags |= PRIM_HAS_TRIM;
            if (match(TokKind::LParen)) {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(t0_slot);
                expect(TokKind::Comma, "Expected ',' in trim:(start, end)");
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(t1_slot);
                expect(TokKind::RParen, "Expected ')'");
            } else {
                emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(t0_slot);
                parse_expr();   emit_op(OpCode::STORE_LOCAL); emit_u8(t1_slot);
            }
            return true;
        }
        if (key == "dash") {
            flags |= PRIM_HAS_DASH;
            expect(TokKind::LParen, "Expected '(dash_len, gap_len)' for dash");
            parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(dash_slot);
            expect(TokKind::Comma, "Expected ',' in dash:(dash_len, gap_len)");
            parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(gap_slot);
            expect(TokKind::RParen, "Expected ')'");
            return true;
        }
        if (key == "dash_offset") {
            flags |= PRIM_HAS_DASH;
            parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(doff_slot);
            return true;
        }
        if (key == "cap") {
            const Token& cap_tok = expect(TokKind::Ident, "Expected round, butt, or square");
            flags &= static_cast<uint16_t>(~(PRIM_CAP_BUTT | PRIM_CAP_SQUARE));
            if (cap_tok.text == "butt")        flags |= PRIM_CAP_BUTT;
            else if (cap_tok.text == "square") flags |= PRIM_CAP_SQUARE;
            else if (cap_tok.text != "round") error("Unknown stroke cap: " + cap_tok.text);
            return true;
        }
        return false;
    }

    void parse_shadow_value(uint16_t& flags, uint8_t sh_slot) {
        flags |= PRIM_HAS_SHADOW;
        expect(TokKind::LParen, "Expected '(dx, dy, blur, color)' for shadow");
        parse_expr(); expect(TokKind::Comma, "Expected ','");
        parse_expr(); expect(TokKind::Comma, "Expected ','");
        parse_expr(); expect(TokKind::Comma, "Expected ','");
        parse_color_expr();
        expect(TokKind::RParen, "Expected ')'");
        emit_op(OpCode::ALLOC_AUX4);
        emit_op(OpCode::STORE_LOCAL); emit_u8(sh_slot);
    }

    void parse_grad_stops(uint16_t& flags, uint8_t off_slot, uint8_t cnt_slot) {
        flags |= PRIM_GRADIENT_MULTI;
        expect(TokKind::LParen, "Expected '(color @ pos, ...)' for stops");
        uint8_t count = 0;
        while (!check(TokKind::RParen) && !check(TokKind::End)) {
            if (count >= 16) error("stops() supports up to 16 gradient stops");
            parse_color_expr();
            expect(TokKind::At, "Expected '@' between stop color and position");
            parse_expr();
            ++count;
            if (!match(TokKind::Comma)) break;
        }
        if (count < 2) error("stops() requires at least 2 gradient stops");
        expect(TokKind::RParen, "Expected ')' closing stops");
        emit_op(OpCode::ALLOC_GRAD_STOPS);
        emit_u8(count);
        emit_op(OpCode::STORE_LOCAL); emit_u8(off_slot);
        emit_f32(float(count));
        emit_op(OpCode::STORE_LOCAL); emit_u8(cnt_slot);
    }

    void parse_path_block() {
        TempScope temp_scope(*this);
        uint16_t flags      = PRIM_NONE;
        uint8_t fill_slot   = alloc_temp_local();
        uint8_t stroke_slot = alloc_temp_local();
        uint8_t sw_slot     = alloc_temp_local();
        uint8_t fth_slot    = alloc_temp_local();
        uint8_t t0_slot     = alloc_temp_local();
        uint8_t t1_slot     = alloc_temp_local();
        uint8_t dash_slot   = alloc_temp_local();
        uint8_t gap_slot    = alloc_temp_local();
        uint8_t doff_slot   = alloc_temp_local();
        uint8_t sh_slot     = alloc_temp_local();

        emit_u32(0);    emit_op(OpCode::STORE_LOCAL); emit_u8(fill_slot);
        emit_u32(0);    emit_op(OpCode::STORE_LOCAL); emit_u8(stroke_slot);
        emit_f32(2.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sw_slot);
        emit_f32(1.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(fth_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(t0_slot);
        emit_f32(1.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(t1_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(dash_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(gap_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(doff_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sh_slot);

        if (match(TokKind::LParen)) {
            while (!check(TokKind::RParen) && !check(TokKind::End)) {
                const Token& key = expect(TokKind::Ident, "Expected path style key");
                expect(TokKind::Colon, "Expected ':'");
                if (key.text == "fill") {
                    flags |= PRIM_HAS_FILL;
                    parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(fill_slot);
                } else if (key.text == "stroke") {
                    flags |= PRIM_HAS_STROKE;
                    parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(stroke_slot);
                } else if (key.text == "width" || key.text == "stroke_width") {
                    parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(sw_slot);
                } else if (key.text == "feather") {
                    parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(fth_slot);
                } else if (key.text == "shadow") {
                    parse_shadow_value(flags, sh_slot);
                } else if (key.text == "fill_rule") {
                    const Token& fr = expect(TokKind::Ident, "Expected nonzero or evenodd");
                    if (fr.text == "evenodd") flags |= PRIM_FILL_EVENODD;
                    else if (fr.text != "nonzero") error("Unknown fill_rule: " + fr.text);
                } else if (!try_parse_stroke_fx_key(key.text, flags, t0_slot, t1_slot, dash_slot, gap_slot, doff_slot)) {
                    error("Unknown path style option: " + key.text);
                }
                match(TokKind::Comma);
            }
            expect(TokKind::RParen, "Expected ')'");
        }

        emit_op(OpCode::BEGIN_PATH);
        bool saved_in_path = in_path_;
        in_path_ = true;
        parse_block();
        in_path_ = saved_in_path;

        emit_op(OpCode::LOAD_LOCAL); emit_u8(fill_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(stroke_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(sw_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(fth_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(t0_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(t1_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(dash_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(gap_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(doff_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(sh_slot);
        emit_op(OpCode::END_PATH);
        emit_u16(flags);
    }

    int map_post_named_arg(PostOpType op_type, const std::string& key_name) {
        const int i = post_param_named(op_type, key_name);
        if (i < 0) error("Unknown post option '" + key_name + "'");
        return i;
    }

    // Loads a GLSL or MSSL (.mssl) file once per use kind; repeated uses share a program.
    uint16_t add_custom_shader(const std::string& spath, bool is_draw) {
        not_in_pack("shader files");
        fs::path full_p = current_file_.empty() ? fs::path(spath) : (current_file_.parent_path() / spath);
        const std::string key = (is_draw ? "draw:" : "post:") + full_p.lexically_normal().string();
        auto it = shader_ids_.find(key);
        if (it != shader_ids_.end()) return it->second;
        std::string raw_src;
        if (!read_asset_source(full_p, raw_src)) error("Cannot open custom shader file: " + full_p.string());
        track_external_file(full_p);
        if (prog_.custom_shaders.size() >= 65535u) error("Custom shader pool overflow (max 65535)");
        const auto sidx = static_cast<uint16_t>(prog_.custom_shaders.size());
        if (is_mssl_path(spath)) {
            MsslCompileResult mr = compile_mssl(raw_src, is_draw, false);
            if (!mr.ok) {
                error("MSSL error in " + spath + ": " + mr.error);
            }
            if (is_draw && mr.is_post) {
                error("MSSL shader '" + spath + "' is declared (post) and cannot be used in shader_rect()");
            }
            if (!is_draw && !mr.is_post) {
                error("MSSL shader '" + spath + "' is declared (draw) and cannot be used in post { shader(...) }");
            }
            raw_src = std::move(mr.glsl);
            mssl_meta_[sidx] = std::move(mr);
        }
        prog_.custom_shaders.push_back(is_draw ? wrap_draw_shader(raw_src) : raw_src);
        shader_ids_[key] = sidx;
        return sidx;
    }

    // shader_rect(x, y, w, h, "bg.frag|bg.mssl", tex0..tex3: asset, p0..p15: number, c0..c7: color, or named MSSL args)
    void parse_shader_rect() {
        TempScope temp_scope(*this);
        uint8_t slots[4 + 4 + 16 + 8];
        for (uint8_t& s : slots) s = alloc_temp_local();
        uint8_t* tex_s = slots + 4;
        uint8_t* p_s   = slots + 8;
        uint8_t* c_s   = slots + 24;
        for (int i = 0; i < 4; ++i) {
            parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(slots[i]);
            expect(TokKind::Comma, "Expected ',' in shader_rect(x, y, w, h, \"file.frag|file.mssl\", ...)");
        }
        for (int i = 4; i < 24; ++i) {
            emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(slots[i]);
        }
        for (int i = 0; i < 8; ++i) {
            emit_u32(0); emit_op(OpCode::STORE_LOCAL); emit_u8(c_s[i]);
        }
        const uint16_t sidx = add_custom_shader(
            expect_string_or_var("Expected GLSL/MSSL shader path"), true);

        const MsslCompileResult* meta = nullptr;
        if (auto mit = mssl_meta_.find(sidx); mit != mssl_meta_.end()) {
            meta = &mit->second;
            for (const auto& mp : meta->params) {
                if (mp.slot >= 0 && mp.slot < 16) {
                    emit_f32(mp.default_val); emit_op(OpCode::STORE_LOCAL); emit_u8(p_s[mp.slot]);
                }
            }
            for (const auto& mc : meta->colors) {
                if (mc.slot >= 0 && mc.slot < 8) {
                    emit_u32(mc.rgba_u32); emit_op(OpCode::STORE_LOCAL); emit_u8(c_s[mc.slot]);
                }
            }
        }

        while (match(TokKind::Comma)) {
            const std::string key = expect(TokKind::Ident, "Expected shader_rect option (tex0..tex3, p0..p15, c0..c7, or MSSL param/color/tex name)").text;
            expect(TokKind::Colon, "Expected ':'");
            auto index_after = [&](const char* prefix, int count) -> int {
                const std::string pre(prefix);
                if (key.rfind(pre, 0) != 0) return -1;
                for (int i = 0; i < count; ++i) {
                    if (key == pre + std::to_string(i)) return i;
                }
                return -1;
            };
            auto parse_tex_arg = [&](int slot) {
                auto ait = check(TokKind::Ident) ? assets_.find(peek().text) : assets_.end();
                if (ait != assets_.end()) {
                    advance();
                    emit_f32(float(ait->second));
                } else {
                    parse_expr();
                }
                emit_op(OpCode::STORE_LOCAL); emit_u8(tex_s[slot]);
            };
            int i = -1;
            bool matched = false;
            if ((i = index_after("tex", 4)) >= 0) {
                parse_tex_arg(i); matched = true;
            } else if ((i = index_after("p", 16)) >= 0) {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p_s[i]); matched = true;
            } else if ((i = index_after("c", 8)) >= 0) {
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(c_s[i]); matched = true;
            } else if (meta) {
                for (const auto& mp : meta->params) {
                    if (mp.name == key && mp.slot >= 0 && mp.slot < 16) {
                        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p_s[mp.slot]);
                        matched = true; break;
                    }
                }
                if (!matched) {
                    for (const auto& mc : meta->colors) {
                        if (mc.name == key && mc.slot >= 0 && mc.slot < 8) {
                            parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(c_s[mc.slot]);
                            matched = true; break;
                        }
                    }
                }
                if (!matched) {
                    for (const auto& mt : meta->textures) {
                        if (mt.name == key && mt.slot >= 0 && mt.slot < 4) {
                            parse_tex_arg(mt.slot);
                            matched = true; break;
                        }
                    }
                }
            }
            if (!matched) {
                error("Unknown shader_rect option: " + key);
            }
        }
        expect(TokKind::RParen, "Expected ')' closing shader_rect()");
        for (uint8_t s : slots) { emit_op(OpCode::LOAD_LOCAL); emit_u8(s); }
        emit_op(OpCode::DRAW_SHADER_RECT);
        emit_u16(sidx);
    }

    // scene3d(x, y, w, h, "stage.msscene|obj.msobj", grid: 0|1, shading: 0|1|2, p0..p15: expr)
    void parse_scene3d() {
        not_in_pack("3D scenes");
        TempScope temp_scope(*this);
        uint8_t slots[4 + 4 + 16 + 8];
        for (uint8_t& s : slots) s = alloc_temp_local();
        uint8_t* p_s = slots + 8;
        uint8_t* c_s = slots + 24;
        for (int i = 0; i < 4; ++i) {
            parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(slots[i]);
            expect(TokKind::Comma, "Expected ',' in scene3d(x, y, w, h, \"file.msscene|file.msobj\", ...)");
        }
        for (int i = 4; i < 24; ++i) {
            emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(slots[i]);
        }
        for (int i = 0; i < 8; ++i) {
            emit_u32(0); emit_op(OpCode::STORE_LOCAL); emit_u8(c_s[i]);
        }

        const std::string spath = expect_string_or_var("Expected .msscene or .msobj path");
        const fs::path full_p = current_file_.empty() ? fs::path(spath) : (current_file_.parent_path() / spath);
        const std::string key = "sdf3d:" + full_p.lexically_normal().string();
        uint16_t sidx = 0;
        if (auto it = shader_ids_.find(key); it != shader_ids_.end()) {
            sidx = it->second;
        } else {
            std::string raw;
            if (!read_asset_source(full_p, raw)) error("Cannot open 3D SDF file: " + full_p.string());
            track_external_file(full_p);
            const bool is_scene = is_msscene_path(spath);
            Sdf3DCompileResult sr = compile_sdf3d(raw, is_scene, full_p.parent_path().string(),
                [dir = full_p.parent_path()](const std::string& rel, std::string& text, std::string& resolved) {
                    const fs::path p = dir / rel;
                    resolved = p.lexically_normal().string();
                    return read_asset_source(p, text);
                }, t_live_values);
            if (!sr.ok) {
                error("3D SDF error in " + spath + ": " + sr.error);
            }
            for (const auto& imp : sr.imported_files) {
                track_external_file(fs::path(imp));
            }
            sidx = add_scene_shader(prog_, std::move(sr));
            shader_ids_[key] = sidx;
        }

        while (match(TokKind::Comma)) {
            const std::string opt = expect(TokKind::Ident, "Expected scene3d option (grid, shading, p0..p15)").text;
            expect(TokKind::Colon, "Expected ':'");
            if (opt == "grid") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p_s[8]); // uParams[2].x
            } else if (opt == "shading") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p_s[9]); // uParams[2].y
            } else {
                bool matched = false;
                for (int i = 0; i < 16; ++i) {
                    if (opt == "p" + std::to_string(i)) {
                        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p_s[i]);
                        matched = true; break;
                    }
                }
                if (!matched) error("Unknown scene3d option: " + opt);
            }
        }
        expect(TokKind::RParen, "Expected ')' closing scene3d()");
        for (uint8_t s : slots) { emit_op(OpCode::LOAD_LOCAL); emit_u8(s); }
        emit_op(OpCode::DRAW_SHADER_RECT);
        emit_u16(sidx);
    }

    void parse_post() {
        TempScope temp_scope(*this);
        expect(TokKind::LBrace, "Expected '{' after post");
        while (!check(TokKind::RBrace) && !check(TokKind::End)) {
            const Token& fn = expect(TokKind::Ident, "Expected post-processing pass name");
            expect(TokKind::LParen, "Expected '('");

            PostOpType op_type = PostOpType::Grain;
            if (post_op_named(fn.text, op_type)) {
                if (op_type == PostOpType::DepthOfField || op_type == PostOpType::DepthGlow)
                    error(fn.text + "() needs the depth of a 3D scene: write it into the post { } of the .msscene file");
            }
            else if (fn.text == "shader") {
                std::string spath = expect_string_or_var("Expected GLSL/MSSL shader path");
                const uint16_t sidx = add_custom_shader(spath, false);
                uint8_t sp_slots[4];
                for (int i = 0; i < 4; ++i) {
                    sp_slots[i] = alloc_temp_local();
                    emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sp_slots[i]);
                }
                const MsslCompileResult* meta = nullptr;
                if (auto mit = mssl_meta_.find(sidx); mit != mssl_meta_.end()) {
                    meta = &mit->second;
                    for (const auto& mp : meta->params) {
                        if (mp.slot >= 0 && mp.slot < 4) {
                            emit_f32(mp.default_val); emit_op(OpCode::STORE_LOCAL); emit_u8(sp_slots[mp.slot]);
                        }
                    }
                }
                int sp_pos = 0;
                while (match(TokKind::Comma)) {
                    if (check(TokKind::Ident) && idx_ + 1 < toks_.size() && toks_[idx_ + 1].kind == TokKind::Colon) {
                        const Token& key = advance(); advance();
                        int t_idx = -1;
                        if (meta) {
                            for (const auto& mp : meta->params) {
                                if (mp.name == key.text && mp.slot >= 0 && mp.slot < 4) {
                                    t_idx = mp.slot; break;
                                }
                            }
                        }
                        if (t_idx < 0) t_idx = map_post_named_arg(PostOpType::CustomShader, key.text);
                        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(sp_slots[t_idx]);
                    } else {
                        parse_expr();
                        if (sp_pos < 4) { emit_op(OpCode::STORE_LOCAL); emit_u8(sp_slots[sp_pos++]); }
                    }
                }
                expect(TokKind::RParen, "Expected ')' closing shader()");
                for (int i = 0; i < 4; ++i) { emit_op(OpCode::LOAD_LOCAL); emit_u8(sp_slots[i]); }
                emit_op(OpCode::POST_SHADER);
                emit_u16(sidx);
                continue;
            }
            else error("Unknown post-processing op: " + fn.text);

            uint8_t col_slot = alloc_temp_local();
            uint8_t p_slots[4];
            emit_u32(pack_rgba(0, 0, 0, 255));
            emit_op(OpCode::STORE_LOCAL); emit_u8(col_slot);
            for (int i = 0; i < 4; ++i) {
                p_slots[i] = alloc_temp_local();
                emit_f32(0.0f);
                emit_op(OpCode::STORE_LOCAL); emit_u8(p_slots[i]);
            }

            int pos_arg = 0;
            while (!check(TokKind::RParen) && !check(TokKind::End)) {
                if (check(TokKind::Ident) && idx_ + 1 < toks_.size() &&
                    toks_[idx_ + 1].kind == TokKind::Colon) {
                    const Token& key = advance();
                    advance();
                    if (key.text == "color" || key.text == "fill") {
                        parse_color_expr();
                        emit_op(OpCode::STORE_LOCAL); emit_u8(col_slot);
                    } else {
                        int target = map_post_named_arg(op_type, key.text);
                        parse_expr();
                        emit_op(OpCode::STORE_LOCAL); emit_u8(p_slots[target]);
                    }
                } else {
                    parse_expr();
                    if (pos_arg < 4) {
                        emit_op(OpCode::STORE_LOCAL); emit_u8(p_slots[pos_arg++]);
                    }
                }
                match(TokKind::Comma);
            }
            expect(TokKind::RParen, "Expected ')'");

            emit_op(OpCode::LOAD_LOCAL); emit_u8(col_slot);
            for (int i = 0; i < 4; ++i) {
                emit_op(OpCode::LOAD_LOCAL); emit_u8(p_slots[i]);
            }
            emit_op(OpCode::POST_OP);
            emit_u8(static_cast<uint8_t>(op_type));
        }
        expect(TokKind::RBrace, "Expected '}' closing post");
    }

    std::string expect_string_or_var(const char* err_msg) {
        if (check(TokKind::String)) {
            return advance().text;
        }
        if (check(TokKind::Ident)) {
            const Token& id = advance();
            auto it = string_vars_.find(id.text);
            if (it != string_vars_.end()) {
                return it->second;
            }
        }
        error(err_msg);
    }

    void parse_caption() {
        std::string cap_str = expect_string_or_var("Expected caption string");
        expect(TokKind::LParen, "Expected '(' before caption timing");
        parse_expr();
        expect(TokKind::DotDot, "Expected '..' in caption timing");
        parse_expr();
        expect(TokKind::RParen, "Expected ')'");
        emit_op(OpCode::CAPTION);
        emit_u16(add_str(cap_str));
    }

    void parse_if() {
        std::vector<size_t> to_end;
        for (;;) {
            parse_expr();
            const size_t else_jmp = emit_jump(OpCode::JMP_IF_FALSE);
            parse_block();
            if (!match(TokKind::KwElse)) { patch_jump(else_jmp); break; }
            to_end.push_back(emit_jump(OpCode::JMP));
            patch_jump(else_jmp);
            if (match(TokKind::KwIf)) continue;
            parse_block();
            break;
        }
        for (const size_t at : to_end) patch_jump(at);
    }

    void parse_break() {
        if (loop_stack_.empty()) error("'break' used outside of a loop");
        LoopContext& ctx = loop_stack_.back();
        if (barrier_depth_ != ctx.barrier_depth) {
            error("'break' cannot exit a layer or clip block");
        }
        for (uint32_t i = ctx.xform_depth; i < xform_depth_; ++i) {
            emit_op(OpCode::POP_XFORM);
        }
        ctx.break_jumps.push_back(emit_jump(OpCode::JMP));
    }

    void parse_continue() {
        if (loop_stack_.empty()) error("'continue' used outside of a loop");
        LoopContext& ctx = loop_stack_.back();
        if (barrier_depth_ != ctx.barrier_depth) {
            error("'continue' cannot jump across a layer or clip block");
        }
        for (uint32_t i = ctx.xform_depth; i < xform_depth_; ++i) {
            emit_op(OpCode::POP_XFORM);
        }
        if (ctx.is_for) {
            ctx.continue_jumps.push_back(emit_jump(OpCode::JMP));
        } else {
            emit_back_loop(ctx.loop_start);
        }
    }

    void parse_while() {
        size_t loop_start = prog_.code.size();
        parse_expr();
        size_t exit_jmp = emit_jump(OpCode::JMP_IF_FALSE);
        loop_stack_.push_back({false, loop_start, xform_depth_, barrier_depth_, {}, {}});
        parse_block();
        LoopContext ctx = std::move(loop_stack_.back());
        loop_stack_.pop_back();
        emit_back_loop(loop_start);
        patch_jump(exit_jmp);
        for (size_t pos : ctx.break_jumps) patch_jump(pos);
    }

    void parse_for() {
        const Token& var = expect(TokKind::Ident, "Expected loop variable name after 'for'");
        if (is_builtin_var(var.text)) {
            error("Cannot use read-only built-in variable as loop variable: " + var.text);
        }
        expect(TokKind::KwIn, "Expected 'in' after loop variable");

        LexicalScope for_scope(*this);
        parse_expr();
        uint8_t var_slot = alloc_temp_local();
        locals_[var.text] = var_slot;
        emit_op(OpCode::STORE_LOCAL);
        emit_u8(var_slot);

        expect(TokKind::DotDot, "Expected '..' in 'for' range");

        parse_expr();
        uint8_t end_slot = alloc_temp_local();
        emit_op(OpCode::STORE_LOCAL);
        emit_u8(end_slot);

        size_t loop_start = prog_.code.size();
        emit_op(OpCode::LOAD_LOCAL); emit_u8(var_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(end_slot);
        emit_op(OpCode::CMP_LT);
        size_t exit_jmp = emit_jump(OpCode::JMP_IF_FALSE);

        loop_stack_.push_back({true, loop_start, xform_depth_, barrier_depth_, {}, {}});
        parse_block();
        LoopContext ctx = std::move(loop_stack_.back());
        loop_stack_.pop_back();

        for (size_t pos : ctx.continue_jumps) patch_jump(pos);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(var_slot);
        emit_f32(1.0f);
        emit_op(OpCode::ADD);
        emit_op(OpCode::STORE_LOCAL); emit_u8(var_slot);

        emit_back_loop(loop_start);
        patch_jump(exit_jmp);
        for (size_t pos : ctx.break_jumps) patch_jump(pos);
    }

    struct Placement {
        bool any = false;
        int  rotate = -1, scale = -1, opacity = -1; // local slots
    };

    /// Every drawing call knows `rotate:`, `scale:` and `opacity:`. They are read before the call itself and taken out of
    /// it, so that no shape has to know them. A shader names its own settings, so its calls are left alone.
    Placement take_placement(const std::string& call) {
        Placement out;
        if (call == "shader_rect" || call == "scene3d") return out;
        size_t start = idx_;
        int depth = 0;
        for (size_t i = idx_; i + 2 < toks_.size(); ++i) {
            const TokKind k = toks_[i].kind;
            if (k == TokKind::LParen || k == TokKind::LBracket) ++depth;
            else if (k == TokKind::RBracket) --depth;
            else if (k == TokKind::RParen) { if (depth-- == 0) break; }
            else if (k == TokKind::LBrace || k == TokKind::RBrace) break;
            if (depth != 0 || k != TokKind::Comma || toks_[i + 1].kind != TokKind::Ident || toks_[i + 2].kind != TokKind::Colon) continue;
            const std::string& key = toks_[i + 1].text;
            int* slot = key == "rotate" ? &out.rotate : key == "opacity" ? &out.opacity
                      : key == "scale" && call != "mist" ? &out.scale : nullptr;
            if (!slot) continue;
            idx_ = i + 1;
            if (*slot >= 0) error("'" + key + "' is given twice");
            idx_ = i + 3;
            parse_expr();
            *slot = alloc_temp_local();
            emit_op(OpCode::STORE_LOCAL); emit_u8(static_cast<uint8_t>(*slot));
            // What stands before it moves up. Moving what follows would mean the whole rest of the script.
            std::move_backward(toks_.begin() + static_cast<std::ptrdiff_t>(start), toks_.begin() + static_cast<std::ptrdiff_t>(i), toks_.begin() + static_cast<std::ptrdiff_t>(idx_));
            start += idx_ - i;
            out.any = true;
            i = idx_ - 1;
        }
        idx_ = start;
        return out;
    }

    void parse_ident_statement() {
        const Token& id = advance();
        if (id.text == "physics" && (check(TokKind::LParen) || check(TokKind::LBrace)) && !is_rig(id.text)) { parse_physics(); return; }
        if (match(TokKind::Eq)) {
            if (is_builtin_var(id.text)) {
                error("Cannot assign read-only built-in variable: " + id.text);
            }
            parse_expr();
            uint8_t slot = get_or_alloc_local(id.text);
            emit_op(OpCode::STORE_LOCAL);
            emit_u8(slot);
            return;
        }

        expect(TokKind::LParen, "Expected '(' or '=' after identifier");

        if (in_fn_) error("Draw/rig statements are not allowed inside value-returning 'fn'");
        if (in_physics_ && id.text != "trace") {
            const bool body = id.text == "ball" || id.text == "box";
            if (body) {     // its number is not asked for
                TempScope unused(*this);
                parse_physics_call(id.text);
                emit_op(OpCode::STORE_LOCAL); emit_u8(alloc_temp_local());
                return;
            }
            if (parse_physics_call(id.text)) return;
            error("Only ball(), box(), spring() and kick() can stand in physics { }, not " + id.text + "()");
        }
        if (id.text == "trace") {
            std::string lbl = expect_string_or_var("Expected label string in trace()");
            expect(TokKind::Comma, "Expected ',' in trace(label, expr)");
            parse_expr();
            expect(TokKind::RParen, "Expected ')'");
            emit_op(OpCode::TRACE);
            emit_u16(add_str(lbl));
            return;
        }
        if (id.text == "emitter" && !is_rig(id.text)) {
            emit_op(OpCode::SET_SOURCE_LINE);
            emit_u16(static_cast<uint16_t>(std::clamp(id.line, 0, 65535)));
            parse_emitter();
            return;
        }
        if (id.text == "fill" || id.text == "clear" || id.text == "background") {
            parse_color_expr();
            expect(TokKind::RParen, "Expected ')'");
            emit_op(OpCode::CLEAR_LAYER);
        } else if (id.text == "translate") {
            parse_expr(); expect(TokKind::Comma, "Expected ','"); parse_expr();
            expect(TokKind::RParen, "Expected ')'");
            emit_op(OpCode::TRANSLATE);
        } else if (id.text == "rotate") {
            parse_expr();
            expect(TokKind::RParen, "Expected ')'");
            emit_op(OpCode::ROTATE);
        } else if (id.text == "scale") {
            parse_expr();
            if (match(TokKind::Comma)) {
                parse_expr();
            } else {
                TempScope scale_tmp(*this);
                uint8_t s = alloc_temp_local();
                emit_op(OpCode::STORE_LOCAL); emit_u8(s);
                emit_op(OpCode::LOAD_LOCAL);  emit_u8(s);
                emit_op(OpCode::LOAD_LOCAL);  emit_u8(s);
            }
            expect(TokKind::RParen, "Expected ')'");
            emit_op(OpCode::SCALE);
        } else if (id.text == "skew") {
            parse_expr();
            if (match(TokKind::Comma)) {
                parse_expr();
            } else {
                emit_f32(0.0f);
            }
            expect(TokKind::RParen, "Expected ')'");
            emit_op(OpCode::SKEW);
        } else if (id.text == "rect" || id.text == "gradient_rect" || id.text == "radial_gradient" ||
                   id.text == "rounded_rect" || id.text == "circle" || id.text == "line" ||
                   id.text == "polygon" || id.text == "bezier" || id.text == "text" ||
                   id.text == "blit" || id.text == "shader_rect" || id.text == "scene3d" || id.text == "mist" ||
                   id.text == "sunburst" || id.text == "stripes" || id.text == "halftone" ||
                   id.text == "grid_pattern" || id.text == "scanlines" || id.text == "rings_pattern" ||
                   id.text == "star" || id.text == "poly" || id.text == "arc" || id.text == "particles") {
            emit_op(OpCode::SET_SOURCE_LINE);
            emit_u16(static_cast<uint16_t>(std::clamp(id.line, 0, 65535)));
            TempScope place_tmp(*this);
            const Placement place = take_placement(id.text);
            if (id.text == "rect")                 parse_rect_like(false);
            else if (id.text == "gradient_rect")   parse_gradient_rect();
            else if (id.text == "radial_gradient") parse_radial_gradient();
            else if (id.text == "rounded_rect")    parse_rect_like(true);
            else if (id.text == "circle")          parse_circle();
            else if (id.text == "line")            parse_line();
            else if (id.text == "polygon")         parse_polygon();
            else if (id.text == "bezier")          parse_bezier();
            else if (id.text == "text")            parse_text();
            else if (id.text == "blit")            parse_blit();
            else if (id.text == "shader_rect")     parse_shader_rect();
            else if (id.text == "scene3d")         parse_scene3d();
            else if (id.text == "mist")            parse_mist();
            else if (id.text == "sunburst")        parse_pattern(0);
            else if (id.text == "stripes")         parse_pattern(1);
            else if (id.text == "halftone")        parse_pattern(2);
            else if (id.text == "grid_pattern")    parse_pattern(3);
            else if (id.text == "scanlines")       parse_pattern(4);
            else if (id.text == "rings_pattern")   parse_pattern(5);
            else if (id.text == "star")            parse_star();
            else if (id.text == "poly")            parse_poly();
            else if (id.text == "arc")             parse_arc();
            else if (id.text == "particles")       parse_particles();
            if (place.any) {
                const auto load = [&](int slot, float otherwise) {
                    if (slot < 0) { emit_f32(otherwise); return; }
                    emit_op(OpCode::LOAD_LOCAL); emit_u8(static_cast<uint8_t>(slot));
                };
                load(place.rotate, 0.0f);
                load(place.scale, 1.0f);
                load(place.opacity, 1.0f);
                emit_op(OpCode::PLACE_ELEMENT);
            }
        } else if (in_path_ && id.text == "move_to") {
            parse_expr(); expect(TokKind::Comma, "Expected ','"); parse_expr();
            expect(TokKind::RParen, "Expected ')'");
            emit_op(OpCode::PATH_MOVE_TO);
            match(TokKind::Comma);
        } else if (in_path_ && id.text == "line_to") {
            parse_expr(); expect(TokKind::Comma, "Expected ','"); parse_expr();
            expect(TokKind::RParen, "Expected ')'");
            emit_op(OpCode::PATH_LINE_TO);
            match(TokKind::Comma);
        } else if (in_path_ && id.text == "quad_to") {
            parse_expr(); expect(TokKind::Comma, "Expected ','");
            parse_expr(); expect(TokKind::Comma, "Expected ','");
            parse_expr(); expect(TokKind::Comma, "Expected ','");
            parse_expr();
            expect(TokKind::RParen, "Expected ')'");
            emit_op(OpCode::PATH_QUAD_TO);
            match(TokKind::Comma);
        } else if (in_path_ && id.text == "cubic_to") {
            for (int ci = 0; ci < 6; ++ci) {
                if (ci > 0) expect(TokKind::Comma, "Expected ','");
                parse_expr();
            }
            expect(TokKind::RParen, "Expected ')'");
            emit_op(OpCode::PATH_CUBIC_TO);
            match(TokKind::Comma);
        } else if (in_path_ && id.text == "close") {
            expect(TokKind::RParen, "Expected ')'");
            emit_op(OpCode::PATH_CLOSE);
            match(TokKind::Comma);
        } else {
            int rig_idx = -1;
            for (int i = 0; i < int(prog_.rigs.size()); ++i) {
                if (prog_.rigs[i].name == id.text) { rig_idx = i; break; }
            }
            if (rig_idx < 0) error("Unknown command or rig: " + id.text);
            if (prog_.rigs[rig_idx].is_fn) {
                error("'" + id.text + "' is a value-returning fn and must be used inside an expression");
            }

            uint8_t argc = 0;
            if (!check(TokKind::RParen)) {
                do { parse_expr(); ++argc; } while (match(TokKind::Comma));
            }
            expect(TokKind::RParen, "Expected ')'");

            const uint8_t expected = prog_.rigs[rig_idx].param_count;
            if (argc != expected) {
                error("Rig '" + id.text + "' expects " + std::to_string(expected) +
                      " argument(s), got " + std::to_string(argc));
            }

            emit_op(OpCode::CALL_RIG);
            emit_u16(static_cast<uint16_t>(rig_idx));
            emit_u8(argc);
        }
    }

    bool is_rig(const std::string& name) const {
        return std::any_of(prog_.rigs.begin(), prog_.rigs.end(), [&](const RigDef& r) { return r.name == name; });
    }

    /// The arguments of a call, found before any of them is read, for calls that need them in another order.
    struct CallArg {
        std::string key;        // empty: without a name
        size_t      from = 0, to = 0;
        bool        used = false;
        std::shared_ptr<std::vector<Token>> words;      // what from and to count in, if it is not what is being read
    };
    struct CallArgs {
        std::vector<CallArg> all;
        size_t               end = 0;   // the closing parenthesis
    };
    /// emitter name(...) outside of shots and rigs, for `like:`.
    std::unordered_map<std::string, std::vector<CallArg>> patterns_;

    /// Reads an argument where it was written, which can be another file.
    struct ReadingArg {
        Compiler&      c;
        const CallArg& a;
        ReadingArg(Compiler& comp, const CallArg& arg) : c(comp), a(arg) {
            if (a.words) std::swap(c.toks_, *a.words);
            c.idx_ = a.from;
        }
        ~ReadingArg() { if (a.words) { std::swap(c.toks_, *a.words); c.idx_ = 0; } }
        ReadingArg(const ReadingArg&) = delete;
        ReadingArg& operator=(const ReadingArg&) = delete;
    };

    CallArgs look_at_args() {
        CallArgs out;
        int    depth = 0;
        size_t from  = idx_;
        const auto close = [&](size_t to) {
            if (to == from) { idx_ = to; error("Expected a value here"); }
            CallArg a{"", from, to, false, nullptr};
            if (from + 1 < to && toks_[from].kind == TokKind::Ident && toks_[from + 1].kind == TokKind::Colon) {
                a.key = toks_[from].text;
                a.from += 2;
            }
            out.all.push_back(std::move(a));
            from = to + 1;
        };
        for (size_t i = idx_;; ++i) {
            const TokKind k = toks_[i].kind;
            if (k == TokKind::End) { idx_ = i; error("Expected ')'"); }
            if (depth == 0 && (k == TokKind::RParen || k == TokKind::Comma)) {
                if (k == TokKind::Comma || i > from || !out.all.empty()) close(i);
                if (k == TokKind::RParen) { out.end = i; break; }
                continue;
            }
            if (k == TokKind::LParen || k == TokKind::LBracket || k == TokKind::LBrace) ++depth;
            else if (k == TokKind::RParen || k == TokKind::RBracket || k == TokKind::RBrace) --depth;
        }
        return out;
    }

    CallArg* find_arg(CallArgs& args, std::initializer_list<const char*> names) {
        CallArg* found = nullptr;
        for (CallArg& a : args.all) {
            if (a.key.empty() || std::none_of(names.begin(), names.end(), [&](const char* n) { return a.key == n; })) continue;
            if (found) { idx_ = a.from; error("'" + a.key + "' is given twice"); }
            found = &a;
        }
        if (found) found->used = true;
        return found;
    }

    void push_arg(const CallArg& a) {
        const ReadingArg reading(*this, a);
        if (a.from == a.to) error("Expected a value for '" + a.key + "'");
        parse_expr();
        if (idx_ != a.to) error("Expected ',' or ')'");
    }
    void push_arg_or(CallArgs& args, std::initializer_list<const char*> names, float otherwise) {
        if (const CallArg* a = find_arg(args, names)) push_arg(*a);
        else emit_f32(otherwise);
    }
    /// The n-th argument without a name, which has to be there.
    void push_plain_arg(CallArgs& args, size_t n, const char* what) {
        for (CallArg& a : args.all) {
            if (!a.key.empty() || n-- != 0) continue;
            a.used = true;
            push_arg(a);
            return;
        }
        idx_ = args.end;
        error(std::string("Expected ") + what);
    }
    /// One value for both, or (lowest, highest).
    void push_range_or(CallArgs& args, std::initializer_list<const char*> names, float otherwise) {
        const CallArg* a = find_arg(args, names);
        if (!a) { emit_f32(otherwise); emit_f32(otherwise); return; }
        size_t comma = 0;
        if (const ReadingArg reading(*this, *a); a->from == a->to) error("Expected a value for '" + a->key + "'");
        else if (toks_[a->from].kind == TokKind::LParen && toks_[a->to - 1].kind == TokKind::RParen) {
            int depth = 0;
            for (size_t i = a->from; i + 1 < a->to; ++i) {
                const TokKind k = toks_[i].kind;
                if (k == TokKind::LParen || k == TokKind::LBracket) ++depth;
                else if (k == TokKind::RParen || k == TokKind::RBracket) { if (--depth == 0) { comma = 0; break; } }
                else if (k == TokKind::Comma && depth == 1 && comma == 0) comma = i;
            }
        }
        if (comma == 0) { push_arg(*a); push_arg(*a); return; }
        push_arg({a->key, a->from + 1, comma, true, a->words});
        push_arg({a->key, comma + 1, a->to - 1, true, a->words});
    }
    void no_arg_left(const CallArgs& args, const std::string& call) {
        for (const CallArg& a : args.all) {
            if (a.used) continue;
            idx_ = a.from;
            error(a.key.empty() ? "Too many values without a name in " + call + "()" : "Unknown option of " + call + "(): " + a.key);
        }
        idx_ = args.end + 1;
    }

    /// Adds what `like: name` says, where the call itself says nothing.
    void add_pattern(CallArgs& args) {
        CallArg* like = find_arg(args, {"like"});
        if (!like) return;
        idx_ = like->from;
        const std::string name = expect(TokKind::Ident, "Expected the name of an emitter after like:").text;
        const auto it = patterns_.find(name);
        if (it == patterns_.end()) { --idx_; error("There is no emitter '" + name + "' above, outside of the shots"); }
        const auto said = [&](const char* key) { return std::any_of(args.all.begin(), args.all.end(), [&](const CallArg& a) { return a.key == key; }); };
        const bool looks = said("shape") || said("image");
        std::vector<CallArg> more;
        for (const CallArg& a : it->second) {
            if (said(a.key.c_str()) || (looks && (a.key == "shape" || a.key == "image"))) continue;
            more.push_back(a);
        }
        args.all.insert(args.all.end(), more.begin(), more.end());
    }

    void parse_emitter_pattern() {
        advance();
        const Token name = expect(TokKind::Ident, "Expected a name: emitter sparks(rate: 40, ...)");
        expect(TokKind::LParen, "Expected '(' after the name of the emitter");
        const size_t from = idx_;
        CallArgs args = look_at_args();
        add_pattern(args);
        const auto words = std::make_shared<std::vector<Token>>(toks_.begin() + std::ptrdiff_t(from), toks_.begin() + std::ptrdiff_t(args.end));
        words->push_back(Token{TokKind::End, "", 0.0, 0, toks_[args.end].line});
        std::vector<CallArg> kept;
        for (CallArg a : args.all) {
            if (a.key == "like") continue;
            if (a.key.empty()) { idx_ = a.from; error("The place of an emitter is given where it is used: emitter(x, y, like: " + name.text + ")"); }
            a.used = false;
            if (!a.words) { a.words = words; a.from -= from; a.to -= from; }
            kept.push_back(std::move(a));
        }
        patterns_[name.text] = std::move(kept);

        // Reads it once, to say here and not later what is wrong with it.
        const size_t code = prog_.code.size(), end = args.end;
        auto         outer = std::move(toks_);
        toks_ = Lexer("0, 0, like: " + name.text + ")").tokenize();
        for (Token& t : toks_) t.line = name.line;
        idx_  = 0;
        locals_.clear();
        next_local_ = max_local_ = 0;
        try { parse_emitter(); } catch (...) { toks_ = std::move(outer); idx_ = end; throw; }
        toks_ = std::move(outer);
        idx_  = end + 1;
        prog_.code.resize(code);
    }

    /// emitter(x, y, rate: 40, life: (0.5, 1), ...). When and how many are read for the moment that is shown. Everything else is
    /// read for the moment when a particle is born, so what flies away from something that moves stays where it was left.
    void parse_emitter() {
        TempScope temp_scope(*this);
        CallArgs args = look_at_args();
        add_pattern(args);

        const CallArg* opacity = find_arg(args, {"opacity"});
        const CallArg* rotate  = find_arg(args, {"rotate"});
        const CallArg* scale   = find_arg(args, {"scale"});
        if (rotate || scale) {      // around the place where it is now
            const uint8_t x = alloc_temp_local(), y = alloc_temp_local();
            push_plain_arg(args, 0, "x"); emit_op(OpCode::STORE_LOCAL); emit_u8(x);
            push_plain_arg(args, 1, "y"); emit_op(OpCode::STORE_LOCAL); emit_u8(y);
            emit_op(OpCode::PUSH_XFORM);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(x); emit_op(OpCode::LOAD_LOCAL); emit_u8(y); emit_op(OpCode::TRANSLATE);
            if (rotate) { push_arg(*rotate); emit_op(OpCode::ROTATE); }
            if (scale)  { push_arg(*scale); push_arg(*scale); emit_op(OpCode::SCALE); }
            emit_op(OpCode::LOAD_LOCAL); emit_u8(x); emit_op(OpCode::NEG);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(y); emit_op(OpCode::NEG); emit_op(OpCode::TRANSLATE);
        }

        push_arg_or(args, {"rate"}, 0.0f);
        push_arg_or(args, {"burst"}, 0.0f);
        push_arg_or(args, {"at"}, 0.0f);
        push_arg_or(args, {"every"}, 0.0f);
        push_arg_or(args, {"until"}, -1.0f);
        push_range_or(args, {"life"}, 1.0f);
        push_arg_or(args, {"seed"}, float(++emitters_));    // two that look alike should not move alike
        emit_op(OpCode::EMITTER_BEGIN);

        EmitterShape shape = EmitterShape::Circle;
        const CallArg* image = find_arg(args, {"image"});
        if (const CallArg* a = find_arg(args, {"shape"})) {
            const ReadingArg reading(*this, *a);
            static constexpr const char* kShapes[] = {"circle", "square", "confetti", "spark", "glow"};
            const std::string name = expect(TokKind::Ident, "Expected circle, square, confetti, spark or glow").text;
            const auto it = std::find_if(std::begin(kShapes), std::end(kShapes), [&](const char* s) { return name == s; });
            if (it == std::end(kShapes)) error("Unknown shape of particles: " + name + ". There are circle, square, confetti, spark and glow");
            if (image) error("Particles have a shape or an image, not both");
            if (idx_ != a->to) error("Expected ',' or ')'");
            shape = static_cast<EmitterShape>(it - std::begin(kShapes));
        }
        if (image) shape = EmitterShape::Image;
        uint8_t flags = 0;

        const size_t loop = prog_.code.size();
        const size_t done = emit_jump(OpCode::EMITTER_NEXT);
        each_particle_ = true;
        push_plain_arg(args, 0, "x");
        push_plain_arg(args, 1, "y");
        push_arg_or(args, {"w"}, 0.0f);
        push_arg_or(args, {"h"}, 0.0f);
        push_arg_or(args, {"angle"}, -90.0f);
        push_arg_or(args, {"spread"}, 30.0f);
        push_range_or(args, {"speed"}, 100.0f);
        push_arg_or(args, {"gravity"}, 0.0f);
        push_arg_or(args, {"wind"}, 0.0f);
        push_arg_or(args, {"drag"}, 0.0f);
        if (const CallArg* a = find_arg(args, {"floor"})) { push_arg(*a); flags |= EMITTER_HAS_FLOOR; } else emit_f32(0.0f);
        push_arg_or(args, {"bounce"}, 0.3f);
        push_range_or(args, {"size"}, shape == EmitterShape::Image ? 32.0f : 8.0f);
        if (const CallArg* a = find_arg(args, {"size_end"})) { push_arg(*a); flags |= EMITTER_HAS_SIZE_END; } else emit_f32(0.0f);
        push_arg_or(args, {"sway"}, 0.0f);
        push_range_or(args, {"spin"}, 0.0f);
        if (const CallArg* a = find_arg(args, {"color"})) push_arg(*a); else emit_u32(0xFFFFFFFFu);
        if (const CallArg* a = find_arg(args, {"color_end"})) { push_arg(*a); flags |= EMITTER_HAS_COLOR_END; } else emit_u32(0u);
        if (image) {
            std::string name;
            if (const ReadingArg reading(*this, *image); check(TokKind::Ident) && image->from + 1 == image->to) name = peek().text;
            if (const auto it = assets_.find(name); it != assets_.end()) emit_f32(float(it->second));
            else push_arg(*image);
        } else emit_f32(0.0f);
        emit_op(OpCode::EMITTER_DRAW);
        emit_u8(static_cast<uint8_t>(shape));
        emit_u8(flags);
        each_particle_ = false;
        emit_back_loop(loop);
        patch_jump(done);

        if (opacity) {
            emit_f32(0.0f);
            emit_f32(1.0f);
            push_arg(*opacity);
            emit_op(OpCode::PLACE_ELEMENT);
        }
        if (rotate || scale) emit_op(OpCode::POP_XFORM);
        no_arg_left(args, "emitter");
    }

    void fixed_in_physics(const char* what) {
        if (in_physics_) error(std::string("Inside physics { } everything says how things start, so ") + what + " can't be used there. Use kick() for what happens later");
    }

    /// physics(gravity: 980, floor: 1000) { let a = ball(300, 200, r: 40) ... }. What is in it runs again for each picture like
    /// everything else, and describes the same things each time. The virtual machine keeps what has come of them.
    void parse_physics() {
        if (in_fn_) error("physics { } can't stand in a 'fn'");
        if (in_physics_) error("physics { } can't stand in another one");
        uint8_t  flags = 0;
        CallArgs args;
        const bool has_args = match(TokKind::LParen);
        if (has_args) args = look_at_args();
        in_physics_ = true;
        push_arg_or(args, {"gravity_x"}, 0.0f);
        push_arg_or(args, {"gravity"}, 980.0f);
        const auto side = [&](const char* name, uint8_t flag) {
            if (const CallArg* a = find_arg(args, {name})) { push_arg(*a); flags |= flag; }
            else emit_f32(0.0f);
        };
        side("floor", PHYSICS_FLOOR);
        side("ceiling", PHYSICS_CEILING);
        side("left", PHYSICS_LEFT);
        side("right", PHYSICS_RIGHT);
        push_arg_or(args, {"bounce"}, 0.3f);
        push_arg_or(args, {"friction"}, 0.5f);
        if (has_args) no_arg_left(args, "physics");
        emit_op(OpCode::PHYSICS_BEGIN);
        emit_u8(flags);

        auto loops = std::move(loop_stack_);    // nothing in here can leave a loop around it
        loop_stack_.clear();
        // No scope of its own: what is named in here is needed below.
        expect(TokKind::LBrace, "Expected '{' after physics");
        while (!check(TokKind::RBrace) && !check(TokKind::End)) parse_statement();
        expect(TokKind::RBrace, "Expected '}' closing physics");
        loop_stack_ = std::move(loops);
        in_physics_ = false;
        emit_op(OpCode::PHYSICS_END);
    }

    /// After the opening parenthesis of what can stand in physics { }. ball() and box() leave a number.
    bool parse_physics_call(const std::string& name) {
        const bool ball = name == "ball", is_body = ball || name == "box";
        if (!is_body && name != "spring" && name != "kick") return false;
        CallArgs args = look_at_args();
        if (is_body) {
            push_plain_arg(args, 0, "x");
            push_plain_arg(args, 1, "y");
            if (ball) {
                const CallArg* r = find_arg(args, {"r"});
                if (r) push_arg(*r); else push_plain_arg(args, 2, "r, its radius");
                emit_f32(0.0f);
            } else {
                const CallArg* w = find_arg(args, {"w"});
                const CallArg* h = find_arg(args, {"h"});
                if (w) push_arg(*w); else push_plain_arg(args, 2, "w, its width");
                if (h) push_arg(*h); else push_plain_arg(args, 3, "h, its height");
            }
            push_arg_or(args, {"angle"}, 0.0f);
            push_arg_or(args, {"vx"}, 0.0f);
            push_arg_or(args, {"vy"}, 0.0f);
            push_arg_or(args, {"spin"}, 0.0f);
            push_arg_or(args, {"mass"}, 0.0f);
            push_arg_or(args, {"bounce"}, -1.0f);       // below 0: as the block says
            push_arg_or(args, {"friction"}, -1.0f);
            push_arg_or(args, {"drag"}, 0.0f);
            push_arg_or(args, {"fixed"}, 0.0f);
            emit_op(OpCode::PHYSICS_BODY);
            emit_u8(ball ? 0u : 1u);
        } else if (name == "spring") {
            push_plain_arg(args, 0, "a body");
            const CallArg* x = find_arg(args, {"x"});
            const CallArg* y = find_arg(args, {"y"});
            const bool point = x || y;
            if (point) {
                if (!x || !y) { idx_ = args.end; error("A spring to a point needs x: and y:"); }
                push_arg(*x);
                push_arg(*y);
            } else {
                push_plain_arg(args, 1, "a second body, or x: and y: of a point");
                emit_f32(0.0f);
            }
            push_arg_or(args, {"length"}, -1.0f);
            push_arg_or(args, {"freq"}, 2.0f);
            push_arg_or(args, {"damping"}, 0.3f);
            emit_op(OpCode::PHYSICS_SPRING);
            emit_u8(point ? 1u : 0u);
        } else {
            push_plain_arg(args, 0, "a body");
            push_arg_or(args, {"at"}, 0.0f);
            push_arg_or(args, {"every"}, 0.0f);
            push_arg_or(args, {"vx"}, 0.0f);
            push_arg_or(args, {"vy"}, 0.0f);
            push_arg_or(args, {"spin"}, 0.0f);
            emit_op(OpCode::PHYSICS_KICK);
        }
        no_arg_left(args, name);
        return true;
    }

    void parse_polygon() {
        TempScope temp_scope(*this);
        emit_op(OpCode::BEGIN_PATH);
        int pt_idx = 0;
        while (check(TokKind::LParen)) {
            advance();
            parse_expr();
            expect(TokKind::Comma, "Expected ',' in polygon vertex");
            parse_expr();
            expect(TokKind::RParen, "Expected ')' after polygon vertex");
            emit_op(pt_idx == 0 ? OpCode::PATH_MOVE_TO : OpCode::PATH_LINE_TO);
            ++pt_idx;
            if (!match(TokKind::Comma)) break;
        }
        if (pt_idx < 3) error("polygon() requires at least 3 (x, y) vertices");
        emit_op(OpCode::PATH_CLOSE);

        uint16_t flags      = PRIM_NONE;
        uint8_t fill_slot   = alloc_temp_local();
        uint8_t stroke_slot = alloc_temp_local();
        uint8_t sw_slot     = alloc_temp_local();
        uint8_t fth_slot    = alloc_temp_local();
        uint8_t t0_slot     = alloc_temp_local();
        uint8_t t1_slot     = alloc_temp_local();
        uint8_t dash_slot   = alloc_temp_local();
        uint8_t gap_slot    = alloc_temp_local();
        uint8_t doff_slot   = alloc_temp_local();
        uint8_t sh_slot     = alloc_temp_local();

        emit_u32(0);    emit_op(OpCode::STORE_LOCAL); emit_u8(fill_slot);
        emit_u32(0);    emit_op(OpCode::STORE_LOCAL); emit_u8(stroke_slot);
        emit_f32(2.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sw_slot);
        emit_f32(1.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(fth_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(t0_slot);
        emit_f32(1.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(t1_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(dash_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(gap_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(doff_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sh_slot);

        while (!check(TokKind::RParen) && !check(TokKind::End)) {
            const Token& key = expect(TokKind::Ident, "Expected style key");
            expect(TokKind::Colon, "Expected ':'");
            if (key.text == "fill") {
                flags |= PRIM_HAS_FILL;
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(fill_slot);
            } else if (key.text == "stroke") {
                flags |= PRIM_HAS_STROKE;
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(stroke_slot);
            } else if (key.text == "width" || key.text == "stroke_width") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(sw_slot);
            } else if (key.text == "feather") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(fth_slot);
            } else if (key.text == "shadow") {
                parse_shadow_value(flags, sh_slot);
            } else if (key.text == "fill_rule") {
                const Token& fr = expect(TokKind::Ident, "Expected nonzero or evenodd");
                if (fr.text == "evenodd") flags |= PRIM_FILL_EVENODD;
                else if (fr.text != "nonzero") error("Unknown fill_rule: " + fr.text);
            } else if (!try_parse_stroke_fx_key(key.text, flags, t0_slot, t1_slot, dash_slot, gap_slot, doff_slot)) {
                error("Unknown polygon style key: " + key.text);
            }
            match(TokKind::Comma);
        }
        expect(TokKind::RParen, "Expected ')' closing polygon()");

        emit_op(OpCode::LOAD_LOCAL); emit_u8(fill_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(stroke_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(sw_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(fth_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(t0_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(t1_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(dash_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(gap_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(doff_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(sh_slot);
        emit_op(OpCode::END_PATH);
        emit_u16(flags);
    }

    void parse_bezier() {
        TempScope temp_scope(*this);
        emit_op(OpCode::BEGIN_PATH);

        expect(TokKind::LParen, "Expected '(x0, y0)' in bezier()");
        parse_expr(); expect(TokKind::Comma, "Expected ','"); parse_expr();
        expect(TokKind::RParen, "Expected ')'");
        emit_op(OpCode::PATH_MOVE_TO);

        expect(TokKind::Comma, "Expected ',' before control point");
        expect(TokKind::LParen, "Expected '(cx, cy)' in bezier()");
        parse_expr(); expect(TokKind::Comma, "Expected ','"); parse_expr();
        expect(TokKind::RParen, "Expected ')'");

        expect(TokKind::Comma, "Expected ',' before end point");
        expect(TokKind::LParen, "Expected '(x1, y1)' in bezier()");
        parse_expr(); expect(TokKind::Comma, "Expected ','"); parse_expr();
        expect(TokKind::RParen, "Expected ')'");
        emit_op(OpCode::PATH_QUAD_TO);

        uint16_t flags      = PRIM_HAS_STROKE;
        uint8_t fill_slot   = alloc_temp_local();
        uint8_t stroke_slot = alloc_temp_local();
        uint8_t sw_slot     = alloc_temp_local();
        uint8_t fth_slot    = alloc_temp_local();
        uint8_t t0_slot     = alloc_temp_local();
        uint8_t t1_slot     = alloc_temp_local();
        uint8_t dash_slot   = alloc_temp_local();
        uint8_t gap_slot    = alloc_temp_local();
        uint8_t doff_slot   = alloc_temp_local();
        uint8_t sh_slot     = alloc_temp_local();

        emit_u32(0); emit_op(OpCode::STORE_LOCAL); emit_u8(fill_slot);
        emit_u32(pack_rgba(255, 255, 255, 255)); emit_op(OpCode::STORE_LOCAL); emit_u8(stroke_slot);
        emit_f32(3.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sw_slot);
        emit_f32(1.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(fth_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(t0_slot);
        emit_f32(1.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(t1_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(dash_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(gap_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(doff_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sh_slot);

        while (match(TokKind::Comma)) {
            const Token& key = expect(TokKind::Ident, "Expected bezier option");
            expect(TokKind::Colon, "Expected ':'");
            if (key.text == "width") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(sw_slot);
            } else if (key.text == "color" || key.text == "stroke") {
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(stroke_slot);
            } else if (key.text == "fill") {
                flags |= PRIM_HAS_FILL;
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(fill_slot);
            } else if (key.text == "feather") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(fth_slot);
            } else if (key.text == "shadow") {
                parse_shadow_value(flags, sh_slot);
            } else if (!try_parse_stroke_fx_key(key.text, flags, t0_slot, t1_slot, dash_slot, gap_slot, doff_slot)) {
                error("Unknown bezier option: " + key.text);
            }
        }
        expect(TokKind::RParen, "Expected ')' closing bezier()");

        emit_op(OpCode::LOAD_LOCAL); emit_u8(fill_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(stroke_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(sw_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(fth_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(t0_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(t1_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(dash_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(gap_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(doff_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(sh_slot);
        emit_op(OpCode::END_PATH);
        emit_u16(flags);
    }

    void parse_blit() {
        TempScope temp_scope(*this);
        if (check(TokKind::Ident)) {
            const Token& id = advance();
            auto it = assets_.find(id.text);
            if (it == assets_.end()) error("Undefined image asset: " + id.text);
            emit_f32(float(it->second));
        } else {
            parse_expr();
        }
        expect(TokKind::Comma, "Expected ',' after asset");
        parse_expr(); expect(TokKind::Comma, "Expected ','");
        parse_expr(); expect(TokKind::Comma, "Expected ','");
        parse_expr(); expect(TokKind::Comma, "Expected ','");
        parse_expr();

        uint8_t  u0_s   = alloc_temp_local(), v0_s = alloc_temp_local();
        uint8_t  u1_s   = alloc_temp_local(), v1_s = alloc_temp_local();
        uint8_t  tint_s = alloc_temp_local();
        uint8_t  r_s    = alloc_temp_local();
        uint8_t  sh_s   = alloc_temp_local();
        uint16_t flags  = PRIM_HAS_FILL;

        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(u0_s);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(v0_s);
        emit_f32(1.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(u1_s);
        emit_f32(1.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(v1_s);
        emit_u32(pack_rgba(255, 255, 255, 255));
        emit_op(OpCode::STORE_LOCAL); emit_u8(tint_s);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(r_s);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sh_s);

        while (match(TokKind::Comma)) {
            const Token& key = expect(TokKind::Ident, "Expected blit option (tint, uv, r, shadow, screen)");
            expect(TokKind::Colon, "Expected ':'");
            if (key.text == "tint") {
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(tint_s);
            } else if (key.text == "r") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(r_s);
            } else if (key.text == "shadow") {
                parse_shadow_value(flags, sh_s);
            } else if (key.text == "uv") {
                expect(TokKind::LParen, "Expected '(u0, v0, u1, v1)'");
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(u0_s);
                expect(TokKind::Comma, "Expected ','");
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(v0_s);
                expect(TokKind::Comma, "Expected ','");
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(u1_s);
                expect(TokKind::Comma, "Expected ','");
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(v1_s);
                expect(TokKind::RParen, "Expected ')'");
            } else if (key.text == "screen") {
                const Token& b = expect(TokKind::Ident, "Expected true or false");
                if (b.text == "true") flags |= PRIM_SCREEN_SPACE;
            } else {
                error("Unknown blit option: " + key.text);
            }
        }
        expect(TokKind::RParen, "Expected ')' closing blit()");

        emit_op(OpCode::LOAD_LOCAL); emit_u8(u0_s);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(v0_s);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(u1_s);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(v1_s);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(tint_s);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(r_s);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(sh_s);
        emit_op(OpCode::DRAW_BLIT);
        emit_u16(flags);
    }

    void compile_sub_expr(std::string_view expr_sv, int line_num) {
        Lexer sub_lexer(expr_sv);
        std::vector<Token> sub_toks = sub_lexer.tokenize();
        for (Token& t : sub_toks) {
            t.line = line_num;
        }
        auto saved_toks = std::move(toks_);
        size_t saved_idx = idx_;
        toks_ = std::move(sub_toks);
        idx_ = 0;
        try {
            parse_expr();
            expect(TokKind::End, "Unexpected trailing tokens in interpolated expression");
        } catch (...) {
            toks_ = std::move(saved_toks);
            idx_ = saved_idx;
            throw;
        }
        toks_ = std::move(saved_toks);
        idx_ = saved_idx;
    }

    void parse_format_spec(std::string_view fmt_sv, TextSegment& out_seg) {
        out_seg.fmt_kind  = 0;
        out_seg.precision = 0;
        out_seg.width     = 0;
        out_seg.zero_pad  = false;

        fmt_sv = trim_view(fmt_sv);
        if (fmt_sv.empty()) return;

        size_t p = 0;
        if (p < fmt_sv.size() && fmt_sv[p] == '0') {
            out_seg.zero_pad = true;
            ++p;
        }
        uint32_t width_val = 0;
        bool has_width = false;
        while (p < fmt_sv.size() && std::isdigit(static_cast<unsigned char>(fmt_sv[p]))) {
            has_width = true;
            width_val = width_val * 10u + uint32_t(fmt_sv[p] - '0');
            ++p;
        }
        out_seg.width = static_cast<uint8_t>(std::min<uint32_t>(width_val, 24u));

        bool has_dot = false;
        if (p < fmt_sv.size() && fmt_sv[p] == '.') {
            has_dot = true;
            ++p;
            uint32_t prec_val = 0;
            bool has_prec_digits = false;
            while (p < fmt_sv.size() && std::isdigit(static_cast<unsigned char>(fmt_sv[p]))) {
                has_prec_digits = true;
                prec_val = prec_val * 10u + uint32_t(fmt_sv[p] - '0');
                ++p;
            }
            if (!has_prec_digits) {
                error("Expected precision digits after '.' in format specifier");
            }
            out_seg.precision = static_cast<uint8_t>(std::min<uint32_t>(prec_val, 9u));
        }

        char type_ch = '\0';
        if (p < fmt_sv.size()) {
            type_ch = fmt_sv[p++];
        }
        if (p != fmt_sv.size()) {
            error("Invalid format specifier: " + std::string(fmt_sv));
        }

        if (type_ch == 'd' || type_ch == 'i') {
            out_seg.fmt_kind = 2;
        } else if (type_ch == 'f') {
            out_seg.fmt_kind = 1;
            if (!has_dot) out_seg.precision = 6;
        } else if (type_ch == 'g') {
            out_seg.fmt_kind = 0;
        } else if (type_ch == '\0') {
            if (has_dot) {
                out_seg.fmt_kind = 1;
            } else if (out_seg.zero_pad || has_width) {
                out_seg.fmt_kind = 2;
            } else {
                out_seg.fmt_kind = 0;
            }
        } else {
            error("Unknown format specifier type '" + std::string(1, type_ch) + "'");
        }
    }

    uint16_t compile_interpolated_template(std::string_view raw, int line_num) {
        TextTemplate tmpl{};
        std::string lit;
        size_t i = 0;
        while (i < raw.size()) {
            char c = raw[i];
            if (c == '{') {
                if (i + 1 < raw.size() && raw[i + 1] == '{') {
                    lit.push_back('{');
                    i += 2;
                    continue;
                }

                size_t j = i + 1;
                int paren_depth = 0;
                while (j < raw.size()) {
                    char cj = raw[j];
                    if (cj == '(') ++paren_depth;
                    else if (cj == ')' && paren_depth > 0) --paren_depth;
                    else if (cj == '}' && paren_depth == 0) break;
                    ++j;
                }
                if (j >= raw.size()) {
                    error("Unclosed '{' in interpolated text() string");
                }

                std::string_view inner = raw.substr(i + 1, j - (i + 1));
                size_t colon_pos = std::string_view::npos;
                int pdepth = 0;
                for (size_t k = 0; k < inner.size(); ++k) {
                    if (inner[k] == '(') ++pdepth;
                    else if (inner[k] == ')' && pdepth > 0) --pdepth;
                    else if (inner[k] == ':' && pdepth == 0) {
                        colon_pos = k;
                        break;
                    }
                }

                std::string_view expr_sv = (colon_pos == std::string_view::npos)
                                               ? trim_view(inner)
                                               : trim_view(inner.substr(0, colon_pos));
                std::string_view fmt_sv = (colon_pos == std::string_view::npos)
                                              ? std::string_view{}
                                              : inner.substr(colon_pos + 1);

                if (expr_sv.empty()) {
                    error("Empty '{}' interpolation placeholder in text()");
                }

                // Inline string template variables directly when no numeric format specifier is present
                if (trim_view(fmt_sv).empty()) {
                    std::string expr_key(expr_sv);
                    auto sv_it = string_vars_.find(expr_key);
                    if (sv_it != string_vars_.end() &&
                        (num_vars_.find(expr_key) == num_vars_.end() ||
                         string_preferred_vars_.find(expr_key) != string_preferred_vars_.end())) {
                        lit += sv_it->second;
                        i = j + 1;
                        continue;
                    }
                }

                if (!lit.empty()) {
                    TextSegment seg{};
                    seg.is_expr = false;
                    seg.str_idx = add_str(lit);
                    tmpl.segments.push_back(seg);
                    lit.clear();
                }

                if (tmpl.expr_count >= 32) {
                    error("text() supports up to 32 interpolated expressions");
                }

                compile_sub_expr(expr_sv, line_num);

                TextSegment seg{};
                seg.is_expr = true;
                parse_format_spec(fmt_sv, seg);
                tmpl.segments.push_back(seg);
                ++tmpl.expr_count;
                i = j + 1;
            } else if (c == '}') {
                if (i + 1 < raw.size() && raw[i + 1] == '}') {
                    lit.push_back('}');
                    i += 2;
                    continue;
                }
                error("Unmatched '}' in text() string (use '}}' for a literal brace)");
            } else {
                lit.push_back(c);
                ++i;
            }
        }

        if (!lit.empty()) {
            TextSegment seg{};
            seg.is_expr = false;
            seg.str_idx = add_str(lit);
            tmpl.segments.push_back(seg);
        }

        if (prog_.text_templates.size() >= 65535u) error("Text template pool overflow");
        prog_.text_templates.push_back(std::move(tmpl));
        return static_cast<uint16_t>(prog_.text_templates.size() - 1);
    }

    void parse_string_expr() {
        if (check(TokKind::String)) {
            uint16_t sid = add_str(advance().text);
            emit_u32(sid);
            return;
        }
        if (check(TokKind::Ident)) {
            const Token& id = peek();
            if (id.text == "glyph_at" && idx_ + 1 < toks_.size() && toks_[idx_ + 1].kind == TokKind::LParen) {
                advance(); advance();
                parse_string_expr();
                expect(TokKind::Comma, "Expected ',' in glyph_at(str, idx)");
                parse_expr();
                expect(TokKind::RParen, "Expected ')' closing glyph_at()");
                emit_op(OpCode::GLYPH_AT);
                return;
            }
            if (idx_ + 1 < toks_.size() && toks_[idx_ + 1].kind == TokKind::LBracket) {
                auto sit = str_arrays_.find(id.text);
                if (sit != str_arrays_.end()) {
                    advance(); advance();
                    parse_expr();
                    expect(TokKind::RBracket, "Expected ']'");
                    emit_op(OpCode::LOAD_STR_ARRAY_ELEM);
                    emit_u16(sit->second);
                    return;
                }
                auto lit = locals_.find(id.text);
                if (lit != locals_.end()) {
                    advance(); advance();
                    emit_op(OpCode::LOAD_LOCAL); emit_u8(lit->second);
                    parse_expr();
                    expect(TokKind::RBracket, "Expected ']'");
                    emit_op(OpCode::LOAD_STR_ARRAY_ELEM_DYN);
                    return;
                }
            }
            auto sv = string_vars_.find(id.text);
            if (sv != string_vars_.end()) {
                advance();
                emit_u32(add_str(sv->second));
                return;
            }
            auto lit = locals_.find(id.text);
            if (lit != locals_.end()) {
                advance();
                emit_op(OpCode::LOAD_LOCAL); emit_u8(lit->second);
                return;
            }
        }
        error("Expected string literal, string var, string array element, glyph_at(), or string parameter");
    }

    void parse_text() {
        TempScope temp_scope(*this);
        int tok_line = peek().line;

        bool is_dynamic = false;
        std::string raw_str;
        bool is_static_str = check(TokKind::String) ||
            (check(TokKind::Ident) && string_vars_.find(peek().text) != string_vars_.end() &&
             !(idx_ + 1 < toks_.size() && toks_[idx_ + 1].kind == TokKind::LBracket));

        if (is_static_str) {
            raw_str = expect_string_or_var("Expected string literal or var as first argument to text()");
        } else {
            is_dynamic = true;
            parse_string_expr();
        }

        expect(TokKind::Comma, "Expected ',' after text string");
        parse_expr();
        expect(TokKind::Comma, "Expected ',' after x");
        parse_expr();

        uint16_t tmpl_or_str_idx = 0;
        bool     is_formatted     = false;
        if (!is_dynamic) {
            const bool has_braces = (raw_str.find('{') != std::string::npos) ||
                                    (raw_str.find('}') != std::string::npos);
            if (has_braces) {
                tmpl_or_str_idx = compile_interpolated_template(raw_str, tok_line);
                is_formatted = (prog_.text_templates[tmpl_or_str_idx].expr_count > 0);
                if (!is_formatted) {
                    std::string flattened;
                    for (const TextSegment& s : prog_.text_templates[tmpl_or_str_idx].segments) {
                        flattened += prog_.str_pool[s.str_idx];
                    }
                    prog_.text_templates.pop_back();
                    tmpl_or_str_idx = add_str(flattened);
                }
            } else {
                tmpl_or_str_idx = add_str(raw_str);
            }
        }

        uint8_t track_slot = alloc_temp_local();
        uint8_t lh_slot    = alloc_temp_local();
        uint8_t maxw_slot  = alloc_temp_local();
        uint8_t size_slot  = alloc_temp_local();
        uint8_t col_slot   = alloc_temp_local();
        uint8_t align_slot = alloc_temp_local();
        uint8_t font_slot_l = alloc_temp_local();
        uint8_t stcol_slot = alloc_temp_local();
        uint8_t stw_slot   = alloc_temp_local();
        uint8_t shdx_slot  = alloc_temp_local();
        uint8_t shdy_slot  = alloc_temp_local();
        uint8_t shcol_slot = alloc_temp_local();
        uint8_t fend_slot  = alloc_temp_local();
        uint8_t edx_slot   = alloc_temp_local();
        uint8_t edy_slot   = alloc_temp_local();
        uint8_t ecol_slot  = alloc_temp_local();
        uint8_t ostc_slot  = alloc_temp_local();
        uint8_t ostw_slot  = alloc_temp_local();
        bool    has_ext_style = false;
        uint8_t ext_style_flags = 0u;
        uint16_t flags     = PRIM_HAS_FILL;

        emit_f32(0.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(track_slot);
        emit_f32(1.25f); emit_op(OpCode::STORE_LOCAL); emit_u8(lh_slot);
        emit_f32(0.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(maxw_slot);
        emit_f32(24.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(size_slot);
        emit_u32(pack_rgba(255, 255, 255, 255)); emit_op(OpCode::STORE_LOCAL); emit_u8(col_slot);
        emit_f32(0.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(align_slot);
        emit_f32(0.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(font_slot_l);
        emit_u32(0u);    emit_op(OpCode::STORE_LOCAL); emit_u8(stcol_slot);
        emit_f32(0.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(stw_slot);
        emit_f32(0.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(shdx_slot);
        emit_f32(0.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(shdy_slot);
        emit_u32(0u);    emit_op(OpCode::STORE_LOCAL); emit_u8(shcol_slot);
        emit_u32(0u);    emit_op(OpCode::STORE_LOCAL); emit_u8(fend_slot);
        emit_f32(0.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(edx_slot);
        emit_f32(0.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(edy_slot);
        emit_u32(0u);    emit_op(OpCode::STORE_LOCAL); emit_u8(ecol_slot);
        emit_u32(0u);    emit_op(OpCode::STORE_LOCAL); emit_u8(ostc_slot);
        emit_f32(0.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(ostw_slot);

        while (match(TokKind::Comma)) {
            if (!check(TokKind::Ident) && !check(TokKind::KwFont)) {
                error("Expected text style option");
            }
            const Token& key = advance();
            expect(TokKind::Colon, "Expected ':'");
            if (key.text == "size") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(size_slot);
            } else if (key.text == "color" || key.text == "fill") {
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(col_slot);
            } else if (key.text == "tracking") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(track_slot);
            } else if (key.text == "line_height") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(lh_slot);
            } else if (key.text == "max_width") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(maxw_slot);
            } else if (key.text == "font") {
                const Token& fn_tok = expect(TokKind::Ident, "Expected named font identifier");
                auto fit = font_slots_.find(fn_tok.text);
                if (fit == font_slots_.end()) error("Undefined named font: " + fn_tok.text);
                emit_f32(float(fit->second));
                emit_op(OpCode::STORE_LOCAL); emit_u8(font_slot_l);
            } else if (key.text == "stroke") {
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(stcol_slot);
                // Default stroke width 2px if user doesn't specify stroke_width
                emit_f32(2.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(stw_slot);
            } else if (key.text == "stroke_width" || key.text == "width") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(stw_slot);
            } else if (key.text == "shadow") {
                expect(TokKind::LParen, "Expected '(' for shadow:(dx, dy, [blur,] color)");
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(shdx_slot);
                expect(TokKind::Comma, "Expected ','");
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(shdy_slot);
                expect(TokKind::Comma, "Expected ','");
                // Optional 3rd blur arg before color (compatible with shape shadow tuple!)
                bool has_4th = false;
                if (!check(TokKind::Color) && !(check(TokKind::Ident) && (palette_.count(peek().text) || peek().text == "with_alpha" || peek().text == "rgb" || peek().text == "rgba" || peek().text == "hsl" || peek().text == "hsla" || peek().text == "mix_color"))) {
                    parse_expr(); // consume optional blur value
                    emit_op(OpCode::STORE_LOCAL); emit_u8(alloc_temp_local());
                    expect(TokKind::Comma, "Expected ',' before shadow color");
                    has_4th = true;
                }
                (void)has_4th;
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(shcol_slot);
                expect(TokKind::RParen, "Expected ')' closing text shadow");
            } else if (key.text == "align") {
                const Token& a = expect(TokKind::Ident, "Expected left, center, or right");
                float av = 0.0f;
                if (a.text == "center")     av = 0.5f;
                else if (a.text == "right") av = 1.0f;
                emit_f32(av);
                emit_op(OpCode::STORE_LOCAL); emit_u8(align_slot);
            } else if (key.text == "screen") {
                const Token& b = expect(TokKind::Ident, "Expected true or false");
                if (b.text == "true") flags |= PRIM_SCREEN_SPACE;
            } else if (key.text == "vertical") {
                const Token& b = expect(TokKind::Ident, "Expected true or false");
                if (b.text == "true") flags |= PRIM_TEXT_VERTICAL;
            } else if (key.text == "valign") {
                const Token& va = expect(TokKind::Ident, "Expected top, middle, or baseline");
                if (va.text == "middle" || va.text == "center") flags |= PRIM_VALIGN_MIDDLE;
            } else if (key.text == "fill_end" || key.text == "color_end") {
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(fend_slot);
                has_ext_style = true; ext_style_flags |= 1u;
            } else if (key.text == "extrude") {
                expect(TokKind::LParen, "Expected '(' for extrude:(dx, dy, color)");
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(edx_slot);
                expect(TokKind::Comma, "Expected ','");
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(edy_slot);
                expect(TokKind::Comma, "Expected ','");
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(ecol_slot);
                expect(TokKind::RParen, "Expected ')' closing extrude");
                has_ext_style = true;
            } else if (key.text == "outer_stroke") {
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(ostc_slot);
                emit_f32(3.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(ostw_slot);
                has_ext_style = true;
            } else if (key.text == "outer_stroke_width") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(ostw_slot);
                has_ext_style = true;
            } else {
                error("Unknown text option: " + key.text);
            }
        }
        expect(TokKind::RParen, "Expected ')'");

        if (has_ext_style) {
            emit_op(OpCode::LOAD_LOCAL); emit_u8(fend_slot);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(edx_slot);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(edy_slot);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(ecol_slot);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(ostc_slot);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(ostw_slot);
            emit_op(OpCode::SET_TEXT_STYLE);
            emit_u8(ext_style_flags);
        }

        emit_op(OpCode::LOAD_LOCAL); emit_u8(track_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(lh_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(maxw_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(size_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(col_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(align_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(font_slot_l);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(stcol_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(stw_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(shdx_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(shdy_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(shcol_slot);
        if (is_dynamic) {
            emit_op(OpCode::DRAW_TEXT_DYN);
            emit_u16(flags);
        } else {
            emit_op(is_formatted ? OpCode::DRAW_TEXT_FMT : OpCode::DRAW_TEXT);
            emit_u16(tmpl_or_str_idx);
            emit_u16(flags);
        }
    }

    void parse_shape_style(uint16_t& flags, uint8_t fill_slot, uint8_t stroke_slot,
                           uint8_t sw_slot, uint8_t fth_slot, uint8_t sh_slot) {
        while (match(TokKind::Comma)) {
            const Token& key = expect(TokKind::Ident, "Expected style key (fill, stroke, width, feather, shadow)");
            expect(TokKind::Colon, "Expected ':'");
            if (key.text == "fill") {
                flags |= PRIM_HAS_FILL;
                parse_color_expr();
                emit_op(OpCode::STORE_LOCAL); emit_u8(fill_slot);
            } else if (key.text == "stroke") {
                flags |= PRIM_HAS_STROKE;
                parse_color_expr();
                emit_op(OpCode::STORE_LOCAL); emit_u8(stroke_slot);
            } else if (key.text == "width" || key.text == "stroke_width") {
                parse_expr();
                emit_op(OpCode::STORE_LOCAL); emit_u8(sw_slot);
            } else if (key.text == "feather") {
                parse_expr();
                emit_op(OpCode::STORE_LOCAL); emit_u8(fth_slot);
            } else if (key.text == "shadow") {
                parse_shadow_value(flags, sh_slot);
            } else {
                error("Unknown shape style attribute: " + key.text);
            }
        }
    }

    void parse_mist() {
        TempScope temp_scope(*this);
        parse_expr(); expect(TokKind::Comma, "Expected ','");
        parse_expr(); expect(TokKind::Comma, "Expected ','");
        parse_expr(); expect(TokKind::Comma, "Expected ','");
        parse_expr();

        uint8_t sc_slot  = alloc_temp_local();
        uint8_t off_slot = alloc_temp_local();
        uint8_t tw_slot  = alloc_temp_local();
        uint8_t bw_slot  = alloc_temp_local();
        uint8_t col_slot = alloc_temp_local();
        emit_f32(48.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sc_slot);
        emit_f32(0.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(off_slot);
        emit_f32(0.3f);  emit_op(OpCode::STORE_LOCAL); emit_u8(tw_slot);
        emit_f32(1.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(bw_slot);
        emit_u32(pack_rgba(255, 255, 255, 20)); emit_op(OpCode::STORE_LOCAL); emit_u8(col_slot);

        while (match(TokKind::Comma)) {
            const Token& key = expect(TokKind::Ident, "Expected mist option");
            expect(TokKind::Colon, "Expected ':'");
            if (key.text == "scale")             { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(sc_slot); }
            else if (key.text == "offset")       { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(off_slot); }
            else if (key.text == "top_weight")   { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(tw_slot); }
            else if (key.text == "bottom_weight"){ parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(bw_slot); }
            else if (key.text == "color")        { parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(col_slot); }
            else error("Unknown mist option: " + key.text);
        }
        expect(TokKind::RParen, "Expected ')' closing mist()");

        emit_op(OpCode::LOAD_LOCAL); emit_u8(sc_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(off_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(tw_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(bw_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(col_slot);
        emit_op(OpCode::DRAW_MIST);
        emit_u8(PRIM_HAS_FILL);
    }

    void parse_gradient_rect() {
        TempScope temp_scope(*this);
        parse_expr(); expect(TokKind::Comma, "Expected ','");
        parse_expr(); expect(TokKind::Comma, "Expected ','");
        parse_expr(); expect(TokKind::Comma, "Expected ','");
        parse_expr();

        uint16_t flags    = PRIM_HAS_FILL | PRIM_GRADIENT_V;
        uint8_t top_slot  = alloc_temp_local();
        uint8_t bot_slot  = alloc_temp_local();
        uint8_t fth_slot  = alloc_temp_local();
        uint8_t pow_slot  = alloc_temp_local();
        uint8_t ang_slot  = alloc_temp_local();
        uint8_t r_slot    = alloc_temp_local();
        uint8_t sh_slot   = alloc_temp_local();
        uint8_t goff_slot = alloc_temp_local();
        uint8_t gcnt_slot = alloc_temp_local();
        emit_u32(pack_rgba(0, 0, 0, 255)); emit_op(OpCode::STORE_LOCAL); emit_u8(top_slot);
        emit_u32(pack_rgba(0, 0, 0, 255)); emit_op(OpCode::STORE_LOCAL); emit_u8(bot_slot);
        emit_f32(1.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(fth_slot);
        emit_f32(1.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(pow_slot);
        emit_f32(90.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(ang_slot);
        emit_f32(0.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(r_slot);
        emit_f32(0.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(sh_slot);
        emit_f32(0.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(goff_slot);
        emit_f32(0.0f);  emit_op(OpCode::STORE_LOCAL); emit_u8(gcnt_slot);

        while (match(TokKind::Comma)) {
            const Token& key = expect(TokKind::Ident, "Expected gradient_rect option");
            expect(TokKind::Colon, "Expected ':'");
            if (key.text == "top" || key.text == "start") {
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(top_slot);
            } else if (key.text == "bottom" || key.text == "end") {
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(bot_slot);
            } else if (key.text == "stops") {
                parse_grad_stops(flags, goff_slot, gcnt_slot);
            } else if (key.text == "shadow") {
                parse_shadow_value(flags, sh_slot);
            } else if (key.text == "feather") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(fth_slot);
            } else if (key.text == "power") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(pow_slot);
            } else if (key.text == "angle") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(ang_slot);
            } else if (key.text == "r") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(r_slot);
            } else {
                error("Unknown gradient_rect option: " + key.text);
            }
        }
        expect(TokKind::RParen, "Expected ')' closing gradient_rect()");

        emit_op(OpCode::LOAD_LOCAL); emit_u8(top_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(bot_slot);
        emit_f32(0.0f);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(fth_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(pow_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(ang_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(r_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(sh_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(goff_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(gcnt_slot);
        emit_op(OpCode::DRAW_RECT);
        emit_u16(flags);
    }

    void parse_radial_gradient() {
        TempScope temp_scope(*this);
        parse_expr(); expect(TokKind::Comma, "Expected ','");
        parse_expr(); expect(TokKind::Comma, "Expected ','");
        if (check(TokKind::Ident) && idx_ + 1 < toks_.size() && toks_[idx_ + 1].kind == TokKind::Colon) {
            expect(TokKind::Ident, "Expected 'r'");
            expect(TokKind::Colon, "Expected ':'");
        }
        parse_expr();

        uint16_t flags    = PRIM_HAS_FILL | PRIM_GRADIENT_R;
        uint8_t in_slot   = alloc_temp_local();
        uint8_t out_slot  = alloc_temp_local();
        uint8_t fth_slot  = alloc_temp_local();
        uint8_t pow_slot  = alloc_temp_local();
        uint8_t sh_slot   = alloc_temp_local();
        uint8_t goff_slot = alloc_temp_local();
        uint8_t gcnt_slot = alloc_temp_local();
        emit_u32(pack_rgba(255, 255, 255, 255)); emit_op(OpCode::STORE_LOCAL); emit_u8(in_slot);
        emit_u32(pack_rgba(0, 0, 0, 255));       emit_op(OpCode::STORE_LOCAL); emit_u8(out_slot);
        emit_f32(1.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(fth_slot);
        emit_f32(1.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(pow_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sh_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(goff_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(gcnt_slot);

        while (match(TokKind::Comma)) {
            const Token& key = expect(TokKind::Ident, "Expected radial_gradient option");
            expect(TokKind::Colon, "Expected ':'");
            if (key.text == "inner" || key.text == "start") {
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(in_slot);
            } else if (key.text == "outer" || key.text == "end") {
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(out_slot);
            } else if (key.text == "stops") {
                parse_grad_stops(flags, goff_slot, gcnt_slot);
            } else if (key.text == "shadow") {
                parse_shadow_value(flags, sh_slot);
            } else if (key.text == "feather") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(fth_slot);
            } else if (key.text == "power") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(pow_slot);
            } else {
                error("Unknown radial_gradient option: " + key.text);
            }
        }
        expect(TokKind::RParen, "Expected ')' closing radial_gradient()");

        emit_op(OpCode::LOAD_LOCAL); emit_u8(in_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(out_slot);
        emit_f32(0.0f);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(fth_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(pow_slot);
        emit_f32(0.0f);
        emit_f32(0.0f); emit_f32(1.0f);
        emit_f32(0.0f); emit_f32(0.0f); emit_f32(0.0f);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(sh_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(goff_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(gcnt_slot);
        emit_op(OpCode::DRAW_CIRCLE);
        emit_u16(flags);
    }

    void parse_rect_like(bool rounded) {
        TempScope temp_scope(*this);
        uint8_t x_slot = alloc_temp_local();
        uint8_t y_slot = alloc_temp_local();
        uint8_t w_slot = alloc_temp_local();
        uint8_t h_slot = alloc_temp_local();
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(x_slot);
        expect(TokKind::Comma, "Expected ','");
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(y_slot);
        expect(TokKind::Comma, "Expected ','");
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(w_slot);
        expect(TokKind::Comma, "Expected ','");
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(h_slot);

        uint8_t r_slot = alloc_temp_local();
        if (rounded) {
            expect(TokKind::Comma, "Expected ',' before corner radius");
            if (check(TokKind::Ident) && idx_ + 1 < toks_.size() && toks_[idx_ + 1].kind == TokKind::Colon) {
                expect(TokKind::Ident, "Expected 'r'");
                expect(TokKind::Colon, "Expected ':'");
            }
            parse_expr();
            emit_op(OpCode::STORE_LOCAL); emit_u8(r_slot);
        } else {
            emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(r_slot);
        }

        uint16_t flags      = PRIM_NONE;
        uint8_t fill_slot   = alloc_temp_local();
        uint8_t stroke_slot = alloc_temp_local();
        uint8_t sw_slot     = alloc_temp_local();
        uint8_t fth_slot    = alloc_temp_local();
        uint8_t sh_slot     = alloc_temp_local();
        uint8_t t0_slot     = alloc_temp_local();
        uint8_t t1_slot     = alloc_temp_local();
        uint8_t dash_slot   = alloc_temp_local();
        uint8_t gap_slot    = alloc_temp_local();
        uint8_t doff_slot   = alloc_temp_local();
        emit_u32(0);    emit_op(OpCode::STORE_LOCAL); emit_u8(fill_slot);
        emit_u32(0);    emit_op(OpCode::STORE_LOCAL); emit_u8(stroke_slot);
        emit_f32(2.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sw_slot);
        emit_f32(1.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(fth_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sh_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(t0_slot);
        emit_f32(1.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(t1_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(dash_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(gap_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(doff_slot);

        bool use_path = false;
        while (match(TokKind::Comma)) {
            const Token& key = expect(TokKind::Ident, "Expected style key");
            expect(TokKind::Colon, "Expected ':'");
            if (key.text == "fill") {
                flags |= PRIM_HAS_FILL;
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(fill_slot);
            } else if (key.text == "stroke") {
                flags |= PRIM_HAS_STROKE;
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(stroke_slot);
            } else if (key.text == "width" || key.text == "stroke_width") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(sw_slot);
            } else if (key.text == "feather") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(fth_slot);
            } else if (key.text == "shadow") {
                parse_shadow_value(flags, sh_slot);
            } else if (try_parse_stroke_fx_key(key.text, flags, t0_slot, t1_slot, dash_slot, gap_slot, doff_slot)) {
                use_path = true;
            } else {
                error("Unknown shape style attribute: " + key.text);
            }
        }
        expect(TokKind::RParen, "Expected ')'");

        if (use_path) {
            // Lower dashed/trimmed rect or rounded_rect cleanly to GPU Path primitive
            uint8_t x1_s = alloc_temp_local();
            uint8_t y1_s = alloc_temp_local();
            emit_op(OpCode::LOAD_LOCAL); emit_u8(x_slot);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(w_slot);
            emit_op(OpCode::ADD); emit_op(OpCode::STORE_LOCAL); emit_u8(x1_s);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(y_slot);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(h_slot);
            emit_op(OpCode::ADD); emit_op(OpCode::STORE_LOCAL); emit_u8(y1_s);

            emit_op(OpCode::BEGIN_PATH);
            if (!rounded) {
                emit_op(OpCode::LOAD_LOCAL); emit_u8(x_slot); emit_op(OpCode::LOAD_LOCAL); emit_u8(y_slot); emit_op(OpCode::PATH_MOVE_TO);
                emit_op(OpCode::LOAD_LOCAL); emit_u8(x1_s);   emit_op(OpCode::LOAD_LOCAL); emit_u8(y_slot); emit_op(OpCode::PATH_LINE_TO);
                emit_op(OpCode::LOAD_LOCAL); emit_u8(x1_s);   emit_op(OpCode::LOAD_LOCAL); emit_u8(y1_s);   emit_op(OpCode::PATH_LINE_TO);
                emit_op(OpCode::LOAD_LOCAL); emit_u8(x_slot); emit_op(OpCode::LOAD_LOCAL); emit_u8(y1_s);   emit_op(OpCode::PATH_LINE_TO);
                emit_op(OpCode::PATH_CLOSE);
            } else {
                // Clamp r to min(w, h) * 0.5
                uint8_t rc_s = alloc_temp_local();
                emit_op(OpCode::LOAD_LOCAL); emit_u8(r_slot);
                emit_op(OpCode::LOAD_LOCAL); emit_u8(w_slot); emit_op(OpCode::LOAD_LOCAL); emit_u8(h_slot); emit_op(OpCode::MIN);
                emit_f32(0.5f); emit_op(OpCode::MUL);
                emit_op(OpCode::MIN); emit_f32(0.0f); emit_op(OpCode::MAX);
                emit_op(OpCode::STORE_LOCAL); emit_u8(rc_s);

                auto add_var = [&](uint8_t a, uint8_t b, OpCode op) {
                    emit_op(OpCode::LOAD_LOCAL); emit_u8(a);
                    emit_op(OpCode::LOAD_LOCAL); emit_u8(b);
                    emit_op(op);
                };
                // Top edge -> TR corner -> Right -> BR -> Bottom -> BL -> Left -> TL
                add_var(x_slot, rc_s, OpCode::ADD); emit_op(OpCode::LOAD_LOCAL); emit_u8(y_slot); emit_op(OpCode::PATH_MOVE_TO);
                add_var(x1_s, rc_s, OpCode::SUB);   emit_op(OpCode::LOAD_LOCAL); emit_u8(y_slot); emit_op(OpCode::PATH_LINE_TO);
                emit_op(OpCode::LOAD_LOCAL); emit_u8(x1_s); emit_op(OpCode::LOAD_LOCAL); emit_u8(y_slot);
                emit_op(OpCode::LOAD_LOCAL); emit_u8(x1_s); add_var(y_slot, rc_s, OpCode::ADD); emit_op(OpCode::PATH_QUAD_TO);
                emit_op(OpCode::LOAD_LOCAL); emit_u8(x1_s); add_var(y1_s, rc_s, OpCode::SUB); emit_op(OpCode::PATH_LINE_TO);
                emit_op(OpCode::LOAD_LOCAL); emit_u8(x1_s); emit_op(OpCode::LOAD_LOCAL); emit_u8(y1_s);
                add_var(x1_s, rc_s, OpCode::SUB); emit_op(OpCode::LOAD_LOCAL); emit_u8(y1_s); emit_op(OpCode::PATH_QUAD_TO);
                add_var(x_slot, rc_s, OpCode::ADD); emit_op(OpCode::LOAD_LOCAL); emit_u8(y1_s); emit_op(OpCode::PATH_LINE_TO);
                emit_op(OpCode::LOAD_LOCAL); emit_u8(x_slot); emit_op(OpCode::LOAD_LOCAL); emit_u8(y1_s);
                emit_op(OpCode::LOAD_LOCAL); emit_u8(x_slot); add_var(y1_s, rc_s, OpCode::SUB); emit_op(OpCode::PATH_QUAD_TO);
                emit_op(OpCode::LOAD_LOCAL); emit_u8(x_slot); add_var(y_slot, rc_s, OpCode::ADD); emit_op(OpCode::PATH_LINE_TO);
                emit_op(OpCode::LOAD_LOCAL); emit_u8(x_slot); emit_op(OpCode::LOAD_LOCAL); emit_u8(y_slot);
                add_var(x_slot, rc_s, OpCode::ADD); emit_op(OpCode::LOAD_LOCAL); emit_u8(y_slot); emit_op(OpCode::PATH_QUAD_TO);
                emit_op(OpCode::PATH_CLOSE);
            }
            emit_op(OpCode::LOAD_LOCAL); emit_u8(fill_slot);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(stroke_slot);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(sw_slot);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(fth_slot);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(t0_slot);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(t1_slot);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(dash_slot);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(gap_slot);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(doff_slot);
            emit_op(OpCode::LOAD_LOCAL); emit_u8(sh_slot);
            emit_op(OpCode::END_PATH);
            emit_u16(flags);
            return;
        }

        emit_op(OpCode::LOAD_LOCAL); emit_u8(x_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(y_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(w_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(h_slot);
        if (rounded) { emit_op(OpCode::LOAD_LOCAL); emit_u8(r_slot); }
        emit_op(OpCode::LOAD_LOCAL); emit_u8(fill_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(stroke_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(sw_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(fth_slot);
        if (!rounded) {
            emit_f32(1.0f);
            emit_f32(90.0f);
            emit_f32(0.0f);
        }
        emit_op(OpCode::LOAD_LOCAL); emit_u8(sh_slot);
        if (!rounded) {
            emit_f32(0.0f);
            emit_f32(0.0f);
        }
        emit_op(rounded ? OpCode::DRAW_ROUNDED_RECT : OpCode::DRAW_RECT);
        emit_u16(flags);
    }

    void parse_pattern(uint8_t subtype) {
        TempScope tmp(*this);
        uint8_t x_s = alloc_temp_local(), y_s = alloc_temp_local(), w_s = alloc_temp_local(), h_s = alloc_temp_local();
        uint8_t p0_s = alloc_temp_local(), p1_s = alloc_temp_local(), p2_s = alloc_temp_local(), p3_s = alloc_temp_local();
        uint8_t ca_s = alloc_temp_local(), cb_s = alloc_temp_local(), fth_s = alloc_temp_local();
        auto init_f = [&](uint8_t sl, float v) { emit_f32(v); emit_op(OpCode::STORE_LOCAL); emit_u8(sl); };
        auto init_c = [&](uint8_t sl, uint32_t c) { emit_u32(c); emit_op(OpCode::STORE_LOCAL); emit_u8(sl); };
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(x_s); expect(TokKind::Comma, "Expected ','");
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(y_s); expect(TokKind::Comma, "Expected ','");
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(w_s); expect(TokKind::Comma, "Expected ','");
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(h_s);

        // Defaults per subtype
        if (subtype == 0) { // sunburst: cx, cy, rays, rot_rad, soft
            init_f(p0_s, 960.0f); init_f(p1_s, 540.0f); init_f(p2_s, 16.0f); init_f(p3_s, 0.0f); init_f(fth_s, 0.02f);
            init_c(ca_s, pack_rgba(255,220,80,255)); init_c(cb_s, pack_rgba(255,140,40,255));
        } else if (subtype == 1) { // stripes: period, angle_rad, duty, phase
            init_f(p0_s, 40.0f); init_f(p1_s, 0.785398f); init_f(p2_s, 0.5f); init_f(p3_s, 0.0f); init_f(fth_s, 1.0f);
            init_c(ca_s, pack_rgba(255,255,255,255)); init_c(cb_s, pack_rgba(0,0,0,0));
        } else if (subtype == 2) { // halftone: cell, radius_ratio, angle_rad, 0
            init_f(p0_s, 16.0f); init_f(p1_s, 0.28f); init_f(p2_s, 0.5236f); init_f(p3_s, 0.0f); init_f(fth_s, 1.0f);
            init_c(ca_s, pack_rgba(255,255,255,180)); init_c(cb_s, pack_rgba(0,0,0,0));
        } else if (subtype == 3) { // grid: cell, line_w, major_every, 0
            init_f(p0_s, 60.0f); init_f(p1_s, 1.0f); init_f(p2_s, 4.0f); init_f(p3_s, 0.0f); init_f(fth_s, 1.0f);
            init_c(ca_s, pack_rgba(255,255,255,36)); init_c(cb_s, pack_rgba(255,255,255,80));
        } else if (subtype == 4) { // scanlines: spacing, thickness, phase, 0
            init_f(p0_s, 6.0f); init_f(p1_s, 2.0f); init_f(p2_s, 0.0f); init_f(p3_s, 0.0f); init_f(fth_s, 1.0f);
            init_c(ca_s, pack_rgba(0,0,0,80)); init_c(cb_s, pack_rgba(0,0,0,0));
        } else { // rings: cx, cy, spacing, line_w, feather=phase
            init_f(p0_s, 960.0f); init_f(p1_s, 540.0f); init_f(p2_s, 80.0f); init_f(p3_s, 2.0f); init_f(fth_s, 0.0f);
            init_c(ca_s, pack_rgba(255,255,255,100)); init_c(cb_s, pack_rgba(0,0,0,0));
        }

        while (match(TokKind::Comma)) {
            const Token& key = expect(TokKind::Ident, "Expected pattern key");
            expect(TokKind::Colon, "Expected ':'");
            if (key.text == "color_a" || key.text == "color" || key.text == "fill") {
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(ca_s);
            } else if (key.text == "color_b" || key.text == "bg" || key.text == "major_color") {
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(cb_s);
            } else if (subtype == 0 && key.text == "cx") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p0_s); }
            else if (subtype == 0 && key.text == "cy") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p1_s); }
            else if (subtype == 0 && key.text == "rays") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p2_s); }
            else if (subtype == 0 && (key.text == "rot" || key.text == "angle")) {
                parse_expr(); emit_f32(0.01745329252f); emit_op(OpCode::MUL); emit_op(OpCode::STORE_LOCAL); emit_u8(p3_s);
            } else if (subtype == 0 && key.text == "soft") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(fth_s); }
            else if (subtype == 1 && key.text == "period") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p0_s); }
            else if (subtype == 1 && key.text == "angle") {
                parse_expr(); emit_f32(0.01745329252f); emit_op(OpCode::MUL); emit_op(OpCode::STORE_LOCAL); emit_u8(p1_s);
            } else if (subtype == 1 && key.text == "duty") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p2_s); }
            else if (subtype == 1 && key.text == "phase") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p3_s); }
            else if (subtype == 2 && key.text == "cell") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p0_s); }
            else if (subtype == 2 && key.text == "radius") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p1_s); }
            else if (subtype == 2 && key.text == "angle") {
                parse_expr(); emit_f32(0.01745329252f); emit_op(OpCode::MUL); emit_op(OpCode::STORE_LOCAL); emit_u8(p2_s);
            } else if (subtype == 3 && key.text == "cell") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p0_s); }
            else if (subtype == 3 && (key.text == "line_w" || key.text == "width")) { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p1_s); }
            else if (subtype == 3 && key.text == "major_every") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p2_s); }
            else if (subtype == 4 && key.text == "spacing") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p0_s); }
            else if (subtype == 4 && key.text == "thickness") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p1_s); }
            else if (subtype == 4 && key.text == "phase") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p2_s); }
            else if (subtype == 5 && key.text == "cx") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p0_s); }
            else if (subtype == 5 && key.text == "cy") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p1_s); }
            else if (subtype == 5 && key.text == "spacing") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p2_s); }
            else if (subtype == 5 && (key.text == "line_w" || key.text == "width")) { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(p3_s); }
            else if (subtype == 5 && key.text == "phase") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(fth_s); }
            else error("Unknown pattern key: " + key.text);
        }
        expect(TokKind::RParen, "Expected ')'");
        for (uint8_t sl : {x_s, y_s, w_s, h_s, p0_s, p1_s, p2_s, p3_s, ca_s, cb_s, fth_s}) {
            emit_op(OpCode::LOAD_LOCAL); emit_u8(sl);
        }
        emit_op(OpCode::DRAW_PATTERN);
        emit_u8(subtype);
        emit_u16(PRIM_HAS_FILL);
    }

    void parse_star() {
        TempScope tmp(*this);
        uint8_t cx_s = alloc_temp_local(), cy_s = alloc_temp_local(), ro_s = alloc_temp_local(), ri_s = alloc_temp_local();
        uint8_t pt_s = alloc_temp_local(), rt_s = alloc_temp_local();
        uint8_t fl_s = alloc_temp_local(), st_s = alloc_temp_local(), sw_s = alloc_temp_local(), sh_s = alloc_temp_local();
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(cx_s); expect(TokKind::Comma, "Expected ','");
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(cy_s); expect(TokKind::Comma, "Expected ','");
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(ro_s); expect(TokKind::Comma, "Expected ','");
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(ri_s);
        emit_f32(5.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(pt_s);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(rt_s);
        emit_u32(0); emit_op(OpCode::STORE_LOCAL); emit_u8(fl_s);
        emit_u32(0); emit_op(OpCode::STORE_LOCAL); emit_u8(st_s);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sw_s);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sh_s);
        uint16_t flags = 0;
        while (match(TokKind::Comma)) {
            const Token& key = expect(TokKind::Ident, "Expected star key");
            expect(TokKind::Colon, "Expected ':'");
            if (key.text == "points" || key.text == "n") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(pt_s); }
            else if (key.text == "rot" || key.text == "rotation") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(rt_s); }
            else if (key.text == "fill") { parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(fl_s); flags |= PRIM_HAS_FILL; }
            else if (key.text == "stroke") { parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(st_s); flags |= PRIM_HAS_STROKE; }
            else if (key.text == "stroke_width" || key.text == "width") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(sw_s); }
            else if (key.text == "shadow") { parse_shadow_value(flags, sh_s); }
            else error("Unknown star key: " + key.text);
        }
        expect(TokKind::RParen, "Expected ')'");
        for (uint8_t sl : {cx_s, cy_s, ro_s, ri_s, pt_s, rt_s, fl_s, st_s, sw_s, sh_s}) {
            emit_op(OpCode::LOAD_LOCAL); emit_u8(sl);
        }
        emit_op(OpCode::DRAW_STAR); emit_u16(flags);
    }

    void parse_poly() {
        TempScope tmp(*this);
        uint8_t cx_s = alloc_temp_local(), cy_s = alloc_temp_local(), r_s = alloc_temp_local();
        uint8_t sd_s = alloc_temp_local(), rt_s = alloc_temp_local();
        uint8_t fl_s = alloc_temp_local(), st_s = alloc_temp_local(), sw_s = alloc_temp_local(), sh_s = alloc_temp_local();
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(cx_s); expect(TokKind::Comma, "Expected ','");
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(cy_s); expect(TokKind::Comma, "Expected ','");
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(r_s);
        emit_f32(6.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sd_s);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(rt_s);
        emit_u32(0); emit_op(OpCode::STORE_LOCAL); emit_u8(fl_s);
        emit_u32(0); emit_op(OpCode::STORE_LOCAL); emit_u8(st_s);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sw_s);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sh_s);
        uint16_t flags = 0;
        while (match(TokKind::Comma)) {
            const Token& key = expect(TokKind::Ident, "Expected poly key");
            expect(TokKind::Colon, "Expected ':'");
            if (key.text == "sides" || key.text == "n") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(sd_s); }
            else if (key.text == "rot" || key.text == "rotation") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(rt_s); }
            else if (key.text == "fill") { parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(fl_s); flags |= PRIM_HAS_FILL; }
            else if (key.text == "stroke") { parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(st_s); flags |= PRIM_HAS_STROKE; }
            else if (key.text == "stroke_width" || key.text == "width") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(sw_s); }
            else if (key.text == "shadow") { parse_shadow_value(flags, sh_s); }
            else error("Unknown poly key: " + key.text);
        }
        expect(TokKind::RParen, "Expected ')'");
        for (uint8_t sl : {cx_s, cy_s, r_s, sd_s, rt_s, fl_s, st_s, sw_s, sh_s}) {
            emit_op(OpCode::LOAD_LOCAL); emit_u8(sl);
        }
        emit_op(OpCode::DRAW_POLY); emit_u16(flags);
    }

    void parse_arc() {
        TempScope tmp(*this);
        uint8_t cx_s = alloc_temp_local(), cy_s = alloc_temp_local(), r_s = alloc_temp_local();
        uint8_t a0_s = alloc_temp_local(), a1_s = alloc_temp_local();
        uint8_t st_s = alloc_temp_local(), sw_s = alloc_temp_local();
        uint8_t da_s = alloc_temp_local(), gp_s = alloc_temp_local(), do_s = alloc_temp_local(), sh_s = alloc_temp_local();
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(cx_s); expect(TokKind::Comma, "Expected ','");
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(cy_s); expect(TokKind::Comma, "Expected ','");
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(r_s);  expect(TokKind::Comma, "Expected ','");
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(a0_s); expect(TokKind::Comma, "Expected ','");
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(a1_s);
        emit_u32(pack_rgba(255,255,255,255)); emit_op(OpCode::STORE_LOCAL); emit_u8(st_s);
        emit_f32(4.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sw_s);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(da_s);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(gp_s);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(do_s);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sh_s);
        uint16_t flags = PRIM_HAS_STROKE;
        while (match(TokKind::Comma)) {
            const Token& key = expect(TokKind::Ident, "Expected arc key");
            expect(TokKind::Colon, "Expected ':'");
            if (key.text == "stroke" || key.text == "color") { parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(st_s); }
            else if (key.text == "stroke_width" || key.text == "width") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(sw_s); }
            else if (key.text == "dash") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(da_s); }
            else if (key.text == "gap") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(gp_s); }
            else if (key.text == "dash_offset") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(do_s); }
            else if (key.text == "shadow") { parse_shadow_value(flags, sh_s); }
            else if (key.text == "cap") {
                const Token& cv = expect(TokKind::Ident, "Expected cap style");
                if (cv.text == "butt") flags |= PRIM_CAP_BUTT;
                else if (cv.text == "square") flags |= PRIM_CAP_SQUARE;
            }
            else error("Unknown arc key: " + key.text);
        }
        expect(TokKind::RParen, "Expected ')'");
        for (uint8_t sl : {cx_s, cy_s, r_s, a0_s, a1_s, st_s, sw_s, da_s, gp_s, do_s, sh_s}) {
            emit_op(OpCode::LOAD_LOCAL); emit_u8(sl);
        }
        emit_op(OpCode::DRAW_ARC); emit_u16(flags);
    }

    void parse_particles() {
        TempScope tmp(*this);
        uint8_t cnt_s = alloc_temp_local(), seed_s = alloc_temp_local();
        uint8_t x_s = alloc_temp_local(), y_s = alloc_temp_local(), w_s = alloc_temp_local(), h_s = alloc_temp_local();
        uint8_t vx_s = alloc_temp_local(), vy_s = alloc_temp_local(), sz_s = alloc_temp_local();
        uint8_t ca_s = alloc_temp_local(), cb_s = alloc_temp_local(), t_s = alloc_temp_local();
        auto init_f = [&](uint8_t sl, float v) { emit_f32(v); emit_op(OpCode::STORE_LOCAL); emit_u8(sl); };
        auto init_c = [&](uint8_t sl, uint32_t c) { emit_u32(c); emit_op(OpCode::STORE_LOCAL); emit_u8(sl); };
        parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(cnt_s);
        init_f(seed_s, 1.0f); init_f(x_s, 0.0f); init_f(y_s, 0.0f); init_f(w_s, 1920.0f); init_f(h_s, 1080.0f);
        init_f(vx_s, 0.0f); init_f(vy_s, -45.0f); init_f(sz_s, 6.0f);
        init_c(ca_s, pack_rgba(255,255,255,180)); init_c(cb_s, 0u);
        emit_op(OpCode::LOAD_TIME); emit_op(OpCode::STORE_LOCAL); emit_u8(t_s);
        uint8_t shape = 0;
        while (match(TokKind::Comma)) {
            const Token& key = expect(TokKind::Ident, "Expected particles key");
            expect(TokKind::Colon, "Expected ':'");
            if (key.text == "seed")      { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(seed_s); }
            else if (key.text == "x")    { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(x_s); }
            else if (key.text == "y")    { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(y_s); }
            else if (key.text == "w")    { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(w_s); }
            else if (key.text == "h")    { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(h_s); }
            else if (key.text == "vx")   { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(vx_s); }
            else if (key.text == "vy")   { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(vy_s); }
            else if (key.text == "size") { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(sz_s); }
            else if (key.text == "t")    { parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(t_s); }
            else if (key.text == "color" || key.text == "color_a") { parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(ca_s); }
            else if (key.text == "color_b") { parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(cb_s); }
            else if (key.text == "shape") {
                const Token& sv = expect(TokKind::Ident, "Expected particle shape (circle, diamond, confetti, petal)");
                if (sv.text == "diamond" || sv.text == "star") shape = 1;
                else if (sv.text == "confetti" || sv.text == "rect") shape = 2;
                else if (sv.text == "petal") shape = 3;
                else shape = 0;
            }
            else error("Unknown particles key: " + key.text);
        }
        expect(TokKind::RParen, "Expected ')'");
        for (uint8_t sl : {cnt_s, seed_s, x_s, y_s, w_s, h_s, vx_s, vy_s, sz_s, ca_s, cb_s, t_s}) {
            emit_op(OpCode::LOAD_LOCAL); emit_u8(sl);
        }
        emit_op(OpCode::DRAW_PARTICLES); emit_u8(shape);
    }

    void parse_circle() {
        TempScope temp_scope(*this);
        parse_expr(); expect(TokKind::Comma, "Expected ','");
        parse_expr(); expect(TokKind::Comma, "Expected ','");
        if (check(TokKind::Ident) && idx_ + 1 < toks_.size() && toks_[idx_ + 1].kind == TokKind::Colon) {
            expect(TokKind::Ident, "Expected 'r'");
            expect(TokKind::Colon, "Expected ':'");
        }
        parse_expr();

        uint16_t flags      = PRIM_NONE;
        uint8_t fill_slot   = alloc_temp_local();
        uint8_t stroke_slot = alloc_temp_local();
        uint8_t sw_slot     = alloc_temp_local();
        uint8_t fth_slot    = alloc_temp_local();
        uint8_t aux_slot    = alloc_temp_local();
        uint8_t tex_slot    = alloc_temp_local();
        uint8_t t0_slot     = alloc_temp_local();
        uint8_t t1_slot     = alloc_temp_local();
        uint8_t dash_slot   = alloc_temp_local();
        uint8_t gap_slot    = alloc_temp_local();
        uint8_t doff_slot   = alloc_temp_local();
        uint8_t sh_slot     = alloc_temp_local();

        emit_u32(0);    emit_op(OpCode::STORE_LOCAL); emit_u8(fill_slot);
        emit_u32(0);    emit_op(OpCode::STORE_LOCAL); emit_u8(stroke_slot);
        emit_f32(2.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sw_slot);
        emit_f32(1.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(fth_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(aux_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(tex_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(t0_slot);
        emit_f32(1.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(t1_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(dash_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(gap_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(doff_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sh_slot);

        while (match(TokKind::Comma)) {
            const Token& key = expect(TokKind::Ident, "Expected circle style key");
            expect(TokKind::Colon, "Expected ':'");
            if (key.text == "fill") {
                flags |= PRIM_HAS_FILL;
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(fill_slot);
            } else if (key.text == "stroke") {
                flags |= PRIM_HAS_STROKE;
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(stroke_slot);
            } else if (key.text == "width" || key.text == "stroke_width") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(sw_slot);
            } else if (key.text == "feather") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(fth_slot);
            } else if (key.text == "shadow") {
                parse_shadow_value(flags, sh_slot);
            } else if (key.text == "falloff") {
                flags |= PRIM_EXP_FALLOFF;
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(aux_slot);
            } else if (key.text == "limb") {
                flags |= PRIM_MOON_SURFACE;
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(aux_slot);
            } else if (key.text == "tex") {
                flags |= PRIM_MOON_SURFACE;
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(tex_slot);
            } else if (!try_parse_stroke_fx_key(key.text, flags, t0_slot, t1_slot, dash_slot, gap_slot, doff_slot)) {
                error("Unknown circle style attribute: " + key.text);
            }
        }
        expect(TokKind::RParen, "Expected ')'");

        emit_op(OpCode::LOAD_LOCAL); emit_u8(fill_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(stroke_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(sw_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(fth_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(aux_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(tex_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(t0_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(t1_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(dash_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(gap_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(doff_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(sh_slot);
        emit_f32(0.0f); emit_f32(0.0f);
        emit_op(OpCode::DRAW_CIRCLE);
        emit_u16(flags);
    }

    void parse_line() {
        TempScope temp_scope(*this);
        parse_expr(); expect(TokKind::Comma, "Expected ','");
        parse_expr(); expect(TokKind::Comma, "Expected ','");
        parse_expr(); expect(TokKind::Comma, "Expected ','");
        parse_expr();

        uint16_t flags    = PRIM_HAS_STROKE;
        uint8_t w_slot    = alloc_temp_local();
        uint8_t col_slot  = alloc_temp_local();
        uint8_t fth_slot  = alloc_temp_local();
        uint8_t t0_slot   = alloc_temp_local();
        uint8_t t1_slot   = alloc_temp_local();
        uint8_t dash_slot = alloc_temp_local();
        uint8_t gap_slot  = alloc_temp_local();
        uint8_t doff_slot = alloc_temp_local();
        uint8_t sh_slot   = alloc_temp_local();

        emit_f32(2.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(w_slot);
        emit_u32(pack_rgba(255, 255, 255, 255)); emit_op(OpCode::STORE_LOCAL); emit_u8(col_slot);
        emit_f32(1.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(fth_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(t0_slot);
        emit_f32(1.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(t1_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(dash_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(gap_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(doff_slot);
        emit_f32(0.0f); emit_op(OpCode::STORE_LOCAL); emit_u8(sh_slot);

        while (match(TokKind::Comma)) {
            const Token& key = expect(TokKind::Ident, "Expected line option");
            expect(TokKind::Colon, "Expected ':'");
            if (key.text == "width") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(w_slot);
            } else if (key.text == "color" || key.text == "stroke") {
                parse_color_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(col_slot);
            } else if (key.text == "feather") {
                parse_expr(); emit_op(OpCode::STORE_LOCAL); emit_u8(fth_slot);
            } else if (key.text == "shadow") {
                parse_shadow_value(flags, sh_slot);
            } else if (!try_parse_stroke_fx_key(key.text, flags, t0_slot, t1_slot, dash_slot, gap_slot, doff_slot)) {
                error("Unknown line option: " + key.text);
            }
        }
        expect(TokKind::RParen, "Expected ')'");

        emit_op(OpCode::LOAD_LOCAL); emit_u8(w_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(col_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(fth_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(t0_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(t1_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(dash_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(gap_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(doff_slot);
        emit_op(OpCode::LOAD_LOCAL); emit_u8(sh_slot);
        emit_op(OpCode::DRAW_LINE);
        emit_u16(flags);
    }

    bool try_parse_color_fn(std::string_view fn_name) {
        if (fn_name == "rgba") {
            expect(TokKind::LParen, "Expected '('");
            parse_expr(); expect(TokKind::Comma, "Expected ','");
            parse_expr(); expect(TokKind::Comma, "Expected ','");
            parse_expr(); expect(TokKind::Comma, "Expected ','");
            parse_expr();
            expect(TokKind::RParen, "Expected ')'");
            emit_op(OpCode::PACK_RGBA);
            return true;
        }
        if (fn_name == "rgb") {
            expect(TokKind::LParen, "Expected '('");
            parse_expr(); expect(TokKind::Comma, "Expected ','");
            parse_expr(); expect(TokKind::Comma, "Expected ','");
            parse_expr();
            expect(TokKind::RParen, "Expected ')'");
            emit_f32(255.0f);
            emit_op(OpCode::PACK_RGBA);
            return true;
        }
        if (fn_name == "hsla") {
            expect(TokKind::LParen, "Expected '('");
            parse_expr(); expect(TokKind::Comma, "Expected ','");
            parse_expr(); expect(TokKind::Comma, "Expected ','");
            parse_expr(); expect(TokKind::Comma, "Expected ','");
            parse_expr();
            expect(TokKind::RParen, "Expected ')'");
            emit_op(OpCode::PACK_HSLA);
            return true;
        }
        if (fn_name == "hsl") {
            expect(TokKind::LParen, "Expected '('");
            parse_expr(); expect(TokKind::Comma, "Expected ','");
            parse_expr(); expect(TokKind::Comma, "Expected ','");
            parse_expr();
            expect(TokKind::RParen, "Expected ')'");
            emit_f32(1.0f);
            emit_op(OpCode::PACK_HSLA);
            return true;
        }
        if (fn_name == "with_alpha") {
            expect(TokKind::LParen, "Expected '('");
            parse_color_expr();
            expect(TokKind::Comma, "Expected ','");
            parse_expr();
            expect(TokKind::RParen, "Expected ')'");
            emit_op(OpCode::SCALE_ALPHA);
            return true;
        }
        if (fn_name == "mix_color") {
            expect(TokKind::LParen, "Expected '('");
            parse_color_expr();
            expect(TokKind::Comma, "Expected ','");
            parse_color_expr();
            expect(TokKind::Comma, "Expected ','");
            parse_expr();
            expect(TokKind::RParen, "Expected ')'");
            emit_op(OpCode::MIX_COLOR);
            return true;
        }
        return false;
    }

    void parse_color_expr() {
        parse_expr();
    }

    void parse_expr() { const DepthGuard guard(*this); parse_ternary(); }

    void parse_ternary() {
        parse_tween();
        if (match(TokKind::Question)) {
            size_t false_jmp = emit_jump(OpCode::JMP_IF_FALSE);
            parse_expr();
            size_t end_jmp = emit_jump(OpCode::JMP);
            expect(TokKind::Colon, "Expected ':' in ternary expression (cond ? a : b)");
            patch_jump(false_jmp);
            parse_expr();
            patch_jump(end_jmp);
        }
    }

    void parse_tween() {
        parse_logic_or();
        if (match(TokKind::Arrow)) {
            parse_logic_or();
            fixed_in_physics("->");
            expect(TokKind::KwOver, "Expected 'over' after '->'");
            parse_logic_or();
            expect(TokKind::DotDot, "Expected '..' in tween duration");
            parse_logic_or();
            EaseType ease = EaseType::Linear;
            if (match(TokKind::KwEase)) ease = parse_ease_name();
            emit_op(OpCode::TWEEN);
            emit_u8(static_cast<uint8_t>(ease));
        }
    }

    void parse_logic_or() {
        parse_logic_and();
        while (match(TokKind::PipePipe)) {
            size_t try_rhs = emit_jump(OpCode::JMP_IF_FALSE);
            emit_f32(1.0f);
            size_t end_true = emit_jump(OpCode::JMP);
            patch_jump(try_rhs);

            parse_logic_and();
            size_t false_jmp = emit_jump(OpCode::JMP_IF_FALSE);
            emit_f32(1.0f);
            size_t end_rhs = emit_jump(OpCode::JMP);
            patch_jump(false_jmp);
            emit_f32(0.0f);

            patch_jump(end_true);
            patch_jump(end_rhs);
        }
    }

    void parse_logic_and() {
        parse_comparison();
        while (match(TokKind::AmpAmp)) {
            size_t false_lhs = emit_jump(OpCode::JMP_IF_FALSE);
            parse_comparison();
            size_t false_rhs = emit_jump(OpCode::JMP_IF_FALSE);
            emit_f32(1.0f);
            size_t end_jmp = emit_jump(OpCode::JMP);

            patch_jump(false_lhs);
            patch_jump(false_rhs);
            emit_f32(0.0f);
            patch_jump(end_jmp);
        }
    }

    EaseType parse_ease_name() {
        const Token& e = expect(TokKind::Ident, "Expected easing function name");
        if (e.text == "bezier") {
            // The curve of CSS's cubic-bezier(): x1 and x2 are in time, from 0 to 1; y may go beyond.
            std::array<float, 4> c{};
            expect(TokKind::LParen, "Expected '(' after bezier");
            for (size_t i = 0; i < 4; ++i) {
                if (i) expect(TokKind::Comma, "bezier() takes four numbers: bezier(x1, y1, x2, y2)");
                const bool neg = match(TokKind::Minus);
                c[i] = std::strtof(std::string(expect(TokKind::Number, "bezier() takes four numbers: bezier(x1, y1, x2, y2)").text).c_str(), nullptr);
                if (neg) c[i] = -c[i];
            }
            expect(TokKind::RParen, "Expected ')' closing bezier()");
            if (c[0] < 0.0f || c[0] > 1.0f || c[2] < 0.0f || c[2] > 1.0f) error("In bezier(x1, y1, x2, y2), x1 and x2 must be from 0 to 1");
            auto& curves = prog_.ease_curves;
            size_t at = static_cast<size_t>(std::find(curves.begin(), curves.end(), c) - curves.begin());
            if (at == curves.size()) {
                if (at == 128u) error("A script can have up to 128 different bezier() curves");
                curves.push_back(c);
            }
            return static_cast<EaseType>(static_cast<size_t>(EaseType::FirstCurve) + at);
        }
        if (e.text == "linear")      return EaseType::Linear;
        if (e.text == "sine_in")     return EaseType::SineIn;
        if (e.text == "sine_out")    return EaseType::SineOut;
        if (e.text == "sine_inout")  return EaseType::SineInOut;
        if (e.text == "quad_in")     return EaseType::QuadIn;
        if (e.text == "quad_out")    return EaseType::QuadOut;
        if (e.text == "quad_inout")  return EaseType::QuadInOut;
        if (e.text == "cubic_in")    return EaseType::CubicIn;
        if (e.text == "cubic_out")   return EaseType::CubicOut;
        if (e.text == "cubic_inout") return EaseType::CubicInOut;
        if (e.text == "quint_in")    return EaseType::QuintIn;
        if (e.text == "quint_out")   return EaseType::QuintOut;
        if (e.text == "quint_inout") return EaseType::QuintInOut;
        if (e.text == "back_out")    return EaseType::BackOut;
        if (e.text == "back_inout")  return EaseType::BackInOut;
        if (e.text == "elastic_out") return EaseType::ElasticOut;
        if (e.text == "bounce_out")  return EaseType::BounceOut;
        error("Unknown easing curve: " + e.text);
    }

    void parse_comparison() {
        parse_term();
        while (check(TokKind::Lt) || check(TokKind::Le) ||
               check(TokKind::Gt) || check(TokKind::Ge) ||
               check(TokKind::EqEq) || check(TokKind::BangEq)) {
            TokKind op = advance().kind;
            parse_term();
            switch (op) {
                case TokKind::Lt:     emit_op(OpCode::CMP_LT); break;
                case TokKind::Le:     emit_op(OpCode::CMP_LE); break;
                case TokKind::Gt:     emit_op(OpCode::CMP_GT); break;
                case TokKind::Ge:     emit_op(OpCode::CMP_GE); break;
                case TokKind::EqEq:   emit_op(OpCode::CMP_EQ); break;
                case TokKind::BangEq: emit_op(OpCode::CMP_NE); break;
                default: break;
            }
        }
    }

    void parse_term() {
        parse_factor();
        while (check(TokKind::Plus) || check(TokKind::Minus)) {
            TokKind op = advance().kind;
            parse_factor();
            emit_op(op == TokKind::Plus ? OpCode::ADD : OpCode::SUB);
        }
    }

    void parse_factor() {
        parse_unary();
        while (check(TokKind::Star) || check(TokKind::Slash) || check(TokKind::Percent)) {
            TokKind op = advance().kind;
            parse_unary();
            if (op == TokKind::Star)       emit_op(OpCode::MUL);
            else if (op == TokKind::Slash) emit_op(OpCode::DIV);
            else                           emit_op(OpCode::MOD);
        }
    }

    void parse_unary() {
        const DepthGuard guard(*this);
        if (match(TokKind::Minus)) { parse_unary(); emit_op(OpCode::NEG); return; }
        if (match(TokKind::Bang))  { parse_unary(); emit_op(OpCode::NOT); return; }
        parse_primary();
    }

    void parse_primary() {
        if (check(TokKind::Color)) {
            emit_u32(advance().color_val);
            return;
        }
        if (check(TokKind::KwKeyframes)) fixed_in_physics("keyframes()");
        if (match(TokKind::KwKeyframes)) {
            expect(TokKind::LParen, "Expected '(' after keyframes");
            std::vector<EaseType> segment_eases;
            uint8_t count = 0;

            while (!check(TokKind::RParen) && !check(TokKind::End)) {
                if (count >= 255) error("keyframes() supports up to 255 stops");
                parse_comparison();
                expect(TokKind::Colon, "Expected ':' after keyframe timestamp");
                parse_comparison();

                if (match(TokKind::KwEase)) {
                    if (count == 0) {
                        error("keyframes() easing belongs on the target stop (e.g. keyframes(0s: 0, 1s: 100 ease quad_out))");
                    }
                    segment_eases.push_back(parse_ease_name());
                } else if (count > 0) {
                    segment_eases.push_back(EaseType::Linear);
                }
                ++count;
                if (!match(TokKind::Comma)) break;
            }
            if (count < 1) error("keyframes() requires at least 1 time:value stop");
            expect(TokKind::RParen, "Expected ')' closing keyframes()");

            emit_op(OpCode::KEYFRAME_EVAL);
            emit_u8(count);
            for (EaseType e : segment_eases) {
                emit_u8(static_cast<uint8_t>(e));
            }
            return;
        }

        if (check(TokKind::Color))  { emit_u32(advance().color_val); return; }
        if (check(TokKind::Number)) { emit_f32(resolve_num(advance())); return; }
        if (check(TokKind::String)) { emit_u32(add_str(advance().text)); return; }
        if (match(TokKind::LParen)) { parse_expr(); expect(TokKind::RParen, "Expected ')'"); return; }
        if (check(TokKind::KwEase) && idx_ + 1 < toks_.size() && toks_[idx_ + 1].kind == TokKind::LParen) {
            advance();
            advance();
            parse_expr();
            expect(TokKind::Comma, "Expected ',' in ease(t, curve)");
            EaseType et = parse_ease_name();
            expect(TokKind::RParen, "Expected ')' closing ease()");
            emit_op(OpCode::EVAL_EASE);
            emit_u8(static_cast<uint8_t>(et));
            return;
        }
        if (check(TokKind::Ident)) {
            const Token& id = advance();
            if (id.text == "cubic_bezier" && match(TokKind::LParen)) {
                for (int ai = 0; ai < 5; ++ai) {
                    parse_expr();
                    if (ai < 4) expect(TokKind::Comma, "Expected ',' in cubic_bezier(t, x1, y1, x2, y2)");
                }
                expect(TokKind::RParen, "Expected ')' closing cubic_bezier()");
                emit_op(OpCode::CUBIC_BEZIER);
                return;
            }
            if (check(TokKind::LParen) && try_parse_color_fn(id.text)) {
                return;
            }
            if (in_physics_ && check(TokKind::LParen) && (id.text == "ball" || id.text == "box")) {
                advance();
                parse_physics_call(id.text);
                return;
            }
            if (in_physics_ && is_builtin_var(id.text) && id.text != "width" && id.text != "height" && id.text != "pi" &&
                id.text != "duration" && id.text != "bpm") {
                fixed_in_physics(id.text.c_str());
            }
            if (id.text == "len" && match(TokKind::LParen)) {
                const Token& arr_tok = expect(TokKind::Ident, "Expected array identifier in len()");
                expect(TokKind::RParen, "Expected ')'");
                auto ait = arrays_.find(arr_tok.text);
                if (ait != arrays_.end()) {
                    emit_f32(float(prog_.arrays[ait->second].size()));
                    return;
                }
                auto sit = str_arrays_.find(arr_tok.text);
                if (sit != str_arrays_.end()) {
                    emit_f32(float(prog_.str_arrays[sit->second].size()));
                    return;
                }
                auto lit = locals_.find(arr_tok.text);
                if (lit != locals_.end()) {
                    emit_op(OpCode::LOAD_LOCAL); emit_u8(lit->second);
                    emit_op(OpCode::ARRAY_LEN_DYN);
                    return;
                }
                error("Undefined array in len(): " + arr_tok.text);
            }
            if (id.text == "measure_text" && match(TokKind::LParen)) {
                parse_string_expr();
                expect(TokKind::Comma, "Expected ',' after string in measure_text(str, size [, font])");
                parse_expr();
                if (match(TokKind::Comma)) {
                    if (check(TokKind::Ident) && idx_ + 1 < toks_.size() && toks_[idx_ + 1].kind == TokKind::Colon) {
                        advance(); advance();
                    }
                    const Token& ft = expect(TokKind::Ident, "Expected font slot name");
                    auto fit = font_slots_.find(ft.text);
                    if (fit == font_slots_.end()) error("Undefined named font: " + ft.text);
                    emit_f32(float(fit->second));
                } else {
                    emit_f32(0.0f);
                }
                expect(TokKind::RParen, "Expected ')' closing measure_text()");
                emit_op(OpCode::MEASURE_TEXT);
                return;
            }
            if (id.text == "glyph_count" && match(TokKind::LParen)) {
                parse_string_expr();
                expect(TokKind::RParen, "Expected ')' closing glyph_count()");
                emit_op(OpCode::GLYPH_COUNT);
                return;
            }
            if (id.text == "glyph_at" && match(TokKind::LParen)) {
                parse_string_expr();
                expect(TokKind::Comma, "Expected ',' in glyph_at(str, idx)");
                parse_expr();
                expect(TokKind::RParen, "Expected ')' closing glyph_at()");
                emit_op(OpCode::GLYPH_AT);
                return;
            }
            if ((id.text == "asset_width" || id.text == "asset_height") && match(TokKind::LParen)) {
                const Token& a_tok = expect(TokKind::Ident, "Expected asset identifier");
                expect(TokKind::RParen, "Expected ')'");
                auto dit = asset_dims_.find(a_tok.text);
                float dim_v = 0.0f;
                if (dit != asset_dims_.end()) {
                    dim_v = float(id.text == "asset_width" ? dit->second.first : dit->second.second);
                } else if (assets_.find(a_tok.text) == assets_.end()) {
                    error("Undefined asset: " + a_tok.text);
                }
                emit_f32(dim_v);
                return;
            }
            if (id.text == "ease" && match(TokKind::LParen)) {
                parse_expr();
                expect(TokKind::Comma, "Expected ',' in ease(t, curve)");
                EaseType et = parse_ease_name();
                expect(TokKind::RParen, "Expected ')' closing ease()");
                emit_op(OpCode::EVAL_EASE);
                emit_u8(static_cast<uint8_t>(et));
                return;
            }
            if (match(TokKind::LParen)) {
                int argc = 0;
                if (!check(TokKind::RParen)) {
                    do { parse_expr(); ++argc; } while (match(TokKind::Comma));
                }
                expect(TokKind::RParen, "Expected ')'");
                if (id.text == "abs" && argc == 1)             emit_op(OpCode::ABS);
                else if (id.text == "sin" && argc == 1)        emit_op(OpCode::SIN);
                else if (id.text == "cos" && argc == 1)        emit_op(OpCode::COS);
                else if (id.text == "tan" && argc == 1)        emit_op(OpCode::TAN);
                else if (id.text == "atan" && argc == 1)       emit_op(OpCode::ATAN);
                else if (id.text == "atan2" && argc == 2)      emit_op(OpCode::ATAN2);
                else if (id.text == "deg" && argc == 1) {
                    emit_f32(57.295779513f); emit_op(OpCode::MUL);
                } else if (id.text == "rad" && argc == 1) {
                    emit_f32(0.0174532925f); emit_op(OpCode::MUL);
                }
                else if (id.text == "lerp" && argc == 3)       emit_op(OpCode::LERP);
                else if (id.text == "sqrt" && argc == 1)       emit_op(OpCode::SQRT);
                else if (id.text == "exp" && argc == 1)        emit_op(OpCode::EXP);
                else if (id.text == "floor" && argc == 1)      emit_op(OpCode::FLOOR);
                else if (id.text == "ceil" && argc == 1)       emit_op(OpCode::CEIL);
                else if (id.text == "fract" && argc == 1)      emit_op(OpCode::FRACT);
                else if (id.text == "sign" && argc == 1)       emit_op(OpCode::SIGN);
                else if (id.text == "mod" && argc == 2)        emit_op(OpCode::MOD);
                else if (id.text == "rand" && argc == 1)       emit_op(OpCode::RAND1);
                else if (id.text == "pow" && argc == 2)        emit_op(OpCode::POW);
                else if (id.text == "min" && argc == 2)        emit_op(OpCode::MIN);
                else if (id.text == "max" && argc == 2)        emit_op(OpCode::MAX);
                else if (id.text == "hash" && argc == 2)       emit_op(OpCode::HASH2);
                else if (id.text == "noise" && argc == 2)      emit_op(OpCode::NOISE2);
                else if (id.text == "noise" && argc == 3)      emit_op(OpCode::NOISE3);
                else if (id.text == "clamp" && argc == 3)      emit_op(OpCode::CLAMP);
                else if (id.text == "smoothstep" && argc == 3) emit_op(OpCode::SMOOTHSTEP);
                else if (id.text == "pingpong" && argc == 2)   emit_op(OpCode::PINGPONG);
                else if (id.text == "spring" && argc == 3)     emit_op(OpCode::SPRING);
                else if (id.text == "pulse" && argc == 3)      emit_op(OpCode::PULSE);
                else if (id.text == "since_last" && argc == 2) emit_op(OpCode::SINCE_LAST);
                else {
                    int fn_idx = -1;
                    for (int i = 0; i < int(prog_.rigs.size()); ++i) {
                        if (prog_.rigs[i].name == id.text) { fn_idx = i; break; }
                    }
                    if (fn_idx >= 0) {
                        if (!prog_.rigs[fn_idx].is_fn) {
                            error("Rig '" + id.text + "' does not return a value; use 'fn' instead");
                        }
                        if (argc != prog_.rigs[fn_idx].param_count) {
                            error("fn '" + id.text + "' expects " +
                                  std::to_string(prog_.rigs[fn_idx].param_count) +
                                  " argument(s), got " + std::to_string(argc));
                        }
                        emit_op(OpCode::CALL_RIG);
                        emit_u16(static_cast<uint16_t>(fn_idx));
                        emit_u8(static_cast<uint8_t>(argc));
                    } else if (argc == 1 && (id.text == "body_x" || id.text == "body_y" || id.text == "body_rot")) {
                        fixed_in_physics(id.text.c_str());
                        emit_op(OpCode::BODY_VALUE);
                        emit_u8(id.text == "body_x" ? 0u : id.text == "body_y" ? 1u : 2u);
                    } else if (argc == 0 && id.text == "body_count") {
                        emit_op(OpCode::BODY_COUNT);
                    } else {
                        error("Unknown function or wrong arg count: " + id.text);
                    }
                }
                return;
            }

            if (match(TokKind::LBracket)) {
                auto ait = arrays_.find(id.text);
                if (ait != arrays_.end()) {
                    parse_expr();
                    expect(TokKind::RBracket, "Expected ']'");
                    emit_op(OpCode::LOAD_ARRAY_ELEM);
                    emit_u16(ait->second);
                    return;
                }
                auto sit = str_arrays_.find(id.text);
                if (sit != str_arrays_.end()) {
                    parse_expr();
                    expect(TokKind::RBracket, "Expected ']'");
                    emit_op(OpCode::LOAD_STR_ARRAY_ELEM);
                    emit_u16(sit->second);
                    return;
                }
                auto lit = locals_.find(id.text);
                if (lit != locals_.end()) {
                    emit_op(OpCode::LOAD_LOCAL); emit_u8(lit->second);
                    parse_expr();
                    expect(TokKind::RBracket, "Expected ']'");
                    emit_op(OpCode::LOAD_ARRAY_ELEM_DYN);
                    return;
                }
                error("Undefined array: " + id.text);
            }

            if (id.text == "transparent" || id.text == "none") { emit_u32(0); return; }
            if (check(TokKind::LParen) && try_parse_color_fn(id.text)) { return; }
            if (id.text == "time")        { emit_op(OpCode::LOAD_SHOT_TIME); return; }
            if (id.text == "global_time") { emit_op(OpCode::LOAD_TIME); return; }
            if (id.text == "duration")    { emit_op(OpCode::LOAD_SHOT_DUR); return; }
            if (id.text == "frame")       { emit_op(OpCode::LOAD_FRAME); return; }
            if (id.text == "width")       { emit_f32(float(prog_.width)); return; }
            if (id.text == "height")      { emit_f32(float(prog_.height)); return; }
            if (id.text == "audio_level") { emit_op(OpCode::LOAD_AUDIO_LEVEL); return; }
            if (id.text == "bass")        { emit_op(OpCode::LOAD_AUDIO_BASS); return; }
            if (id.text == "audio_mid")   { emit_op(OpCode::LOAD_AUDIO_MID); return; }
            if (id.text == "audio_high")  { emit_op(OpCode::LOAD_AUDIO_HIGH); return; }
            if (id.text == "beat")        { emit_op(OpCode::LOAD_AUDIO_BEAT); return; }
            if (id.text == "bpm")         { emit_op(OpCode::LOAD_BPM); return; }
            if (id.text == "song_beat")   { emit_op(OpCode::LOAD_SONG_BEAT); return; }
            if (id.text == "song_bar")    { emit_op(OpCode::LOAD_SONG_BAR); return; }
            {
                auto ait = arrays_.find(id.text);
                if (ait != arrays_.end()) { emit_u32(ait->second); return; }
                auto sit = str_arrays_.find(id.text);
                if (sit != str_arrays_.end()) { emit_u32(0x80000000u | sit->second); return; }
            }
            if (id.text == "pi")          { emit_f32(3.14159265358979323846f); return; }

            auto it = locals_.find(id.text);
            if (it != locals_.end()) {
                emit_op(OpCode::LOAD_LOCAL);
                emit_u8(it->second);
                return;
            }
            auto nit = num_vars_.find(id.text);
            if (nit != num_vars_.end()) {
                emit_f32(nit->second);
                return;
            }
            auto pit = palette_.find(id.text);
            if (pit != palette_.end()) {
                emit_u32(pit->second);
                return;
            }
            auto svit = string_vars_.find(id.text);
            if (svit != string_vars_.end()) { emit_u32(add_str(svit->second)); return; }
            if (id.text == "particle") {
                if (!each_particle_) error("'particle' is the number of a particle, for the color, size and flight in emitter(...)");
                emit_op(OpCode::EMITTER_NUMBER);
                return;
            }
            error("Undefined identifier: " + id.text);
        }
        error("Expected expression");
    }

    uint8_t get_or_alloc_local(const std::string& name) {
        auto it = locals_.find(name);
        if (it != locals_.end()) return it->second;
        uint8_t slot = alloc_temp_local();
        locals_[name] = slot;
        return slot;
    }
};

} // namespace

bool compile_masl(std::string_view source,
                  CompiledProgram& out_program,
                  std::string& out_error,
                  std::string_view source_path,
                  const std::unordered_map<std::string, std::string>* cli_vars,
                  const AudioOverride* audio_override) {
    try {
        CompiledProgram candidate{};
        candidate.compile_id = g_compile_seq.fetch_add(1, std::memory_order_relaxed);
        Lexer lexer(source);
        auto tokens = lexer.tokenize();
        Compiler compiler(std::move(tokens), candidate, source_path, cli_vars, audio_override);
        compiler.parse_program();
        out_program = std::move(candidate);
        return true;
    } catch (const std::exception& ex) {
        out_error = ex.what();
        return false;
    }
}

} // namespace masl

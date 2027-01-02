#include "pack.hpp"

#include <array>
#include <cctype>

namespace masl {

namespace {

constexpr char kDigits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

const char* kind_of(const std::vector<uint8_t>& b) noexcept {
    if (b.size() > 8u && b[0] == 0x89u && b[1] == 'P' && b[2] == 'N' && b[3] == 'G') return "png";
    if (b.size() > 3u && b[0] == 0xFFu && b[1] == 0xD8u && b[2] == 0xFFu) return "jpeg";
    return nullptr;
}

/// Goes over a comment or a string that starts at `i`. False if neither does.
bool skip_over(std::string_view s, size_t& i) noexcept {
    if (s[i] == '"') {
        for (++i; i < s.size() && s[i] != '"'; ++i) if (s[i] == '\\') ++i;
        i = i < s.size() ? i + 1u : s.size();
        return true;
    }
    if (s[i] == '/' && i + 1u < s.size() && (s[i + 1u] == '/' || s[i + 1u] == '*')) {
        const bool   line = s[i + 1u] == '/';
        const size_t end  = line ? s.find('\n', i) : s.find("*/", i + 2u);
        i = end == std::string_view::npos ? s.size() : line ? end : end + 2u;
        return true;
    }
    return false;
}

} // namespace

bool is_msprt_path(std::string_view path) noexcept {
    constexpr std::string_view kEnd = ".msprt";
    if (path.size() < kEnd.size()) return false;
    for (size_t i = 0; i < kEnd.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(path[path.size() - kEnd.size() + i])) != kEnd[i]) return false;
    }
    return true;
}

bool is_picture_data(std::string_view text) noexcept { return text.substr(0u, 5u) == "data:"; }

bool picture_bytes(std::string_view uri, std::vector<uint8_t>& out) {
    out.clear();
    if (!is_picture_data(uri)) return false;
    const size_t comma = uri.find(',');
    if (comma == std::string_view::npos || comma > 64u) return false;
    const std::string_view head = uri.substr(5u, comma - 5u);
    if (head != "image/png;base64" && head != "image/jpeg;base64") return false;
    static const std::array<int8_t, 256> kValues = [] {
        std::array<int8_t, 256> v{};
        v.fill(-1);
        for (int i = 0; i < 64; ++i) v[static_cast<uint8_t>(kDigits[i])] = static_cast<int8_t>(i);
        return v;
    }();
    out.reserve((uri.size() - comma) / 4u * 3u);
    uint32_t bits  = 0u;
    int      count = 0;
    for (size_t i = comma + 1u; i < uri.size() && uri[i] != '='; ++i) {
        if (std::isspace(static_cast<unsigned char>(uri[i]))) continue;
        const int8_t v = kValues[static_cast<uint8_t>(uri[i])];
        if (v < 0) { out.clear(); return false; }
        bits = (bits << 6u) | uint32_t(v);
        if ((count += 6) >= 8) {
            count -= 8;
            out.push_back(static_cast<uint8_t>((bits >> count) & 0xFFu));
        }
    }
    if (kind_of(out)) return true;
    out.clear();
    return false;
}

std::string picture_data(const std::vector<uint8_t>& file) {
    const char* kind = kind_of(file);
    if (!kind) return {};
    std::string out = std::string("data:image/") + kind + ";base64,";
    out.reserve(out.size() + file.size() / 3u * 4u + 4u);
    for (size_t i = 0; i < file.size(); i += 3u) {
        const size_t   left = file.size() - i;
        const uint32_t v = uint32_t(file[i]) << 16u | (left > 1u ? uint32_t(file[i + 1u]) << 8u : 0u) | (left > 2u ? uint32_t(file[i + 2u]) : 0u);
        out.push_back(kDigits[v >> 18u]);
        out.push_back(kDigits[(v >> 12u) & 63u]);
        out.push_back(left > 1u ? kDigits[(v >> 6u) & 63u] : '=');
        out.push_back(left > 2u ? kDigits[v & 63u] : '=');
    }
    return out;
}

bool embed_pictures(std::string_view s, const std::function<bool(const std::string&, std::vector<uint8_t>&)>& read, std::string& out, std::string& error) {
    out.clear();
    error.clear();
    int  depth = 0;
    bool in_assets = false;
    for (size_t i = 0; i < s.size();) {
        const size_t from = i;
        if (s[i] == '"' && in_assets && depth == 1) {
            skip_over(s, i);
            std::string path;
            for (size_t k = from + 1u; k + 1u < i; ++k) {
                if (s[k] == '\\' && k + 2u < i && (s[k + 1u] == '\\' || s[k + 1u] == '"')) ++k;
                path.push_back(s[k]);
            }
            if (is_picture_data(path)) { out.append(s.substr(from, i - from)); continue; }
            std::vector<uint8_t> file;
            if (!read(path, file)) { error = "The picture " + path + " can't be read"; return false; }
            const std::string data = picture_data(file);
            if (data.empty()) { error = "The picture " + path + " is not a PNG or JPEG file"; return false; }
            out += '"' + data + '"';
            continue;
        }
        if (skip_over(s, i)) { out.append(s.substr(from, i - from)); continue; }
        if (std::isalpha(static_cast<unsigned char>(s[i])) || s[i] == '_') {
            while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_')) ++i;
            if (depth == 0) in_assets = s.substr(from, i - from) == "assets";
            out.append(s.substr(from, i - from));
            continue;
        }
        if (s[i] == '{') ++depth;
        if (s[i] == '}') --depth;
        out.push_back(s[i++]);
    }
    return true;
}

} // namespace masl

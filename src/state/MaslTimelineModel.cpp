#include "MaslTimelineModel.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>

namespace melovio::state {

namespace {

constexpr float kPi = 3.14159265358979323846f;

bool isIdentStart(char c) noexcept {
    return std::isalpha(static_cast<unsigned char>(c)) != 0 || c == '_';
}

bool isIdentChar(char c) noexcept {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

bool isSpace(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

std::string trimCopy(std::string_view sv) {
    while (!sv.empty() && isSpace(sv.front())) sv.remove_prefix(1);
    while (!sv.empty() && isSpace(sv.back())) sv.remove_suffix(1);
    return std::string(sv);
}

std::size_t lineStartOffset(const std::string& src, std::size_t pos) {
    std::size_t i = std::min(pos, src.size());
    while (i > 0u && src[i - 1u] != '\n') --i;
    return i;
}

int countLinesUpTo(const std::string& src, std::size_t pos) {
    int line = 1;
    const std::size_t lim = std::min(pos, src.size());
    for (std::size_t i = 0u; i < lim; ++i) {
        if (src[i] == '\n') ++line;
    }
    return line;
}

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

struct TimeValue { float sec = 0.0f, unit_sec = 1.0f; std::string unit = "s"; };

/// "2", "2.5s", "4b", "1.5beats", "4bars", as MASL reads them: a bar has four beats.
std::optional<TimeValue> readTime(std::string_view sv, float bpm) {
    const std::string s = trimCopy(sv);
    char* end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    if (end == s.c_str() || !std::isfinite(v)) return std::nullopt;
    const std::string unit = trimCopy(std::string_view(end));
    TimeValue out;
    if (unit == "b" || unit == "beat" || unit == "beats") { out.unit_sec = 60.0f / bpm; out.unit = "b"; }
    else if (unit == "bar" || unit == "bars") { out.unit_sec = 240.0f / bpm; out.unit = "bars"; }
    else if (!unit.empty() && unit != "s" && unit != "S") return std::nullopt;
    out.sec = v * out.unit_sec;
    return out;
}

void skipBlank(const std::string& src, std::size_t& i) {
    while (i < src.size() && (isSpace(src[i]) || skipComment(src, i))) if (i < src.size() && isSpace(src[i])) ++i;
}

/// The tempo that the script gives for its beats and bars.
float scriptBpm(const std::string& src) {
    for (std::size_t i = 0u; i < src.size();) {
        if (skipComment(src, i)) continue;
        if (src[i] == '"') { i = skipString(src, i); continue; }
        if (!isIdentStart(src[i])) { ++i; continue; }
        const std::size_t from = i;
        while (i < src.size() && isIdentChar(src[i])) ++i;
        if (std::string_view(src).substr(from, i - from) == "shot") break;
        if (std::string_view(src).substr(from, i - from) != "bpm") continue;
        skipBlank(src, i);
        if (const float v = std::strtof(src.c_str() + i, nullptr); v > 0.0f) return v;
    }
    return 120.0f;
}

std::string_view wordAt(const std::string& src, std::size_t i) {
    std::size_t e = i;
    if (e < src.size() && isIdentStart(src[e])) while (e < src.size() && isIdentChar(src[e])) ++e;
    return std::string_view(src).substr(i, e - i);
}

std::string unescapeQuoted(std::string_view sv) {
    if (sv.size() < 2u || sv.front() != '"' || sv.back() != '"') return std::string(sv);
    std::string out;
    out.reserve(sv.size() - 2u);
    for (std::size_t i = 1u; i + 1u < sv.size(); ++i) {
        if (sv[i] == '\\' && i + 2u < sv.size()) {
            out.push_back(sv[i + 1u]);
            ++i;
            continue;
        }
        out.push_back(sv[i]);
    }
    return out;
}

std::string inferLabelBeforeCall(const std::string& src, std::size_t call_start, const char* fallback_prefix, int line) {
    const std::size_t ls = lineStartOffset(src, call_start);
    std::string_view before(src.data() + ls, call_start - ls);
    // Trim trailing whitespace
    while (!before.empty() && isSpace(before.back())) before.remove_suffix(1);
    if (!before.empty() && (before.back() == '=' || before.back() == ':')) {
        before.remove_suffix(1);
        while (!before.empty() && isSpace(before.back())) before.remove_suffix(1);
        std::size_t end = before.size();
        std::size_t start = end;
        while (start > 0u && isIdentChar(before[start - 1u])) --start;
        if (start < end) return std::string(before.substr(start, end - start));
    }
    return std::string(fallback_prefix) + " L" + std::to_string(line);
}

int findShotIndexForOffset(const std::vector<MaslShotBlock>& shots, std::size_t pos) {
    for (std::size_t i = 0u; i < shots.size(); ++i) {
        if (pos >= shots[i].block_start && pos <= shots[i].block_end) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

MaslInsertResult insertAtTopOfActiveShot(std::string& source,
                                         const std::string& statement,
                                         const std::string& active_shot_name) {
    MaslInsertResult res{};
    const auto shots = parseMaslShots(source);
    if (shots.empty()) {
        return insertMaslStatementInShot(source, statement, active_shot_name);
    }
    const MaslShotBlock* target = &shots.back();
    if (!active_shot_name.empty()) {
        for (const auto& s : shots) {
            if (s.name == active_shot_name) {
                target = &s;
                break;
            }
        }
    }
    // Find opening '{' inside target shot header
    std::size_t lb = target->block_start;
    while (lb < target->block_end && source[lb] != '{') {
        if (skipComment(source, lb)) continue;
        if (source[lb] == '"') {
            lb = skipString(source, lb);
            continue;
        }
        ++lb;
    }
    if (lb >= target->block_end) {
        return insertMaslStatementInShot(source, statement, active_shot_name);
    }
    std::size_t insert_at = lb + 1u;
    if (insert_at < source.size() && source[insert_at] == '\r') ++insert_at;
    if (insert_at < source.size() && source[insert_at] == '\n') ++insert_at;
    else {
        source.insert(lb + 1u, "\n");
        insert_at = lb + 2u;
    }
    const std::string chunk = "  " + statement + "\n";
    source.insert(insert_at, chunk);
    res.inserted = true;
    res.inserted_line = countLinesUpTo(source, insert_at + 2u);
    return res;
}

std::string formatCompact4(float v) {
    if (std::fabs(v) < 1e-6f) return "0";
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.3f", v);
    std::string s(buf);
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    if (s == "-0") s = "0";
    return s;
}

} // namespace

MaslErrorPlace parseMaslErrorPlace(const std::string& message) {
    MaslErrorPlace at;
    const auto number = [&](std::size_t from) { return std::atoi(message.c_str() + from); };
    const auto digit = [&](std::size_t i) { return i < message.size() && std::isdigit(static_cast<unsigned char>(message[i])); };
    // "stage.masl:12: ..." - the last one is the file furthest in, where the mistake is.
    for (const std::string_view ending : {".masl:", ".mssl:", ".msobj:", ".msscene:", ".msprt:"}) {
        for (std::size_t p = message.find(ending); p != std::string::npos; p = message.find(ending, p + 1u)) {
            const std::size_t after = p + ending.size();
            if (!digit(after)) continue;
            std::size_t start = p;
            while (start > 0u && message[start - 1u] != ' ' && message[start - 1u] != '/' && message[start - 1u] != '\\') --start;
            at.file = message.substr(start, after - 1u - start);
            at.line = number(after);
        }
    }
    // "... error in hero.msobj: Line 7: ..."
    if (const auto p = message.rfind("Line "); p != std::string::npos && digit(p + 5u)) {
        at.line = number(p + 5u);
        if (const auto in = message.rfind(" error in ", p); in != std::string::npos && p >= in + 12u) at.file = message.substr(in + 10u, p - in - 12u);
    } else if (at.line == 0) {
        if (const auto q = message.find("line "); q != std::string::npos) at.line = number(q + 5u);
    }
    return at;
}

const std::vector<const char*>& maslEaseNames() {
    static const std::vector<const char*> kEases = {
        "linear",
        "sine_in", "sine_out", "sine_inout",
        "quad_in", "quad_out", "quad_inout",
        "cubic_in", "cubic_out", "cubic_inout",
        "quint_in", "quint_out", "quint_inout",
        "back_out", "back_inout",
        "elastic_out", "bounce_out",
    };
    return kEases;
}

bool parseMaslEaseCurve(std::string_view ease, float (&xy)[4]) noexcept {
    if (ease.substr(0u, 6u) != "bezier") return false;
    const auto open = ease.find('('), close = ease.rfind(')');
    if (open == std::string_view::npos || close == std::string_view::npos || close < open) return false;
    std::string_view rest = ease.substr(open + 1u, close - open - 1u);
    for (int i = 0; i < 4; ++i) {
        const auto comma = rest.find(',');
        if ((comma == std::string_view::npos) != (i == 3)) return false;
        std::string_view part = rest.substr(0u, comma);
        while (!part.empty() && isSpace(part.front())) part.remove_prefix(1u);
        while (!part.empty() && isSpace(part.back())) part.remove_suffix(1u);
        char buf[32];
        if (part.empty() || part.size() >= sizeof(buf)) return false;
        part.copy(buf, part.size());
        buf[part.size()] = '\0';
        char* end = nullptr;
        xy[i] = std::strtof(buf, &end);
        if (end != buf + part.size()) return false;
        if (i < 3) rest.remove_prefix(comma + 1u);
    }
    return true;
}

std::string formatMaslEaseCurve(float x1, float y1, float x2, float y2) {
    const auto x = [](float v) { return formatCompact4(std::clamp(v, 0.0f, 1.0f)); };
    return "bezier(" + x(x1) + ", " + formatCompact4(y1) + ", " + x(x2) + ", " + formatCompact4(y2) + ")";
}

float evalMaslEase(float u, std::string_view e) noexcept {
    const float t = std::clamp(u, 0.0f, 1.0f);
    if (float c[4]; parseMaslEaseCurve(e, c)) return evalCubicBezierCurve(t, c[0], c[1], c[2], c[3]);
    if (e == "sine_in")     return 1.0f - std::cos(t * kPi * 0.5f);
    if (e == "sine_out")    return std::sin(t * kPi * 0.5f);
    if (e == "sine_inout")  return 0.5f * (1.0f - std::cos(kPi * t));
    if (e == "quad_in")     return t * t;
    if (e == "quad_out")    return 1.0f - (1.0f - t) * (1.0f - t);
    if (e == "quad_inout")  return (t < 0.5f) ? 2.0f * t * t : 1.0f - std::pow(-2.0f * t + 2.0f, 2.0f) * 0.5f;
    if (e == "cubic_in")    return t * t * t;
    if (e == "cubic_out") {
        const float k = 1.0f - t;
        return 1.0f - k * k * k;
    }
    if (e == "cubic_inout") return (t < 0.5f) ? 4.0f * t * t * t : 1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) * 0.5f;
    if (e == "quint_in")    return t * t * t * t * t;
    if (e == "quint_out") {
        const float k = 1.0f - t;
        return 1.0f - k * k * k * k * k;
    }
    if (e == "quint_inout") return (t < 0.5f) ? 16.0f * t * t * t * t * t : 1.0f - std::pow(-2.0f * t + 2.0f, 5.0f) * 0.5f;
    if (e == "back_out") {
        constexpr float c1 = 1.70158f;
        constexpr float c3 = c1 + 1.0f;
        const float k = t - 1.0f;
        return 1.0f + c3 * k * k * k + c1 * k * k;
    }
    if (e == "back_inout") {
        constexpr float c1 = 1.70158f;
        constexpr float c2 = c1 * 1.525f;
        return (t < 0.5f)
            ? (std::pow(2.0f * t, 2.0f) * ((c2 + 1.0f) * 2.0f * t - c2)) * 0.5f
            : (std::pow(2.0f * t - 2.0f, 2.0f) * ((c2 + 1.0f) * (t * 2.0f - 2.0f) + c2) + 2.0f) * 0.5f;
    }
    if (e == "elastic_out") {
        if (t == 0.0f) return 0.0f;
        if (t == 1.0f) return 1.0f;
        constexpr float c4 = (2.0f * kPi) / 3.0f;
        return std::pow(2.0f, -10.0f * t) * std::sin((t * 10.0f - 0.75f) * c4) + 1.0f;
    }
    if (e == "bounce_out") {
        constexpr float n1 = 7.5625f;
        constexpr float d1 = 2.75f;
        float x = t;
        if (x < 1.0f / d1) return n1 * x * x;
        if (x < 2.0f / d1) { x -= 1.5f / d1; return n1 * x * x + 0.75f; }
        if (x < 2.5f / d1) { x -= 2.25f / d1; return n1 * x * x + 0.9375f; }
        x -= 2.625f / d1;
        return n1 * x * x + 0.984375f;
    }
    return t; // linear
}

float evalCubicBezierCurve(float t, float x1, float y1, float x2, float y2) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    x1 = std::clamp(x1, 0.0f, 1.0f);
    x2 = std::clamp(x2, 0.0f, 1.0f);

    const float cx = 3.0f * x1;
    const float bx = 3.0f * (x2 - x1) - cx;
    const float ax = 1.0f - cx - bx;

    const float cy = 3.0f * y1;
    const float by = 3.0f * (y2 - y1) - cy;
    const float ay = 1.0f - cy - by;

    auto sample_x = [&](float u) { return ((ax * u + bx) * u + cx) * u; };
    auto sample_dx = [&](float u) { return (3.0f * ax * u + 2.0f * bx) * u + cx; };
    auto sample_y = [&](float u) { return ((ay * u + by) * u + cy) * u; };

    float u = t;
    for (int i = 0; i < 6; ++i) {
        const float err = sample_x(u) - t;
        if (std::fabs(err) < 1e-5f) break;
        const float d = sample_dx(u);
        if (std::fabs(d) < 1e-6f) break;
        u = std::clamp(u - err / d, 0.0f, 1.0f);
    }
    if (std::fabs(sample_x(u) - t) > 1e-4f) {
        float lo = 0.0f, hi = 1.0f;
        for (int i = 0; i < 12; ++i) {
            const float mid = 0.5f * (lo + hi);
            if (sample_x(mid) < t) lo = mid;
            else hi = mid;
        }
        u = 0.5f * (lo + hi);
    }
    return sample_y(u);
}

float evalMaslKeyframeTrack(const MaslKeyframeTrack& track, float local_time) noexcept {
    if (track.stops.empty()) return 0.0f;
    if (local_time <= track.stops.front().time_sec) return track.stops.front().value;
    if (local_time >= track.stops.back().time_sec) return track.stops.back().value;
    for (std::size_t i = 1u; i < track.stops.size(); ++i) {
        const auto& a = track.stops[i - 1u];
        const auto& b = track.stops[i];
        if (local_time <= b.time_sec) {
            const float span = std::max(1e-6f, b.time_sec - a.time_sec);
            const float u = std::clamp((local_time - a.time_sec) / span, 0.0f, 1.0f);
            const float e = evalMaslEase(u, b.ease);
            return a.value + (b.value - a.value) * e;
        }
    }
    return track.stops.back().value;
}

std::vector<MaslShotBlock> parseMaslShots(const std::string& source) {
    std::vector<MaslShotBlock> out;
    int depth = 0;
    float running_t = 0.0f, bpm = 120.0f;
    std::size_t i = 0u;
    while (i < source.size()) {
        if (skipComment(source, i)) continue;
        if (source[i] == '"') {
            i = skipString(source, i);
            continue;
        }
        if (source[i] == '{') { ++depth; ++i; continue; }
        if (source[i] == '}') { if (depth > 0) --depth; ++i; continue; }
        if (depth == 0 && isIdentStart(source[i])) {
            const std::size_t kw_start = i;
            while (i < source.size() && isIdentChar(source[i])) ++i;
            const std::string_view keyword(source.data() + kw_start, i - kw_start);
            if (keyword == "bpm") {
                std::size_t j = i;
                skipBlank(source, j);
                if (const float v = j < source.size() ? std::strtof(source.c_str() + j, nullptr) : 0.0f; v > 0.0f) bpm = v;
                continue;
            }
            if (keyword == "shot") {
                MaslShotBlock blk{};
                std::size_t j = i;
                skipBlank(source, j);
                if (j >= source.size() || source[j] != '"') continue;
                const std::size_t str_end = skipString(source, j);
                blk.name = unescapeQuoted(std::string_view(source.data() + j, str_end - j));
                j = str_end;
                skipBlank(source, j);
                float at_sec = 0.0f;
                if (wordAt(source, j) == "at") {
                    j += 2u;
                    skipBlank(source, j);
                    blk.at_start = j;
                    while (j < source.size() && !isSpace(source[j]) && source[j] != '(' && source[j] != '/') ++j;
                    blk.at_end = j;
                    const auto at = readTime(std::string_view(source).substr(blk.at_start, blk.at_end - blk.at_start), bpm);
                    if (!at) continue;
                    at_sec = at->sec;
                    blk.anchored = true;
                    skipBlank(source, j);
                }
                if (j >= source.size() || source[j] != '(') continue;
                const std::size_t rp = findMatchingDelim(source, j, '(', ')');
                if (rp == std::string::npos) continue;

                std::size_t ds = j + 1u;
                std::size_t de = rp;
                while (ds < de && isSpace(source[ds])) ++ds;
                while (de > ds && isSpace(source[de - 1u])) --de;
                const auto length = readTime(std::string_view(source).substr(ds, de - ds), bpm);
                if (!length) continue;

                std::size_t k = rp + 1u;
                skipBlank(source, k);
                blk.trans_start = blk.trans_end = rp + 1u;
                if (wordAt(source, k) == "transition") {
                    blk.trans_start = k;
                    k += std::string_view("transition").size();
                    skipBlank(source, k);
                    blk.transition = std::string(wordAt(source, k));
                    k += blk.transition.size();
                    skipBlank(source, k);
                    const std::size_t close = findMatchingDelim(source, k, '(', ')');
                    if (close == std::string::npos) continue;
                    const std::string_view options = std::string_view(source).substr(k + 1u, close - k - 1u);
                    const auto lasts = readTime(options.substr(0u, options.find(',')), bpm);
                    if (!lasts) continue;
                    blk.transition_sec = std::max(0.0f, lasts->sec);
                    for (std::size_t p = options.find("pad"); p != std::string_view::npos; p = options.find("pad", p + 3u)) {
                        std::size_t v = p + 3u;
                        while (v < options.size() && (isSpace(options[v]) || options[v] == ':')) ++v;
                        if (options.substr(v, 4u) == "true") blk.pad_sec = blk.transition_sec;
                    }
                    blk.trans_end = k = close + 1u;
                    skipBlank(source, k);
                }
                if (k >= source.size() || source[k] != '{') continue;
                const std::size_t rb = findMatchingDelim(source, k, '{', '}');
                if (rb == std::string::npos) continue;

                // The same sums as MASL's own: a transition lets the next shot begin before this one ends.
                blk.duration_sec = length->sec + blk.pad_sec;
                blk.transition_sec = std::min(blk.transition_sec, std::max(0.0f, blk.duration_sec) * 0.9f);
                blk.start_sec = blk.anchored ? at_sec : running_t;
                if (!blk.anchored && !out.empty() && out.back().transition_sec > 0.0f) {
                    auto& before = out.back();
                    before.transition_sec = std::min(before.transition_sec, std::max(0.0f, blk.duration_sec) * 0.9f);
                    blk.start_sec = std::max(before.start_sec, before.start_sec + before.duration_sec - before.transition_sec);
                }
                blk.unit_sec = length->unit_sec;
                blk.unit = length->unit;
                blk.start_line = countLinesUpTo(source, kw_start);
                blk.block_start = lineStartOffset(source, kw_start);
                blk.block_end = rb + 1u;
                blk.dur_start = ds;
                blk.dur_end = de;
                running_t = blk.start_sec + std::max(0.0f, blk.duration_sec);
                out.push_back(std::move(blk));
                i = rb + 1u;
                continue;
            }
            continue;
        }
        ++i;
    }
    return out;
}

bool patchMaslShotDuration(std::string& source, std::size_t shot_index, float new_duration_sec) {
    const auto shots = parseMaslShots(source);
    if (shot_index >= shots.size()) return false;
    const auto& shot = shots[shot_index];
    const float clamped = std::clamp(new_duration_sec - shot.pad_sec, 0.25f, 3600.0f);
    const std::string rep = formatMaslNumber(clamped / shot.unit_sec) + shot.unit;    // beats stay beats
    return applyMaslPatches(source, {{shots[shot_index].dur_start, shots[shot_index].dur_end, rep}});
}

bool setMaslShotTransition(std::string& source, std::size_t shot_index, const std::string& kind, float length_sec) {
    const auto shots = parseMaslShots(source);
    if (shot_index >= shots.size()) return false;
    const auto& s = shots[shot_index];
    std::string words = source.substr(s.trans_start, s.trans_end - s.trans_start);
    if (kind.empty()) {
        if (words.empty()) return false;
        std::size_t from = s.trans_start;
        while (from > 0u && (source[from - 1u] == ' ' || source[from - 1u] == '\t')) --from;
        source.erase(from, s.trans_end - from);
        return true;
    }
    if (!words.empty()) {
        words.replace(words.find(s.transition, std::string_view("transition").size()), s.transition.size(), kind);
        return applyMaslPatches(source, {{s.trans_start, s.trans_end, words}});
    }
    source.insert(s.trans_start, " transition " + kind + "(" + formatMaslNumber(std::clamp(length_sec, 0.05f, 60.0f)) + "s)");
    return true;
}

bool swapMaslShots(std::string& source, std::size_t index_a, std::size_t index_b) {
    const auto shots = parseMaslShots(source);
    if (index_a >= shots.size() || index_b >= shots.size() || index_a == index_b) return false;
    if (index_a > index_b) std::swap(index_a, index_b);
    const auto& a = shots[index_a];
    const auto& b = shots[index_b];
    std::string sa = source.substr(a.block_start, a.block_end - a.block_start);
    std::string sb = source.substr(b.block_start, b.block_end - b.block_start);
    // A fixed time belongs to the place, or the one that moves would stay where it is.
    if (a.anchored && b.anchored) {
        const std::string ta = source.substr(a.at_start, a.at_end - a.at_start), tb = source.substr(b.at_start, b.at_end - b.at_start);
        sa.replace(a.at_start - a.block_start, ta.size(), tb);
        sb.replace(b.at_start - b.block_start, tb.size(), ta);
    }
    return applyMaslPatches(source, {
        {b.block_start, b.block_end, sa},
        {a.block_start, a.block_end, sb},
    });
}

bool appendMaslShot(std::string& source, const std::string& name, float duration_sec) {
    const float clamped = std::clamp(duration_sec, 0.25f, 3600.0f);
    if (!source.empty() && source.back() != '\n') source.push_back('\n');
    source += "\nshot " + formatMaslStringLiteral(name) + " (" + formatMaslNumber(clamped) + "s) {\n"
              "  layer main {\n"
              "    rect(0, 0, width, height, fill: #0B0C0F)\n"
              "  }\n"
              "}\n";
    return true;
}

bool duplicateMaslShot(std::string& source, std::size_t shot_index) {
    const auto shots = parseMaslShots(source);
    if (shot_index >= shots.size()) return false;
    const auto& s = shots[shot_index];
    std::string copy = source.substr(s.block_start, s.block_end - s.block_start);
    const std::string old_lit = formatMaslStringLiteral(s.name);
    const std::string new_lit = formatMaslStringLiteral(s.name + "_copy");
    if (const std::size_t p = copy.find(old_lit); p != std::string::npos) {
        copy.replace(p, old_lit.size(), new_lit);
    }
    const std::size_t ins_pos = s.block_end;
    source.insert(ins_pos, "\n\n" + copy);
    return true;
}

bool deleteMaslShot(std::string& source, std::size_t shot_index) {
    const auto shots = parseMaslShots(source);
    if (shots.size() <= 1u || shot_index >= shots.size()) return false;
    const auto& s = shots[shot_index];
    std::size_t end = s.block_end;
    while (end < source.size() && (source[end] == ' ' || source[end] == '\t' || source[end] == '\r')) ++end;
    if (end < source.size() && source[end] == '\n') ++end;
    source.erase(s.block_start, end - s.block_start);
    return true;
}

std::vector<MaslKeyframeTrack> parseMaslKeyframeTracks(const std::string& source) {
    std::vector<MaslKeyframeTrack> out;
    const auto shots = parseMaslShots(source);
    const float bpm = scriptBpm(source);
    std::size_t i = 0u;
    while (i < source.size()) {
        if (skipComment(source, i)) continue;
        if (source[i] == '"') {
            i = skipString(source, i);
            continue;
        }
        if (isIdentStart(source[i])) {
            const std::size_t id_s = i;
            while (i < source.size() && isIdentChar(source[i])) ++i;
            if (std::string_view(source.data() + id_s, i - id_s) != "keyframes") continue;
            std::size_t p = i;
            while (p < source.size() && isSpace(source[p])) ++p;
            if (p >= source.size() || source[p] != '(') continue;
            const std::size_t rp = findMatchingDelim(source, p, '(', ')');
            if (rp == std::string::npos) continue;

            // Split top-level comma items inside keyframes(...)
            std::vector<MaslKeyframeStop> stops;
            bool ok = true;
            std::size_t arg_s = p + 1u;
            int depth = 0;
            auto parseStop = [&](std::size_t s, std::size_t e) {
                const std::string item = trimCopy(std::string_view(source.data() + s, e - s));
                if (item.empty()) return;
                const std::size_t colon = item.find(':');
                if (colon == std::string::npos) { ok = false; return; }
                const auto at = readTime(std::string_view(item).substr(0u, colon), bpm);
                if (!at) { ok = false; return; }
                std::string rhs = trimCopy(std::string_view(item).substr(colon + 1u));
                std::string ease_name = "linear";
                // Look for trailing `ease <ident>`
                for (std::size_t k = 0u; k + 4u <= rhs.size(); ++k) {
                    if (rhs.compare(k, 4u, "ease") == 0 &&
                        (k == 0u || isSpace(rhs[k - 1u])) &&
                        k + 4u < rhs.size() && isSpace(rhs[k + 4u])) {
                        ease_name = trimCopy(std::string_view(rhs).substr(k + 4u));
                        rhs = trimCopy(std::string_view(rhs).substr(0u, k));
                        break;
                    }
                }
                float v_val = 0.0f;
                if (!parseFloatExact(rhs, v_val)) {
                    ok = false;
                    return;
                }
                stops.push_back({at->sec, v_val, std::move(ease_name), at->unit_sec, at->unit});
            };

            for (std::size_t j = p + 1u; j < rp; ++j) {
                if (skipComment(source, j)) continue;
                if (source[j] == '"') { j = skipString(source, j); --j; continue; }
                if (source[j] == '(') ++depth;
                else if (source[j] == ')' && depth > 0) --depth;
                else if (source[j] == ',' && depth == 0) {
                    parseStop(arg_s, j);
                    arg_s = j + 1u;
                }
            }
            parseStop(arg_s, rp);

            if (ok && !stops.empty()) {
                std::stable_sort(stops.begin(), stops.end(),
                                 [](const auto& a, const auto& b) { return a.time_sec < b.time_sec; });
                stops[0].ease = "linear";
                MaslKeyframeTrack tr{};
                tr.line = countLinesUpTo(source, id_s);
                tr.label = inferLabelBeforeCall(source, id_s, "keyframes", tr.line);
                tr.shot_index = findShotIndexForOffset(shots, id_s);
                tr.call_start = id_s;
                tr.call_end = rp + 1u;
                tr.stops = std::move(stops);
                out.push_back(std::move(tr));
            }
            i = rp + 1u;
            continue;
        }
        ++i;
    }
    return out;
}

std::string formatMaslKeyframesCall(std::vector<MaslKeyframeStop> stops) {
    if (stops.empty()) stops = {{0.0f, 0.0f, "linear"}};
    std::stable_sort(stops.begin(), stops.end(),
                     [](const auto& a, const auto& b) { return a.time_sec < b.time_sec; });
    if (stops.size() > 255u) stops.resize(255u);
    stops[0].ease = "linear";

    std::string out = "keyframes(";
    for (std::size_t i = 0u; i < stops.size(); ++i) {
        if (i > 0u) out += ", ";
        out += formatCompact4(std::max(0.0f, stops[i].time_sec) / stops[i].unit_sec) + stops[i].unit + ": " + formatMaslNumber(stops[i].value);
        if (i > 0u && !stops[i].ease.empty() && stops[i].ease != "linear") {
            out += " ease " + stops[i].ease;
        }
    }
    out += ")";
    return out;
}

bool patchMaslKeyframeTrack(std::string& source,
                            const MaslKeyframeTrack& track,
                            std::vector<MaslKeyframeStop> new_stops) {
    if (new_stops.empty() || track.call_start >= track.call_end || track.call_end > source.size()) {
        return false;
    }
    return applyMaslPatches(source, {{track.call_start, track.call_end, formatMaslKeyframesCall(std::move(new_stops))}});
}

MaslInsertResult insertStarterKeyframeTrack(std::string& source,
                                            const std::string& var_name,
                                            const std::string& active_shot_name) {
    const std::string safe_var = var_name.empty() ? "anim_val" : var_name;
    const std::string stmt = "let " + safe_var + " = keyframes(0s: 0, 1s: 1 ease quad_out, 2s: 0.5 ease cubic_inout)";
    return insertAtTopOfActiveShot(source, stmt, active_shot_name);
}

std::vector<MaslBezierCall> parseMaslBezierCalls(const std::string& source) {
    std::vector<MaslBezierCall> out;
    std::size_t i = 0u;
    while (i < source.size()) {
        if (skipComment(source, i)) continue;
        if (source[i] == '"') {
            i = skipString(source, i);
            continue;
        }
        if (isIdentStart(source[i])) {
            const std::size_t id_s = i;
            while (i < source.size() && isIdentChar(source[i])) ++i;
            if (std::string_view(source.data() + id_s, i - id_s) != "cubic_bezier") continue;
            std::size_t p = i;
            while (p < source.size() && isSpace(source[p])) ++p;
            if (p >= source.size() || source[p] != '(') continue;
            const std::size_t rp = findMatchingDelim(source, p, '(', ')');
            if (rp == std::string::npos) continue;

            std::vector<std::string> args;
            std::size_t arg_s = p + 1u;
            int depth = 0;
            for (std::size_t j = p + 1u; j < rp; ++j) {
                if (skipComment(source, j)) continue;
                if (source[j] == '"') { j = skipString(source, j); --j; continue; }
                if (source[j] == '(') ++depth;
                else if (source[j] == ')' && depth > 0) --depth;
                else if (source[j] == ',' && depth == 0) {
                    args.push_back(trimCopy(std::string_view(source.data() + arg_s, j - arg_s)));
                    arg_s = j + 1u;
                }
            }
            args.push_back(trimCopy(std::string_view(source.data() + arg_s, rp - arg_s)));

            if (args.size() == 5u) {
                float x1 = 0.0f, y1 = 0.0f, x2 = 0.0f, y2 = 0.0f;
                if (parseFloatExact(args[1], x1) && parseFloatExact(args[2], y1) &&
                    parseFloatExact(args[3], x2) && parseFloatExact(args[4], y2)) {
                    MaslBezierCall bz{};
                    bz.line = countLinesUpTo(source, id_s);
                    bz.label = inferLabelBeforeCall(source, id_s, "bezier", bz.line);
                    bz.call_start = id_s;
                    bz.call_end = rp + 1u;
                    bz.t_expr = args[0];
                    bz.x1 = x1;
                    bz.y1 = y1;
                    bz.x2 = x2;
                    bz.y2 = y2;
                    out.push_back(std::move(bz));
                }
            }
            i = rp + 1u;
            continue;
        }
        ++i;
    }
    return out;
}

bool patchMaslBezierCall(std::string& source,
                         const MaslBezierCall& call,
                         float x1,
                         float y1,
                         float x2,
                         float y2) {
    if (call.call_start >= call.call_end || call.call_end > source.size()) return false;
    x1 = std::clamp(x1, 0.0f, 1.0f);
    x2 = std::clamp(x2, 0.0f, 1.0f);
    y1 = std::clamp(y1, -0.5f, 1.5f);
    y2 = std::clamp(y2, -0.5f, 1.5f);
    const std::string rep = "cubic_bezier(" + call.t_expr + ", " +
                            formatCompact4(x1) + ", " + formatCompact4(y1) + ", " +
                            formatCompact4(x2) + ", " + formatCompact4(y2) + ")";
    return applyMaslPatches(source, {{call.call_start, call.call_end, rep}});
}

MaslInsertResult insertStarterBezier(std::string& source,
                                     const std::string& var_name,
                                     const std::string& active_shot_name) {
    const std::string safe_var = var_name.empty() ? "curve_val" : var_name;
    const std::string stmt = "let " + safe_var + " = cubic_bezier(clamp(time / 1.5, 0.0, 1.0), 0.22, 1, 0.36, 1)";
    return insertAtTopOfActiveShot(source, stmt, active_shot_name);
}

} // namespace melovio::state

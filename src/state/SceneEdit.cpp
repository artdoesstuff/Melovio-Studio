#include "SceneEdit.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace melovio::state {

using namespace source_detail;

namespace {
constexpr std::size_t npos = std::string::npos;

bool blank(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }
bool letter(char c) { return inWord(c) && std::isdigit(static_cast<unsigned char>(c)) == 0; }

// ---------------------------------------------------------------- Reading

class Reader {
public:
    explicit Reader(std::string_view text) : text_(text), code_(onlyCode(text)) {}

    std::vector<SceneItem> read() {
        body(0u, -1, 0);
        return std::move(items_);
    }

private:
    std::size_t skip(std::size_t k) const { while (k < code_.size() && blank(code_[k])) ++k; return k; }
    std::size_t wordEnd(std::size_t k) const { while (k < code_.size() && inWord(code_[k])) ++k; return k; }

    /// A name or a "name in quotes" behind `k`, which moves behind it.
    std::string name(std::size_t& k) const {
        std::size_t q = k;
        while (q < text_.size() && blank(text_[q])) ++q;
        if (q < text_.size() && text_[q] == '"') {
            const auto close = text_.find_first_of("\"\n", q + 1u);
            if (close == npos || text_[close] == '\n') return {};
            k = close + 1u;
            return std::string(text_.substr(q + 1u, close - q - 1u));
        }
        const std::size_t from = skip(k);
        if (from >= code_.size() || !letter(code_[from])) return {};
        k = wordEnd(from);
        return code_.substr(from, k - from);
    }

    int add(const char* kind, std::size_t begin, int parent) {
        SceneItem it;
        it.kind = kind;
        it.begin = it.end = begin;
        it.parent = parent;
        for (; counted_ < begin; ++counted_) if (code_[counted_] == '\n') ++line_;
        it.line = line_;
        items_.push_back(std::move(it));
        return static_cast<int>(items_.size()) - 1;
    }
    SceneItem& at(int i) { return items_[static_cast<std::size_t>(i)]; }

    /// "name: value" at `k`, which moves behind it. False if there is no colon.
    bool field(int item, std::size_t& k) {
        const std::size_t end = wordEnd(k), colon = skip(end);
        if (colon >= code_.size() || code_[colon] != ':') return false;
        const std::size_t stop = valueEnd(code_, skip(colon + 1u));
        auto f = readField(text_, code_, code_.substr(k, end - k), colon + 1u, stop);
        readRange(text_, f);
        at(item).fields.push_back(std::move(f));
        k = std::max(stop, colon + 1u);
        return true;
    }

    /// What is between braces, up to and with the "}".
    std::size_t body(std::size_t k, int parent, int depth) {
        static constexpr std::array<std::string_view, 4> kBoxes = {"scene", "object", "group", "post"};
        static constexpr std::array<std::string_view, 10> kLeaves = {"place", "light", "camera3d", "sky", "fog", "material", "emitter", "physics", "spring", "kick"};
        while (k < code_.size()) {
            if (code_[k] == '}') return k + 1u;
            if (code_[k] == '{') {
                if (depth <= 90) { k = body(k + 1u, parent, depth + 1); continue; }
                for (int open = 0; k < code_.size(); ++k) {         // no scene is this deep, and the stack has an end
                    if (code_[k] == '{') ++open;
                    else if (code_[k] == '}' && --open == 0) { ++k; break; }
                }
                continue;
            }
            if (!letter(code_[k])) { ++k; continue; }
            const std::size_t begin = k, end = wordEnd(k);
            const std::string word = code_.substr(begin, end - begin);
            const std::size_t next = skip(end);
            const char after = next < code_.size() ? code_[next] : '\0';
            if (after == ':') { if (parent < 0 || !field(parent, k)) k = next + 1u; continue; }
            if (word == "import" || depth > 90) { k = end; continue; }

            const auto box = std::find(kBoxes.begin(), kBoxes.end(), word);
            const auto leaf = std::find(kLeaves.begin(), kLeaves.end(), word);
            if (box != kBoxes.end() || leaf != kLeaves.end()) {
                const int me = add(word.c_str(), begin, parent);
                k = end;
                at(me).name = name(k);
                if (word == "spring" && !at(me).name.empty()) if (const std::string other = name(k); !other.empty()) at(me).name += " " + other;
                at(me).end = k;
                const std::size_t brace = skip(k);
                if (brace >= code_.size() || code_[brace] != '{') continue;
                at(me).open = brace + 1u;
                if (box != kBoxes.end()) k = body(brace + 1u, me, depth + 1);
                else {
                    k = brace + 1u;
                    while (k < code_.size() && code_[k] != '}') if (!letter(code_[k]) || !field(me, k)) ++k;
                    k = std::min(k + 1u, code_.size());
                }
                at(me).end = k;
                continue;
            }
            if (after != '(' && after != '{') { k = end; continue; }
            const int me = add(parent >= 0 && at(parent).kind == "post" ? "effect" : "shape", begin, parent);
            at(me).name = word;
            k = next;
            if (after == '(') { k = arguments(me, next + 1u); at(me).end = k; k = skip(k); }
            if (k < code_.size() && code_[k] == '{') {
                at(me).open = k + 1u;
                k = body(k + 1u, me, depth + 1);
                at(me).end = k;
            } else k = at(me).end;
        }
        return k;
    }

    /// "size: (1, 2, 1), 0.1)". Arguments without a name get the one that they stand for.
    std::size_t arguments(int item, std::size_t k) {
        const auto named = [&](std::size_t i) -> std::string {
            static const std::vector<std::pair<std::string_view, std::vector<const char*>>> kOrder = {
                {"sphere", {"r"}}, {"cylinder", {"r", "h"}}, {"torus", {"major", "minor"}}, {"cone", {"r", "h"}}, {"capsule", {"h", "r"}},
                {"plane", {"y"}}, {"octahedron", {"r"}}, {"hex_prism", {"r", "h"}}, {"tri_prism", {"r", "h"}}, {"capped_cone", {"r1", "r2", "h"}},
                {"round_cone", {"r1", "r2", "h"}}, {"link", {"length", "major", "minor"}}, {"circle", {"r"}}, {"rect", {"w", "h"}},
                {"polygon", {"r", "sides"}}, {"star", {"r", "points", "inner"}}, {"extrude", {"h"}}, {"revolve", {"offset"}},
                {"twist", {"k"}},
                {"grain", {"amount"}}, {"posterize", {"levels"}}, {"threshold", {"threshold", "softness"}}, {"blur", {"radius"}}, {"letterbox", {"aspect"}},
                {"bloom", {"threshold", "intensity", "radius"}}, {"vignette", {"strength", "power"}}, {"contrast", {"amount"}}, {"zoom_blur", {"strength"}},
                {"glitch", {"amount", "seed", "bands"}}, {"dof", {"focus", "range", "blur"}}, {"depth_glow", {"strength", "near", "far"}}, {"bend", {"k"}}, {"displace", {"amp", "freq"}}, {"noise", {"amp", "freq"}}};
            for (const auto& [shape, names] : kOrder) if (shape == items_[static_cast<std::size_t>(item)].name && i < names.size()) return names[i];
            return i < 3u ? std::string(1u, "xyz"[i]) : std::to_string(i + 1u);
        };
        int depth = 0;
        std::size_t from = k, count = 0u;
        for (; k < code_.size(); ++k) {
            const char c = code_[k];
            if (c == '(') ++depth;
            const bool last = c == ')' && depth == 0;
            if (c == ')' && !last) --depth;
            if (c == '{' || c == '}') return k;           // not closed yet
            if (!last && (c != ',' || depth > 0)) continue;
            std::size_t a = skip(from);
            if (a < k) {
                const std::size_t e = wordEnd(a), colon = skip(e);
                std::string key = named(count);
                if (letter(code_[a]) && colon < k && code_[colon] == ':') { key = code_.substr(a, e - a); a = colon + 1u; }
                at(item).fields.push_back(readField(text_, code_, std::move(key), a, k));
                ++count;
            }
            if (last) return k + 1u;
            from = k + 1u;
        }
        return k;
    }

    std::string_view text_;
    std::string code_;
    std::vector<SceneItem> items_;
    std::size_t counted_ = 0u;
    int line_ = 1;
};

// ---------------------------------------------------------------- Computing

class Calculator {
public:
    Calculator(std::string_view s, const SceneClock& clock) : s_(s), clock_(clock) {}
    bool run(float& out) {
        out = static_cast<float>(sum());
        space();
        return ok_ && i_ == s_.size() && std::isfinite(out);
    }

private:
    void space() { while (i_ < s_.size() && blank(s_[i_])) ++i_; }
    bool take(char c) { space(); if (i_ < s_.size() && s_[i_] == c) { ++i_; return true; } return false; }
    double sum() {
        double v = product();
        for (;;) {
            if (take('+')) v += product();
            else if (take('-')) v -= product();
            else return v;
        }
    }
    static double wrapped(double a, double b) { return a - b * std::floor(a / b); }
    double product() {
        double v = signedValue();
        for (;;) {
            if (take('*')) v *= signedValue();
            else if (take('/')) v /= signedValue();
            else if (take('%')) v = wrapped(v, signedValue());
            else return v;
        }
    }
    double signedValue() {
        if (++depth_ > 200) { ok_ = false; return 0.0; }
        double v = 0.0;
        if (take('-')) v = -signedValue();
        else if (take('+')) v = signedValue();
        else v = value();
        --depth_;
        return v;
    }
    static double random(double n) { const double x = std::sin(n * 127.1 + 11.7) * 43758.5453; return x - std::floor(x); }
    double value() {
        space();
        if (!ok_ || i_ >= s_.size()) { ok_ = false; return 0.0; }
        if (take('(')) { const double v = sum(); if (!take(')')) ok_ = false; return v; }
        const std::size_t from = i_;
        if (!letter(s_[i_])) {
            while (i_ < s_.size() && (std::isdigit(static_cast<unsigned char>(s_[i_])) || s_[i_] == '.')) ++i_;
            if (i_ == from) { ok_ = false; return 0.0; }
            return std::strtod(std::string(s_.substr(from, i_ - from)).c_str(), nullptr);
        }
        while (i_ < s_.size() && inWord(s_[i_])) ++i_;
        const std::string_view id = s_.substr(from, i_ - from);
        if (!take('(')) {
            if (id == "time" || id == "global_time") return clock_.time;
            if (id == "beat") return clock_.beat;
            if (id == "audio") return clock_.audio;
            if (id == "bass") return clock_.bass;
            if (id == "mid") return clock_.mid;
            if (id == "high") return clock_.high;
            if (id == "pi") return 3.14159265;
            ok_ = false;
            return 0.0;
        }
        std::array<double, 3> a{};
        std::size_t n = 0u;
        do { const double v = sum(); if (n < a.size()) a[n] = v; ++n; } while (ok_ && take(','));
        if (!take(')')) ok_ = false;
        const auto clamp = [](double v, double lo, double hi) { return std::min(std::max(v, lo), hi); };
        if (id == "sin") return std::sin(a[0]);
        if (id == "cos") return std::cos(a[0]);
        if (id == "tan") return std::tan(a[0]);
        if (id == "abs") return std::fabs(a[0]);
        if (id == "sqrt") return std::sqrt(a[0]);
        if (id == "exp") return std::exp(a[0]);
        if (id == "floor") return std::floor(a[0]);
        if (id == "ceil") return std::ceil(a[0]);
        if (id == "fract") return a[0] - std::floor(a[0]);
        if (id == "sign") return a[0] > 0.0 ? 1.0 : a[0] < 0.0 ? -1.0 : 0.0;
        if (id == "hash") return random(a[0]);
        if (id == "noise") {
            const double i = std::floor(a[0]), f = a[0] - i, w = f * f * (3.0 - 2.0 * f);
            return random(i) * (1.0 - w) + random(i + 1.0) * w;
        }
        if (id == "pow" && n == 2u) return std::pow(a[0], a[1]);
        if (id == "mod" && n == 2u) return wrapped(a[0], a[1]);
        if (id == "min" && n == 2u) return std::min(a[0], a[1]);
        if (id == "max" && n == 2u) return std::max(a[0], a[1]);
        if (id == "clamp" && n == 3u) return clamp(a[0], a[1], a[2]);
        if (id == "mix" && n == 3u) return a[0] + (a[1] - a[0]) * a[2];
        if (id == "smoothstep" && n == 3u) { const double x = clamp((a[2] - a[0]) / (a[1] - a[0]), 0.0, 1.0); return x * x * (3.0 - 2.0 * x); }
        ok_ = false;
        return 0.0;
    }

    std::string_view s_;
    const SceneClock& clock_;
    std::size_t i_ = 0u;
    int depth_ = 0;
    bool ok_ = true;
};

// The shader turns points with rot2(y) in xz, rot2(x) in yz and rot2(z) in xy to get into an object. This goes either way.
void turnPair(float& a, float& b, float degrees, bool out) {
    const float r = degrees * 3.14159265f / 180.0f, c = std::cos(r), s = out ? -std::sin(r) : std::sin(r);
    const float a2 = c * a + s * b, b2 = -s * a + c * b;
    a = a2;
    b = b2;
}
Vec3 turned(Vec3 p, const Vec3& rot, bool out) {
    if (!out) { turnPair(p[0], p[2], rot[1], false); turnPair(p[1], p[2], rot[0], false); turnPair(p[0], p[1], rot[2], false); }
    else { turnPair(p[0], p[1], rot[2], true); turnPair(p[1], p[2], rot[0], true); turnPair(p[0], p[2], rot[1], true); }
    return p;
}

// ---------------------------------------------------------------- Writing

std::string vectorText(const Vec3& v) { return "(" + sourceNumber(v[0]) + ", " + sourceNumber(v[1]) + ", " + sourceNumber(v[2]) + ")"; }

std::size_t lineStart(std::string_view s, std::size_t k) { while (k > 0u && s[k - 1u] != '\n') --k; return k; }
std::string indentAt(std::string_view s, std::size_t k) {
    const std::size_t from = lineStart(s, k);
    std::size_t to = from;
    while (to < s.size() && (s[to] == ' ' || s[to] == '\t')) ++to;
    return std::string(s.substr(from, to - from));
}

/// Takes the whole lines if nothing else is on them.
std::pair<std::size_t, std::size_t> wholeLines(const std::string& text, std::size_t begin, std::size_t end) {
    const std::size_t from = lineStart(text, begin);
    std::size_t to = end;
    while (to < text.size() && (text[to] == ' ' || text[to] == '\t' || text[to] == ';' || text[to] == ',' || text[to] == '\r')) ++to;
    if (!std::all_of(text.begin() + static_cast<std::ptrdiff_t>(from), text.begin() + static_cast<std::ptrdiff_t>(begin), blank)) return {begin, end};
    if (to < text.size() && text[to] != '\n') return {begin, end};
    return {from, std::min(to + 1u, text.size())};
}

/// Adds lines at the end of the scene { }. Returns where they begin, or npos.
std::size_t appendToScene(std::string& text, const std::vector<std::string>& lines) {
    const auto items = readScene(text);
    const auto scene = std::find_if(items.begin(), items.end(), [](const SceneItem& i) { return i.kind == "scene" && i.open != npos; });
    if (scene == items.end() || scene->end == 0u || text[scene->end - 1u] != '}') return npos;
    const std::size_t brace = scene->end - 1u;
    const std::string indent = indentAt(text, scene->begin);
    std::string chunk;
    for (const auto& l : lines) chunk += l.empty() ? "\n" : indent + "  " + l + "\n";
    const std::size_t from = lineStart(text, brace);
    if (from > scene->open && std::all_of(text.begin() + static_cast<std::ptrdiff_t>(from), text.begin() + static_cast<std::ptrdiff_t>(brace), blank)) {
        text.insert(from, chunk);
        return from;
    }
    text.insert(brace, "\n" + chunk + indent);
    return brace + 1u;
}

int itemFrom(const std::string& text, std::size_t begin, std::string_view kind) {
    const auto items = readScene(text);
    for (std::size_t i = 0u; i < items.size(); ++i) if (items[i].begin >= begin && items[i].kind == kind) return static_cast<int>(i);
    return -1;
}

/// "cube" gives "cube_1", or the next number that is free.
std::string freeName(const std::vector<SceneItem>& items, const std::string& base) {
    for (int n = 1;; ++n) {
        const std::string name = base + "_" + std::to_string(n);
        if (std::none_of(items.begin(), items.end(), [&](const SceneItem& i) { return i.name == name; })) return name;
    }
}
std::string withoutNumber(const std::string& name) {
    const auto cut = name.find_last_not_of("0123456789");
    return cut != npos && cut + 1u < name.size() && cut > 0u && name[cut] == '_' ? name.substr(0u, cut) : name;
}
/// Written by addSceneShape for one place.
bool madeHere(const std::string& name) {
    const std::string base = withoutNumber(name);
    return base != name && std::any_of(sceneShapes().begin(), sceneShapes().end(), [&](const SceneShape& s) { return base == s.id; });
}

/// The name of an item as it stands in the text, with its quotes.
std::pair<std::size_t, std::size_t> nameSpan(const std::string& text, const SceneItem& item) {
    std::size_t k = item.begin + item.kind.size();
    while (k < text.size() && blank(text[k])) ++k;
    return {k, k + item.name.size() + (k < text.size() && text[k] == '"' ? 2u : 0u)};
}

std::size_t placesOf(const std::vector<SceneItem>& items, const std::string& object) {
    return static_cast<std::size_t>(std::count_if(items.begin(), items.end(), [&](const SceneItem& i) { return i.kind == "place" && i.name == object; }));
}
} // namespace

std::vector<SceneItem> readScene(std::string_view text) { return Reader(text).read(); }

bool evalSceneExpression(std::string_view text, const SceneClock& clock, float& out) { return Calculator(text, clock).run(out); }

Vec3 sceneVector(const std::string& text, const SceneItem& item, std::string_view field, const Vec3& otherwise, const SceneClock& clock) {
    const SourceField* f = item.field(field);
    if (!f || f->parts.empty()) return otherwise;
    Vec3 v = otherwise;
    for (std::size_t i = 0u; i < v.size(); ++i) {
        const auto& p = f->parts[f->parts.size() == 1u ? 0u : std::min(i, f->parts.size() - 1u)];
        float x = p.value;
        if (p.number || evalSceneExpression(std::string_view(text).substr(p.begin, p.end - p.begin), clock, x)) v[i] = x;
    }
    return v;
}

Vec3 sceneTurned(const Vec3& p, const Vec3& rot) { return turned(p, rot, true); }

Vec3 scenePosition(const std::string& text, const std::vector<SceneItem>& items, int index, const SceneClock& clock) {
    Vec3 p{};
    for (int i = index; i >= 0; i = items[static_cast<std::size_t>(i)].parent) {
        const auto& it = items[static_cast<std::size_t>(i)];
        if (it.kind != "group" && i != index) continue;
        if (i != index) {
            const Vec3 scale = sceneVector(text, it, "scale", {1.0f, 1.0f, 1.0f}, clock);
            for (std::size_t c = 0u; c < 3u; ++c) p[c] *= std::max(std::fabs(scale[c]), 0.001f);
            p = turned(p, sceneVector(text, it, "rot", {}, clock), true);
        }
        const Vec3 pos = sceneVector(text, it, "pos", {}, clock);
        for (std::size_t c = 0u; c < 3u; ++c) p[c] += pos[c];
    }
    return p;
}

Vec3 sceneDirectionInside(const std::string& text, const std::vector<SceneItem>& items, int index, const Vec3& world, const SceneClock& clock) {
    std::vector<int> around;
    for (int i = items[static_cast<std::size_t>(index)].parent; i >= 0; i = items[static_cast<std::size_t>(i)].parent)
        if (items[static_cast<std::size_t>(i)].kind == "group") around.push_back(i);
    Vec3 d = world;
    for (auto i = around.rbegin(); i != around.rend(); ++i) {
        const auto& it = items[static_cast<std::size_t>(*i)];
        d = turned(d, sceneVector(text, it, "rot", {}, clock), false);
        const Vec3 scale = sceneVector(text, it, "scale", {1.0f, 1.0f, 1.0f}, clock);
        for (std::size_t c = 0u; c < 3u; ++c) d[c] /= std::max(std::fabs(scale[c]), 0.001f);
    }
    return d;
}

std::string shiftedExpression(std::string_view expression, float by) {
    std::string s(expression);
    while (!s.empty() && blank(s.back())) s.pop_back();
    while (!s.empty() && blank(s.front())) s.erase(0u, 1u);
    const auto number = [](std::string_view t, float& v) {
        if (t.empty() || !std::all_of(t.begin(), t.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)) || c == '.'; })) return false;
        v = std::strtof(std::string(t).c_str(), nullptr);
        return true;
    };
    float v = 0.0f;
    if (number(s, v)) return sourceNumber(v + by);
    if (s.size() > 1u && s[0] == '-' && number(std::string_view(s).substr(1u), v)) return sourceNumber(by - v);

    const std::string code = onlyCode(s);
    int depth = 0;
    std::size_t last = npos;            // the last + or - that is outside of parentheses and joins two values
    bool simple = true;
    char before = '\0';
    for (std::size_t i = 0u; i < code.size(); ++i) {
        const char c = code[i];
        if (c == '(' || c == '[') ++depth;
        else if (c == ')' || c == ']') --depth;
        else if (depth == 0 && (c == '+' || c == '-') && (before == ')' || before == ']' || before == '.' || inWord(before))) last = i;
        if (depth == 0 && std::string_view("<>=?&|:,").find(c) != std::string_view::npos) simple = false;    // "0 -> 5 over ..."
        if (!blank(c)) before = c;
    }
    if (!simple) { s = "(" + s + ")"; last = npos; }
    if (last != npos) {
        std::size_t n = last + 1u;
        while (n < s.size() && blank(s[n])) ++n;
        if (number(std::string_view(s).substr(n), v)) {
            by += s[last] == '-' ? -v : v;
            s.erase(last);
            while (!s.empty() && blank(s.back())) s.pop_back();
        }
    }
    const std::string amount = sourceNumber(std::fabs(by));
    if (amount == "0.0") return s;
    return s + (by < 0.0f ? " - " : " + ") + amount;
}

void setSceneField(std::string& text, const SceneItem& item, std::string_view field, const std::string& value) {
    if (const auto* f = item.field(field)) { patchSource(text, f->begin, f->end, value); return; }
    if (item.kind == "shape") return;
    const std::string setting = std::string(field) + ": " + value;
    if (item.open == npos) { text.insert(item.end, " { " + setting + " }"); return; }
    if (item.end <= item.open || text[item.end - 1u] != '}') return;            // still being typed
    const std::size_t brace = item.end - 1u;
    // Groups have things inside; their own settings come first.
    std::size_t last = item.open;
    if (item.kind == "group") { for (const auto& f : item.fields) last = std::max(last, f.end); }
    else {
        const std::string code = onlyCode(text);
        last = brace;
        while (last > item.open && blank(code[last - 1u])) --last;
    }
    const bool empty = last == item.open;
    const std::size_t line = std::min(text.find('\n', last), text.size());
    if (line > brace) {                                                         // "{ pos: (0, 1, 0) }"
        const bool comma = !empty && text[last - 1u] != ',' && text[last - 1u] != ';';
        text.insert(last, (comma ? ", " : " ") + setting + (empty && !blank(text[last]) ? " " : ""));
        return;
    }
    const bool own_line = !empty && lineStart(text, last) > item.open;
    const std::string indent = own_line ? indentAt(text, last) : indentAt(text, item.begin) + "  ";
    text.insert(line, "\n" + indent + setting);
}

namespace {
void changeVector(std::string& text, const SceneItem& item, std::string_view field, const Vec3& otherwise, const Vec3& by, bool multiply) {
    const SourceField* f = item.field(field);
    const auto changed = [&](const SourceField::Part& p, std::size_t c) {
        if (multiply && p.number) return sourceNumber(p.value * by[c]);
        const std::string written = text.substr(p.begin, p.end - p.begin);
        return multiply ? "(" + written + ") * " + sourceNumber(by[c]) : shiftedExpression(written, by[c]);
    };
    if (!f || f->parts.empty()) {
        Vec3 v = otherwise;
        for (std::size_t c = 0u; c < 3u; ++c) v[c] = multiply ? v[c] * by[c] : v[c] + by[c];
        setSceneField(text, item, field, vectorText(v));
        return;
    }
    if (f->parts.size() < 3u) {
        const auto& p = f->parts[0];
        if (by[0] == by[1] && by[1] == by[2]) { patchSource(text, p.begin, p.end, changed(p, 0u)); return; }
        patchSource(text, f->begin, f->end, "(" + changed(p, 0u) + ", " + changed(p, 1u) + ", " + changed(p, 2u) + ")");
        return;
    }
    for (std::size_t c = 3u; c-- > 0u;) {                                       // from behind, so that the places in front stay right
        if (by[c] == (multiply ? 1.0f : 0.0f)) continue;
        const auto p = f->parts[c];
        patchSource(text, p.begin, p.end, changed(p, c));
    }
}
} // namespace

void shiftSceneVector(std::string& text, const SceneItem& item, std::string_view field, const Vec3& by, float otherwise) {
    changeVector(text, item, field, {otherwise, otherwise, otherwise}, by, false);
}
void growSceneItem(std::string& text, const SceneItem& item, const Vec3& by) {
    const bool body = item.field("body") != nullptr;
    const std::size_t begin = item.begin;
    changeVector(text, item, "scale", {1.0f, 1.0f, 1.0f}, by, true);
    if (!body) return;
    // What falls has a size of its own, which has to match what is seen.
    for (const auto& now : readScene(text)) {
        if (now.begin != begin) continue;
        const float most = std::max({std::abs(by[0]), std::abs(by[1]), std::abs(by[2])});
        if (now.field("size")) changeVector(text, now, "size", {1.0f, 1.0f, 1.0f}, by, true);
        else if (now.field("r")) changeVector(text, now, "r", {0.5f, 0.5f, 0.5f}, {most, most, most}, true);
        return;
    }
}

const std::vector<SceneShape>& sceneShapes() {
    static const std::vector<SceneShape> kShapes = {
        {"cube", "Cube", "Shapes", "material look { color: #38D9C8, style: pbr }\nbox(size: (1.0, 1.0, 1.0), round: 0.04)", 0.5f},
        {"ball", "Ball", "Shapes", "material look { color: #9678FF, style: pbr }\nsphere(r: 0.5)", 0.5f},
        {"cylinder", "Cylinder", "Shapes", "material look { color: #F2B84B, style: pbr }\ncylinder(r: 0.4, h: 1.0)", 0.5f},
        {"cone", "Cone", "Shapes", "material look { color: #F25F82, style: pbr }\ncone(r: 0.5, h: 1.0)", 0.5f},
        {"capsule", "Capsule", "Shapes", "material look { color: #5AA8FF, style: pbr }\ncapsule(h: 0.6, r: 0.25)", 0.55f},
        {"ring", "Ring", "Shapes", "material look { color: #F2B84B, style: metal, metallic: 0.8, roughness: 0.3 }\nrotate(90, 0, 0) {\n  torus(major: 0.5, minor: 0.14)\n}", 0.64f},
        {"egg", "Egg", "Shapes", "material look { color: #ECEFF5, style: matte }\nellipsoid(size: (0.75, 1.0, 0.75))", 0.5f},
        {"gem", "Gem", "Shapes", "material look { color: #38D9C8, style: glass, glow: 0.3 }\noctahedron(r: 0.6)", 0.6f},
        {"wedge", "Wedge", "Shapes", "material look { color: #4FD18B, style: pbr }\nrotate(90, 0, 0) {\n  tri_prism(r: 0.6, h: 0.6)\n}", 0.3f},
        {"hexagon", "Hexagon", "Shapes", "material look { color: #5AA8FF, style: pbr }\nhex_prism(r: 0.5, h: 0.4)", 0.2f},
        {"star", "Star", "Shapes", "material look { color: #F2B84B, style: toon, glow: 0.4 }\nextrude(h: 0.2) {\n  star(r: 0.6, points: 5, inner: 0.45)\n}", 0.5f},
        {"chain_link", "Chain link", "Shapes", "material look { color: #C8D0E0, style: metal, metallic: 0.9, roughness: 0.25 }\nlink(length: 0.5, major: 0.28, minor: 0.08)", 0.61f},
        {"tree", "Tree", "Ready-made", "material bark { color: #7A5236, style: matte }\nmaterial leaf { color: #3FA66A, style: toon }\ntranslate(0, 0.25, 0) {\n  cylinder(r: 0.09, h: 0.5, mat: bark)\n}\n"
                                     "translate(0, 0.8, 0) {\n  cone(r: 0.5, h: 0.8, mat: leaf)\n}\ntranslate(0, 1.2, 0) {\n  cone(r: 0.38, h: 0.7, mat: leaf)\n}", 0.0f},
        {"rock", "Rock", "Ready-made", "material stone { color: #8A90A0, style: matte }\nnoise(amp: 0.12, freq: 3.5) {\n  ellipsoid(size: (1.1, 0.8, 0.9))\n}", 0.28f},
        {"mushroom", "Mushroom", "Ready-made", "material stem { color: #ECE4D4, style: matte }\nmaterial cap { color: #E5484D, style: toon }\ntranslate(0, 0.25, 0) {\n  cylinder(r: 0.1, h: 0.5, mat: stem)\n}\n"
                                             "translate(0, 0.5, 0) {\n  ellipsoid(size: (0.8, 0.45, 0.8), mat: cap)\n}", 0.0f},
        {"planet", "Planet", "Ready-made", "material ground { color: #9678FF, style: pbr }\nmaterial band { color: #F2B84B, style: emissive }\nsphere(r: 0.5, mat: ground)\nrotate(18, 0, 12) {\n  scale(1.0, 0.15, 1.0) {\n    torus(major: 0.85, minor: 0.1, mat: band)\n  }\n}", 1.0f},
        {"crystals", "Crystals", "Ready-made", "material ice { color: #7FE7FF, style: glass, glow: 0.5 }\nscale(0.4, 1.3, 0.4) {\n  octahedron(r: 0.8)\n}\ntranslate(0.35, -0.3, 0.1) {\n  rotate(0, 0, -20) {\n    scale(0.4, 1.0, 0.4) {\n      octahedron(r: 0.6)\n    }\n  }\n}\n"
                                             "translate(-0.3, -0.35, 0.15) {\n  rotate(0, 0, 24) {\n    scale(0.4, 1.0, 0.4) {\n      octahedron(r: 0.5)\n    }\n  }\n}", 0.85f},
        {"floor", "Floor", "Ground", "material ground { color: #3A4050, style: matte }\nplane(y: 0.0)", 0.0f},
        {"wall", "Wall", "Ground", "material paint { color: #6B7488, style: matte }\nbox(size: (4.0, 2.4, 0.15))", 1.2f},
        {"platform", "Platform", "Ground", "material ground { color: #4A5266, style: matte }\ncylinder(r: 1.6, h: 0.2)", 0.1f},
    };
    return kShapes;
}

std::string emptyScene(const std::string& name) {
    return "// Add things with the Add button of the 3D view, or write them here.\n"
           "scene \"" + name + "\" {\n"
           "  sky { top: #1B2338, bottom: #59647E }\n"
           "  fog { color: #59647E, density: 0.02 }\n\n"
           "  camera3d main { pos: (3.0, 2.2, 5.0), target: (0.0, 0.5, 0.0), fov: 50 }\n"
           "  light sun { kind: directional, dir: (-0.5, 0.8, 0.4), color: #FFF4E0, intensity: 1.1 }\n"
           "}\n";
}

int addSceneShape(std::string& text, const SceneShape& shape, const Vec3& at) {
    const std::string name = freeName(readScene(text), shape.id);
    std::vector<std::string> lines = {"", "object \"" + name + "\" {"};
    const std::string body = shape.body;
    for (std::size_t from = 0u; from < body.size();) {
        const std::size_t to = std::min(body.find('\n', from), body.size());
        lines.push_back("  " + body.substr(from, to - from));
        from = to + 1u;
    }
    lines.emplace_back("}");
    lines.push_back("place " + name + " { pos: " + vectorText(at) + ", rot: (0.0, 0.0, 0.0), scale: (1.0, 1.0, 1.0) }");
    const std::size_t begin = appendToScene(text, lines);
    return begin == npos ? -1 : itemFrom(text, begin, "place");
}

int addSceneObject(std::string& text, const std::string& file, const std::string& object, const Vec3& at) {
    if (object.empty() || !std::all_of(object.begin(), object.end(), inWord) || !letter(object[0])) return -1;
    std::size_t begin = appendToScene(text, {"place " + object + " { pos: " + vectorText(at) + ", rot: (0.0, 0.0, 0.0), scale: (1.0, 1.0, 1.0) }"});
    if (begin == npos) return -1;
    const std::string line = "import \"" + file + "\"";
    if (text.find(line) == npos) {
        const auto items = readScene(text);
        const auto scene = std::find_if(items.begin(), items.end(), [](const SceneItem& i) { return i.kind == "scene"; });
        text.insert(lineStart(text, scene->begin), line + "\n");
        begin += line.size() + 1u;
    }
    return itemFrom(text, begin, "place");
}

int addSceneLight(std::string& text, bool lamp, const Vec3& at) {
    const std::string name = freeName(readScene(text), lamp ? "lamp" : "sun");
    const std::size_t begin = appendToScene(text, {"light " + name + (lamp ? " { kind: point, pos: " + vectorText(at) + ", color: #FFD9A0, intensity: 0.8 }"
                                                                           : " { kind: directional, dir: (0.6, 0.7, -0.3), color: #BFD4FF, intensity: 0.6 }")});
    return begin == npos ? -1 : itemFrom(text, begin, "light");
}

int sceneObjectOf(const std::vector<SceneItem>& items, int place) {
    if (place < 0 || static_cast<std::size_t>(place) >= items.size() || items[static_cast<std::size_t>(place)].kind != "place") return -1;
    for (std::size_t i = 0u; i < items.size(); ++i) if (items[i].kind == "object" && items[i].name == items[static_cast<std::size_t>(place)].name) return static_cast<int>(i);
    return -1;
}

const std::vector<SceneEmitter>& sceneEmitters() {
    static const std::vector<SceneEmitter> kEmitters = {
        {"sparks", "Sparks", "Fly up, fall and bounce", "rate: 80, life: (0.5, 1.2), speed: (1.5, 3.5), spread: 35, gravity: 6, floor: 0, bounce: 0.4, size: (0.02, 0.05), color: #FFD37A, color_end: #FF3B1F", {0.0f, 0.1f, 0.0f}},
        {"fire", "Fire", "Burns in its place", "area: (0.25, 0, 0.25), rate: 70, life: (0.5, 1), speed: (0.5, 1.1), spread: 14, gravity: -0.6, size: (0.12, 0.24), size_end: 0.02, color: #FFB347, color_end: #E5301F", {0.0f, 0.1f, 0.0f}},
        {"smoke", "Smoke", "Rises and spreads", "rate: 14, life: (2, 3.5), speed: (0.3, 0.6), spread: 16, gravity: -0.15, size: 0.2, size_end: 0.7, shape: glow, blend: normal, color: #8A93A850", {0.0f, 0.2f, 0.0f}},
        {"snow", "Snow", "Falls everywhere", "area: (5, 0, 5), rate: 90, life: (5, 7), speed: (0.5, 0.8), dir: (0, -1, 0), spread: 12, wind: (0.15, 0, 0), floor: 0, bounce: 0, size: (0.02, 0.045), shape: disc, blend: normal, color: #FFFFFF", {0.0f, 4.0f, 0.0f}},
        {"fireflies", "Fireflies", "Float through the air", "area: (2.5, 0.8, 2.5), rate: 10, life: (2.5, 4), speed: (0.1, 0.3), spread: 180, size: (0.03, 0.06), color: #C8FF6B", {0.0f, 1.0f, 0.0f}},
        {"burst", "Burst on the beat", "Bursts four times a bar", "burst: 50, every: 1 beat, life: (0.4, 0.9), speed: (1.5, 3), spread: 180, drag: 2, size: (0.03, 0.07), color: #7FE7FF, color_end: #9678FF", {0.0f, 1.0f, 0.0f}},
    };
    return kEmitters;
}

int addSceneEmitter(std::string& text, const SceneEmitter& emitter, const Vec3& at) {
    const std::string name = freeName(readScene(text), emitter.id);
    const std::size_t begin = appendToScene(text, {"emitter " + name + " { pos: " + vectorText({at[0] + emitter.rest[0], at[1] + emitter.rest[1], at[2] + emitter.rest[2]}) + ", " + emitter.settings + " }"});
    return begin == npos ? -1 : itemFrom(text, begin, "emitter");
}

int addSceneEffect(std::string& text, const std::string& effect) {
    const auto items = readScene(text);
    const auto post = std::find_if(items.begin(), items.end(), [](const SceneItem& i) { return i.kind == "post" && i.open != npos; });
    std::size_t begin = 0u;
    if (post == items.end()) begin = appendToScene(text, {"post {", "  " + effect, "}"});
    else {
        if (post->end == 0u || text[post->end - 1u] != '}') return -1;
        const std::size_t brace = post->end - 1u, line = lineStart(text, brace);
        const bool own_line = line > post->open && std::all_of(text.begin() + static_cast<std::ptrdiff_t>(line), text.begin() + static_cast<std::ptrdiff_t>(brace), blank);
        begin = own_line ? line : brace;
        text.insert(begin, own_line ? indentAt(text, post->begin) + "  " + effect + "\n" : " " + effect + " ");
    }
    return begin == npos ? -1 : itemFrom(text, begin, "effect");
}

namespace {
std::string bodyId(std::string& text, int place) {
    const auto items = readScene(text);
    const auto& it = items[static_cast<std::size_t>(place)];
    if (const auto* id = it.field("id")) return id->text;
    std::string name;
    for (int n = 1; name.empty(); ++n) {
        const std::string wanted = withoutNumber(it.name) + "_" + std::to_string(n);
        if (std::none_of(items.begin(), items.end(), [&](const SceneItem& i) { const auto* f = i.field("id"); return f && f->text == wanted; })) name = wanted;
    }
    setSceneField(text, it, "id", name);
    return name;
}
std::string unquoted(std::string s) { s.erase(std::remove(s.begin(), s.end(), '"'), s.end()); return s; }
} // namespace

bool makeSceneBody(std::string& text, int place, const std::string& shape, const SceneClock& clock) {
    auto items = readScene(text);
    if (place < 0 || static_cast<std::size_t>(place) >= items.size() || items[static_cast<std::size_t>(place)].kind != "place") return false;
    for (int i = items[static_cast<std::size_t>(place)].parent; i >= 0; i = items[static_cast<std::size_t>(i)].parent) if (items[static_cast<std::size_t>(i)].kind == "group") return false;
    const auto it = [&] { return readScene(text)[static_cast<std::size_t>(place)]; };
    if (const auto* body = it().field("body")) {
        if (!shape.empty()) patchSource(text, body->begin, body->end, shape);
        return true;
    }

    // How large it is: what its object is made of, if that is a single shape, times its own size.
    Vec3 size{1.0f, 1.0f, 1.0f};
    std::string looks = "box";
    if (const int object = sceneObjectOf(items, place); object >= 0) {
        int shapes = 0;
        for (std::size_t i = static_cast<std::size_t>(object) + 1u; i < items.size() && items[i].begin < items[static_cast<std::size_t>(object)].end; ++i) {
            if (items[i].kind != "shape") continue;
            if (items[i].name == "plane") return false;             // it has no end
            if (++shapes > 1) continue;
            const float r = sceneVector(text, items[i], "r", {0.5f, 0.5f, 0.5f}, clock)[0];
            if (items[i].name == "sphere" || items[i].name == "octahedron") { looks = "ball"; size = {r * 2.0f, r * 2.0f, r * 2.0f}; }
            else if (items[i].name == "box" || items[i].name == "rounded_box" || items[i].name == "ellipsoid") size = sceneVector(text, items[i], "size", size, clock);
            else if (items[i].name == "cylinder" || items[i].name == "cone") size = {r * 2.0f, sceneVector(text, items[i], "h", {1.0f, 1.0f, 1.0f}, clock)[0], r * 2.0f};
        }
        if (shapes != 1) { looks = "box"; size = {1.0f, 1.0f, 1.0f}; }
    }
    const std::string before = text;
    setSceneMotion(text, place, SceneMotion::Still, clock);
    const Vec3 scale = sceneVector(text, it(), "scale", {1.0f, 1.0f, 1.0f}, clock);
    for (std::size_t c = 0u; c < 3u; ++c) size[c] = std::max(0.02f, std::fabs(size[c] * scale[c]));
    for (const char* field : {"pos", "rot"})        // still computed with something that only the shader knows
        if (const auto now = it(); const auto* f = now.field(field)) for (const auto& p : f->parts) if (!p.number) { text = before; return false; }
    if (!it().field("pos")) setSceneField(text, it(), "pos", vectorText({0.0f, size[1] * 0.5f, 0.0f}));
    const std::string kind = shape.empty() ? looks : shape;
    setSceneField(text, it(), "body", kind);
    if (!it().field("size") && !it().field("r")) {
        if (kind == "ball") setSceneField(text, it(), "r", sourceNumber(std::max({size[0], size[1], size[2]}) * 0.5f));
        else setSceneField(text, it(), "size", vectorText(size));
    }
    if (!it().field("bounce")) setSceneField(text, it(), "bounce", "0.4");

    items = readScene(text);
    if (std::any_of(items.begin(), items.end(), [](const SceneItem& i) { return i.kind == "physics"; })) return true;
    const auto scene = std::find_if(items.begin(), items.end(), [](const SceneItem& i) { return i.kind == "scene" && i.open != npos; });
    if (scene == items.end()) { text = before; return false; }
    text.insert(scene->open, "\n" + indentAt(text, scene->begin) + "  physics { gravity: 9.8, floor: 0.0, friction: 0.5 }");
    return true;
}

void freeSceneBody(std::string& text, int place) {
    const auto items = readScene(text);
    if (place < 0 || static_cast<std::size_t>(place) >= items.size()) return;
    const SceneItem it = items[static_cast<std::size_t>(place)];
    const auto* body = it.field("body");
    if (!body) return;
    const std::string id = it.field("id") ? unquoted(it.field("id")->text) : std::string{};
    const auto names = [&](const SceneItem& i) {
        if (id.empty() || (i.kind != "spring" && i.kind != "kick")) return false;
        const auto gap = i.name.find(' ');
        return i.name.substr(0u, gap) == id || (gap != npos && i.name.substr(gap + 1u) == id);
    };
    // From behind, so that the places in front stay right.
    for (auto i = items.rbegin(); i != items.rend(); ++i) {
        if (i->begin > it.begin && names(*i)) { const auto [from, to] = wholeLines(text, i->begin, i->end); text.erase(from, to - from); }
        if (const auto* on = i->kind == "emitter" ? i->field("on") : nullptr; on && !id.empty() && i->begin > it.begin && unquoted(on->text) == id) {
            const std::size_t word = text.rfind("on", on->begin);       // it goes on where the body was
            const Vec3 at = sceneVector(text, it, "pos", {}, {});
            text.replace(word, on->end - word, i->field("pos") ? "glow: 1" : "pos: " + vectorText(at));
        }
    }
    std::vector<SourceField> gone;
    for (const auto& f : it.fields) for (const char* name : {"body", "id", "size", "r", "fixed", "vel", "spin", "mass", "bounce", "friction", "drag"}) if (f.name == name) { gone.push_back(f); break; }
    std::sort(gone.begin(), gone.end(), [](const SourceField& a, const SourceField& b) { return a.begin > b.begin; });
    for (const auto& f : gone) {
        const std::size_t from = text.rfind(f.name, text.rfind(':', f.begin));
        std::size_t to = f.end;
        while (to < text.size() && (text[to] == ' ' || text[to] == '\t')) ++to;
        if (to < text.size() && (text[to] == ',' || text[to] == ';')) { ++to; while (to < text.size() && (text[to] == ' ' || text[to] == '\t')) ++to; }
        text.erase(from, to - from);
    }
}

int addSceneSpring(std::string& text, int place) {
    const auto items = readScene(text);
    if (place < 0 || static_cast<std::size_t>(place) >= items.size() || !items[static_cast<std::size_t>(place)].field("body")) return -1;
    const Vec3 at = sceneVector(text, items[static_cast<std::size_t>(place)], "pos", {}, {});
    const std::string id = bodyId(text, place);
    const std::size_t begin = appendToScene(text, {"spring " + id + " { to: " + vectorText({at[0], at[1] + 2.0f, at[2]}) + ", length: 1.5, freq: 1.5, damping: 0.15 }"});
    return begin == npos ? -1 : itemFrom(text, begin, "spring");
}

int addSceneKick(std::string& text, int place) {
    const auto items = readScene(text);
    if (place < 0 || static_cast<std::size_t>(place) >= items.size() || !items[static_cast<std::size_t>(place)].field("body")) return -1;
    const std::string id = bodyId(text, place);
    const std::size_t begin = appendToScene(text, {"kick " + id + " { at: 1 bar, every: 1 bar, vel: (0.0, 5.0, 0.0), spin: (0.0, 90.0, 120.0) }"});
    return begin == npos ? -1 : itemFrom(text, begin, "kick");
}

int duplicateSceneItem(std::string& text, int index, const Vec3& by) {
    const auto items = readScene(text);
    if (index < 0 || static_cast<std::size_t>(index) >= items.size()) return -1;
    const SceneItem item = items[static_cast<std::size_t>(index)];
    const bool place = item.kind == "place";
    if (!place && item.kind != "light" && item.kind != "emitter") return -1;
    std::string name = item.name;
    const int object = sceneObjectOf(items, index);
    const bool own = object >= 0 && madeHere(item.name) && placesOf(items, item.name) == 1u;
    if (!place || own) name = freeName(items, withoutNumber(item.name.empty() ? item.kind : item.name));

    const auto renamed = [&](const SceneItem& it, const std::string& quote) {
        std::string copy = text.substr(it.begin, it.end - it.begin);
        const auto [from, to] = nameSpan(text, it);
        if (!it.name.empty()) copy.replace(from - it.begin, to - from, quote + name + quote);
        return copy;
    };
    const std::string indent = indentAt(text, item.begin);
    std::size_t after = wholeLines(text, item.begin, item.end).second;
    const bool alone = after > item.end;
    std::string copy = (alone ? indent : " ") + renamed(item, "") + (alone ? "\n" : "");
    if (alone && text[after - 1u] != '\n') copy.insert(0u, "\n");
    text.insert(after, copy);
    if (own) {
        const auto& o = items[static_cast<std::size_t>(object)];
        const std::string whole = "\n" + indentAt(text, o.begin) + renamed(o, "\"");
        if (o.end <= after) after += whole.size();
        text.insert(o.end, whole);
    }
    const int copied = itemFrom(text, after, item.kind);
    if (copied >= 0) {
        // Two bodies can't have the same id.
        if (const auto twin = readScene(text)[static_cast<std::size_t>(copied)]; const auto* id = twin.field("id")) {
            std::string free = unquoted(id->text);
            for (int n = 2; std::any_of(items.begin(), items.end(), [&](const SceneItem& i) { const auto* f = i.field("id"); return f && unquoted(f->text) == free; }); ++n) free = withoutNumber(unquoted(id->text)) + "_" + std::to_string(n);
            patchSource(text, id->begin, id->end, free);
        }
        const auto now = readScene(text);
        if (place || now[static_cast<std::size_t>(copied)].field("pos")) shiftSceneVector(text, now[static_cast<std::size_t>(copied)], "pos", by);
    }
    return copied;
}

bool removeSceneItem(std::string& text, int index) {
    auto items = readScene(text);
    if (index < 0 || static_cast<std::size_t>(index) >= items.size()) return false;
    if (items[static_cast<std::size_t>(index)].kind == "place" && items[static_cast<std::size_t>(index)].field("body")) { freeSceneBody(text, index); items = readScene(text); }
    const SceneItem item = items[static_cast<std::size_t>(index)];
    const auto erase = [&](const SceneItem& it) {
        const auto [from, to] = wholeLines(text, it.begin, it.end);
        text.erase(from, to - from);
    };
    erase(item);
    if (item.kind == "place" && madeHere(item.name)) {
        items = readScene(text);
        if (placesOf(items, item.name) == 0u)
            for (const auto& i : items) if (i.kind == "object" && i.name == item.name) { erase(i); break; }
    }
    return true;
}

void setSceneCamera(std::string& text, const Vec3& pos, const Vec3& target, float fov) {
    const auto camera = [&]() -> int { return itemFrom(text, 0u, "camera3d"); };
    if (camera() < 0) {
        appendToScene(text, {"camera3d main { pos: " + vectorText(pos) + ", target: " + vectorText(target) + ", fov: " + sourceNumber(fov) + " }"});
        return;
    }
    for (const auto& [field, value] : {std::pair<const char*, std::string>{"pos", vectorText(pos)}, {"target", vectorText(target)}, {"fov", sourceNumber(fov)}})
        setSceneField(text, readScene(text)[static_cast<std::size_t>(camera())], field, value);
}

int scenePlaceNumber(const std::vector<SceneItem>& items, int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= items.size() || items[static_cast<std::size_t>(index)].kind != "place") return -1;
    return static_cast<int>(std::count_if(items.begin(), items.begin() + index, [](const SceneItem& i) { return i.kind == "place"; }));
}
int scenePlaceAt(const std::vector<SceneItem>& items, int number) {
    for (std::size_t i = 0u; i < items.size(); ++i) if (items[i].kind == "place" && number-- == 0) return static_cast<int>(i);
    return -1;
}

void setSceneMotion(std::string& text, int index, SceneMotion motion, const SceneClock& clock) {
    const auto item = [&] { return readScene(text)[static_cast<std::size_t>(index)]; };
    if (index < 0 || static_cast<std::size_t>(index) >= readScene(text).size()) return;
    if (motion == SceneMotion::Still) {
        for (const char* field : {"pos", "rot", "scale"}) {
            const auto it = item();
            const auto* f = it.field(field);
            if (!f) continue;
            for (std::size_t c = f->parts.size(); c-- > 0u;) {
                const auto& p = f->parts[c];
                float v = 0.0f;
                if (p.number || !evalSceneExpression(std::string_view(text).substr(p.begin, p.end - p.begin), clock, v)) continue;
                if (f->name == "rot") v = std::remainder(v, 360.0f);
                patchSource(text, p.begin, p.end, sourceNumber(v));
            }
        }
        return;
    }
    const char* field = motion == SceneMotion::Spin ? "rot" : motion == SceneMotion::Bob ? "pos" : "scale";
    const char* what = motion == SceneMotion::Spin ? "time * 40.0" : motion == SceneMotion::Bob ? "sin(time * 2.0) * 0.15" : "bass * 0.5";
    if (!item().field(field)) setSceneField(text, item(), field, vectorText(motion == SceneMotion::Pulse ? Vec3{1.0f, 1.0f, 1.0f} : Vec3{}));
    const auto it = item();
    const auto* f = it.field(field);
    if (!f) return;
    for (std::size_t c = f->parts.size(); c-- > 0u;) {
        const auto& p = f->parts[c];
        if (!p.number || (motion != SceneMotion::Pulse && f->parts.size() == 3u && c != 1u)) continue;
        patchSource(text, p.begin, p.end, shiftedExpression(what, p.value));
    }
}

std::vector<std::string> sceneWords(const SourceBlock& block, const SourceField& field) {
    if (field.kind != SourceField::Kind::Word) return {};
    if (block.kind == "material" && field.name == "style") return {"pbr", "toon", "emissive", "glass", "matte", "metal"};
    if (block.kind == "place" && field.name == "body") return {"ball", "box"};
    if (block.kind == "emitter" && field.name == "shape") return {"glow", "disc"};
    if (block.kind == "emitter" && field.name == "blend") return {"add", "normal"};
    if (block.kind == "light" && field.name == "kind") return {"directional", "point"};
    if (block.kind == "sky" && field.name == "tonemap") return {"none", "aces"};
    return {};
}

} // namespace melovio::state

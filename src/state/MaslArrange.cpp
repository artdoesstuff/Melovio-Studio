#include "MaslArrange.hpp"
#include "MaslMotion.hpp"

#include "MaslSourcePatcher.hpp"
#include "SceneEdit.hpp"
#include "SourceParams.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace melovio::state {

using source_detail::inWord;
using source_detail::onlyCode;

namespace {
constexpr std::size_t npos = std::string::npos;

bool blank(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }

std::size_t lineBegin(const std::string& s, std::size_t k) { while (k > 0u && s[k - 1u] != '\n') --k; return k; }
std::size_t lineEnd(const std::string& s, std::size_t k) { const auto n = s.find('\n', k); return n == npos ? s.size() : n + 1u; }
int lineOf(const std::string& s, std::size_t k) { return 1 + static_cast<int>(std::count(s.begin(), s.begin() + static_cast<std::ptrdiff_t>(std::min(k, s.size())), '\n')); }
std::size_t offsetOfLine(const std::string& s, int line) {
    std::size_t k = 0u;
    for (; line > 1; --line) { k = s.find('\n', k); if (k == npos) return npos; ++k; }
    return k;
}
std::string indentOf(const std::string& s, std::size_t k) {
    const std::size_t from = lineBegin(s, k);
    std::size_t to = from;
    while (to < s.size() && (s[to] == ' ' || s[to] == '\t')) ++to;
    return s.substr(from, to - from);
}

std::size_t closing(const std::string& code, std::size_t open) {
    const char in = code[open], out = in == '(' ? ')' : '}';
    int depth = 0;
    for (std::size_t i = open; i < code.size(); ++i) {
        if (code[i] == in) ++depth;
        else if (code[i] == out && --depth == 0) return i;
    }
    return npos;
}
std::size_t skip(const std::string& code, std::size_t k) { while (k < code.size() && blank(code[k])) ++k; return k; }

std::string trimmed(std::string_view s) {
    while (!s.empty() && blank(s.front())) s.remove_prefix(1u);
    while (!s.empty() && blank(s.back())) s.remove_suffix(1u);
    return std::string(s);
}

/// "translate(1, 2)" at `k`, which moves behind it. Only with plain numbers.
bool numbers(const std::string& code, std::size_t& k, std::string_view fn, std::vector<float>& out, std::size_t count) {
    std::size_t i = skip(code, k);
    if (code.compare(i, fn.size(), fn) != 0) return false;
    i = skip(code, i + fn.size());
    if (i >= code.size() || code[i] != '(') return false;
    const std::size_t close = closing(code, i);
    if (close == npos) return false;
    std::size_t found = 0u;
    for (std::size_t from = i + 1u; from <= close;) {
        const std::size_t to = std::min(code.find(',', from), close);
        const std::string word = trimmed(std::string_view(code).substr(from, to - from));
        char* end = nullptr;
        const float v = std::strtof(word.c_str(), &end);
        if (word.empty() || *end != '\0') return false;
        out.push_back(v);
        ++found;
        from = to + 1u;
    }
    k = close + 1u;
    return found == count;
}

std::string header(float x, float y, float turn, float size, float px, float py) {
    const auto n = [](float v) { return formatMaslNumber(v); };
    const float grown = std::round(size * 1000.0f) / 1000.0f;
    return "translate(" + n(x) + ", " + n(y) + ") rotate(" + n(turn) + ") scale(" + sourceNumber(grown) + ") translate(" + n(-px) + ", " + n(-py) + ")";
}

/// Gives lines another indentation, and a line end to the last one.
std::string indented(const std::string& lines, const std::string& from, const std::string& to) {
    std::string out;
    for (std::size_t k = 0u; k < lines.size();) {
        const std::size_t end = lineEnd(lines, k);
        std::string line = lines.substr(k, end - k);
        if (line.compare(0u, from.size(), from) == 0 && !trimmed(line).empty()) line = to + line.substr(from.size());
        out += line;
        k = end;
    }
    if (!out.empty() && out.back() != '\n') out += '\n';
    return out;
}

/// The units of these lines in order, without those that are inside of others. Empty if one of them can't be taken out.
std::vector<MaslUnit> unitsOf(const std::string& source, std::vector<int> lines) {
    std::sort(lines.begin(), lines.end());
    lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
    std::vector<MaslUnit> units;
    for (const int l : lines) {
        if (!units.empty() && l <= units.back().last_line) continue;
        units.push_back(maslUnitAt(source, l));
        if (!units.back().valid || !units.back().alone) return {};
    }
    return units;
}

/// Takes the units out and puts them in at `at`, which is not inside any of them. Returns the lines on which they start then.
std::vector<int> relocate(std::string& source, const std::vector<MaslUnit>& units, std::size_t at, const std::string& before, const std::string& behind, const std::string& indent) {
    std::string chunk = before;
    std::vector<std::size_t> starts;
    for (const auto& u : units) {
        starts.push_back(chunk.size());
        chunk += indented(source.substr(u.begin, u.end - u.begin), indentOf(source, u.begin), indent);
    }
    chunk += behind;
    for (auto u = units.rbegin(); u != units.rend(); ++u) {
        source.erase(u->begin, u->end - u->begin);
        if (u->begin < at) at -= u->end - u->begin;
    }
    source.insert(at, chunk);
    std::vector<int> lines;
    for (const auto s : starts) lines.push_back(lineOf(source, at + s));
    return lines;
}

void endWithNewline(std::string& source) { if (!source.empty() && source.back() != '\n') source += '\n'; }

/// Every draw call between two lines.
std::vector<ParsedMaslCall> callsBetween(const std::string& source, int first, int last) {
    std::vector<ParsedMaslCall> out;
    for (int l = first; l <= last; ++l)
        if (auto c = parseMaslCallAtLine(source, l); c.valid) out.push_back(std::move(c));
    return out;
}
} // namespace

namespace {
/// A script, and what is needed to find something in it quickly.
struct Text {
    const std::string& source;
    std::string code = onlyCode(source);
    std::vector<std::size_t> lines = startsOf(source);

    static std::vector<std::size_t> startsOf(const std::string& s) {
        std::vector<std::size_t> out{0u};
        for (std::size_t k = s.find('\n'); k != npos; k = s.find('\n', k + 1u)) out.push_back(k + 1u);
        return out;
    }
    std::size_t start(int line) const { return line > 0 && static_cast<std::size_t>(line) <= lines.size() ? lines[static_cast<std::size_t>(line) - 1u] : npos; }
    int line(std::size_t k) const { return static_cast<int>(std::upper_bound(lines.begin(), lines.end(), k) - lines.begin()); }
};

MaslUnit unitAt(const Text& text, int line) {
    const std::string& source = text.source;
    const std::string& code = text.code;
    MaslUnit u;
    const std::size_t from = text.start(line);
    if (from == npos || from >= source.size()) return u;
    const std::size_t stop = std::min(code.find('\n', from), code.size());
    std::size_t first = npos, last = npos;
    for (std::size_t k = from; k < stop && first == npos;) {
        if (!inWord(code[k])) { ++k; continue; }
        const std::size_t begin = k;
        while (k < stop && inWord(code[k])) ++k;
        const std::string word = code.substr(begin, k - begin);
        std::size_t next = skip(code, k);
        if (word == "group" && next < code.size() && code[next] == '{') {
            u.group = true;
            first = begin;
            last = closing(code, next);
            const std::size_t eol = std::min(source.find('\n', next), source.size());
            const std::size_t note = source.find("//", next);
            if (note != npos && note < eol && code.find_first_not_of(" \t", next + 1u) >= eol) u.name = trimmed(std::string_view(source).substr(note + 2u, eol - note - 2u));
        } else if (word == "path" && next < code.size() && (code[next] == '(' || code[next] == '{')) {
            first = begin;
            u.name = word;
            if (code[next] == '(') { next = closing(code, next); if (next != npos) next = skip(code, next + 1u); }
            last = next != npos && next < code.size() && code[next] == '{' ? closing(code, next) : npos;
        } else if (const auto call = parseMaslCallOnLine(source, from, line); call.valid && call.call_start == begin) {
            first = begin;
            last = call.rparen_pos;
            u.name = call.fn_name;
        }
    }
    if (first == npos || last == npos) return MaslUnit{};
    u.valid = true;
    u.line = line;
    u.last_line = text.line(last);
    u.begin = from;
    u.end = lineEnd(source, last);
    const auto empty = [&](std::size_t a, std::size_t b) { return std::all_of(code.begin() + static_cast<std::ptrdiff_t>(a), code.begin() + static_cast<std::ptrdiff_t>(b), [](char c) { return blank(c) || c == ';'; }); };
    u.alone = empty(from, first) && empty(last + 1u, u.end);
    return u;
}

std::vector<MaslGroup> groupsIn(const Text& text) {
    std::vector<MaslGroup> out;
    const std::string& source = text.source;
    const std::string& code = text.code;
    for (std::size_t k = code.find("group"); k != npos; k = code.find("group", k + 5u)) {
        if ((k > 0u && inWord(code[k - 1u])) || (k + 5u < code.size() && inWord(code[k + 5u]))) continue;
        const std::size_t brace = skip(code, k + 5u);
        if (brace >= code.size() || code[brace] != '{') continue;
        MaslGroup g;
        g.close = closing(code, brace);
        if (g.close == npos) continue;
        g.unit = unitAt(text, text.line(k));
        if (!g.unit.valid || !g.unit.group) continue;
        g.open = brace + 1u;
        for (const auto& other : out) if (other.open <= k && g.close < other.close) g.parent = other.unit.line;
        g.head_end = g.open;
        if (!g.unit.name.empty()) g.head_end = std::min(source.find('\n', g.open), g.close);
        g.head = skip(code, g.head_end);
        std::size_t at = g.head;
        std::vector<float> v;
        if (numbers(code, at, "translate", v, 2u) && numbers(code, at, "rotate", v, 1u) && numbers(code, at, "scale", v, 1u) && numbers(code, at, "translate", v, 2u)) {
            g.plain = true;
            g.x = v[0]; g.y = v[1]; g.turn = v[2]; g.size = v[3]; g.px = -v[4]; g.py = -v[5];
            g.head_end = at;
        }
        out.push_back(std::move(g));
    }
    return out;
}
} // namespace

MaslUnit maslUnitAt(const std::string& source, int line) { return line > 0 ? unitAt(Text{source}, line) : MaslUnit{}; }
std::vector<MaslGroup> findMaslGroups(const std::string& source) { return groupsIn(Text{source}); }

struct MaslIndex::Found {
    std::string source;
    Text text{source};
    std::unordered_map<int, MaslUnit> units;
    std::unordered_map<int, ParsedMaslCall> calls;
    std::optional<std::vector<MaslGroup>> groups;
    std::optional<std::vector<MaslShotBlock>> shots;
    std::optional<std::vector<MaslKeyframeTrack>> tracks;
    std::optional<std::vector<MaslBezierCall>> beziers;
    explicit Found(std::string s) : source(std::move(s)) {}
};

MaslIndex::MaslIndex() : found_(std::make_unique<Found>(std::string())) {}
MaslIndex::~MaslIndex() = default;

MaslIndex& MaslIndex::of(const std::string& source) {
    if (found_->source != source) found_ = std::make_unique<Found>(source);
    return *this;
}
const std::string& MaslIndex::source() const { return found_->source; }
const MaslUnit& MaslIndex::unit(int line) {
    const auto [at, is_new] = found_->units.try_emplace(line);
    if (is_new) at->second = unitAt(found_->text, line);
    return at->second;
}
const ParsedMaslCall& MaslIndex::call(int line) {
    const auto [at, is_new] = found_->calls.try_emplace(line);
    if (const auto from = found_->text.start(line); is_new && from != npos) at->second = parseMaslCallOnLine(found_->source, from, line);
    return at->second;
}
const std::vector<MaslGroup>& MaslIndex::groups() { if (!found_->groups) found_->groups = groupsIn(found_->text); return *found_->groups; }
const std::vector<MaslShotBlock>& MaslIndex::shots() { if (!found_->shots) found_->shots = parseMaslShots(found_->source); return *found_->shots; }
const std::vector<MaslBezierCall>& MaslIndex::beziers() { if (!found_->beziers) found_->beziers = parseMaslBezierCalls(found_->source); return *found_->beziers; }
const std::vector<MaslKeyframeTrack>& MaslIndex::tracks() {
    if (!found_->tracks) {
        found_->tracks = parseMaslKeyframeTracks(found_->source);
        for (auto& t : *found_->tracks) t.label = trackName(found_->source, t);
    }
    return *found_->tracks;
}

int maslGroupAround(const std::vector<MaslGroup>& groups, int line, bool outermost) {
    int found = 0;
    for (const auto& g : groups)        // outer groups come first
        if (g.unit.line < line && line <= g.unit.last_line && (found == 0 || !outermost)) found = g.unit.line;
    return found;
}

int groupMaslUnits(std::string& source, std::vector<int> lines, float px, float py, const std::string& name) {
    endWithNewline(source);
    const auto units = unitsOf(source, std::move(lines));
    if (units.empty()) return 0;
    const std::string indent = indentOf(source, units.back().begin);
    const auto now = relocate(source, units, units.back().begin, indent + "group { // " + name + "\n" + indent + "  " + header(px, py, 0.0f, 1.0f, px, py) + "\n", indent + "}\n", indent + "  ");
    return now.front() - 2;
}

bool setMaslGroup(std::string& source, int line, float x, float y, float turn, float size) {
    for (const auto& g : findMaslGroups(source)) {
        if (g.unit.line != line || !g.plain) continue;
        source.replace(g.head, g.head_end - g.head, header(x, y, turn, std::clamp(size, 0.01f, 100.0f), g.px, g.py));
        return true;
    }
    return false;
}

bool renameMaslGroup(std::string& source, int line, const std::string& name) {
    std::string clean = trimmed(name);
    std::replace(clean.begin(), clean.end(), '\n', ' ');
    for (const auto& g : findMaslGroups(source)) {
        if (g.unit.line != line) continue;
        const std::size_t eol = std::min(source.find('\n', g.open), source.size());
        if (g.close < eol || (g.unit.name.empty() && g.head < eol)) return false;
        source.replace(g.open, eol - g.open, clean.empty() ? "" : " // " + clean);
        return true;
    }
    return false;
}

std::vector<int> ungroupMasl(std::string& source, int line) {
    endWithNewline(source);
    const auto groups = findMaslGroups(source);
    const auto g = std::find_if(groups.begin(), groups.end(), [&](const MaslGroup& i) { return i.unit.line == line; });
    if (g == groups.end() || !g->unit.alone) return {};
    const std::string code = onlyCode(source);
    const std::string indent = indentOf(source, g->unit.begin);

    // What else turns or moves its contents?
    std::string rest;                       // statements that each element has to keep
    std::size_t inside = g->head_end;
    if (!g->plain) {
        for (;;) {
            const std::size_t k = skip(code, inside);
            std::size_t e = k;
            while (e < code.size() && inWord(code[e])) ++e;
            const std::string word = code.substr(k, e - k);
            const std::size_t open = skip(code, e);
            if ((word != "translate" && word != "rotate" && word != "scale" && word != "skew") || open >= code.size() || code[open] != '(') break;
            const std::size_t close = closing(code, open);
            if (close == npos) return {};
            rest += (rest.empty() ? "" : " ") + source.substr(k, close + 1u - k);
            inside = close + 1u;
        }
    } else if (std::fabs(g->turn) > 1e-3f || std::fabs(g->size - 1.0f) > 1e-4f) rest = header(g->x, g->y, g->turn, g->size, g->px, g->py);
    const float dx = g->plain ? g->x - g->px : 0.0f, dy = g->plain ? g->y - g->py : 0.0f;

    std::string body = source.substr(inside, g->close - inside);
    while (!body.empty() && blank(body.back())) body.pop_back();
    if (const auto text = body.find_first_not_of(" \t\r\n"); text != npos) {
        const auto newline = body.rfind('\n', text);
        body = newline == npos ? indent + body.substr(text) : body.substr(newline + 1u);
    }
    body = indented(body, body.substr(0u, body.find_first_not_of(" \t") == npos ? 0u : body.find_first_not_of(" \t")), indent);
    const std::size_t at = g->unit.begin;
    source.replace(at, g->unit.end - at, body);

    std::vector<int> lines;
    const int end_line = lineOf(source, at + body.size());
    for (int l = line; l < end_line;) {
        const auto u = maslUnitAt(source, l);
        if (u.valid) lines.push_back(l);
        l = u.valid ? u.last_line + 1 : l + 1;
    }
    for (std::size_t i = lines.size(); i-- > 0u;) {     // from the bottom, so that the lines above stay where they are
        const auto u = maslUnitAt(source, lines[i]);
        std::string around = rest;
        if (around.empty()) {
            if ((dx == 0.0f && dy == 0.0f) || shiftMaslUnits(source, {{lines[i], dx, dy}}, 0.0f, 0.0f)) continue;
            around = "translate(" + formatMaslNumber(dx) + ", " + formatMaslNumber(dy) + ")";
        }
        if (!u.alone) continue;
        const std::string in = indentOf(source, u.begin);
        relocate(source, {u}, u.begin, in + "group {\n" + in + "  " + around + "\n", in + "}\n", in + "  ");
        for (std::size_t j = i + 1u; j < lines.size(); ++j) lines[j] += 3;
    }
    return lines;
}

std::vector<int> reorderMaslUnits(std::string& source, std::vector<int> lines, int target, bool in_front) {
    endWithNewline(source);
    const auto units = unitsOf(source, std::move(lines));
    const auto goal = maslUnitAt(source, target);
    if (units.empty() || !goal.valid || !goal.alone) return {};
    for (const auto& u : units) if (goal.line >= u.line && goal.line <= u.last_line) return {};
    return relocate(source, units, in_front ? goal.end : goal.begin, "", "", indentOf(source, goal.begin));
}

std::vector<int> duplicateMaslUnits(std::string& source, std::vector<int> lines) {
    endWithNewline(source);
    const auto units = unitsOf(source, std::move(lines));
    std::vector<int> out;
    int added = 0;
    std::size_t moved = 0u;
    for (const auto& u : units) {
        const std::string copy = source.substr(u.begin + moved, u.end - u.begin);
        source.insert(u.end + moved, copy);
        added += u.last_line - u.line + 1;
        moved += copy.size();
        out.push_back(u.line + added);
    }
    return out;
}

bool deleteMaslUnits(std::string& source, std::vector<int> lines) {
    const auto units = unitsOf(source, std::move(lines));
    for (auto u = units.rbegin(); u != units.rend(); ++u) source.erase(u->begin, u->end - u->begin);
    return !units.empty();
}

bool shiftMaslUnits(std::string& source, const std::vector<MaslShift>& shifts, float canvas_w, float canvas_h, float snap) {
    return shiftMaslUnitsAt(source, shifts, canvas_w, canvas_h, -1.0f, snap);
}

bool shiftMaslUnitsAt(std::string& source, const std::vector<MaslShift>& shifts, float canvas_w, float canvas_h, float time_sec, float snap) {
    std::vector<MaslArgPatch> patches;
    std::vector<MaslGroup> groups;
    for (const auto& s : shifts) {
        const auto shift = [&](const MaslParsedArg* arg, float by, float side) {
            if (!arg || by == 0.0f) return;
            const auto on_grid = [&](float v) { return snap > 0.0f ? std::round(v / snap) * snap : v; };
            std::string text;
            if (arg->is_numeric) text = formatMaslNumber(on_grid(arg->numeric_val + by));
            else if (arg->is_dim_ratio && side > 0.0f) text = formatMaslCoordForArg(*arg, on_grid(arg->dim_ratio * side + by), canvas_w, canvas_h);
            else if (const auto track = time_sec >= 0.0f ? keyframesOf(source, *arg) : std::nullopt)
                text = withKey(source, *arg, on_grid(evalMaslKeyframeTrack(*track, time_sec) + by), time_sec).replacement;
            else text = shiftedExpression(arg->raw_value, by);
            patches.push_back({arg->value_start, arg->value_end, std::move(text)});
        };
        if (const auto call = parseMaslCallAtLine(source, s.line); call.valid && !maslUnitAt(source, s.line).group) {
            const int at = call.positionIndex();
            if (at < 0) continue;
            const auto i = static_cast<std::size_t>(at);
            shift(call.positional(i), s.dx, canvas_w);
            shift(call.positional(i + 1u), s.dy, canvas_h);
            if (call.fn_name == "line") { shift(call.positional(2u), s.dx, canvas_w); shift(call.positional(3u), s.dy, canvas_h); }
            continue;
        }
        if (groups.empty()) groups = findMaslGroups(source);
        for (const auto& g : groups) {
            if (g.unit.line != s.line) continue;
            if (g.plain) {
                patches.push_back({g.head, g.head_end, header(g.x + s.dx, g.y + s.dy, g.turn, g.size, g.px, g.py)});
                break;
            }
            // Written by hand: what moves it stands first, or is put there.
            const std::string code = onlyCode(source);
            const std::size_t open = code.compare(g.head, 9u, "translate") == 0 ? skip(code, g.head + 9u) : npos;
            const std::size_t close = open != npos && open < code.size() && code[open] == '(' ? closing(code, open) : npos;
            std::size_t comma = npos;
            int depth = 0;
            for (std::size_t k = open; close != npos && k < close; ++k) {
                if (code[k] == '(') ++depth;
                else if (code[k] == ')') --depth;
                else if (code[k] == ',' && depth == 1 && comma == npos) comma = k;
            }
            if (comma != npos) {
                patches.push_back({open + 1u, comma, shiftedExpression(source.substr(open + 1u, comma - open - 1u), s.dx)});
                patches.push_back({comma + 1u, close, " " + shiftedExpression(source.substr(comma + 1u, close - comma - 1u), s.dy)});
            } else patches.push_back({g.head, g.head, "translate(" + formatMaslNumber(s.dx) + ", " + formatMaslNumber(s.dy) + ") "});
            break;
        }
    }
    return !patches.empty() && applyMaslPatches(source, std::move(patches));
}

int recolorMaslUnits(std::string& source, const std::vector<int>& lines, const std::string& key, const std::string& value) {
    std::vector<MaslArgPatch> patches;
    for (const int l : lines) {
        const auto u = maslUnitAt(source, l);
        if (!u.valid) continue;
        for (const auto& c : callsBetween(source, u.line, u.last_line))
            if (const auto* a = c.named(key)) patches.push_back({a->value_start, a->value_end, value});
    }
    const int n = static_cast<int>(patches.size());
    return n > 0 && applyMaslPatches(source, std::move(patches)) ? n : 0;
}

int followLine(const std::string& before, const std::string& now, int line) {
    const std::size_t at = offsetOfLine(before, line);
    if (at == npos) return line;
    const std::size_t shorter = std::min(before.size(), now.size());
    std::size_t same = 0u, tail = 0u;
    while (same < shorter && before[same] == now[same]) ++same;
    if (lineEnd(before, at) <= same + 1u) return line;
    while (tail < shorter - same && before[before.size() - 1u - tail] == now[now.size() - 1u - tail]) ++tail;
    if (at < before.size() - tail && at + 1u < before.size() - tail) return line;
    return line + static_cast<int>(std::count(now.begin(), now.end(), '\n') - std::count(before.begin(), before.end(), '\n'));
}

} // namespace melovio::state

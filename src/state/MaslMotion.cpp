#include "MaslMotion.hpp"

#include "SceneEdit.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace melovio::state {

namespace {

/// Where the value of a top-level `let <name> = [...]` stands. Empty if there is none.
std::optional<std::pair<std::size_t, std::size_t>> listOf(const std::string& source, const std::string& name) {
    const std::string head = "let " + name;
    for (std::size_t p = source.find(head); p != std::string::npos; p = source.find(head, p + 1u)) {
        if (p > 0u && source[p - 1u] != '\n') continue;
        std::size_t i = p + head.size();
        while (i < source.size() && source[i] == ' ') ++i;
        if (i >= source.size() || source[i] != '=') continue;
        ++i;
        while (i < source.size() && source[i] == ' ') ++i;
        if (i >= source.size() || source[i] != '[') continue;
        bool quoted = false;
        for (std::size_t e = i + 1u; e < source.size(); ++e) {
            if (source[e] == '\\' && quoted) ++e;
            else if (source[e] == '"') quoted = !quoted;
            else if (source[e] == ']' && !quoted) return std::pair{i, e + 1u};
        }
    }
    return std::nullopt;
}

constexpr std::size_t npos = std::string::npos;

/// The same text with spaces where comments and strings are.
std::string onlyCode(const std::string& s) {
    std::string out = s;
    for (std::size_t i = 0u; i < s.size();) {
        std::size_t end = i;
        if (s[i] == '"') {
            for (end = i + 1u; end < s.size() && s[end] != '"'; ++end) if (s[end] == '\\') ++end;
            ++end;
        } else if (s.compare(i, 2u, "//") == 0) end = s.find('\n', i);
        else if (s.compare(i, 2u, "/*") == 0) { end = s.find("*/", i + 2u); if (end != npos) end += 2u; }
        if (end == i) { ++i; continue; }
        end = std::min(end, s.size());
        for (; i < end; ++i) if (out[i] != '\n') out[i] = ' ';
    }
    return out;
}

bool wordChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

/// The next `word` that isn't inside of brackets, counted from `from`.
std::size_t findWord(const std::string& code, std::string_view word, std::size_t from, std::size_t to) {
    int depth = 0;
    for (std::size_t i = from; i < to; ++i) {
        const char c = code[i];
        if (c == '{' || c == '(' || c == '[') ++depth;
        else if (c == '}' || c == ')' || c == ']') --depth;
        else if (depth == 0 && wordChar(c)) {
            std::size_t e = i;
            while (e < to && wordChar(code[e])) ++e;
            if (std::string_view(code).substr(i, e - i) == word) return i;
            i = e - 1u;
        }
    }
    return npos;
}

struct Block { std::size_t open = npos, close = npos; }; // behind "{", and at "}"

Block blockAfter(const std::string& code, std::size_t from) {
    int round = 0, curly = 0;
    Block b;
    for (std::size_t i = from; i < code.size(); ++i) {
        const char c = code[i];
        if (c == '(') ++round;
        else if (c == ')') --round;
        else if (c == '{' && round == 0) { if (curly++ == 0) b.open = i + 1u; }
        else if (c == '}' && round == 0 && --curly == 0) { b.close = i; return b; }
    }
    return {};
}

/// The shot of this name, or the last one.
Block shotBlock(const std::string& source, const std::string& code, const std::string& name) {
    Block last;
    for (std::size_t at = findWord(code, "shot", 0u, code.size()); at != npos;) {
        const Block b = blockAfter(code, at);
        if (b.close == npos) break;
        last = b;
        if (const auto q = source.find('"', at); !name.empty() && q < b.open && source.compare(q + 1u, name.size() + 1u, name + "\"") == 0) break;
        at = findWord(code, "shot", b.close + 1u, code.size());
    }
    return last;
}

Block postBlock(const std::string& code, const Block& shot) {
    Block last;
    if (shot.close == npos) return last;
    for (std::size_t at = findWord(code, "post", shot.open, shot.close); at != npos; at = findWord(code, "post", last.close + 1u, shot.close)) last = blockAfter(code, at);
    return last;
}

} // namespace

std::vector<MotionValue> motionValues(const ParsedMaslCall& call) {
    std::vector<MotionValue> out;
    if (!call.valid) return out;
    const auto place = [&](const char* label, std::size_t i) { if (call.positional(i)) out.push_back({label, "", i, 0.0f}); };
    const std::string& fn = call.fn_name;
    if (fn == "line") { place("X1", 0u); place("Y1", 1u); place("X2", 2u); place("Y2", 3u); }
    else if (const int at = call.positionIndex(); at >= 0) {
        const auto i = static_cast<std::size_t>(at);
        place("X", i);
        place("Y", i + 1u);
        if (call.hasSize()) { place("W", i + 2u); place("H", i + 3u); }
        else if (fn == "circle" || fn == "poly" || fn == "arc" || fn == "star" || fn == "radial_gradient") {
            if (call.named("r")) out.push_back({"Radius", "r", 0u, 0.0f});
            else place("Radius", 2u);
            if (fn == "star") place("Inner radius", 3u);
            if (fn == "arc") { place("From", 3u); place("To", 4u); }
        }
    }
    if (fn == "emitter") {
        for (const auto& [label, key] : {std::pair{"Area, across", "w"}, std::pair{"Area, down", "h"}}) if (call.named(key)) out.push_back({label, key, 0u, 0.0f});
    }
    if (fn == "text") out.push_back({"Letter size", "size", 0u, 48.0f});
    for (const char* key : {"stroke_width", "width"}) if (call.named(key)) out.push_back({fn == "line" || fn == "bezier" ? "Thickness" : "Outline", key, 0u, 2.0f});
    if (fn != "shader_rect" && fn != "scene3d") {
        out.push_back({"Rotation", "rotate", 0u, 0.0f});
        if (fn != "mist") out.push_back({"Scale", "scale", 0u, 1.0f});
        out.push_back({"Opacity", "opacity", 0u, 1.0f});
    }
    return out;
}

const MaslParsedArg* find(const ParsedMaslCall& call, const MotionValue& value) {
    return value.key.empty() ? call.positional(value.position) : call.named(value.key);
}

std::string elementName(const std::string& function) {
    if (function == "blit") return "picture";
    if (function == "scene3d") return "3D scene";
    if (function == "shader_rect") return "shader";
    if (function == "gradient_rect") return "gradient";
    if (function == "emitter") return "particles";
    std::string name = function;
    std::replace(name.begin(), name.end(), '_', ' ');
    return name;
}

std::string trackName(const std::string& source, const MaslKeyframeTrack& track) {
    // The bracket that the keyframes stand in, and the name in front of it.
    int depth = 0;
    std::size_t i = track.call_start;
    while (i > 0u) {
        const char c = source[--i];
        if (c == ')') ++depth;
        else if (c == '(' && depth-- == 0) break;
        else if (c == '{' || c == '}') return track.label;
    }
    if (i == 0u) return track.label;
    std::size_t start = i;
    while (start > 0u && source[start - 1u] == ' ') --start;
    while (start > 0u && wordChar(source[start - 1u])) --start;
    const auto call = parseMaslCallAt(source, start);
    if (!call.valid) return track.label;
    std::string name = elementName(call.fn_name);
    if (!call.args.empty() && call.args[0].is_string) name = "\"" + call.args[0].string_val + "\"";
    for (const auto& v : motionValues(call)) if (const auto* a = find(call, v); a && a->value_start == track.call_start) return name + " " + v.label;
    for (const auto& a : call.args) if (!a.key.empty() && a.value_start == track.call_start) return name + " " + a.key;
    return name;
}

const std::vector<MaslEffectKind>& maslEffectKinds() {
    static const std::vector<MaslEffectKind> kinds = {
        {"bloom", "Glow", "Bright things glow", "bloom(threshold: 0.6, intensity: 0.8, radius: 12)",
         {{"threshold", "From brightness", 0.0f, 1.0f, 0.0f}, {"intensity", "Strength", 0.0f, 3.0f, 0.0f}, {"radius", "Width", 0.0f, 40.0f, 0.0f}}},
        {"blur", "Blur", "Everything gets soft", "blur(radius: 6)", {{"radius", "Radius", 0.0f, 40.0f, 0.0f}}},
        {"vignette", "Dark corners", "Darker towards the corners", "vignette(strength: 0.5, exponent: 2.2)",
         {{"strength", "Strength", 0.0f, 1.0f, 0.0f}, {"exponent", "Shape", 0.5f, 6.0f, 0.0f}}},
        {"grade", "Color", "Strength, tint and contrast of all colors", "grade(sat: 1, hue: 0, contrast: 1, lift: 0)",
         {{"sat", "Saturation", 0.0f, 3.0f, 0.0f}, {"hue", "Hue", -180.0f, 180.0f, 0.0f}, {"contrast", "Contrast", 0.0f, 3.0f, 0.0f}, {"lift", "Brightness", -0.5f, 0.5f, 0.0f}}},
        {"grain", "Film grain", "Fine noise that moves", "grain(amount: 0.06, seed: frame)", {{"amount", "Amount", 0.0f, 0.5f, 0.0f}}},
        {"chromatic_shift", "Colored edges", "Red and blue move apart, with the beat", "chromatic_shift(x: 6 * beat, y: 0)",
         {{"x", "Across", -40.0f, 40.0f, 0.0f}, {"y", "Down", -40.0f, 40.0f, 0.0f}}},
        {"glitch", "Glitch", "Slices that jump with the beat", "glitch(amount: 24 * beat, seed: floor(time * 12), slices: 20)",
         {{"amount", "Amount", 0.0f, 100.0f, 0.0f}, {"slices", "Slices", 2.0f, 64.0f, 0.0f}}},
        {"zoom_blur", "Zoom blur", "Rushes out of the middle", "zoom_blur(strength: 0.15, cx: 0.5, cy: 0.5)",
         {{"strength", "Strength", 0.0f, 0.5f, 0.0f}, {"cx", "Middle, across", 0.0f, 1.0f, 0.0f}, {"cy", "Middle, down", 0.0f, 1.0f, 0.0f}}},
        {"trail", "Trails", "The last pictures stay for a while", "trail(decay: 0.85, zoom: 1, dx: 0, dy: 0)",
         {{"decay", "How long", 0.0f, 0.99f, 0.0f}, {"zoom", "Grows", 0.9f, 1.1f, 1.0f}, {"dx", "Across", -20.0f, 20.0f, 0.0f}, {"dy", "Down", -20.0f, 20.0f, 0.0f}}},
        {"refract", "Broken glass", "Bends the picture", "refract(strength: 12, scale: 4, seed: 1, mode: 0)",
         {{"strength", "Strength", 0.0f, 60.0f, 0.0f}, {"scale", "Size", 1.0f, 20.0f, 0.0f}}},
        {"posterize", "Few colors", "Like a printed poster", "posterize(levels: 6)", {{"levels", "Levels", 2.0f, 32.0f, 0.0f}}},
        {"halftone_post", "Printed dots", "Like an old newspaper", "halftone_post(cell: 8, strength: 0.7)",
         {{"cell", "Dot size", 2.0f, 40.0f, 0.0f}, {"strength", "Strength", 0.0f, 1.0f, 0.0f}}},
        {"letterbox", "Cinema bars", "Black bars above and below", "letterbox(aspect: 2.39)", {{"aspect", "Shape", 1.0f, 4.0f, 0.0f}}},
    };
    return kinds;
}

std::vector<ParsedMaslCall> shotEffects(const std::string& source, const std::string& shot_name) {
    std::vector<ParsedMaslCall> out;
    const std::string code = onlyCode(source);
    const Block post = postBlock(code, shotBlock(source, code, shot_name));
    for (std::size_t i = post.open; post.close != npos && i < post.close; ++i) {
        if (!wordChar(code[i])) continue;
        auto call = parseMaslCallAt(source, i);
        if (!call.valid) { while (i < post.close && wordChar(code[i])) ++i; continue; }
        i = call.rparen_pos;
        out.push_back(std::move(call));
    }
    return out;
}

bool addEffect(std::string& source, const std::string& shot_name, const std::string& effect) {
    const std::string code = onlyCode(source);
    const Block shot = shotBlock(source, code, shot_name);
    if (shot.close == npos) return false;
    const Block post = postBlock(code, shot);
    // On a line of its own, in front of the closing bracket.
    const auto put = [&](std::size_t close, const std::string& lines) {
        std::size_t at = close;
        while (at > 0u && (source[at - 1u] == ' ' || source[at - 1u] == '\t')) --at;
        const bool own_line = at > 0u && source[at - 1u] == '\n';
        source.insert(own_line ? at : close, (own_line ? "" : "\n") + lines);
    };
    if (post.close != npos) put(post.close, "    " + effect + "\n");
    else put(shot.close, "  post {\n    " + effect + "\n  }\n");
    return true;
}

bool removeCall(std::string& source, const ParsedMaslCall& call) {
    if (!call.valid || call.rparen_pos >= source.size()) return false;
    std::size_t from = call.call_start, to = call.rparen_pos + 1u;
    std::size_t line = from, end = to;
    while (line > 0u && (source[line - 1u] == ' ' || source[line - 1u] == '\t')) --line;
    while (end < source.size() && (source[end] == ' ' || source[end] == '\t' || source[end] == '\r')) ++end;
    if ((line == 0u || source[line - 1u] == '\n') && (end == source.size() || source[end] == '\n')) { from = line; to = std::min(end + 1u, source.size()); }
    source.erase(from, to - from);
    return true;
}

std::string nameAsset(std::string& source, const std::string& path) {
    const std::string code = onlyCode(source);
    const std::size_t word = findWord(code, "assets", 0u, code.size());
    const Block list = word == npos ? Block{} : blockAfter(code, word);
    const std::string quoted = formatMaslStringLiteral(path);
    std::vector<std::string> taken;
    for (std::size_t i = list.open; list.close != npos && i < list.close; ++i) {
        if (!wordChar(code[i])) continue;
        std::size_t e = i;
        while (e < list.close && wordChar(code[e])) ++e;
        const std::string name = source.substr(i, e - i);
        const std::size_t value = code.find(':', e) == npos ? npos : source.find_first_not_of(" \t\r\n", code.find(':', e) + 1u);
        if (value != npos && source.compare(value, quoted.size(), quoted) == 0) return name;
        taken.push_back(name);
        i = e;
    }
    // "My Photo (2).png" becomes My_Photo_2; a name can't start with a number or be one that MASL uses itself.
    std::string stem = path.substr(path.find_last_of("/\\") == npos ? 0u : path.find_last_of("/\\") + 1u);
    stem = stem.substr(0u, stem.rfind('.'));
    std::string name = "pic";
    for (const char c : stem) {
        if (std::isalnum(static_cast<unsigned char>(c)) != 0 && static_cast<unsigned char>(c) < 0x80u) name += name == "pic" ? std::string("_") + c : std::string(1u, c);
        else if (name.back() != '_') name += '_';
    }
    while (name.back() == '_') name.pop_back();
    const std::string plain = name;
    for (int n = 2; std::find(taken.begin(), taken.end(), name) != taken.end(); ++n) name = plain + "_" + std::to_string(n);

    const std::string entry = name + ": " + quoted;
    if (list.close != npos) {
        std::size_t at = list.close;
        while (at > list.open && std::isspace(static_cast<unsigned char>(source[at - 1u]))) --at;
        source.insert(at, std::string(taken.empty() || source[at - 1u] == ',' ? "" : ",") + "\n  " + entry);
    } else {
        const std::size_t shot = findWord(code, "shot", 0u, code.size());
        if (shot == npos) return {};
        source.insert(shot, "assets {\n  " + entry + "\n}\n\n");
    }
    return name;
}

std::optional<MaslKeyframeTrack> keyframesOf(const std::string& source, const MaslParsedArg& arg) {
    if (arg.raw_value.rfind("keyframes", 0u) != 0u) return std::nullopt;
    for (auto& t : parseMaslKeyframeTracks(source)) {
        if (t.call_start == arg.value_start && t.call_end == arg.value_end) return std::move(t);
    }
    return std::nullopt;
}

int keyAt(const MaslKeyframeTrack& track, float time_sec) noexcept {
    for (std::size_t i = 0u; i < track.stops.size(); ++i) {
        if (std::fabs(track.stops[i].time_sec - time_sec) <= kSameKeySec) return static_cast<int>(i);
    }
    return -1;
}

MaslArgPatch withKey(const std::string& source, const MaslParsedArg& arg, float value, float time_sec) {
    const float t = std::max(0.0f, time_sec);
    std::vector<MaslKeyframeStop> stops;
    if (auto track = keyframesOf(source, arg)) {
        stops = std::move(track->stops);
        if (const int k = keyAt(MaslKeyframeTrack{{}, 0, -1, 0u, 0u, stops}, t); k >= 0) {
            stops[static_cast<std::size_t>(k)].value = value;
            return {arg.value_start, arg.value_end, formatMaslKeyframesCall(std::move(stops))};
        }
        // A keyframe that comes before all others: the one after it now moves, too.
        if (!stops.empty() && t < stops.front().time_sec) stops.front().ease = "sine_inout";
    }
    stops.push_back({t, value, "sine_inout"});
    return {arg.value_start, arg.value_end, formatMaslKeyframesCall(std::move(stops))};
}

std::optional<MaslArgPatch> withoutKey(const std::string& source, const MaslParsedArg& arg, float time_sec) {
    auto track = keyframesOf(source, arg);
    if (!track) return std::nullopt;
    const int k = keyAt(*track, time_sec);
    if (k < 0) return std::nullopt;
    if (track->stops.size() == 1u) return MaslArgPatch{arg.value_start, arg.value_end, formatMaslNumber(track->stops.front().value)};
    track->stops.erase(track->stops.begin() + k);
    return MaslArgPatch{arg.value_start, arg.value_end, formatMaslKeyframesCall(std::move(track->stops))};
}

MaslArgPatch movedBy(const std::string& source, const MaslParsedArg& arg, float now, float delta, float time_sec,
                     float canvas_w, float canvas_h) {
    MaslArgPatch p{arg.value_start, arg.value_end, arg.raw_value};
    if (arg.is_numeric || arg.is_dim_ratio) {
        p.replacement = formatMaslCoordForArg(arg, now + delta, canvas_w, canvas_h);
    } else if (keyframesOf(source, arg)) {
        p = withKey(source, arg, now + delta, time_sec);
    } else {
        p.replacement = shiftedExpression(arg.raw_value, delta);
    }
    return p;
}

std::vector<LyricLine> lyricLines(std::vector<VocalNoteData> notes, float pause_sec) {
    std::stable_sort(notes.begin(), notes.end(), [](const auto& a, const auto& b) { return a.start_sec < b.start_sec; });
    std::vector<LyricLine> out;
    bool latin_before = false;
    for (const auto& n : notes) {
        std::string word = n.lyric;
        while (!word.empty() && word.front() == ' ') word.erase(word.begin());
        const auto start = static_cast<float>(n.start_sec), end = static_cast<float>(n.start_sec + n.duration_sec);
        const bool breath = out.empty() || start - out.back().end_sec > pause_sec;
        const bool sound = word.empty() || word == "-" || word == "+" || word == "ー" || word.front() == '<' || word.front() == '/';
        if (sound) { // held on, or an event such as <breath>
            if (!breath && word.rfind('<', 0u) != 0u) out.back().end_sec = std::max(out.back().end_sec, end);
            if (word == "ー" && !breath) out.back().text += word;
            continue;
        }
        const bool latin = static_cast<unsigned char>(word.front()) < 0x80u;
        const bool hyphen = !breath && !out.back().text.empty() && out.back().text.back() == '-';
        if (breath) out.push_back({word, start, end});
        else {
            if (hyphen) out.back().text.pop_back(); // "hel-" "lo"
            else if (latin && latin_before) out.back().text += ' ';
            out.back().text += word;
            out.back().end_sec = std::max(out.back().end_sec, end);
        }
        latin_before = latin;
    }
    for (auto& l : out) while (!l.text.empty() && (l.text.back() == '-' || l.text.back() == ' ')) l.text.pop_back();
    // A line stays a moment longer, but not into the next one.
    for (std::size_t i = 0u; i < out.size(); ++i) {
        const float until = out[i].end_sec + 0.4f;
        out[i].end_sec = i + 1u < out.size() ? std::min(until, std::max(out[i].end_sec, out[i + 1u].start_sec)) : until;
    }
    return out;
}

MaslInsertResult writeLyrics(std::string& source, const std::vector<LyricLine>& lines, const std::string& active_shot_name) {
    MaslInsertResult res{};
    if (lines.empty()) return res;
    std::string words = "[", from = "[", to = "[";
    for (std::size_t i = 0u; i < lines.size(); ++i) {
        if (i > 0u) { words += ",\n              "; from += ", "; to += ", "; }
        std::string text;
        for (const char c : lines[i].text) { // braces would be read as a value to fill in
            if (c != '{' && c != '}') text += c;
        }
        words += formatMaslStringLiteral(text);
        from += formatMaslNumber(lines[i].start_sec);
        to += formatMaslNumber(lines[i].end_sec);
    }
    words += "]";
    from += "]";
    to += "]";

    const auto a = listOf(source, "lyrics"), b = listOf(source, "lyrics_from"), c = listOf(source, "lyrics_to");
    if (a && b && c) {
        if (!applyMaslPatches(source, {{a->first, a->second, words}, {b->first, b->second, from}, {c->first, c->second, to}})) return res;
        res.inserted = true;
        if (const auto p = source.find("text(lyrics["); p != std::string::npos) {
            res.inserted_line = 1 + static_cast<int>(std::count(source.begin(), source.begin() + static_cast<std::ptrdiff_t>(p), '\n'));
        }
        return res;
    }
    const auto shots = parseMaslShots(source);
    if (shots.empty()) return res;
    source.insert(shots.front().block_start, "// The words of the song, and from when to when each line is there (seconds)\nlet lyrics      = " + words +
                                                 "\nlet lyrics_from = " + from + "\nlet lyrics_to   = " + to + "\n\n");
    res = insertMaslStatementInShot(source,
        "for i in 0..len(lyrics) { if global_time >= lyrics_from[i] && global_time < lyrics_to[i] {\n"
        "    text(lyrics[i], width * 0.5, height * 0.86, size: 64, color: #FFFFFF, align: center, stroke: #00000099, stroke_width: 3, "
        "opacity: min(global_time - lyrics_from[i], lyrics_to[i] - global_time) * 5)\n"
        "  } }", active_shot_name);
    if (res.inserted) ++res.inserted_line; // the text itself, so that it can be selected
    return res;
}

bool fitToSong(std::string& source, float song_sec, float last_shot_start_sec) {
    const auto shots = parseMaslShots(source);
    const float length = song_sec - last_shot_start_sec;
    return !shots.empty() && length >= 0.25f && patchMaslShotDuration(source, shots.size() - 1u, length);
}

} // namespace melovio::state

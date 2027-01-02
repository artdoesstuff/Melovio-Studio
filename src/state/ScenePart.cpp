#include "ScenePart.hpp"

#include <wauvio/sfx.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <set>
#include <sstream>

namespace melovio::state {

namespace scenes = wauvio::sfx::scenes;

namespace {
std::string number(double v) {
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%.3f", v);
    std::string s(buf);
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
    return s == "-0" ? "0" : s;
}
std::string joined(const std::vector<std::string>& words, const char* by) {
    std::string s;
    for (const auto& w : words) s += (s.empty() ? "" : by) + w;
    return s;
}
/// Spaces would end a word, and "#" the line.
std::string oneWord(std::string s, char instead = '_') {
    for (char& c : s) if (std::isspace(static_cast<unsigned char>(c)) || c == '#' || c == '|') c = instead;
    return s;
}
} // namespace

std::string scenePartText(const scenes::Part& p) {
    std::ostringstream out;
    if (!p.words.empty()) out << "words " << joined(p.words, " ") << "\n";
    out << "kind " << p.kind << "\n";
    if (!p.implies.empty()) out << "implies " << joined(p.implies, " ") << "\n";
    if (p.indoors) out << "indoors\n";
    if (p.rate != 1.0) out << "rate " << number(p.rate) << "\n";
    if (p.space_size > 0.0) out << "space size=" << number(p.space_size) << " t60=" << number(p.space_t60) << " damp=" << number(p.space_damp) << "\n";
    const scenes::Element usual;
    for (const auto& e : p.elements) {
        std::vector<std::string> sounds;
        for (const auto& s : e.sounds) sounds.push_back(oneWord(s));
        if (sounds.empty()) continue;
        out << (e.event ? "event " : "bed ") << oneWord(e.name.empty() ? "sound" : e.name) << " : " << joined(sounds, "|") << " level=" << number(e.level);
        const auto one = [&](const char* name, double v, double otherwise) { if (number(v) != number(otherwise)) out << " " << name << "=" << number(v); };
        const auto two = [&](const char* name, const scenes::Range& r, const scenes::Range& otherwise) {
            if (number(r.lo) == number(otherwise.lo) && number(r.hi) == number(otherwise.hi)) return;
            out << " " << name << "=" << number(r.lo);
            if (number(r.hi) != number(r.lo)) out << ".." << number(r.hi);
        };
        one("width", e.width, usual.width);
        if (!e.event) {
            one("swell", e.swell, usual.swell);
            one("slow", e.slow, usual.slow);
            one("gust", e.gust, usual.gust);
        } else {
            one("rate", e.rate, usual.rate);
            one("voices", e.voices, usual.voices);
            two("count", e.count, usual.count);
            two("gap", e.gap, usual.gap);
            two("dist", e.dist, usual.dist);
            two("pan", e.pan, usual.pan);
            two("dur", e.dur, usual.dur);
            one("loose", e.loose, usual.loose);
            one("pitch", e.pitch, usual.pitch);
            one("walk", e.walk, usual.walk);
            if (e.moves) out << " moves";
        }
        if (!e.needs.empty()) out << " if=" << joined(e.needs, ",");
        if (!e.avoids.empty()) out << " not=" << joined(e.avoids, ",");
        out << "\n";
    }
    return out.str();
}

std::string scenePartExtras(const std::string& text) {
    std::string lost;
    if (text.find('#') != std::string::npos) lost = "comments";
    try {
        if (scenes::parse_part(text, "part").versions.size() > 1u) lost += lost.empty() ? "other versions" : " and other versions";
    } catch (const std::exception&) {}
    return lost;
}

scenes::Part newScenePart() {
    scenes::Part p;
    p.id = "my_place";
    p.kind = "place";
    p.space_size = 40.0;
    scenes::Element air;
    air.name = "air";
    air.sounds = {"wind_soft"};
    air.level = -38.0;
    air.swell = 4.0;
    scenes::Element birds;
    birds.event = true;
    birds.name = "birds";
    birds.sounds = {"bird_chirp", "bird_whistle"};
    birds.level = -30.0;
    birds.rate = 8.0;
    birds.voices = 2;
    birds.count = {2.0, 5.0};
    birds.gap = {0.25, 0.5};
    birds.dist = {8.0, 40.0};
    birds.pitch = 3.0;
    p.elements = {air, birds};
    return p;
}

scenes::Scene sceneWithPart(const scenes::Part& part, const std::string& words, const std::string& dir) {
    scenes::Scene sc = scenes::read(words, dir);
    sc.text = words + " " + part.id;
    // read() fills in "day" and "anywhere" when nothing says otherwise; here the part may.
    std::set<std::string> kinds{part.kind};
    for (const auto& p : scenes::parts()) if (sc.tags.count(p.id)) kinds.insert(p.kind);
    sc.tags.insert(part.id);
    for (const auto& other : part.implies) sc.tags.insert(other);
    if (!kinds.count("time")) sc.tags.insert("day");
    if (kinds.count("place")) sc.tags.erase("anywhere");
    else sc.tags.insert("anywhere");
    if (part.indoors) sc.tags.insert("indoors");
    const bool indoors = sc.tags.count("indoors") != 0;
    sc.rate *= part.rate;
    if (part.space_size > 0.0 && (!indoors || part.indoors)) { sc.space_size = part.space_size; sc.space_t60 = part.space_t60; sc.space_damp = part.space_damp; }
    for (auto e : part.elements) {
        const auto here = [&](const std::string& t) { return sc.tags.count(t) != 0; };
        if (!std::all_of(e.needs.begin(), e.needs.end(), here) || std::any_of(e.avoids.begin(), e.avoids.end(), here)) continue;
        e.outside = indoors && !part.indoors && part.kind != "thing";
        for (auto& s : e.sounds)
            if (s.find(".wsfx") != std::string::npos && !dir.empty() && !std::filesystem::path(s).is_absolute()) s = (std::filesystem::path(dir) / s).generic_string();
        sc.elements.push_back(std::move(e));
    }
    return sc;
}

const std::vector<std::string>& sceneSoundNames() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> v;
        for (const auto& s : scenes::kSounds) v.emplace_back(s.id);
        std::sort(v.begin(), v.end());
        const auto made = static_cast<std::ptrdiff_t>(v.size());
        for (const auto& s : wauvio::sfx::emoji_sounds::kPack) if (std::find(v.begin(), v.end(), s.id) == v.end()) v.emplace_back(s.id);
        std::sort(v.begin() + made, v.end());
        return v;
    }();
    return names;
}

std::string scenePartFileName(const std::string& wanted) {
    std::string s = oneWord(wanted);
    if (s.empty()) s = "my_place";
    if (!scenes::detail::is_scene_file(s)) s += scenes::WSCENE_EXT;
    return s;
}

} // namespace melovio::state

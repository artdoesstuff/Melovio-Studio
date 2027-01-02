// The documentation in docs/manual: its examples go through the real parsers, its links lead somewhere, and its lists hold
// what is really there. With MELOVIO_UPDATE_MANUAL=1 in the environment the lists are written anew instead.
#include "check.hpp"
#include "engine/InstrumentFactory.hpp"
#include "state/FxState.hpp"
#include "state/Manual.hpp"
#include "state/ThemeSpec.hpp"
#include "state/VisualGraph.hpp"

#include <wauvio/compose.hpp>
#include <wauvio/ext/genre/genre_registry.hpp>
#include <wauvio/ext/genre/wgp_format.hpp>
#include <wauvio/ext/presets/winst_format.hpp>
#include <wauvio/score.hpp>
#include <wauvio/sfx.hpp>
#include <wauvio/sfx/scenes/scene.hpp>

#ifdef MELOVIO_HAS_MASL
#include <masl.h>
#endif

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace manual = melovio::manual;
namespace sfx = wauvio::sfx;
using manual::Block;

static const fs::path kDocs = MELOVIO_MANUAL_DIR;
static const fs::path kDir = fs::temp_directory_path() / "melovio_manual_test";

static std::string read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::string s(std::istreambuf_iterator<char>(in), {});
    std::erase(s, '\r');
    return s;
}

static std::string replaced(std::string s, const std::string& what, const std::string& with) {
    for (std::size_t at = 0u; (at = s.find(what, at)) != std::string::npos; at += with.size()) s.replace(at, what.size(), with);
    return s;
}

// ---------------------------------------------------------------- Reading Markdown

static int markdown() {
    const auto p = manual::parse("x.md", "# Title\ngroup: G\nabout: A b.\nfile: .x\n\nfirst\n\n## One\nText **bold** and `a|b`\nin two lines, [there](y.md).\n"
                                         "- item\n2. second\n| a | b |\n| --- | --- |\n| `1\\|2` | c |\n\n```masl shot\nx\n\ny\n```\n## Two\r\nend");
    CHECK(p.title == "Title" && p.group == "G" && p.about == "A b." && p.file == ".x" && p.sections.size() == 3u);
    const auto& one = p.sections[1];
    CHECK(one.title == "One" && one.blocks.size() == 5u);
    CHECK(one.blocks[0].text.size() == 7u && one.blocks[0].text[1].kind == manual::Span::Kind::Bold && one.blocks[0].text[3].text == "a|b");
    CHECK(one.blocks[0].text[4].text == " in two lines, " && one.blocks[0].text[5].page == "y.md");
    CHECK(one.blocks[1].kind == Block::Kind::Bullet && one.blocks[2].kind == Block::Kind::Number && one.blocks[2].number == 2);
    CHECK(one.blocks[3].rows.size() == 2u && one.blocks[3].rows[1][0][0].text == "1|2");
    CHECK(one.blocks[4].code == "x\n\ny" && one.blocks[4].lang == "masl" && one.blocks[4].mode == "shot");
    CHECK(p.sections[2].title == "Two" && p.sections[2].plain == "end ");
    return 0;
}

static int pagesAndLinks() {
    std::set<std::string> ids, titles;
    for (const auto& p : manual::pages()) {
        CHECK(!p.title.empty() && !p.group.empty() && !p.about.empty() && !p.sections.empty());
        CHECK(ids.insert(p.id).second && titles.insert(p.title).second);
    }
    std::size_t files = 0u;
    for (const auto& f : fs::directory_iterator(kDocs)) files += f.path().extension() == ".md";
    CHECK(files == manual::pages().size());
    int bad = 0;
    const auto line = [&](const manual::Page& p, const std::vector<manual::Span>& spans) {
        for (const auto& s : spans) if (s.kind == manual::Span::Kind::Link && !manual::find(s.page)) { std::fprintf(stderr, "%s: no page %s\n", p.id.c_str(), s.page.c_str()); ++bad; }
    };
    for (const auto& p : manual::pages()) for (const auto& s : p.sections) {
        if (s.blocks.empty()) { std::fprintf(stderr, "%s: nothing under %s\n", p.id.c_str(), s.title.c_str()); ++bad; }
        for (const auto& b : s.blocks) {
            line(p, b.text);
            for (const auto& r : b.rows) {
                for (const auto& c : r) line(p, c);
                if (r.size() != b.rows[0].size()) { std::fprintf(stderr, "%s, %s: a row with %zu cells\n", p.id.c_str(), s.title.c_str(), r.size()); ++bad; }
            }
        }
    }
    CHECK(bad == 0);
    return 0;
}

static int searching() {
    const auto first = [](const char* q) { const auto h = manual::search(q); return h.empty() ? std::string() : manual::pages()[h[0].page].id + "/" + manual::pages()[h[0].page].sections[h[0].section].title; };
    CHECK(first("tuplets") == "20-score.md/Tuplets");
    CHECK(first("TRANSITION crossfade") == "40-masl.md/Shots");
    CHECK(manual::search("nothing is called qwxzy").empty() && manual::search("  ").empty());
    for (const auto& h : manual::search("drum")) CHECK(!h.excerpt.empty() && h.excerpt.size() < 150u);
    return 0;
}

// ---------------------------------------------------------------- Examples

using Problems = std::string;

static std::string indent(const std::string& s) { return replaced("\n" + s, "\n", "\n    ") + "\n"; }

static Problems checkScore(const Block& b) {
    std::string text = b.code;
    if (b.mode == "top") text += "\ntrack t : AcousticGrandPiano {\n    C4/1\n}\n";
    else if (b.mode == "part") text = "track t : AcousticGrandPiano {" + indent(text) + "}\n";
    else if (b.mode == "drums") text = "drums t : Kit808 {" + indent(text) + "}\n";
    else if (b.mode == "voice") text = "vocal t : yune {" + indent(text) + "}\n";
    Problems out;
    const auto sc = wauvio::score::parse(text, kDir.string());
    for (const auto& w : sc.warnings) out += w + "\n";
    if (sc.tracks.empty()) out += "no tracks\n";
    std::size_t events = 0u;
    for (const auto& t : sc.tracks) {
        events += t.events.size();
        if (t.kind == wauvio::score::TrackKind::Vocal) continue;
        const auto& reg = wauvio::instruments::ensure_builtin_instruments_registered();
        if (!reg.find_instrument(t.source) && !reg.find_drum_kit(t.source)) out += "no instrument " + t.source + "\n";
    }
    if (events == 0u) out += "nothing plays\n";
    return out;
}

static Problems checkTheme(const Block& b) {
    const auto r = melovio::theme::parse(b.code);
    Problems out = r.error;
    for (const auto& w : r.theme.warnings) out += w + "\n";
    return out;
}

static Problems checkWsfx(const Block& b) {
    sfx::wsfx::WsfxPreset p;
    std::string err;
    if (!sfx::wsfx::parse(b.code, p, &err)) return err;
    for (const auto& w : p.warnings) err += w + "\n";
    const auto preset = sfx::wsfx::to_preset(p, &sfx::builtin_registry());
    if (preset.id.empty()) err += "no id\n";
    return err;
}

static Problems checkWinst(const Block& b) {
    wauvio::music::winst::WinstPreset p;
    std::string err;
    if (!wauvio::music::winst::parse(b.code, p, &err)) return err;
    return p.name.empty() ? "no name" : "";
}

static Problems checkWgp(const Block& b) {
    wauvio::music::genre::GenrePreset p;
    std::string err;
    if (!wauvio::music::genre::wgp::parse(b.code, p, &err)) return err;
    return p.name.empty() ? "no name" : "";
}

static Problems checkWcp(const Block& b) {
    wauvio::compose::WcpBank bank;
    std::string err;
    if (!wauvio::compose::wcp_from_text(b.code, bank, &err)) return err;
    for (const auto& p : bank.progressions) if (p.chords.empty()) return "no chords";
    return bank.progressions.empty() && bank.motifs.empty() ? "empty" : "";
}

static Problems checkWscene(const Block& b) {
    std::ofstream(kDir / "harbour.wscene", std::ios::binary) << b.code;
    Problems out;
    for (const auto& w : sfx::scenes::read("harbour.wscene at night", kDir.string(), 1).unknown) out += "not known: " + w + "\n";
    const auto day = sfx::scenes::read("harbour.wscene", kDir.string(), 1);
    if (day.elements.size() < 2u) out += "too little to hear\n";
    sfx::scenes::render(day, 1.0, 22050, 1u);       // says so if a sound is missing
    return out;
}

#ifdef MELOVIO_HAS_MASL
struct Engine {
    masl_engine_t* e = masl_create(4u * 1024u * 1024u);
    ~Engine() { masl_destroy(e); }
};

static Problems checkMasl(const Block& b) {
    std::string text = b.code;
    if (b.mode == "shot") text = "canvas 1920x1080 @ 60fps\nbpm 120\nshot \"s\" (4s) {" + indent(text) + "}\n";
    else if (b.mode == "top") text = "canvas 1920x1080 @ 60fps\nbpm 120\n" + text + "\nshot \"s\" (4s) { circle(100, 100, 50) }\n";
    Engine eng;
    const auto path = (kDir / "example.masl").string();
    if (!masl_compile_with_path(eng.e, text.data(), text.size(), path.c_str())) return masl_get_error(eng.e);
    std::size_t drawn = 0u;
    for (const float t : {0.0f, 0.4f, 1.1f, 2.2f, 3.3f}) {
        if (!masl_eval_frame(eng.e, t)) return std::string("frame: ") + masl_get_error(eng.e);
        drawn += masl_get_draw_cmd_count(eng.e);
    }
    return drawn == 0u ? "nothing is drawn" : "";
}

/// A pack is checked by using it: each of its emitters is shown.
static Problems checkPack(const Block& b) {
    const auto path = kDir / "checked.msprt";
    std::ofstream(path, std::ios::binary) << b.code;
    Engine eng;
    std::string text = "canvas 640x360 @ 60fps\nbpm 120\nimport \"checked.msprt\"\nshot \"s\" (4s) {\n";
    for (std::size_t at = b.code.find("emitter "); at != std::string::npos; at = b.code.find("emitter ", at + 1u)) text += "emitter(320, 180, like: " + b.code.substr(at + 8u, b.code.find('(', at) - at - 8u) + ")\n";
    text += "}\n";
    const auto script = (kDir / "example.masl").string();
    if (!masl_make_pack(eng.e, b.code.data(), b.code.size(), path.string().c_str()) || !masl_compile_with_path(eng.e, text.data(), text.size(), script.c_str())) return masl_get_error(eng.e);
    if (!masl_eval_frame(eng.e, 0.6f)) return std::string("frame: ") + masl_get_error(eng.e);
    return masl_get_draw_cmd_count(eng.e) < 20u ? "too few particles" : "";
}

static void keepGlsl(masl_engine_t* e) {
    static int n = 0;
    if (const char* dir = std::getenv("MELOVIO_GLSL_DIR")) std::ofstream(fs::path(dir) / ("manual" + std::to_string(n++) + ".frag")) << masl_get_transpiled_glsl(e);
}

static Problems checkMssl(const Block& b) {
    Engine eng;
    if (!masl_compile_mssl_preview(eng.e, b.code.data(), b.code.size())) return masl_get_error(eng.e);
    masl_compile_mssl_to_glsl(eng.e, b.code.data(), b.code.size(), b.code.find("(draw)") != std::string::npos);
    keepGlsl(eng.e);
    return {};
}

static Problems check3D(const Block& b) {
    Engine eng;
    if (!masl_compile_sdf3d_to_glsl(eng.e, b.code.data(), b.code.size(), b.lang == "msscene", nullptr)) return masl_get_error(eng.e);
    keepGlsl(eng.e);
    return {};
}
#endif

static int examples() {
    fs::create_directories(kDir);
    for (const auto& p : manual::pages()) for (const auto& s : p.sections) for (const auto& b : s.blocks) {     // for the scripts that use them
        if (b.lang == "msscene" && !fs::exists(kDir / "scene.msscene")) std::ofstream(kDir / "scene.msscene", std::ios::binary) << b.code;
        if (b.lang == "msprt") std::ofstream(kDir / "embers.msprt", std::ios::binary) << b.code;
    }
    std::map<std::string, std::function<Problems(const Block&)>> checks{
        {"wscore", checkScore}, {"mstyle", checkTheme}, {"wsfx", checkWsfx}, {"winst", checkWinst}, {"wgp", checkWgp}, {"wcp", checkWcp}, {"wscene", checkWscene},
#ifdef MELOVIO_HAS_MASL
        {"masl", checkMasl}, {"mssl", checkMssl}, {"msobj", check3D}, {"msscene", check3D}, {"msprt", checkPack},
#endif
    };
    int bad = 0, good = 0;
    for (const auto& p : manual::pages()) for (const auto& s : p.sections) for (const auto& b : s.blocks) {
        if (b.kind != Block::Kind::Code || b.lang == "text") continue;
        const auto check = checks.find(b.lang);
        if (check == checks.end()) {
#ifndef MELOVIO_HAS_MASL
            if (b.lang[0] == 'm') continue;
#endif
            std::fprintf(stderr, "%s, %s: unknown language '%s'\n", p.id.c_str(), s.title.c_str(), b.lang.c_str());
            ++bad;
            continue;
        }
        Problems wrong;
        try { wrong = check->second(b); } catch (const std::exception& e) { wrong = e.what(); }
        if (wrong.empty()) ++good;
        else { std::fprintf(stderr, "%s, %s (%s): %s\n", p.id.c_str(), s.title.c_str(), b.lang.c_str(), wrong.c_str()); ++bad; }
    }
    std::printf("    %d examples work\n", good);
    fs::remove_all(kDir);
    CHECK(bad == 0);
    return 0;
}

// ---------------------------------------------------------------- Lists

static std::string number(double v) {
    char s[32];
    std::snprintf(s, sizeof(s), "%g", v);
    return s;
}

/// What a person wrote behind a name in a table of the page, so that a new list keeps it.
static std::string noteOf(const std::string& page, const std::string& name) {
    const std::string start = "| **" + name + "** | ";
    const auto at = page.find(start);
    if (at == std::string::npos) return {};
    const auto from = at + start.size();
    return page.substr(from, page.find(" |", from) - from);
}

static std::string instruments() {
    std::vector<std::string> families;
    std::map<std::string, std::string> names, variants;
    for (const auto& e : melovio::engine::instrumentCatalog()) {
        const std::string family = e.family;
        if (!names.count(family)) families.push_back(family);
        auto& line = (std::string(e.title) == e.name ? names : variants)[family];
        line += (line.empty() ? "`" : " `") + std::string(e.name) + "`";
    }
    std::string out;
    for (const auto& f : families) {
        std::string title = replaced(f, "_", " ");
        title[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(title[0])));
        out += "## " + title + "\n" + names[f] + "\n\n";
        if (!variants[f].empty()) out += "Variants: " + variants[f] + "\n\n";
    }
    return out;
}

static std::string sounds() {
    std::vector<std::string> groups;
    std::map<std::string, std::string> rows;
    for (const auto& p : sfx::builtin_registry().all()) {
        const std::string g = sfx::category_name(p.category);
        if (!rows.count(g)) groups.push_back(g);
        rows[g] += "| `" + p.id + "` | " + replaced(p.description, "|", "\\|") + " |\n";
    }
    std::string out;
    for (const auto& g : groups) out += "## " + g + "\n| Name | What it is |\n| --- | --- |\n" + rows[g] + "\n";
    return out;
}

static std::string emoji() {
    std::string out = "| Sound | Emoji |\n| --- | --- |\n";
    for (const auto& e : sfx::emoji_sounds::kPack) {
        const std::string text = e.text;
        const auto at = text.find("name \"") + 6u;
        out += "| " + text.substr(at, text.find('"', at) - at) + " | " + e.emojis + " |\n";
    }
    return out;
}

static std::string effects() {
    using namespace melovio::state;
    std::vector<std::string> groups;
    std::map<std::string, std::string> rows;
    const std::string page = read(kDocs / "25-effects.md");
    for (std::size_t i = 0u; i < static_cast<std::size_t>(FxType::Count); ++i) {
        const auto& fx = fxInfo(static_cast<FxType>(i));
        if (!rows.count(fx.group)) groups.push_back(fx.group);
        std::string knobs;
        for (const auto& k : fx.params) {
            if (!k.label) break;
            knobs += (knobs.empty() ? "" : ", ") + std::string(k.label);
            if (k.choices) {
                knobs += ": ";
                for (int c = 0; c < k.choice_count; ++c) knobs += (c ? " / " : "") + std::string(k.choices[c]);
            } else if (k.toggle) knobs += k.def > 0.5f ? " (on)" : " (off)";
            else knobs += " (" + number(k.def) + ", " + number(k.min) + " to " + number(k.max) + ")";
        }
        rows[fx.group] += "| **" + std::string(fx.name) + "** | " + noteOf(page, fx.name) + " | " + knobs + " |\n";
    }
    std::string out;
    for (const auto& g : groups) out += "## " + g + "\n| Effect | What it is good for | Knobs |\n| --- | --- | --- |\n" + rows[g] + "\n";
    return out;
}

static std::string genres() {
    std::string out;
    for (const auto& f : wauvio::music::genre::families()) {
        out += "### " + f + "\n| Genre | Usual tempo | |\n| --- | --- | --- |\n";
        for (const auto& g : wauvio::music::genre::in_family(f))
            out += "| " + g->name + " | " + (g->bpm_max > 0.0 ? number(g->bpm_min) + " to " + number(g->bpm_max) : "") + " | " + replaced(g->description, "|", "\\|") + " |\n";
        out += "\n";
    }
    return out;
}

static std::string scenes() {
    static constexpr std::pair<const char*, const char*> kKinds[] = {{"place", "Places"}, {"weather", "Weather"}, {"time", "Time"}, {"thing", "Things"}, {"amount", "How much"}};
    std::string out = "| | Words that mean the same |\n| --- | --- |\n";
    for (const auto& [kind, title] : kKinds)
        for (const auto& p : sfx::scenes::parts()) {
            if (p.kind != kind) continue;
            out += "| " + std::string(title) + " | ";
            for (const auto& w : p.words) out += (w == p.words.front() ? "`" : " `") + w + "`";
            out += " |\n";
        }
    return out;
}

static std::string sceneSounds() {
    std::set<std::string> names;
    for (const auto& p : sfx::scenes::parts()) for (const auto& e : p.elements) for (const auto& s : e.sounds) names.insert(s);
    std::string out;
    for (const auto& n : names) out += (out.empty() ? "`" : " `") + n + "`";
    return out + "\n";
}

static std::string nodes() {
    using namespace melovio::state;
    std::vector<NodeCategory> order;
    std::map<NodeCategory, std::string> rows;
    const std::string page = read(kDocs / "47-nodes.md");
    for (const auto& d : allVisualNodeDefs()) {
        if (!rows.count(d.category)) order.push_back(d.category);
        std::string ends;
        const auto pins = [&](const char* what, const std::vector<PinDef>& list) {
            if (list.empty()) return;
            ends += (ends.empty() ? "" : " ") + std::string(what) + ":";
            for (const auto& p : list) ends += " `" + std::string(p.name) + "`";
            ends += ".";
        };
        pins("In", d.inputs);
        pins("Out", d.outputs);
        for (const auto& p : d.default_params) {
            const auto choices = visualParamChoices(d.type_id, p.name);
            if (choices.empty()) continue;
            ends += " " + p.name + ":";
            for (const char* c : choices) ends += " `" + std::string(c) + "`";
            ends += ".";
        }
        rows[d.category] += "| **" + std::string(d.title) + "** | " + noteOf(page, d.title) + " | " + ends + " |\n";
    }
    std::string out;
    for (const auto c : order) out += "## " + std::string(nodeCategoryName(c)) + "\n| Node | What it does | In and out |\n| --- | --- | --- |\n" + rows[c] + "\n";
    return out;
}

static std::string themeColors() {
    std::string out = "| Color | Where it is |\n| --- | --- |\n";
    for (std::size_t i = 0u; i < melovio::theme::kTokens; ++i) {
        const auto t = static_cast<melovio::theme::Token>(i);
        out += "| `" + std::string(melovio::theme::tokenName(t)) + "` | " + melovio::theme::tokenHelp(t) + " |\n";
    }
    return out;
}

static int lists() {
    const std::map<std::string, std::string (*)()> made{{"instruments", instruments}, {"sounds", sounds}, {"emoji", emoji}, {"effects", effects}, {"genres", genres},
                                                        {"scenes", scenes}, {"scene_sounds", sceneSounds}, {"nodes", nodes}, {"theme_colors", themeColors}};
    const bool update = std::getenv("MELOVIO_UPDATE_MANUAL") != nullptr;
    std::size_t found = 0u;
    int old = 0;
    for (const auto& page : manual::pages()) {
        std::string text = read(kDocs / page.id);
        const std::string before = text;
        for (const auto& [name, make] : made) {
            const std::string open = "<!-- list:" + name + " -->\n";
            const auto at = text.find(open);
            if (at == std::string::npos) continue;
            ++found;
            const auto from = at + open.size(), to = text.find("<!-- /list -->", from);
            CHECK(to != std::string::npos);
            const std::string want = make();
            if (want.find("** |  |") != std::string::npos) { std::fprintf(stderr, "%s: something in the list has no description yet\n", page.id.c_str()); ++old; }
            if (text.compare(from, to - from, want) != 0) {
                text.replace(from, to - from, want);
                if (!update) { std::fprintf(stderr, "%s: the list of %s is out of date. Run this test with MELOVIO_UPDATE_MANUAL=1.\n", page.id.c_str(), name.c_str()); ++old; }
            }
        }
        if (update && text != before) std::ofstream(kDocs / page.id, std::ios::binary) << text;
    }
    CHECK(found == made.size());
    CHECK(old == 0);
    return 0;
}

int main() {
    if (std::getenv("MELOVIO_UPDATE_MANUAL")) { RUN(lists); std::puts("Written. Build again to check the pages."); return 0; }
    RUN(markdown);
    RUN(pagesAndLinks);
    RUN(searching);
    RUN(lists);
    RUN(examples);
    std::puts("manual_test: all passed");
    return 0;
}

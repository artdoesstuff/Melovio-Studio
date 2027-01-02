// Themes, settings, the command search, undo of scripts, and Discord's Rich Presence. None of it needs a window.
#include "check.hpp"
#include "app/DiscordPresence.hpp"
#include "app/Recovery.hpp"
#include "app/Settings.hpp"
#include "state/Fuzzy.hpp"
#include "state/MaslTimelineModel.hpp"
#include "state/SourceParams.hpp"
#include "state/ThemeSpec.hpp"
#include "ui/EditHistory.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
namespace theme = melovio::theme;
using theme::Token;

static const fs::path kDir = fs::temp_directory_path() / "melovio_shell_test";

static void write(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}
static std::string read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}
static bool near(theme::Color c, int r, int g, int b, int a = 255) {
    const auto is = [](float v, int want) { return std::fabs(v * 255.0f - static_cast<float>(want)) < 1.01f; };
    return is(c.r, r) && is(c.g, g) && is(c.b, b) && is(c.a, a);
}

static int themeLanguage() {
    const auto r = theme::parse(R"(// a comment
theme "Test \"1\"" { author = "Me"  version = "2" }
palette { base = #102030  glow = rgb(200, 100, 50) }
colors {
    background = base
    text = #FFF
    accent = mix(glow, base, 50%)     /* between */
    good = alpha(#00FF00, 50%)
    window = lighten(base, 10%)
}
shape { rounding = 3  padding = 4, 5  window_opacity = 80% }
fonts { ui = "fonts/a.ttf", 18 }
images { background = "b.png", fit: tile, opacity: 35% }
)");
    CHECK(r.ok && r.error.empty());
    const auto& t = r.theme;
    CHECK(t.name == "Test \"1\"" && t.author == "Me" && t.warnings.empty() && !t.is_default);
    CHECK(near(t[Token::Background], 16, 32, 48) && near(t[Token::Text], 255, 255, 255));
    CHECK(near(t[Token::Accent], 108, 66, 49) && near(t[Token::Good], 0, 255, 0, 128));
    CHECK(theme::brightness(t[Token::Window]) > theme::brightness(t[Token::Background]));
    CHECK(t.shape.rounding == 3.0f && t.shape.padding[0] == 4.0f && t.shape.padding[1] == 5.0f && std::fabs(t.window_opacity - 0.8f) < 1e-4f);
    CHECK(t.ui_font.asset == "fonts/a.ttf" && t.ui_font.size == 18.0f);
    CHECK(t.background.fit == theme::Fit::Tile && std::fabs(t.background.opacity - 0.35f) < 1e-4f);
    CHECK((theme::assetNames(t) == std::vector<std::string>{"fonts/a.ttf", "b.png"}));

    // What is wrong is said with its line; what is only unknown is no error.
    CHECK(!theme::parse("theme \"x\" { }\ncolors {\n    text = mix(#FFF\n}").ok);
    const auto bad = theme::parse("theme \"x\" { }\ncolors {\n    text = nothing\n}");
    CHECK(!bad.ok && bad.line == 3 && bad.error.find("Line 3") == 0u);
    const auto open = theme::parse("theme \"x\" {\ncolors { text = #FFF }\n");
    CHECK(!open.ok && open.line == 1);
    const auto odd = theme::parse("theme \"x\" { }\ncolors { backgruond = #000 }\nfuture { a = 1 }");
    CHECK(odd.ok && odd.theme.warnings.size() == 2u && odd.theme.warnings[0].find("background") != std::string::npos);
    CHECK(!theme::parse("").ok && !theme::parse("colors { }").ok && !theme::parse("theme \"x\" { } palette { a = a } colors { text = a }").ok);
    for (const char* path : {"../secret.png", "/etc/passwd", "C:\\x.png", "a/../../b.png", "..\\b.png"}) {
        std::string quoted;
        for (const char* c = path; *c; ++c) { if (*c == '\\') quoted += '\\'; quoted += *c; }
        CHECK(!theme::parse("theme \"x\" { }\nimages { background = \"" + quoted + "\" }").ok);
    }
    return 0;
}

static int builtInThemes() {
    const auto& all = theme::builtIn();
    CHECK(all.size() >= 5u && all.front().is_default && all.front().name == "Obsidian");
    std::set<std::string> names;
    for (const auto& t : all) {
        CHECK(names.insert(t.name).second && t.warnings.empty());
        // Text has to be readable on everything that it is written on.
        for (const Token on : {Token::Background, Token::Window, Token::Panel, Token::Popup, Token::Field, Token::Button, Token::Title, Token::Menu, Token::CodeBackground})
            CHECK(std::fabs(theme::brightness(t[Token::Text]) - theme::brightness(t[on])) > 0.45f);
        CHECK(std::fabs(theme::brightness(t[Token::CodeText]) - theme::brightness(t[Token::CodeBackground])) > 0.45f);
    }
    // Studio's own look leaves every color alone.
    const theme::Color any{0.3f, 0.7f, 0.1f, 0.4f};
    CHECK(theme::recolor(all.front(), any) == any);
    CHECK(theme::recolor(all[2], {0.0f, 0.0f, 0.0f, 0.5f}) == (theme::Color{0.0f, 0.0f, 0.0f, 0.5f}));
    const auto own = theme::parse(theme::starterSource("My \"own\" theme"));
    CHECK(own.ok && own.theme.name == "My \"own\" theme" && own.theme.warnings.empty());
    return 0;
}

static int themeEditing() {
    std::string s = theme::starterSource("A");
    s = theme::setColor(s, Token::Accent, {1.0f, 0.0f, 0.0f, 1.0f});
    s = theme::setColor(s, Token::Canvas, {0.0f, 0.0f, 1.0f, 0.5f});        // stands there only as a comment
    s = theme::setColor(s, Token::Canvas, {0.0f, 1.0f, 1.0f, 1.0f});
    auto r = theme::parse(s);
    CHECK(r.ok && near(r.theme[Token::Accent], 255, 0, 0) && near(r.theme[Token::Canvas], 0, 255, 255));
    CHECK(s.find("accent     = #FF0000\n") != std::string::npos);
    // In one line, with a comment behind it, and without the block.
    s = theme::setColor("theme \"B\" { }\ncolors { text = #FFF }", Token::Text, {0.0f, 0.0f, 0.0f, 1.0f});
    CHECK(theme::parse(s).ok && near(theme::parse(s).theme[Token::Text], 0, 0, 0));
    s = theme::setColor("theme \"B\" { }\ncolors {\n  text = mix(#FFF, #000, 5%) // text = here\n}\n", Token::Text, {0.0f, 1.0f, 0.0f, 1.0f});
    CHECK(s.find("text = #00FF00 // text = here\n") != std::string::npos);
    s = theme::setColor("theme \"B\" { }\n", Token::Bad, {1.0f, 1.0f, 0.0f, 1.0f});
    CHECK(theme::parse(s).ok && near(theme::parse(s).theme[Token::Bad], 255, 255, 0));
    s = theme::setName("// theme \"no\"\ntheme \"B\" { author = \"theme\" }\n", "C \"c\"");
    CHECK(theme::parse(s).ok && theme::parse(s).theme.name == "C \"c\"" && theme::parse(s).theme.author == "theme");
    return 0;
}

static int themePackages() {
    const fs::path folder = kDir / "theme";
    const std::string png("\x89PNG\r\n\x1a\n rest of a picture", 27);
    write(folder / "look.mstyle", "theme \"Päck\" { author = \"Me\" }\ncolors { accent = #FF8800 }\nimages { background = \"pics/b.png\" }\n");
    write(folder / "pics" / "b.png", png);
    auto r = theme::load(folder / "look.mstyle");
    CHECK(r.ok && r.theme.assets.size() == 1u);
    std::string error;
    CHECK(theme::pack(r.theme, kDir / "look.mtheme", error) && error.empty());
    const auto p = theme::load(kDir / "look.mtheme");
    CHECK(p.ok && p.theme.name == "Päck" && p.theme.assets == r.theme.assets && p.theme.colors == r.theme.colors && p.theme.source == r.theme.source);
    // And back into files.
    const auto file = theme::unpack(p.theme, kDir / "again", error);
    CHECK(error.empty() && theme::load(file).ok && read(kDir / "again" / "pics" / "b.png") == png);
    theme::unpack(p.theme, kDir / "again", error);
    CHECK(!error.empty());      // never over somebody's files

    // Damaged and foreign files are turned away.
    std::string bytes = read(kDir / "look.mtheme");
    for (const std::size_t at : {std::size_t{0}, bytes.size() / 3u, bytes.size() / 2u, bytes.size() - 2u}) {
        std::string broken = bytes;
        broken[at] = static_cast<char>(broken[at] ^ 0x5A);
        write(kDir / "broken.mtheme", broken);
        CHECK(!theme::load(kDir / "broken.mtheme").ok);
    }
    for (std::size_t n = 0u; n < bytes.size(); n += 7u) {
        write(kDir / "broken.mtheme", bytes.substr(0u, n));
        CHECK(!theme::load(kDir / "broken.mtheme").ok);
    }
    CHECK(!theme::load(kDir / "missing.mtheme").ok && !theme::load(kDir / "missing.mstyle").ok);
    write(folder / "font.mstyle", "theme \"F\" { }\nfonts { ui = \"f.ttf\" }\n");
    write(folder / "f.ttf", "this is no font");
    CHECK(!theme::load(folder / "font.mstyle").ok);
#ifndef _WIN32
    write(kDir / "secret.png", png);
    std::error_code ec;
    fs::create_symlink(kDir / "secret.png", folder / "link.png", ec);
    write(folder / "link.mstyle", "theme \"L\" { }\nimages { background = \"link.png\" }\n");
    CHECK(ec || !theme::load(folder / "link.mstyle").ok);
#endif
    return 0;
}

static int settingsFile() {
    const fs::path file = kDir / "sub" / "settings.txt";
    {
        melovio::app::Settings s(file);
        s.set("theme", std::string("file:/a = b\\c\nline 2"));
        s.set("scale", 1.25f);
        s.set("discord", true);
        for (int i = 0; i < 20; ++i) s.opened("/songs/" + std::to_string(i) + ".mvp");
        s.opened("/songs/15.mvp");
        s.forget("/songs/18.mvp");
        s.save();
    }
    const melovio::app::Settings s(file);
    CHECK(s.text("theme") == "file:/a = b\\c\nline 2" && s.number("scale", 1.0f) == 1.25f && s.flag("discord", false));
    CHECK(s.number("theme", 7.0f) == 7.0f && s.text("none", "x") == "x" && !s.flag("none", false));
    CHECK(s.recent().size() == 11u && s.recent()[0] == "/songs/15.mvp" && s.recent()[1] == "/songs/19.mvp" && s.recent()[2] == "/songs/17.mvp");
    melovio::app::Settings nowhere;
    nowhere.set("a", std::string("b"));
    nowhere.save();
    CHECK(nowhere.text("a") == "b");
    return 0;
}

static int commandSearch() {
    using melovio::state::fuzzyScore;
    CHECK(fuzzyScore("ex mi", "Export MIDI...") > 0 && fuzzyScore("zzz", "Export MIDI...") == 0);
    CHECK(fuzzyScore("th pa", "Theme: Paper Look") > fuzzyScore("th pa", "Split the clip at the playing position Arrange"));
    CHECK(fuzzyScore("save", "Save as...") > fuzzyScore("save", "Show a vocal editor"));
    CHECK(fuzzyScore("mix", "Go to Mix") > fuzzyScore("mix", "Metronome in exports"));
    CHECK(fuzzyScore("", "Anything") > 0);
    return 0;
}

static int scriptUndo() {
    melovio::ui::EditHistory h;
    std::string a = "a", b = "b";
    const auto watch = [&](bool busy = false) { h.watch(1u, a, busy); h.watch(2u, b, busy); };
    const auto set = [&](std::uint64_t doc, const std::string& text) { (doc == 1u ? a : b) = text; };
    watch();
    a = "a1"; watch(true);
    a = "a12"; watch(true);
    a = "a123"; watch();        // typing is one step
    b = "b1"; watch();
    CHECK(h.undo(set) && b == "b" && a == "a123");
    watch();
    CHECK(h.undo(set) && a == "a" && !h.canUndo());
    watch();
    CHECK(h.redo(set) && a == "a123");
    a = "other"; watch();
    CHECK(!h.canRedo() && h.undo(set) && a == "a123");
    h.forget(1u);
    CHECK(!h.canUndo() && !h.canRedo());
    return 0;
}

static int compilerMessages() {
    using melovio::state::parseMaslErrorPlace;
    CHECK(parseMaslErrorPlace("no place at all").line == 0);
    CHECK(parseMaslErrorPlace("Line 12: unexpected token").line == 12);
    return 0;
}

static int discordMessages() {
    const auto json = melovio::app::DiscordPresence::activityJson({"Mixing \"loud\"\n", "My song", 1234}, 42, 7);
    CHECK(json.find("\"SET_ACTIVITY\"") != std::string::npos && json.find("\\\"loud\\\"") != std::string::npos && json.find('\n') == std::string::npos);
    CHECK(json.find("1234") != std::string::npos && json.find("\"pid\":42") != std::string::npos);
#ifndef _WIN32
    // A stand-in for the Discord app.
    const fs::path run = kDir / "run";
    fs::create_directories(run);
    setenv("XDG_RUNTIME_DIR", run.string().c_str(), 1);
    const int server = socket(AF_UNIX, SOCK_STREAM, 0);
    sockaddr_un at{};
    at.sun_family = AF_UNIX;
    const std::string path = (run / "discord-ipc-0").string();
    CHECK(path.size() < sizeof(at.sun_path));
    path.copy(at.sun_path, path.size());
    CHECK(server >= 0 && bind(server, reinterpret_cast<sockaddr*>(&at), sizeof(at)) == 0 && listen(server, 1) == 0);

    const auto ready = [](int s) { pollfd p{s, POLLIN, 0}; return poll(&p, 1, 8000) == 1; };
    const auto all = [&](int s, std::size_t n) {
        std::string out;
        while (out.size() < n && ready(s)) {
            char c[512];
            const auto got = recv(s, c, std::min(sizeof(c), n - out.size()), 0);
            if (got <= 0) break;
            out.append(c, static_cast<std::size_t>(got));
        }
        return out;
    };
    const auto message = [&](int s, int& op) {
        const std::string head = all(s, 8u);
        op = -1;
        if (head.size() < 8u) return std::string();
        op = head[0];
        return all(s, static_cast<unsigned char>(head[4]) + 256u * static_cast<unsigned char>(head[5]));
    };
    const auto answer = [](int s, const std::string& json_text) {
        std::string m(8u, '\0');
        m[0] = 1;
        m[4] = static_cast<char>(json_text.size());
        m += json_text;
        return ::send(s, m.data(), m.size(), 0) == static_cast<ssize_t>(m.size());
    };

    melovio::app::DiscordPresence discord;
    discord.show({"Mixing", "", 99});
    CHECK(ready(server));
    const int peer = accept(server, nullptr, nullptr);
    int op = 0;
    const std::string hello = message(peer, op);
    CHECK(op == 0 && hello.find(melovio::app::DiscordPresence::kApplicationId) != std::string::npos);
    CHECK(answer(peer, R"({"cmd":"DISPATCH","evt":"READY","data":{}})"));
    const std::string shown = message(peer, op);
    CHECK(op == 1 && shown.find("Mixing") != std::string::npos && shown.find("SET_ACTIVITY") != std::string::npos);
    CHECK(discord.status() == melovio::app::DiscordPresence::Status::Connected);
    discord.stop();
    CHECK(discord.status() == melovio::app::DiscordPresence::Status::Off);
    const std::string gone = message(peer, op);          // the line is taken away, or the connection just ends
    CHECK(gone.empty() || gone.find("Mixing") == std::string::npos);
    ::close(peer);
    ::close(server);
    fs::remove(path);

    // Without Discord, nothing happens and nothing hangs.
    const auto before = std::chrono::steady_clock::now();
    discord.show({"Mixing", "", 99});
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    discord.stop();
    CHECK(std::chrono::steady_clock::now() - before < std::chrono::seconds(2));
#endif
    return 0;
}

// Controls read the values of shaders and 3D files and write them back without touching the rest.
static int sourceValues() {
    using namespace melovio::state;
    std::string shader = "// param no: 1\nshader glow {\n  param speed: 1.8 // 0..5\n  param off: (0.5, -2)\n  color tint: #38D9C8\n"
                         "  fn pixel(uv) { let speed2 = 3.0; return tint; }\n}\n";
    auto blocks = findSourceBlocks(shader);
    CHECK(blocks.size() == 1u && blocks[0].kind == "param" && blocks[0].fields.size() == 3u);
    const auto* speed = blocks[0].field("speed");
    CHECK(speed && speed->kind == SourceField::Kind::Numbers && speed->ranged && speed->low == 0.0f && speed->high == 5.0f);
    CHECK(std::fabs(speed->parts[0].value - 1.8f) < 1e-5f);
    const auto* off = blocks[0].field("off");
    CHECK(off && off->parts.size() == 2u && off->parts[1].value == -2.0f && !off->ranged);
    const auto* tint = blocks[0].field("tint");
    CHECK(tint && tint->kind == SourceField::Kind::Color && std::fabs(tint->color[1] - 217.0f / 255.0f) < 1e-3f);
    patchSource(shader, tint->begin, tint->end, sourceColor({1.0f, 0.0f, 0.0f, 1.0f}));
    patchSource(shader, off->parts[1].begin, off->parts[1].end, sourceNumber(3.25f));
    patchSource(shader, speed->parts[0].begin, speed->parts[0].end, sourceNumber(0.1f));
    CHECK(shader.find("param speed: 0.1 // 0..5") != std::string::npos);
    CHECK(shader.find("param off: (0.5, 3.25)") != std::string::npos);
    CHECK(shader.find("color tint: #FF0000") != std::string::npos);

    const std::string scene = "import \"toy.msobj\"\nscene \"s\" {\n  sky { top: #30405A, bottom: #C8B8A8, tonemap: aces }\n"
                              "  camera3d main { pos: (sin(time) * 1.0, 1.4, 7.5), target: (0, 0.6, 0), fov: 50 }\n"
                              "  place toy { pos: (1, -0.5, 0) rot: (0, time * 20, 0) }\n  place toy { pos: (2, 0, 0) }\n}\n";
    blocks = findSourceBlocks(scene);
    CHECK(blocks.size() == 4u);
    CHECK(blocks[0].kind == "sky" && blocks[0].field("tonemap")->kind == SourceField::Kind::Word);
    CHECK(blocks[1].line == 4 && !blocks[1].field("pos")->parts[0].number && blocks[1].field("pos")->parts[2].value == 7.5f);
    CHECK(blocks[2].name == "toy" && blocks[2].field("pos")->parts[1].value == -0.5f && !blocks[2].field("rot")->parts[1].number);
    CHECK(blocks[3].line == 6);
    for (std::size_t cut = 0u; cut < scene.size(); ++cut) (void)findSourceBlocks(std::string_view(scene).substr(0u, cut));   // while typing
    return 0;
}

int lostWork() {
    using melovio::app::Recovery;
    namespace fs = std::filesystem;
    const fs::path folder = fs::temp_directory_path() / "melovio_recovery_test";
    fs::remove_all(folder);
    {
        Recovery first(folder), second(folder);
        CHECK(!first.found() && !second.found() && first.song() != second.song());     // two Studios don't share a folder
        first.keep({{{"main.masl", "circle()\nrect()", true}, {"a.mssl", "", false}}, std::string("g\0h", 3)});
        first.keep({{{"main.masl", "circle()\nrect()", true}}, std::string("g\0h", 3)});
        std::ofstream(first.song()) << "song";
        second.keep({{{"b.masl", "x", false}}, {}});
        second.clear();
    }
    {
        Recovery next(folder);
        CHECK(next.found() && fs::exists(next.song()));
        const auto w = next.work();
        CHECK(w.scripts.size() == 1u && w.scripts[0].title == "main.masl" && w.scripts[0].text == "circle()\nrect()" && w.scripts[0].entry);
        CHECK(w.graph == std::string("g\0h", 3));
        CHECK(!Recovery(folder).found());       // it is being looked at already
        next.clear();
    }
    CHECK(!Recovery(folder).found());
    CHECK(Recovery({}).song().empty());
    fs::remove_all(folder);
    return 0;
}

int main() {
    std::error_code ec;
    fs::remove_all(kDir, ec);
    fs::create_directories(kDir);
    RUN(themeLanguage);
    RUN(builtInThemes);
    RUN(themeEditing);
    RUN(themePackages);
    RUN(settingsFile);
    RUN(commandSearch);
    RUN(scriptUndo);
    RUN(compilerMessages);
    RUN(sourceValues);
    RUN(discordMessages);
    RUN(lostWork);
    fs::remove_all(kDir, ec);
    return 0;
}

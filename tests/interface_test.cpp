// Runs parts of the interface without a window: ImGui gets a screen size, a mouse and keys, and nothing is drawn.
#include "app/Theme.hpp"
#include "ui/CodeEditor.hpp"
#include "ui/RollTools.hpp"

#include <imgui.h>

#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>

using melovio::theme::Theme;

#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

namespace {
template <class F> void frame(F&& content) {
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1000.0f, 700.0f);
    io.DeltaTime = 1.0f / 60.0f;
    melovio::app::beginThemeFrame();
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(900.0f, 600.0f));
    ImGui::Begin("window");
    content();
    ImGui::End();
    ImGui::Render();
    for (ImTextureData* t : ImGui::GetPlatformIO().Textures) {
        if (t->Status == ImTextureStatus_WantDestroy) t->SetStatus(ImTextureStatus_Destroyed);
        else if (t->Status != ImTextureStatus_Destroyed) { t->SetTexID(1); t->SetStatus(ImTextureStatus_OK); }
    }
}

void click(float x, float y) {
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(x, y);
    io.AddMouseButtonEvent(0, true);
    io.AddMouseButtonEvent(0, false);
}

std::string lines(int n, const char* word) {
    std::string s;
    for (int i = 0; i < n; ++i) s += word + std::to_string(i) + " = #112233\n";
    return s;
}

/// Art's crash in 1.4.0: a click into a built-in theme's text, then another theme.
int readOnlyTextIsReplaced() {
    melovio::ui::CodeEditor editor;
    std::string text = lines(400, "accent");
    bool read_only = true;
    const auto show = [&] { editor.render("##text", text, ImVec2(800.0f, 500.0f), melovio::ui::CodeLanguage::Theme, 0, read_only); };
    for (int i = 0; i < 3; ++i) frame(show);
    click(400.0f, 200.0f);
    for (int i = 0; i < 4; ++i) frame(show);
    const int clicked = editor.cursorLine();
    CHECK(clicked > 1);

    const std::string longer = lines(900, "window"), shorter = "a = 1\n", own = lines(30, "mine");
    for (const std::string& next : {shorter, longer, own, shorter}) {
        text = next;
        editor.reload();
        for (int i = 0; i < 3; ++i) frame(show);
        CHECK(text == next);
    }
    // Then one that can be changed, and back.
    for (int round = 0; round < 3; ++round) {
        read_only = false;
        text = own;
        editor.reload();
        for (int i = 0; i < 40; ++i) frame(show);       // long enough for the next click not to be a double click
        CHECK(text == own);
        click(300.0f, 60.0f);
        for (int i = 0; i < 4; ++i) frame(show);
        ImGui::GetIO().AddInputCharacter('x');
        for (int i = 0; i < 3; ++i) frame(show);
        CHECK(text.size() == own.size() + 1u);
        read_only = true;
        text = longer;
        editor.reload();
        for (int i = 0; i < 3; ++i) frame(show);
        CHECK(text == longer);
        click(300.0f, 60.0f);
        for (int i = 0; i < 4; ++i) frame(show);
    }
    return 0;
}

std::shared_ptr<Theme> withFont(const char* file) {
    std::ifstream in(std::string(MELOVIO_TEST_FONTS) + "/" + file, std::ios::binary);
    auto t = std::make_shared<Theme>(melovio::theme::builtIn().front());
    t->assets[file].assign(std::istreambuf_iterator<char>(in), {});
    t->ui_font.asset = file;
    return t;
}

/// ImGui makes a letter when it is first shown, from the font inside the theme, so the theme has to be there until then.
int fontsStayWhileTheyAreRead() {
    char letters[3] = "!";
    const auto show = [&] { ImGui::TextUnformatted(letters); letters[0] = static_cast<char>(letters[0] < 126 ? letters[0] + 1 : '!'); };
    for (int round = 0; round < 3; ++round) {
        auto first = withFont("Roboto-Medium.ttf");
        CHECK(!first->assets.begin()->second.empty());
        std::weak_ptr<Theme> read = first;
        melovio::app::useTheme(first);
        frame(show);
        // Each change of a color in the editor is a new theme with the same font. The font isn't loaded anew for it.
        for (int i = 0; i < 4; ++i) {
            melovio::app::useTheme(std::make_shared<Theme>(*first));
            if (i == 1) first.reset();
            if (!first) { CHECK(!read.expired()); first = withFont("Roboto-Medium.ttf"); }
            frame(show);
            CHECK(!read.expired());
        }
        // Two others before the next frame.
        frame([&] {
            melovio::app::useTheme(withFont("Cousine-Regular.ttf"));
            melovio::app::useTheme(withFont("DroidSans.ttf"));
            show();
        });
        CHECK(!read.expired());
        frame(show);
        CHECK(read.expired());      // and no longer than that
    }
    melovio::app::useTheme(std::make_shared<Theme>(melovio::theme::builtIn().front()));
    frame(show);
    return 0;
}
} // namespace

int severalNotes() {
    using namespace melovio::ui;
    using melovio::state::MidiNoteData;
    using Hand = NoteHand<MidiNoteData>;
    melovio::state::Project p;
    const Grid grid(120.0, 4, 4, 2);        // eighths: 0.25 s
    CHECK(std::fabs(grid.unit - 0.25) < 1e-9 && grid.parts() == 2 && Grid(120.0, 6, 8, 2).unit == grid.unit);
    CHECK(std::fabs(grid.distance(-0.3) + 0.25) < 1e-9 && grid.round(-1.0) == 0.0);
    std::vector<MidiNoteData> notes(2);
    for (std::size_t i = 0u; i < 2u; ++i) { notes[i].id = p.allocateId(); notes[i].start_sec = 0.5 + static_cast<double>(i); notes[i].midi_note = 60 + 5 * static_cast<int>(i); }
    Hand h;
    CHECK(!h.act(Act::Delete, notes, p, grid, 0.0, 0, 127));
    h.act(Act::SelectAll, notes, p, grid, 0.0, 0, 127);
    CHECK(h.count() == 2u && h.act(Act::OctaveUp, notes, p, grid, 0.0, 0, 75) && notes[0].midi_note == 70 && notes[1].midi_note == 75);    // together, up to the limit
    CHECK(h.act(Act::Earlier, notes, p, grid, 0.0, 0, 127) && h.act(Act::Earlier, notes, p, grid, 0.0, 0, 127));
    CHECK(notes[0].start_sec == 0.0 && !h.act(Act::Earlier, notes, p, grid, 0.0, 0, 127) && std::fabs(notes[1].start_sec - 1.0) < 1e-9);
    CHECK(h.act(Act::Duplicate, notes, p, grid, 0.0, 0, 127) && notes.size() == 4u && std::fabs(notes[2].start_sec - 1.5) < 1e-9 && h.count() == 2u && h.has(notes[3].id));
    CHECK(!h.act(Act::Copy, notes, p, grid, 0.0, 0, 127) && h.act(Act::Paste, notes, p, grid, 8.0, 0, 127));
    CHECK(notes.size() == 6u && std::fabs(notes[4].start_sec - 8.0) < 1e-9);

    // Dragging one of several takes all along, and never to before the song.
    h.act(Act::SelectAll, notes, p, grid, 0.0, 0, 127);
    ImGui::GetIO().MousePos = {0.0f, 0.0f};
    h.grab(notes, notes[1], false, 1.0, 75, false);
    ImGui::GetIO().MousePos = {50.0f, 0.0f};
    CHECK(h.follow(notes, 0.1, 77, grid, 0, 127) && notes[0].start_sec == 0.0 && notes[1].midi_note == 77 && notes[0].midi_note == 72);
    CHECK(h.letGo(notes) != nullptr);
    return 0;
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    melovio::app::useTheme(std::make_shared<Theme>(melovio::theme::builtIn().front()));
    int failed = 0;
    const auto run = [&](const char* name, int (*test)()) {
        const int r = test();
        std::printf("%s  %s\n", r == 0 ? "ok" : "FAILED", name);
        failed += r;
    };
    run("readOnlyTextIsReplaced", readOnlyTextIsReplaced);
    run("fontsStayWhileTheyAreRead", fontsStayWhileTheyAreRead);
    run("severalNotes", severalNotes);
    melovio::app::shutdownTheme();
    ImGui::DestroyContext();
    return failed;
}

#include "ScoreView.hpp"

#include "Widgets.hpp"

#include <imgui_internal.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace melovio::ui {

namespace {

namespace score = wauvio::score;
namespace fs = std::filesystem;

constexpr const char* kStart = R"(title "New song"
tempo 100
meter 4/4
key C major
master warm

pattern beat {
    kick  X... .... X... ....
    snare .... X... .... X...
    hat   x.x. x.x. x.x. x.x. @p
}

section verse bars=4 {
    track keys : ElectricPiano gain=0.7 fx=reverb(decay=2,mix=0.25) {
        Cmaj7/1 | Am7/1 | Fmaj7/1 | G7/1
    }
    track bass : ElectricBassFinger gain=0.8 {
        C2/2 G2/2 | A1/2 E2/2 | F1/2 C2/2 | G1/2 D2/2
    }
    vocal yune : yune gain=0.9 fx=reverb(mix=0.2) {
        E4/4 "さ" G4/4 "く" A4/2 "ら" | C5/4 "さ" B4/4 "く" A4/2 "ら"
        A4/4 "は" G4/4 "る" E4/2 "の" | D4/2 "そ" G4/2 "ら"
    }
    drums kit : Kit808 gain=0.7 {
        use beat*4
    }
}

arrange verse
)";

struct HelpLine { const char* title; const char* text; };
constexpr HelpLine kHelp[] = {
    {"The head", "title \"Name\"\ntempo 120\nmeter 4/4\nkey A minor\nswing 0.2\ngenre \"lofi\"\nmaster warm lufs=-14\nsmart_duck on"},
    {"A section", "section verse bars=4 {\n    track piano : AcousticGrandPiano gain=0.8 {\n        C4/4 E4 G4/2 | Am7/1\n    }\n}\narrange verse verse*2"},
    {"Notes", "C4/4   a quarter note\nE4     as long as the last one\nr/8    rest\n-/2    hold on\n(C4 E4 G4)/2   together\nC4~D4/2   slide\n@mf    from here on this loud"},
    {"Chords", "Cmaj7/1   a chord by name\n[Am7/2 Dm7/2]*4   repeat"},
    {"Drums", "pattern beat {\n    kick  X... X...\n    hat   E(7,16) @p\n}\ndrums kit : Kit808 {\n    use beat*4\n}"},
    {"Singing", "vocal lead : yune {\n    A4:さ/4 A4:く/4 B4:ら/2\n}"},
    {"Effects", "fx=reverb(decay=2,mix=0.3)\nfx=eq(high=3)\nfx=chorus(mix=0.25)"},
    {"Sounds", "sfx boom : \"cinematic_impact\" at=4 gain=0.6\nemoji 🥑 : \"splat\""},
};

std::string readFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    std::string s = text.str();
    if (s.rfind("\xEF\xBB\xBF", 0) == 0) s.erase(0, 3);
    s.erase(std::remove(s.begin(), s.end(), '\r'), s.end());
    return s;
}

} // namespace

void ScoreView::setText(std::string text, std::string dir) {
    studio_.project.score_text = std::move(text);
    studio_.project.score_dir = std::move(dir);
    studio_.project.markDirty();
    path_.clear();
    edited_ = {};
}

void ScoreView::openFile(const std::string& path) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) { studio_.complain("Can't open " + path); return; }
    setText(readFile(path), fs::absolute(path, ec).parent_path().string());
    path_ = path;
    studio_.say("Opened " + fileName(path));
}

void ScoreView::fail(const std::string& error) {
    error_ = error;
    error_line_ = 0;
    if (const auto at = error.find("line "); at != std::string::npos) error_line_ = std::atoi(error.c_str() + at + 5u);
}

void ScoreView::check() {
    const auto& text = studio_.project.score_text;
    if (text == checked_text_ || std::chrono::steady_clock::now() - edited_ < std::chrono::milliseconds(700)) return;
    if (text.empty()) {
        checked_text_.clear();
        error_.clear();
        warnings_.clear();
        facts_.clear();
        error_line_ = 0;
        return;
    }
    studio_.jobs.start("Checking the score", [this, text, dir = studio_.project.score_dir]() -> melovio::app::Jobs::Then {
        std::string error, facts;
        std::vector<std::string> warnings;
        try {
            const auto sc = score::parse(text, dir);
            warnings = sc.warnings;
            std::size_t events = 0u;
            for (const auto& t : sc.tracks) events += t.events.size();
            char line[160];
            std::snprintf(line, sizeof(line), "%zu tracks, %zu notes and chords, %.0f BPM, %d/%d, %s", sc.tracks.size(), events, sc.tempo,
                          sc.meter_num, sc.meter_den, sc.key_name.c_str());
            facts = line;
        } catch (const std::exception& e) {
            error = e.what();
        }
        return [this, text, error, facts, warnings] {
            checked_text_ = text;
            fail(error);
            facts_ = facts;
            warnings_ = warnings;
        };
    }, nullptr);
}

void ScoreView::use(Into into) {
    const char* what = into == Into::Listen ? "Rendering the score" : into == Into::Stems ? "Rendering the parts" : "Making tracks";
    studio_.jobs.start(what, [this, into, text = studio_.project.score_text, dir = studio_.project.score_dir, sr = studio_.sampleRate()]() -> melovio::app::Jobs::Then {
        melovio::format::ensureV3VoicebankDir();
        const auto sc = score::parse(text, dir);
        if (into == Into::Listen) {
            score::ScoreRenderOptions o;
            o.sample_rate = sr;
            auto a = melovio::app::Studio::asset(score::render(sc, o), sr, sc.title.empty() ? "Score" : sc.title);
            return [this, a] { studio_.listen(a); };
        }
        auto song = std::make_shared<melovio::engine::SongImport>(into == Into::Stems ? melovio::engine::scoreToStems(sc, sr) : melovio::engine::scoreToTracks(sc, sr));
        return [this, song, into] {
            warnings_ = song->notes;
            const auto n = song->tracks.size();
            for (const auto& a : song->assets) studio_.peaks.requestPeaks(a);
            melovio::engine::addSong(studio_.project, studio_.undo, std::move(*song), into == Into::Replace);
            studio_.say("Added " + std::to_string(n) + " tracks from the score");
            if (studio_.go) studio_.go(melovio::app::Tab::Arrange);
        };
    }, [this](const std::string& e) { fail(e); studio_.complain(e); });
}

void ScoreView::toolbar() {
    auto& p = studio_.project;
    if (ImGui::Button("New")) ImGui::OpenPopup("##NewScore");
    if (ImGui::BeginPopup("##NewScore")) {
        if (ImGui::MenuItem("Small example song")) setText(kStart);
        if (ImGui::MenuItem("Empty page")) setText("title \"New song\"\ntempo 120\nmeter 4/4\nkey C major\n\n");
        ImGui::EndPopup();
    }
    flow("Open...");
    if (ImGui::Button("Open...")) studio_.dialogs.open(melovio::app::files::score, [this](const std::string& f) { openFile(f); });
    flow("Save...");
    if (ImGui::Button("Save...")) {
        studio_.dialogs.save(melovio::app::files::score, [this](const std::string& f) {
            std::ofstream out(f, std::ios::binary);
            out << studio_.project.score_text;
            if (!out.flush()) { studio_.complain("Can't write " + f); return; }
            path_ = f;
            std::error_code ec;
            studio_.project.score_dir = fs::absolute(f, ec).parent_path().string();
            studio_.say("Saved " + fileName(f));
        });
    }
    flow("Write from project");
    if (ImGui::Button("Write from project")) {
        try {
            std::vector<std::string> left_out;
            setText(melovio::engine::projectToScore(p, &left_out));
            warnings_ = std::move(left_out);
        } catch (const std::exception& e) {
            studio_.complain(e.what());
        }
    }
    hint("Writes the tracks of the project as a score. Below the page you see what a score can't hold.");

    const bool nothing = p.score_text.empty();
    ImGui::BeginDisabled(nothing);
    flow("Listen", 20.0f);
    const bool playing = studio_.engine.telemetry().preview_playing.load(std::memory_order_relaxed);
    if (playing ? ImGui::Button("Stop##score") : primaryButton("Listen")) {
        if (playing) studio_.engine.stopPreview();
        else use(Into::Listen);
    }
    flow("Add as tracks");
    if (primaryButton("Add as tracks")) use(Into::Tracks);
    hint("Instruments and drums become MIDI tracks, voices become Yune tracks. You can go on editing them.");
    flow("Replace project");
    if (ImGui::Button("Replace project")) use(Into::Replace);
    hint("Takes the present tracks away first. Undo brings them back.");
    flow("Add as audio");
    if (ImGui::Button("Add as audio")) use(Into::Stems);
    hint("Every part as finished audio, exactly as Wauvio renders it.");
    ImGui::EndDisabled();
    flow("Help", 20.0f);
    ImGui::Checkbox("Help", &show_help_);
}

void ScoreView::editor(ImVec2 size) {
    auto& text = studio_.project.score_text;
    const float line_h = ImGui::GetFontSize();
    const float gutter = ImGui::CalcTextSize("0000 ").x;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(at.x + gutter, at.y));
    if (inputLines("##ScoreText", text, ImVec2(size.x - gutter, size.y), ImGuiInputTextFlags_AllowTabInput)) {
        studio_.project.markDirty();
        edited_ = std::chrono::steady_clock::now();
        if (studio_.project.score_text != checked_text_) error_line_ = 0;
    }
    // The text scrolls in a window of its own; the line numbers follow it.
    char name[256];
    const ImGuiWindow* self = ImGui::GetCurrentWindow();
    std::snprintf(name, sizeof(name), "%s/%s_%08X", self->Name, "##ScoreText", ImGui::GetID("##ScoreText"));
    const ImGuiWindow* inner = ImGui::FindWindowByName(name);
    const float scroll = inner ? inner->Scroll.y : 0.0f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(at, ImVec2(at.x + size.x, at.y + size.y), true);
    const int lines = 1 + static_cast<int>(std::count(text.begin(), text.end(), '\n'));
    const float top = at.y + ImGui::GetStyle().FramePadding.y - scroll;
    for (int i = std::max(0, static_cast<int>((at.y - top) / line_h)); i < lines && top + static_cast<float>(i) * line_h < at.y + size.y; ++i) {
        const float y = top + static_cast<float>(i) * line_h;
        const bool wrong = i + 1 == error_line_;
        if (wrong) dl->AddRectFilled(ImVec2(at.x, y), ImVec2(at.x + gutter - 3.0f, y + line_h), IM_COL32(200, 60, 60, 160), 3.0f);
        char num[12];
        std::snprintf(num, sizeof(num), "%d", i + 1);
        dl->AddText(ImVec2(at.x + gutter - 8.0f - ImGui::CalcTextSize(num).x, y), wrong ? IM_COL32(255, 235, 235, 255) : IM_COL32(110, 122, 145, 255), num);
    }
    dl->PopClipRect();
}

void ScoreView::messages(ImVec2 size) {
    ImGui::BeginChild("##ScoreMessages", size, ImGuiChildFlags_Borders);
    if (!path_.empty()) { ImGui::TextDisabled("%s", fileName(path_).c_str()); ImGui::SameLine(0.0f, 16.0f); }
    if (!error_.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, kBad);
        ImGui::TextWrapped("%s", error_.c_str());
        ImGui::PopStyleColor();
    } else if (!facts_.empty()) {
        ImGui::TextColored(kGood, "%s", facts_.c_str());
    } else {
        ImGui::TextDisabled("A score is a page of text. Write one, or start with New.");
    }
    ImGui::PushStyleColor(ImGuiCol_Text, kWarn);
    for (const auto& w : warnings_) ImGui::TextWrapped("%s", w.c_str());
    ImGui::PopStyleColor();
    ImGui::EndChild();
}

void ScoreView::render() {
    check();
    if (ImGui::Begin("Score")) {
        toolbar();
        const ImVec2 room = ImGui::GetContentRegionAvail();
        const float help_w = show_help_ ? std::min(320.0f, room.x * 0.32f) : 0.0f;
        const float below = std::clamp(room.y * 0.18f, 54.0f, 130.0f);
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        const float left = room.x - (show_help_ ? help_w + gap : 0.0f);
        ImGui::BeginGroup();
        editor(ImVec2(left, std::max(80.0f, room.y - below - ImGui::GetStyle().ItemSpacing.y)));
        messages(ImVec2(left, below));
        ImGui::EndGroup();
        if (show_help_) {
            ImGui::SameLine();
            ImGui::BeginChild("##ScoreHelp", ImVec2(help_w, room.y), ImGuiChildFlags_Borders);
            for (const auto& h : kHelp) {
                ImGui::SeparatorText(h.title);
                ImGui::TextUnformatted(h.text);
                if (ImGui::IsItemClicked()) ImGui::SetClipboardText(h.text);
                hint("Click to copy");
            }
            ImGui::EndChild();
        }
    }
    ImGui::End();
}

} // namespace melovio::ui

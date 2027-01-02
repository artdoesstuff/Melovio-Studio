#include "ComposeViews.hpp"
#include "../app/Skin.hpp"

#include "Widgets.hpp"

#include "../engine/AudioImporter.hpp"
#include "../engine/InstrumentFactory.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>

namespace melovio::ui {

namespace {

using namespace wauvio::compose;

constexpr std::array<const char*, 12> kRoots = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
constexpr std::array<const char*, 12> kScales = {"Major", "Minor", "Harmonic minor", "Melodic minor", "Dorian", "Phrygian", "Lydian",
                                                 "Mixolydian", "Major pentatonic", "Minor pentatonic", "Blues", "Whole tone"};
constexpr std::array<const char*, 8> kMoods = {"Bright", "Melancholic", "Epic", "Chill", "Energetic", "Jazzy", "Ambient", "Retro"};
constexpr std::array<const char*, 9> kAccompaniments = {"As the mood suggests", "Pad", "Block chords", "Arpeggio up", "Arpeggio down",
                                                        "Arpeggio up and down", "Alberti", "Pulsing eighths", "Offbeat"};
constexpr std::array<const char*, 7> kBasses = {"As the mood suggests", "Whole notes", "Root and fifth", "Octaves", "Driving eighths", "Walking", "Syncopated"};
constexpr std::array<const char*, 10> kDrums = {"As the mood suggests", "None", "Pop and rock", "Four on the floor", "Half time", "Breakbeat",
                                                "Waltz", "Jazz swing", "Bossa nova", "Lo-fi"};
constexpr std::array<const char*, 7> kRoles = {"Intro", "Verse", "Pre-chorus", "Chorus", "Bridge", "Breakdown", "Outro"};
constexpr const char* kSuggested = "As the mood suggests";

const std::vector<std::string>& soundNames(bool kits) {
    static const auto split = [] {
        std::array<std::vector<std::string>, 2> names;
        for (const auto& e : melovio::engine::instrumentCatalog()) {
            const bool kit = std::string(e.family) == "percussion" && wauvio::instruments::create_kit_by_name(e.name) != nullptr;
            names[kit ? 1u : 0u].push_back(e.title);
        }
        return names;
    }();
    return split[kits ? 1u : 0u];
}

const std::vector<std::string>& genreNames() {
    static const std::vector<std::string> names = [] {
        auto n = wauvio::music::genre::names();
        std::sort(n.begin(), n.end());
        return n;
    }();
    return names;
}

void label(const char* text) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(text);
    ImGui::SameLine(ImGui::GetFontSize() * 8.0f);
    ImGui::SetNextItemWidth(-1.0f);
}

} // namespace

void BandSettings::render() {
    ImGui::PushID("band");
    label("Mood");
    combo("##mood", mood, kMoods);
    label("Genre");
    searchCombo("##genre", genre, genreNames(), "None");
    if (!genre.empty()) {
        label("Genre strength");
        melovio::ui::sliderFloat("##strength", &genre_strength, 0.0f, 1.0f, "%.2f");
    }
    label("Chords play");
    combo("##acc", accompaniment, kAccompaniments);
    label("Bass plays");
    combo("##bass", bass, kBasses);
    label("Drums play");
    combo("##drums", drums, kDrums);
    if (ImGui::TreeNode("Instruments")) {
        const auto pick = [](const char* name, std::string& value, bool kits) {
            label(name);
            ImGui::PushID(name);
            searchCombo("##i", value, soundNames(kits), kSuggested);
            ImGui::PopID();
        };
        pick("Lead", lead, false);
        pick("Chords", chords, false);
        pick("Bass", bass_sound, false);
        pick("Second voice", counter, false);
        pick("Drum kit", kit, true);
        ImGui::TreePop();
    }
    label("Seed");
    const float dice = ImGui::CalcTextSize("Another").x + ImGui::GetStyle().FramePadding.x * 2.0f;
    ImGui::SetNextItemWidth(-dice - ImGui::GetStyle().ItemSpacing.x);
    ImGui::InputInt("##seed", &seed, 0);
    hint("The same seed writes the same song again.");
    ImGui::SameLine();
    if (ImGui::Button("Another")) seed = static_cast<int>(std::random_device{}() % 1000000u);
    ImGui::PopID();
}

void BandSettings::fill(ComposeConfig& cfg) const {
    cfg.mood = static_cast<Mood>(mood);
    cfg.genre = genre;
    cfg.genre_strength = genre_strength;
    cfg.seed = static_cast<std::uint64_t>(std::max(0, seed));
    cfg.quick_bars = bars;
    cfg.mood_accompaniment = accompaniment == 0;
    if (accompaniment > 0) cfg.accompaniment = static_cast<AccompanimentPattern>(accompaniment - 1);
    cfg.mood_bass = bass == 0;
    if (bass > 0) cfg.bass_pattern = static_cast<BassPattern>(bass - 1);
    cfg.drum_pattern = static_cast<DrumPattern>(drums);
    const auto make = [](const std::string& name) { return name.empty() ? nullptr : wauvio::instruments::create_by_name(name); };
    cfg.lead_instrument = make(lead);
    cfg.chord_instrument = make(chords);
    cfg.bass_instrument = make(bass_sound);
    cfg.counter_instrument = make(counter);
    if (!kit.empty()) cfg.drum_kit = wauvio::instruments::create_kit_by_name(kit);
}

// ---------------------------------------------------------------- Composer

void ComposerView::openBank(const std::string& path) {
    std::string err;
    WcpBank bank;
    if (!load_wcp(path, bank, &err)) { studio_.complain(err.empty() ? "Can't read " + path : err); return; }
    bank_ = std::move(bank);
    bank_path_ = path;
    root_ = bank_.key.root_pc();
    scale_ = static_cast<int>(bank_.key.scale);
    if (!bank_.progressions.empty()) { chord_source_ = 1; progression_ = bank_.progressions.front().name; }
    if (!bank_.motifs.empty()) motif_ = bank_.motifs.front().name;
    studio_.say("Opened " + fileName(path) + ": " + std::to_string(bank_.progressions.size()) + " chord sequences, " + std::to_string(bank_.motifs.size()) + " motifs");
}

ComposeConfig ComposerView::config() const {
    ComposeConfig cfg;
    band_.fill(cfg);
    cfg.key = Key(static_cast<PitchClass>(root_), static_cast<ScaleType>(scale_));
    cfg.bpm = studio_.project.bpm;
    cfg.meter.beats_per_bar = studio_.project.time_sig_num;
    cfg.meter.beat_unit = studio_.project.time_sig_den;
    if (chord_source_ == 1) {
        const auto* p = bank_.find_progression(progression_);
        if (!p) p = find_progression(progression_);
        if (p) cfg.progression = *p;
    } else if (chord_source_ == 2) {
        cfg.progression = chords_from_text(typed_chords_, cfg.key, cfg.meter);
    }
    if (!motif_.empty()) {
        const auto* m = bank_.find_motif(motif_);
        if (!m) m = find_motif(motif_);
        if (m) cfg.motif = *m;
    }
    if (own_sections_) cfg.sections = sections_;
    return cfg;
}

void ComposerView::compose() {
    try {
        song_ = std::make_shared<const ComposedSong>(Composer(config()).compose());
        // One line for each section, with its chords.
        summary_.clear();
        for (const auto& s : song_->sections) {
            summary_ += (summary_.empty() ? "" : "\n") + (s.spec.name.empty() || s.spec.name == "Draft" ? std::string("Song") : s.spec.name) + ", " + std::to_string(s.spec.bars) + (s.spec.bars == 1 ? " bar:  " : " bars:  ");
            for (std::size_t c = 0u; c < s.chords.size(); ++c) summary_ += (c ? "  " : "") + s.chords[c].name();
        }
    } catch (const std::exception& e) {
        song_.reset();
        summary_.clear();
        studio_.complain(e.what());
    }
}

void ComposerView::sections() {
    if (ImGui::Checkbox("Choose the sections myself", &own_sections_) && sections_.empty()) sections_ = compose_detail::default_sections(band_.bars);
    if (!own_sections_) return;
    int remove = -1, up = -1;
    if (ImGui::BeginTable("##sections", 9, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_BordersInnerH)) {
        ImGui::TableSetupColumn("Section", ImGuiTableColumnFlags_WidthStretch, 1.3f);
        ImGui::TableSetupColumn("Bars", ImGuiTableColumnFlags_WidthStretch, 0.7f);
        ImGui::TableSetupColumn("Energy", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        for (const char* n : {"Lead", "Chords", "Bass", "Drums", "Second"}) ImGui::TableSetupColumn(n);
        ImGui::TableSetupColumn("##move");
        ImGui::TableHeadersRow();
        for (std::size_t i = 0u; i < sections_.size(); ++i) {
            auto& s = sections_[i];
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextColumn();
            int role = static_cast<int>(s.role);
            ImGui::SetNextItemWidth(-1.0f);
            if (combo("##role", role, kRoles)) { s.role = static_cast<SectionRole>(role); s.name = kRoles[static_cast<std::size_t>(role)]; }
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::DragInt("##bars", &s.bars, 0.1f, 1, 64)) s.bars = std::clamp(s.bars, 1, 64);
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-1.0f);
            float energy = static_cast<float>(s.energy);
            if (melovio::ui::sliderFloat("##energy", &energy, 0.0f, 1.0f, "%.2f")) s.energy = energy;
            for (bool* on : {&s.enable_melody, &s.enable_chords, &s.enable_bass, &s.enable_drums, &s.enable_counter}) {
                ImGui::TableNextColumn();
                ImGui::PushID(on);
                ImGui::Checkbox("##on", on);
                ImGui::PopID();
            }
            ImGui::TableNextColumn();
            if (ImGui::ArrowButton("##up", ImGuiDir_Up) && i > 0u) up = static_cast<int>(i);
            ImGui::SameLine();
            if (ImGui::SmallButton("x")) remove = static_cast<int>(i);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (up > 0) std::swap(sections_[static_cast<std::size_t>(up)], sections_[static_cast<std::size_t>(up) - 1u]);
    if (remove >= 0) sections_.erase(sections_.begin() + remove);
    if (ImGui::Button("Add section")) {
        SectionSpec s = sections_.empty() ? SectionSpec{} : sections_.back();
        sections_.push_back(s);
    }
    ImGui::SameLine();
    if (ImGui::Button("Usual sections")) sections_ = compose_detail::default_sections(band_.bars);
}

void ComposerView::render() {
    if (!ImGui::Begin("Composer")) { ImGui::End(); return; }
    const ImVec2 room = ImGui::GetContentRegionAvail();
    const float left = std::clamp(room.x * 0.42f, 300.0f, 520.0f);

    ImGui::BeginChild("##ComposerSettings", ImVec2(left, room.y), ImGuiChildFlags_Borders);
    ImGui::SeparatorText("Song");
    label("Key");
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 4.5f);
    combo("##root", root_, kRoots);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0f);
    combo("##scale", scale_, kScales);
    label("Length");
    ImGui::BeginDisabled(own_sections_);
    if (melovio::ui::sliderInt("##bars", &band_.bars, 4, 64, "%d bars")) band_.bars = std::clamp(band_.bars, 1, 256);
    ImGui::EndDisabled();
    label("Tempo");
    ImGui::Text("%.1f BPM, %d/%d", studio_.project.bpm, studio_.project.time_sig_num, studio_.project.time_sig_den);
    hint("The song takes the tempo and time signature of the project. Change them in the bar at the top.");

    ImGui::SeparatorText("Band");
    band_.render();

    ImGui::SeparatorText("Chords and melody");
    static constexpr std::array<const char*, 3> kSources = {"Written for the song", "A known sequence", "My own"};
    label("Chords");
    combo("##source", chord_source_, kSources);
    if (chord_source_ == 1) {
        std::vector<std::string> names;
        for (const auto& p : bank_.progressions) names.push_back(p.name);
        for (const auto& p : builtin_progressions()) names.push_back(p.name);
        if (progression_.empty()) progression_ = names.front();
        label("Sequence");
        searchCombo("##prog", progression_, names);
    } else if (chord_source_ == 2) {
        label("My chords");
        inputText("##typed", typed_chords_, "C | Am | F:2 G:2 | C");
        hint("Chord names with | between the bars. A number after : is a length in beats. Roman numerals such as IV or V7 work too.");
    }
    std::vector<std::string> motifs;
    for (const auto& m : bank_.motifs) motifs.push_back(m.name);
    for (const auto& m : builtin_motifs()) motifs.push_back(m.name);
    label("Motif");
    searchCombo("##motif", motif_, motifs, "Written for the song");
    if (ImGui::Button("Open chords and motifs (.wcp)...")) studio_.dialogs.open(melovio::app::files::chords, [this](const std::string& f) { openBank(f); });
    if (!bank_path_.empty()) ImGui::TextDisabled("%s", fileName(bank_path_).c_str());
    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::BeginChild("##ComposerSong", ImVec2(0.0f, room.y), ImGuiChildFlags_Borders);
    ImGui::SeparatorText("Sections");
    sections();
    ImGui::SeparatorText("Result");
    if (primaryButton("Compose")) compose();
    flow("Another one");
    if (ImGui::Button("Another one")) { band_.seed = static_cast<int>(std::random_device{}() % 1000000u); compose(); }
    ImGui::BeginDisabled(!song_);
    flow("Listen", 20.0f);
    const bool playing = studio_.engine.telemetry().preview_playing.load(std::memory_order_relaxed);
    const auto render = [this](const char* what, bool place) {
        studio_.work(what, [this, song = song_, sr = studio_.sampleRate(), place]() -> melovio::app::Jobs::Then {
            auto a = melovio::app::Studio::asset(song->render(sr), sr, "Composed song");
            return [this, a, place] { place ? studio_.place(a) : studio_.listen(a); };
        });
    };
    if (ImGui::Button(playing ? "Stop##composer" : "Listen")) {
        if (playing) studio_.engine.stopPreview();
        else render("Rendering the song", false);
    }
    flow("Add as tracks");
    if (primaryButton("Add as tracks")) {
        studio_.work("Making tracks", [this, song = song_, sr = studio_.sampleRate()]() -> melovio::app::Jobs::Then {
            auto in = std::make_shared<melovio::engine::SongImport>(melovio::engine::composedToTracks(*song, sr));
            return [this, in] {
                const auto n = in->tracks.size();
                melovio::engine::addSong(studio_.project, studio_.undo, std::move(*in), false);
                studio_.say("Added " + std::to_string(n) + " tracks");
                if (studio_.go) studio_.go(melovio::app::Tab::Arrange);
            };
        });
    }
    flow("Open as score");
    if (ImGui::Button("Open as score")) {
        try { to_score_(to_wscore(*song_).text); } catch (const std::exception& e) { studio_.complain(e.what()); }
    }
    flow("Add as audio");
    if (ImGui::Button("Add as audio")) render("Rendering the song to audio", true);
    ImGui::EndDisabled();
    ImGui::Spacing();
    if (summary_.empty()) ImGui::TextDisabled("Compose a song to see its chords here.");
    else ImGui::TextWrapped("%s", summary_.c_str());
    ImGui::EndChild();
    ImGui::End();
}

// ---------------------------------------------------------------- Hum

void HumView::take(std::shared_ptr<melovio::state::AudioAsset> audio) {
    studio_.work("Listening for the tune", [this, audio]() -> melovio::app::Jobs::Then {
        wauvio::StereoBuffer b(audio->left.size());
        b.L = audio->left;
        b.R = audio->right.size() == audio->left.size() ? audio->right : audio->left;
        auto hum = std::make_shared<const wauvio::analyze::HumTake>(wauvio::analyze::transcribe_hum(b, static_cast<int>(audio->sample_rate)));
        std::string facts, problem;
        try {
            const auto t = read_tune(*hum);
            char line[160];
            std::snprintf(line, sizeof(line), "%zu notes, about %.0f BPM, %s", hum->notes.size(), t.bpm, t.key.name().c_str());
            facts = line;
        } catch (const std::exception& e) {
            problem = hum->notes.empty() ? "No tune found in this recording." : e.what();
        }
        return [this, audio, hum, facts, problem] {
            audio_ = audio;
            hum_ = hum;
            facts_ = facts;
            warnings_.clear();
            if (!problem.empty()) studio_.complain(problem);
        };
    });
}

void HumView::openRecording(const std::string& path) {
    studio_.work("Opening the recording", [this, path]() -> melovio::app::Jobs::Then {
        auto r = melovio::engine::importAudioFile(path, 48000u);
        if (!r.ok()) throw std::runtime_error(r.error);
        return [this, a = r.asset] { take(a); };
    });
}

melovio::engine::HumSongOptions HumView::options() const {
    melovio::engine::HumSongOptions o;
    band_.fill(o.config);
    o.tune.bpm = bpm_ >= 20.0f ? bpm_ : 0.0;
    o.tune.beats_per_bar = beats_per_bar_ == 0 ? 0 : beats_per_bar_ + 2;
    if (root_ > 0) o.tune.key = Key(static_cast<PitchClass>(root_ - 1), static_cast<ScaleType>(scale_));
    o.chords = chords_;
    o.lyrics = lyrics_.empty() ? "la" : lyrics_;
    o.voice = voice_;
    o.sing = sing_;
    o.hum = follow_;
    return o;
}

void HumView::use(Into into) {
    auto opt = options();
    if (into == Into::Voice) {
        studio_.work("Teaching Yune the tune", [this, opt, hum = hum_, start = studio_.playheadSec()]() -> melovio::app::Jobs::Then {
            auto song = std::make_shared<melovio::engine::SongImport>();
            auto warnings = std::make_shared<std::vector<std::string>>();
            auto t = melovio::engine::voiceFromHum(*hum, opt, warnings.get());
            for (auto& n : t.vocal.notes) n.start_sec += start;
            for (auto& lane : t.vocal.expr_lanes) for (auto& p : lane) p.first += start;
            song->title = "Hummed voice";
            song->tracks.push_back(std::move(t));
            return [this, song, warnings] {
                warnings_ = *warnings;
                song->bpm = studio_.project.bpm;
                song->time_sig_num = studio_.project.time_sig_num;
                song->time_sig_den = studio_.project.time_sig_den;
                song->master_fx = studio_.project.master_fx_chain;
                song->mastering = studio_.project.mastering;
                song->smart_duck = studio_.project.smart_duck;
                melovio::engine::addSong(studio_.project, studio_.undo, std::move(*song), false);
                studio_.say("Yune sings your tune on a new track");
                if (studio_.go) studio_.go(melovio::app::Tab::Voice);
            };
        });
        return;
    }
    studio_.work("Making a song of the tune", [this, opt, hum = hum_, into, sr = studio_.sampleRate()]() -> melovio::app::Jobs::Then {
        auto made = std::make_shared<melovio::engine::HumSong>(melovio::engine::songFromHum(*hum, opt));
        if (into == Into::Listen) {
            auto a = melovio::app::Studio::asset(made->song.render(sr), sr, "Song of the tune");
            return [this, a, made] { chords_ = made->chords; warnings_ = made->warnings; studio_.listen(a); };
        }
        if (into == Into::Score) {
            auto text = std::make_shared<std::string>(to_wscore(made->song).text);
            return [this, text, made] { chords_ = made->chords; warnings_ = made->warnings; to_score_(*text); };
        }
        auto in = std::make_shared<melovio::engine::SongImport>(melovio::engine::composedToTracks(made->song, sr));
        for (auto& t : made->voice) in->tracks.insert(in->tracks.begin(), std::move(t));
        return [this, in, made] {
            chords_ = made->chords;
            warnings_ = made->warnings;
            const auto n = in->tracks.size();
            melovio::engine::addSong(studio_.project, studio_.undo, std::move(*in), false);
            studio_.say("Added " + std::to_string(n) + " tracks");
            if (studio_.go) studio_.go(melovio::app::Tab::Arrange);
        };
    });
}

void HumView::source() {
    if (mic_.recording()) {
        mic_.poll();
        ImGui::PushStyleColor(ImGuiCol_Button, skin4(0.72f, 0.20f, 0.22f, 1.0f));
        const bool stop = ImGui::Button("Stop recording");
        ImGui::PopStyleColor();
        ImGui::SameLine();
        char text[32];
        std::snprintf(text, sizeof(text), "%.1f s", mic_.seconds());
        ImGui::ProgressBar(std::min(1.0f, mic_.level()), ImVec2(200.0f, 0.0f), text);
        if (stop || mic_.seconds() > 600.0) {
            wauvio::StereoBuffer b(0u);
            b.L = mic_.stop();
            b.R = b.L;
            if (b.L.empty()) studio_.complain("Nothing came from the microphone.");
            else take(melovio::app::Studio::asset(std::move(b), melovio::engine::MicRecorder::kSampleRate, "Hummed tune"));
        }
        return;
    }
    if (primaryButton("Record")) {
        std::string err;
        studio_.engine.pause();
        studio_.engine.stopPreview();
        if (!mic_.start(microphone_, &err)) studio_.complain("Can't use the microphone: " + err);
    }
    hint("Hum or sing \"la la la\", one note at a time. Choose the microphone under Settings.");
    flow("Open recording...");
    if (ImGui::Button("Open recording...")) studio_.dialogs.open(melovio::app::files::audio, [this](const std::string& f) { openRecording(f); });
    flow("Use selected clip");
    const auto* clip = studio_.project.findClip(studio_.project.selected_clip_id);
    const auto asset = clip ? studio_.project.findAsset(clip->asset_id) : nullptr;
    ImGui::BeginDisabled(!asset);
    if (ImGui::Button("Use selected clip")) take(asset);
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!audio_);
    flow("Hear it");
    const bool playing = studio_.engine.telemetry().preview_playing.load(std::memory_order_relaxed);
    if (ImGui::Button(playing ? "Stop##hum" : "Hear it")) playing ? studio_.engine.stopPreview() : studio_.listen(audio_);
    flow("Keep on timeline");
    if (ImGui::Button("Keep on timeline")) studio_.place(audio_);
    ImGui::EndDisabled();
}

/// The pitch of the recording as a line, with the notes that were heard in it.
void HumView::tune(float height) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const ImVec2 size(ImGui::GetContentRegionAvail().x, height);
    ImGui::Dummy(size);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 end(at.x + size.x, at.y + size.y);
    dl->AddRectFilled(at, end, skin32(16, 18, 24, 255), 5.0f);
    if (!hum_ || hum_->notes.empty()) {
        dl->AddText(ImVec2(at.x + 12.0f, at.y + 10.0f), skin32(128, 140, 163, 255), "Record a tune or open one. Its notes appear here.");
        return;
    }
    int lo = 127, hi = 0;
    for (const auto& n : hum_->notes) { lo = std::min(lo, n.midi); hi = std::max(hi, n.midi); }
    lo -= 2;
    hi += 2;
    const double seconds = std::max(0.5, hum_->notes.back().end_sec() + 0.2);
    const auto x = [&](double t) { return at.x + static_cast<float>(t / seconds) * size.x; };
    const auto y = [&](double m) { return end.y - static_cast<float>((m - lo) / (hi - lo)) * size.y; };
    dl->PushClipRect(at, end, true);
    for (const auto& n : hum_->notes)
        dl->AddRectFilled(ImVec2(x(n.start_sec), y(n.midi + 0.5)), ImVec2(x(n.end_sec()) - 1.0f, y(n.midi - 0.5)), skin32(168, 74, 120, 230), 3.0f);
    ImVec2 last{};
    bool joined = false;
    for (float px = 0.0f; px < size.x; px += 2.0f) {
        const double t = px / size.x * seconds;
        const bool voiced = std::any_of(hum_->notes.begin(), hum_->notes.end(), [&](const auto& n) { return t >= n.start_sec && t <= n.end_sec(); });
        if (!voiced) { joined = false; continue; }
        const ImVec2 p(at.x + px, y(hum_->pitch_at(t) - hum_->tuning));
        if (joined) dl->AddLine(last, p, skin32(255, 214, 72, 235), 2.0f);
        last = p;
        joined = true;
    }
    dl->PopClipRect();
}

void HumView::render() {
    if (!ImGui::Begin("Hum")) { ImGui::End(); return; }
    source();
    tune(std::clamp(ImGui::GetContentRegionAvail().y * 0.24f, 70.0f, 200.0f));
    if (!facts_.empty()) ImGui::TextColored(kGood, "%s", facts_.c_str());

    const ImVec2 room = ImGui::GetContentRegionAvail();
    const float half = (room.x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    ImGui::BeginChild("##HumSong", ImVec2(half, room.y), ImGuiChildFlags_Borders);
    ImGui::SeparatorText("Tune");
    label("Tempo");
    if (ImGui::DragFloat("##bpm", &bpm_, 0.5f, 0.0f, 300.0f, bpm_ >= 20.0f ? "%.1f BPM" : "Found from the hum") && bpm_ < 20.0f) bpm_ = 0.0f;
    static constexpr std::array<const char*, 3> kBars = {"Found from the hum", "3 beats", "4 beats"};
    label("Bar");
    combo("##bar", beats_per_bar_, kBars);
    static const auto kKeys = [] {
        std::array<const char*, 13> k{"Found from the hum"};
        std::copy(kRoots.begin(), kRoots.end(), k.begin() + 1);
        return k;
    }();
    label("Key");
    combo("##key", root_, kKeys);
    if (root_ > 0) { label("Scale"); combo("##scale", scale_, kScales); }
    label("Chords");
    inputText("##chords", chords_, "Found for the tune");
    hint("For example C | Am | F:2 G:2 | C. The chords of the last song are filled in, so you can change them.");
    ImGui::SeparatorText("Band");
    band_.render();
    label("Extra bars");
    melovio::ui::sliderInt("##bars", &band_.bars, 4, 64, "%d bars");
    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::BeginChild("##HumVoice", ImVec2(0.0f, room.y), ImGuiChildFlags_Borders);
    ImGui::SeparatorText("Voice");
    ImGui::Checkbox("Yune sings the tune", &sing_);
    hint("Off: an instrument plays the tune in the song.");
    label("Singer");
    static const auto kVoices = melovio::format::availableV3VoiceIds();
    searchCombo("##voice", voice_, kVoices);
    ImGui::TextUnformatted("Lyrics (an empty line starts the next verse)");
    inputLines("##lyrics", lyrics_, ImVec2(-1.0f, ImGui::GetFontSize() * 6.0f));
    ImGui::Checkbox("Move into the voice's range", &follow_.auto_octave);
    label("Transpose");
    melovio::ui::sliderInt("##transpose", &follow_.transpose, -24, 24, "%d semitones");
    label("In tune");
    melovio::ui::sliderFloat("##tune", &follow_.tune, 0.0f, 1.0f, "%.2f");
    hint("1 puts every note in tune, 0 keeps exactly the pitch you hummed.");
    label("Loud and soft");
    melovio::ui::sliderFloat("##dynamics", &follow_.dynamics, 0.0f, 1.0f, "%.2f");
    hint("How much of the loudness of your humming stays.");

    ImGui::SeparatorText("Make");
    ImGui::BeginDisabled(!hum_ || hum_->notes.empty());
    if (primaryButton("Song as tracks")) use(Into::Tracks);
    flow("Only the voice");
    if (primaryButton("Only the voice")) use(Into::Voice);
    hint("Yune sings the tune on a track of its own, at the playhead and in the timing you hummed it.");
    flow("Listen to the band");
    if (ImGui::Button("Listen to the band")) use(Into::Listen);
    flow("Song as score");
    if (ImGui::Button("Song as score")) use(Into::Score);
    ImGui::EndDisabled();
    ImGui::PushStyleColor(ImGuiCol_Text, kWarn);
    for (const auto& w : warnings_) ImGui::TextWrapped("%s", w.c_str());
    ImGui::PopStyleColor();
    ImGui::EndChild();
    ImGui::End();
}

} // namespace melovio::ui

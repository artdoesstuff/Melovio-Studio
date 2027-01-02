#include "SoundViews.hpp"
#include "../app/Skin.hpp"

#include "Widgets.hpp"

#include "../engine/MidiRenderWorker.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>
#include <utility>

namespace melovio::ui {

namespace {

namespace sfx = wauvio::sfx;
namespace wsfx = wauvio::sfx::wsfx;

struct SoundRow {
    std::string id, name, group, about;
    std::string tags = {};              ///< more words to find it by
};

/// The emoji pack as a list. Its sounds are read when one of them is asked for.
const std::vector<SoundRow>& emojiRows() {
    static const std::vector<SoundRow> rows = [] {
        std::vector<SoundRow> v;
        for (const auto& e : sfx::emoji_sounds::kPack) {
            const std::string text = e.text;
            const auto quoted = [&](const char* key) {
                const auto at = text.find(std::string(key) + " \"");
                if (at == std::string::npos) return std::string();
                const auto from = at + std::strlen(key) + 2u;
                return text.substr(from, text.find('"', from) - from);
            };
            const auto line = [&](const char* key) {
                const auto at = text.find("\n" + std::string(key) + " ");
                return at == std::string::npos ? std::string() : text.substr(at + 1u, text.find('\n', at + 1u) - at - 1u);
            };
            v.push_back({std::string("emoji:") + e.id, quoted("name"), "Emoji", quoted("description") + "\nPlays for " + e.emojis + " in a score.", line("tags")});
        }
        return v;
    }();
    return rows;
}

std::vector<SoundRow> ownRows() {
    std::vector<SoundRow> v;
    for (const auto& p : wsfx::custom_registry().all()) v.push_back({p.id, p.name, "Mine", p.description});
    return v;
}

const std::vector<SoundRow>& builtinRows() {
    static const std::vector<SoundRow> rows = [] {
        std::vector<SoundRow> v;
        for (const auto& p : sfx::builtin_registry().all()) v.push_back({p.id, p.name, sfx::category_name(p.category), p.description});
        return v;
    }();
    return rows;
}

const sfx::Preset* findSound(const std::string& id) {
    if (id.rfind("emoji:", 0) == 0) {
        for (const auto& e : sfx::emoji_sounds::kPack) {
            if (id.compare(6u, std::string::npos, e.id) != 0) continue;
            const std::string all = e.emojis;
            return wsfx::find_emoji(all.substr(0, all.find(' ')), sfx::builtin_registry());
        }
        return nullptr;
    }
    if (const auto* p = wsfx::custom_registry().find(id)) return p;
    return sfx::builtin_registry().find(id);
}

const std::vector<std::string>& families() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> v{"All families"};
        for (const auto& e : melovio::engine::instrumentCatalog()) if (std::find(v.begin(), v.end(), e.family) == v.end()) v.emplace_back(e.family);
        return v;
    }();
    return names;
}

bool pickOne(const char* label, int& index, const std::vector<std::string>& names) {
    bool changed = false;
    if (ImGui::BeginCombo(label, names[static_cast<std::size_t>(index)].c_str(), ImGuiComboFlags_HeightLarge)) {
        for (int i = 0; i < static_cast<int>(names.size()); ++i)
            if (ImGui::Selectable(names[static_cast<std::size_t>(i)].c_str(), i == index)) { index = i; changed = true; }
        ImGui::EndCombo();
    }
    return changed;
}

} // namespace

// ---------------------------------------------------------------- Rendering

void SoundViews::render(const sfx::Preset& preset, const std::map<std::string, float>& values, int seed, double start_sec, bool place) {
    studio_.work(place ? "Placing the sound" : "Playing the sound", [this, preset, values, seed, start_sec, place, sr = studio_.sampleRate(), bpm = studio_.project.bpm]() -> melovio::app::Jobs::Then {
        sfx::Effect fx(preset);
        fx.tempo(std::clamp(bpm, 20.0, 400.0)).seed(static_cast<std::uint64_t>(std::max(1, seed)));
        for (const auto& [name, v] : values) if (fx.has(name)) fx.set(name, v);
        sfx::RenderSettings rs;
        rs.sample_rate = sr;
        auto audio = fx.render(rs).to_stereo();
        audio.provenance = static_cast<std::uint8_t>(audio.provenance | wauvio::PROVENANCE_USER);
        auto a = melovio::app::Studio::asset(std::move(audio), sr, preset.name);
        return [this, a, start_sec, place] {
            if (!place) { studio_.listen(a); return; }
            studio_.place(a, start_sec);
            studio_.say(a->display_name + " is on the timeline");
        };
    });
}

void SoundViews::placeSound(const std::string& id, double start_sec) {
    if (const auto* p = findSound(id)) render(*p, {}, static_cast<int>(p->default_seed), start_sec, true);
}

void SoundViews::playNote(const melovio::state::MidiTrackData& midi, const std::string& name, bool drums) {
    auto one = midi;
    melovio::state::MidiNoteData n;
    n.midi_note = drums ? 36 : 60;
    n.duration_sec = 0.9;
    one.notes = {n};
    studio_.work("Playing a note", [this, one, name, sr = studio_.sampleRate()]() -> melovio::app::Jobs::Then {
        auto r = melovio::engine::MidiRenderWorker::renderTrackSync(0u, one, static_cast<std::uint32_t>(sr));
        if (!r.asset) throw std::runtime_error(r.error);
        r.asset->display_name = name;
        return [this, r] { studio_.listen(r.asset); if (!r.warning.empty()) studio_.complain(r.warning); };
    });
}

// ---------------------------------------------------------------- Files

void SoundViews::openSoundFont(const std::string& path) {
    try {
        sf2_presets_ = melovio::engine::soundFontPresets(path);
        sf2_path_ = path;
        studio_.say(fileName(path) + ": " + std::to_string(sf2_presets_.size()) + " presets");
    } catch (const std::exception& e) {
        studio_.complain(e.what());
    }
}

void SoundViews::openInstrument(const std::string& path) {
    melovio::state::MidiTrackData midi;
    midi.source = melovio::state::MidiSource::PresetFile;
    midi.preset_path = path;
    const auto sound = melovio::engine::makeTrackSound(midi);
    if (!sound.problem.empty()) { studio_.complain(sound.problem); return; }
    studio_.addMidiTrack(midi, sound.name);
    if (studio_.go) studio_.go(melovio::app::Tab::Notes);
}

void SoundViews::openSound(const std::string& path) {
    wsfx::WsfxPreset p;
    std::string err;
    if (!wsfx::load(path, p, &err)) { studio_.complain(err); return; }
    if (!wsfx::custom_registry().find(p.id) && !wsfx::register_file(path, &sfx::builtin_registry(), &err)) { studio_.complain(err); return; }
    choose(p.id);
    text_ = [&] { std::ifstream in(path, std::ios::binary); return std::string(std::istreambuf_iterator<char>(in), {}); }();
    as_text_ = true;
    if (!p.warnings.empty()) studio_.complain(fileName(path) + ": " + p.warnings.front());
    else studio_.say("Opened " + fileName(path));
}

// ---------------------------------------------------------------- Browser

void SoundViews::renderBrowser() {
    if (ImGui::Begin("Browser")) {
        if (ImGui::BeginTabBar("##BrowserTabs")) {
            if (ImGui::BeginTabItem("Instruments")) { instruments(); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Sounds")) { sounds(); ImGui::EndTabItem(); }
            ImGui::EndTabBar();
        }
    }
    ImGui::End();
}

void SoundViews::instruments() {
    using melovio::state::MidiSource;
    using melovio::state::MidiTrackData;
    if (ImGui::Button("SoundFont...")) studio_.dialogs.open(melovio::app::files::soundfont, [this](const std::string& f) { openSoundFont(f); });
    flow("Preset file...");
    if (ImGui::Button("Preset file...")) studio_.dialogs.open(melovio::app::files::preset, [this](const std::string& f) { openInstrument(f); });
    hint("A Wauvio instrument preset (.winst)");
    flow("Recording...");
    if (ImGui::Button("Recording...")) {
        studio_.dialogs.open(melovio::app::files::audio, [this](const std::string& f) {
            MidiTrackData midi;
            midi.source = MidiSource::Sampler;
            midi.sampler.path = f;
            studio_.addMidiTrack(midi, std::filesystem::path(f).stem().string());
            if (studio_.go) studio_.go(melovio::app::Tab::Notes);
        });
    }
    hint("Makes a sampler track: the recording is played on the keys, or cut into slices. Its settings are in the Notes tab.");

    ImGui::SetNextItemWidth(-1.0f);
    pickOne("##family", family_, families());
    ImGui::SetNextItemWidth(-1.0f);
    char search[64];
    std::snprintf(search, sizeof(search), "Search %zu instruments", melovio::engine::instrumentCatalog().size());
    inputText("##InstrumentSearch", instrument_search_, search);

    ImGui::BeginChild("##Instruments", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
    const auto row = [&](const MidiTrackData& midi, const std::string& name, const char* about, bool drums) {
        if (ImGui::SmallButton("+")) { studio_.addMidiTrack(midi, name); if (studio_.go) studio_.go(melovio::app::Tab::Notes); }
        hint("New track with this instrument");
        ImGui::SameLine();
        if (ImGui::Selectable(name.c_str())) playNote(midi, name, drums);
        if (midi.source == MidiSource::Named && ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload("MELOVIO_INST", name.c_str(), name.size() + 1u);
            ImGui::TextUnformatted(name.c_str());
            ImGui::EndDragDropSource();
        }
        if (about) { ImGui::SameLine(); ImGui::TextDisabled("%s", about); }
    };
    if (!sf2_presets_.empty() && ImGui::CollapsingHeader((fileName(sf2_path_) + "###sf2").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
        int id = 0;
        for (const auto& p : sf2_presets_) {
            ImGui::PushID(id++);
            if (instrument_search_.empty() || containsNoCase(p.name, instrument_search_)) {
                MidiTrackData midi;
                midi.source = MidiSource::SoundFont;
                midi.sf2_path = sf2_path_;
                midi.sf2_bank = p.bank;
                midi.sf2_program = p.program;
                row(midi, p.name, nullptr, p.bank == 128);
            }
            ImGui::PopID();
        }
        ImGui::SeparatorText("Wauvio");
    }
    int id = 0x10000;
    for (const auto& e : melovio::engine::instrumentCatalog()) {
        ImGui::PushID(id++);
        const bool in_family = family_ == 0 || families()[static_cast<std::size_t>(family_)] == e.family;
        if (in_family && (instrument_search_.empty() || containsWords(std::string(e.title) + " " + e.name + " " + e.family + " " + e.tags, instrument_search_))) {
            MidiTrackData midi;
            midi.instrument_name = e.title;
            row(midi, e.title, family_ == 0 ? e.family : nullptr, std::strcmp(e.family, "percussion") == 0);
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
}

void SoundViews::sounds() {
    if (ImGui::Button("Open sound (.wsfx)...")) studio_.dialogs.open(melovio::app::files::sfx, [this](const std::string& f) { openSound(f); });
    listSounds("##BrowserSounds", 0.0f, false);
}

void SoundViews::listSounds(const char* list_id, float height, bool in_designer) {
    static const std::vector<std::string> kGroups = [] {
        std::vector<std::string> v{"All sounds"};
        for (const auto c : sfx::all_categories()) v.push_back(sfx::category_name(c));
        v.push_back("Emoji");
        v.push_back("Mine");
        return v;
    }();
    const auto own = ownRows();
    ImGui::SetNextItemWidth(-1.0f);
    pickOne("##group", category_, kGroups);
    ImGui::SetNextItemWidth(-1.0f);
    char search[64];
    std::snprintf(search, sizeof(search), "Search %zu sounds", builtinRows().size() + emojiRows().size() + own.size());
    inputText("##SoundSearch", sound_search_, search);
    ImGui::BeginChild(list_id, ImVec2(0.0f, height), ImGuiChildFlags_Borders);
    int id = 0;
    const auto show = [&](const std::vector<SoundRow>& rows) {
        for (const auto& r : rows) {
            ImGui::PushID(id++);
            const bool in_group = category_ == 0 || kGroups[static_cast<std::size_t>(category_)] == r.group;
            const bool found = sound_search_.empty() || containsWords(r.name + " " + r.id + " " + r.about + " " + r.tags, sound_search_);
            if (in_group && found) {
                if (ImGui::SmallButton("+")) placeSound(r.id, -1.0);
                hint("Put it on the timeline at the playhead");
                ImGui::SameLine();
                if (ImGui::Selectable(r.name.c_str(), in_designer && r.id == chosen_id_)) {
                    if (in_designer) choose(r.id);
                    if (const auto* p = findSound(r.id)) render(*p, {}, static_cast<int>(p->default_seed), 0.0, false);
                }
                hint(r.about.c_str());
                if (ImGui::BeginDragDropSource()) {
                    ImGui::SetDragDropPayload("MELOVIO_SFX", r.id.c_str(), r.id.size() + 1u);
                    ImGui::TextUnformatted(r.name.c_str());
                    ImGui::EndDragDropSource();
                }
                if (category_ == 0) { ImGui::SameLine(); ImGui::TextDisabled("%s", r.group.c_str()); }
            }
            ImGui::PopID();
        }
    };
    show(own);
    show(builtinRows());
    show(emojiRows());
    ImGui::EndChild();
}

// ---------------------------------------------------------------- Designer

void SoundViews::choose(const std::string& id) {
    const auto* p = findSound(id);
    if (!p) return;
    chosen_id_ = id;
    chosen_ = *p;
    values_.clear();
    for (const auto& s : p->params) values_[s.name] = static_cast<float>(s.def);
    seed_ = static_cast<int>(std::max<std::uint64_t>(1u, p->default_seed));
    text_error_.clear();
    if (as_text_) text_ = designedText();
}

std::string SoundViews::designedText() const {
    if (!chosen_) return {};
    if (chosen_id_.rfind("emoji:", 0) == 0)
        for (const auto& e : sfx::emoji_sounds::kPack) if (chosen_id_.compare(6u, std::string::npos, e.id) == 0) return e.text;
    wsfx::WsfxPreset p;
    p.id = "my_" + chosen_->id;
    p.name = "My " + chosen_->name;
    p.description = chosen_->description;
    p.category = chosen_->category;
    p.behavior = chosen_->behavior;
    p.extends_id = chosen_->id;
    p.seed = static_cast<std::uint64_t>(std::max(1, seed_));
    for (const auto& s : chosen_->params) {
        const auto v = values_.find(s.name);
        if (v != values_.end() && v->second != static_cast<float>(s.def)) p.param_overrides[s.name] = v->second;
    }
    return wsfx::to_text(p);
}

std::optional<sfx::Preset> SoundViews::designed() {
    if (!as_text_) return chosen_;
    wsfx::WsfxPreset p;
    text_error_.clear();
    try {
        if (!wsfx::parse(text_, p, &text_error_)) return {};
        for (const auto& w : p.warnings) text_error_ += (text_error_.empty() ? "" : "\n") + w;
        return wsfx::to_preset(p, &sfx::builtin_registry());
    } catch (const std::exception& e) {
        text_error_ = e.what();
        return {};
    }
}

void SoundViews::renderDesigner() {
    if (!ImGui::Begin("Sound Designer")) { ImGui::End(); return; }
    if (!chosen_) choose(builtinRows().front().id);
    const ImVec2 room = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("##DesignerList", ImVec2(std::clamp(room.x * 0.3f, 200.0f, 340.0f), room.y));
    listSounds("##DesignerSounds", 0.0f, true);
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("##DesignerSound", ImVec2(0.0f, room.y), ImGuiChildFlags_Borders);

    ImGui::TextColored(kGood, "%s", chosen_->name.c_str());
    ImGui::TextWrapped("%s", chosen_->description.c_str());
    const auto use = [&](bool place) {
        if (const auto p = designed()) render(*p, as_text_ ? std::map<std::string, float>{} : values_, as_text_ ? static_cast<int>(p->default_seed) : seed_, -1.0, place);
    };
    if (primaryButton("Listen")) use(false);
    flow("Add to timeline");
    if (primaryButton("Add to timeline")) use(true);
    flow("Another take", 20.0f);
    if (ImGui::Button("Another take")) {
        seed_ = seed_ % 999999 + 1;
        if (!as_text_) use(false);
    }
    hint("Every seed gives a slightly different sound.");
    flow("Defaults");
    if (ImGui::Button("Defaults")) choose(std::string(chosen_id_));
    flow("Open .wsfx...", 20.0f);
    if (ImGui::Button("Open .wsfx...")) studio_.dialogs.open(melovio::app::files::sfx, [this](const std::string& f) { openSound(f); });
    flow("Save .wsfx...");
    if (ImGui::Button("Save .wsfx...")) {
        studio_.dialogs.save(melovio::app::files::sfx, [this, text = as_text_ ? text_ : designedText()](const std::string& f) {
            std::ofstream out(f, std::ios::binary);
            out << text;
            if (!out.flush()) studio_.complain("Can't write " + f);
            else studio_.say("Saved " + fileName(f));
        }, chosen_id_);
    }
    ImGui::Separator();

    if (ImGui::Checkbox("Edit the recipe as text", &as_text_) && as_text_) text_ = designedText();
    hint("A .wsfx recipe can also build a sound from layers of its own. The sounds of the emoji pack are good examples.");
    if (as_text_) {
        const float below = text_error_.empty() ? 0.0f : ImGui::GetTextLineHeightWithSpacing() * 3.0f;
        if (inputLines("##Recipe", text_, ImVec2(-1.0f, std::max(120.0f, ImGui::GetContentRegionAvail().y - below)))) text_error_.clear();
        ImGui::PushStyleColor(ImGuiCol_Text, kBad);
        if (!text_error_.empty()) ImGui::TextWrapped("%s", text_error_.c_str());
        ImGui::PopStyleColor();
    } else {
        ImGui::PushItemWidth(std::max(140.0f, ImGui::GetContentRegionAvail().x * 0.5f));
        for (const auto& s : chosen_->params) {
            char format[32];
            const std::string unit = s.unit.find("..") != std::string::npos ? "" : s.unit == "%" ? " %%" : s.unit.empty() ? "" : " " + s.unit;   // "0..1" is a range
            std::snprintf(format, sizeof(format), "%s%s", s.integer ? "%.0f" : "%.2f", unit.c_str());
            std::string name = s.name;
            std::replace(name.begin(), name.end(), '_', ' ');
            if (!name.empty()) name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
            float& v = values_[s.name];
            if (melovio::ui::sliderFloat(name.c_str(), &v, static_cast<float>(s.min), static_cast<float>(s.max), format) && s.integer) v = std::round(v);
            v = std::clamp(v, static_cast<float>(s.min), static_cast<float>(s.max));
            hint(s.description.c_str());
        }
        ImGui::InputInt("Seed", &seed_);
        seed_ = std::max(1, seed_);
        ImGui::PopItemWidth();
    }
    ImGui::EndChild();
    ImGui::End();
}

// ---------------------------------------------------------------- Scenes

void SoundViews::renderScenes() {
    namespace scenes = sfx::scenes;
    if (!ImGui::Begin("Scenes")) { ImGui::End(); return; }
    if (ImGui::BeginTabBar("##ScenePages")) {
        const bool scene = ImGui::BeginTabItem("Scene", nullptr, std::exchange(show_scene_, false) ? ImGuiTabItemFlags_SetSelected : 0);
        if (scene) { renderSceneWords(); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("Make a part (.wscene)", nullptr, std::exchange(show_part_, false) ? ImGuiTabItemFlags_SetSelected : 0)) { renderPartMaker(); ImGui::EndTabItem(); }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

void SoundViews::renderSceneWords() {
    namespace scenes = sfx::scenes;
    ImGui::TextWrapped("Describe a place, and Wauvio fills it with sound. The parts know each other: cars hiss on a wet road, owls only call after dark.");
    ImGui::SetNextItemWidth(-1.0f);
    inputText("##Scene", scene_, "rainy street at night");
    if (scene_ != scene_read_) {
        scene_read_ = scene_;
        scene_problem_.clear();
        scene_versions_ = {1};
        try {
            const auto sc = scenes::read(scene_, scene_dir_, 1);
            scene_versions_.assign(sc.versions.begin(), sc.versions.end());
            for (const auto& w : sc.unknown) scene_problem_ += (scene_problem_.empty() ? "Not known: " : ", ") + w;
            if (sc.elements.empty() && scene_problem_.empty()) scene_problem_ = "Nothing to hear yet. Choose some words below.";
        } catch (const std::exception& e) {
            scene_problem_ = e.what();
        }
        if (std::find(scene_versions_.begin(), scene_versions_.end(), scene_version_) == scene_versions_.end()) scene_version_ = scene_versions_.front();
    }
    if (scene_problem_.empty()) ImGui::NewLine();
    else ImGui::TextColored(kWarn, "%s", scene_problem_.c_str());

    ImGui::PushItemWidth(std::min(320.0f, ImGui::GetContentRegionAvail().x * 0.5f));
    melovio::ui::sliderFloat("Length", &scene_seconds_, 5.0f, 300.0f, "%.0f s", ImGuiSliderFlags_Logarithmic);
    scene_seconds_ = std::clamp(scene_seconds_, 1.0f, 3600.0f);
    ImGui::InputInt("Seed", &scene_seed_);
    scene_seed_ = std::max(1, scene_seed_);
    hint("The same words and seed give the same audio. Another seed is another evening in the same place.");
    if (scene_versions_.size() > 1u) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Version");
        for (const int v : scene_versions_) {
            ImGui::SameLine();
            ImGui::RadioButton(std::to_string(v).c_str(), &scene_version_, v);
        }
    }
    ImGui::PopItemWidth();

    const auto use = [&](bool place) {
        studio_.work("Rendering the scene", [this, place, text = scene_, dir = scene_dir_, seconds = static_cast<double>(place ? scene_seconds_ : std::min(scene_seconds_, 20.0f)),
                                             seed = scene_seed_, version = scene_version_, sr = studio_.sampleRate()]() -> melovio::app::Jobs::Then {
            const auto sc = scenes::read(text, dir, version);
            if (sc.elements.empty()) throw std::runtime_error("There is nothing to hear in this scene.");
            auto audio = scenes::render(sc, seconds, sr, static_cast<std::uint64_t>(seed));
            audio.provenance = static_cast<std::uint8_t>(audio.provenance | wauvio::PROVENANCE_USER);
            auto a = melovio::app::Studio::asset(std::move(audio), sr, text);
            return [this, a, place] {
                if (!place) { studio_.listen(a); return; }
                studio_.place(a);
                studio_.say("The scene is on the timeline");
            };
        });
    };
    const bool playing = studio_.engine.telemetry().preview_playing.load(std::memory_order_relaxed);
    if (primaryButton(playing ? "Stop###scene" : "Listen###scene")) playing ? studio_.engine.stopPreview() : use(false);
    hint("Plays the first 20 seconds");
    flow("Add to timeline");
    if (primaryButton("Add to timeline")) use(true);
    flow("Add my own part (.wscene)...", 20.0f);
    if (ImGui::Button("Add my own part (.wscene)...")) {
        studio_.dialogs.open(melovio::app::files::scene, [this](const std::string& f) {
            const std::string name = fileName(f);
            if (name.find(' ') != std::string::npos) { studio_.complain("A .wscene file can't have a space in its name."); return; }
            scene_dir_ = std::filesystem::path(f).parent_path().string();
            scene_ += (scene_.empty() ? "" : " ") + name;
        });
    }
    flow("Make one...");
    if (ImGui::Button("Make one...")) show_part_ = true;
    hint("A word of your own, with sounds that you choose.");

    ImGui::SeparatorText("Words");
    ImGui::BeginChild("##SceneWords");
    static constexpr std::array<std::pair<const char*, const char*>, 5> kKinds = {{{"place", "Places"}, {"weather", "Weather"}, {"time", "Time"}, {"thing", "Things"}, {"amount", "How much"}}};
    for (const auto& [kind, title] : kKinds) {
        ImGui::TextDisabled("%s", title);
        bool first = true;
        for (const auto& p : scenes::parts()) {
            if (p.kind != kind || p.words.empty()) continue;
            const auto& word = p.words.front();
            if (!first) flow(word.c_str());
            first = false;
            const std::string spaced = " " + scene_ + " ";
            const bool on = spaced.find(" " + word + " ") != std::string::npos;
            if (on) ImGui::PushStyleColor(ImGuiCol_Button, skin4(0.20f, 0.44f, 0.50f, 1.0f));
            if (ImGui::Button(word.c_str())) {
                if (on) scene_.erase(std::min(spaced.find(" " + word + " "), scene_.size()), word.size() + 1u);
                else scene_ += (scene_.empty() || scene_.back() == ' ' ? "" : " ") + word;
                if (!scene_.empty() && scene_.front() == ' ') scene_.erase(0, 1);
            }
            if (on) ImGui::PopStyleColor();
        }
    }
    ImGui::EndChild();
}

} // namespace melovio::ui

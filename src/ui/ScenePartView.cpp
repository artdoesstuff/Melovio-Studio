// "Make a part" on the Scenes screen: a .wscene file, put together from sounds that are always there and sounds that come and go.
#include "SoundViews.hpp"

#include "SliderWidgets.hpp"
#include "Widgets.hpp"

#include "../app/Theme.hpp"
#include "../state/ScenePart.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>

namespace melovio::ui {

namespace state = melovio::state;
namespace scenes = wauvio::sfx::scenes;

namespace {
std::string listed(const std::vector<std::string>& words) {
    std::string s;
    for (const auto& w : words) s += (s.empty() ? "" : " ") + w;
    return s;
}

/// A list of words as one field. It is taken apart once the typing is done, so that spaces can be typed.
bool wordsInput(const char* label, std::vector<std::string>& words, const char* empty) {
    static ImGuiID typing = 0;
    static std::string typed;
    const ImGuiID id = ImGui::GetID(label);
    std::string s = typing == id ? typed : listed(words);
    inputText(label, s, empty);
    if (ImGui::IsItemActive()) { typing = id; typed = s; return false; }
    if (typing != id) return false;
    typing = 0;
    std::replace(s.begin(), s.end(), ',', ' ');
    std::istringstream in(s);
    std::vector<std::string> now{std::istream_iterator<std::string>(in), {}};
    if (now == words) return false;
    words = std::move(now);
    return true;
}

bool slider(const char* label, double& v, float low, float high, const char* format, const char* about, ImGuiSliderFlags flags = 0) {
    float f = static_cast<float>(v);
    const bool changed = sliderFloat(label, &f, low, high, format, flags);
    hint(about);
    if (changed) v = f;
    return changed;
}

bool range(const char* label, scenes::Range& r, float speed, float low, float high, const char* format, const char* about) {
    float lo = static_cast<float>(r.lo), hi = static_cast<float>(r.hi);
    const bool changed = ImGui::DragFloatRange2(label, &lo, &hi, speed, low, high, format, nullptr, ImGuiSliderFlags_AlwaysClamp);
    hint(about);
    if (changed) r = {lo, hi};
    return changed;
}

bool isFile(const std::string& sound) { return sound.find(".wsfx") != std::string::npos; }
} // namespace

std::string SoundViews::partFolder() const { return part_path_.empty() ? std::string{} : std::filesystem::path(part_path_).parent_path().string(); }

void SoundViews::usePart(scenes::Part part, const std::string& path) {
    part_ = std::move(part);
    part_path_ = path;
    part_text_ = state::scenePartText(*part_);
    part_error_.clear();
    part_as_text_ = false;
    part_changed_ = false;
}

void SoundViews::openPart(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::string text{std::istreambuf_iterator<char>(in), {}};
    if (!in) { studio_.complain("Could not open " + fileName(path)); return; }
    try {
        usePart(scenes::parse_part(text, std::filesystem::path(path).stem().string()), path);
    } catch (const std::exception& e) {
        part_ = state::newScenePart();
        part_->id = std::filesystem::path(path).stem().string();
        part_path_ = path;
        part_error_ = e.what();
        part_as_text_ = true;
        part_changed_ = false;
    }
    if (!state::scenePartExtras(text).empty()) part_as_text_ = true;       // the controls would lose them
    part_text_ = std::move(text);
    show_part_ = true;
}

bool SoundViews::savePart(const std::string& wanted) {
    const auto target = std::filesystem::path(wanted);
    const std::string path = (target.parent_path() / state::scenePartFileName(target.filename().string())).string();
    if (std::error_code ec; path != wanted && path != wanted + scenes::WSCENE_EXT && path != part_path_ && std::filesystem::exists(path, ec)) {
        studio_.complain("There is already a " + fileName(path) + ". Spaces can't be in the name, so choose another one.");      // the dialog asked about the name with spaces
        return false;
    }
    if (!part_as_text_) {
        // Sounds of one's own are named from where the part is.
        std::error_code ec;
        for (auto& e : part_->elements) for (auto& s : e.sounds) {
            if (!isFile(s)) continue;
            const auto whole = std::filesystem::path(s).is_absolute() || part_path_.empty() ? std::filesystem::path(s) : std::filesystem::path(partFolder()) / s;
            const auto near = std::filesystem::relative(whole, target.parent_path(), ec);
            s = ec || near.empty() ? whole.generic_string() : near.generic_string();
            if (s.find(' ') != std::string::npos) { studio_.complain("A scene can't use " + s + ", because there is a space in its name or folder."); return false; }
        }
        part_text_ = state::scenePartText(*part_);
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << part_text_;
    out.close();
    if (!out) { studio_.complain("Could not save " + path); return false; }
    part_path_ = path;
    part_->id = std::filesystem::path(path).stem().string();
    part_changed_ = false;
    scene_read_ = "\n";         // the scene may use it
    studio_.say("Saved " + fileName(path));
    return true;
}

void SoundViews::savePartThen(std::function<void()> then) {
    if (!part_changed_) { if (then) then(); return; }
    if (!part_path_.empty()) { if (savePart(part_path_) && then) then(); return; }
    studio_.say("Choose a name for the sound scene part");
    studio_.dialogs.save(melovio::app::files::scene, [this, then = std::move(then)](const std::string& f) { if (savePart(f) && then) then(); }, part_->id);
}

bool SoundViews::renderPartElement(scenes::Element& e, std::size_t index) {
    bool changed = false;
    static constexpr std::array<const char*, 2> kWhen = {"All the time", "Now and then"};
    int when = e.event ? 1 : 0;
    std::string name = e.name;
    if (inputText("Name", name)) { e.name = name; changed = true; }
    if (combo("Plays", when, kWhen)) { e.event = when == 1; if (e.event && e.sounds.size() > 8u) e.sounds.resize(8u); changed = true; }

    // Its sounds
    for (std::size_t i = 0u; i < e.sounds.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        if (i > 0u) flow((e.sounds[i] + "   x").c_str());
        if (ImGui::Button(((isFile(e.sounds[i]) ? fileName(e.sounds[i]) : e.sounds[i]) + "   x").c_str()) && e.sounds.size() > 1u) {
            e.sounds.erase(e.sounds.begin() + static_cast<std::ptrdiff_t>(i));
            changed = true;
        }
        hint(e.sounds.size() > 1u ? "Click to take it out" : "The only sound of this line");
        ImGui::PopID();
    }
    std::string add;
    if (searchCombo("##addsound", add, state::sceneSoundNames(), e.event || e.sounds.empty() ? "Add another sound..." : "Use another sound...") && !add.empty()) {
        if (!e.event) e.sounds.clear();         // only the first would play
        e.sounds.push_back(add);
        changed = true;
    }
    hint(e.event ? "One of these is chosen each time." : "A steady sound plays one of them.");
    flow("My own (.wsfx)...");
    if (ImGui::Button("My own (.wsfx)...")) {
        studio_.dialogs.open(melovio::app::files::sfx, [this, index](const std::string& f) {
            if (!part_ || index >= part_->elements.size()) return;
            if (f.find(' ') != std::string::npos) { studio_.complain("A scene can't use a .wsfx file with a space in its name or folder."); return; }
            auto& sounds = part_->elements[index].sounds;
            if (!part_->elements[index].event) sounds.clear();
            sounds.push_back(std::filesystem::path(f).generic_string());
            part_text_ = state::scenePartText(*part_);
            part_changed_ = true;
        });
    }
    hint("A sound effect that you made in the designer and saved.");

    changed = slider("Loudness", e.level, -60.0f, -12.0f, "%.0f dB", e.event ? "Of its loudest moment, when it is near" : "On average") || changed;
    if (e.event) {
        changed = slider("How often", e.rate, 0.1f, 60.0f, "%.1f per minute", "All voices together", ImGuiSliderFlags_Logarithmic) || changed;
        changed = sliderInt("Voices", &e.voices, 1, 12) || changed;
        hint("How many different ones there are, each with a place of its own");
        changed = range("In a row", e.count, 0.1f, 1.0f, 60.0f, "%.0f", "How many sounds come one after the other") || changed;
        changed = range("Pause between", e.gap, 0.01f, 0.05f, 10.0f, "%.2f s", "From one sound in a row to the next") || changed;
        changed = range("Distance", e.dist, 0.2f, 0.5f, 300.0f, "%.0f m", "How far away") || changed;
        changed = range("Side", e.pan, 0.01f, -1.0f, 1.0f, "%.2f", "-1 is left, 1 is right") || changed;
    }
    if (ImGui::TreeNode("More")) {
        changed = slider("Width", e.width, 0.0f, 1.0f, "%.2f", "0 is a point, 1 is all around") || changed;
        if (e.event) {
            changed = slider("Uneven pace", e.loose, 0.0f, 1.0f, "%.2f", "0 is steady like steps, 1 is random like a crackling fire") || changed;
            changed = slider("Different pitch", e.pitch, 0.0f, 12.0f, "%.1f semitones", "How much higher or lower a voice may be") || changed;
            changed = slider("Walks by", e.walk, 0.0f, 20.0f, "%.1f m/s", "It crosses from one side to the other") || changed;
            changed = range("Length of each", e.dur, 0.05f, 0.0f, 30.0f, "%.1f s", "0 is as long as the sound is") || changed;
            changed = ImGui::Checkbox("The sound moves by itself", &e.moves) || changed;
            hint("For sounds that drive or fly past on their own, such as cars.");
        } else {
            changed = slider("Swell", e.swell, 0.0f, 18.0f, "%.1f dB", "How much it gets louder and softer by itself") || changed;
            changed = slider("Swell time", e.slow, 0.5f, 60.0f, "%.0f s", "About how long one swell takes", ImGuiSliderFlags_Logarithmic) || changed;
            changed = slider("Gusts", e.gust, 0.0f, 18.0f, "%.1f dB", "Moves with the wind, which all sounds of a scene share") || changed;
        }
        changed = wordsInput("Only with", e.needs, "night rain") || changed;
        hint("It is heard only when the scene has all of these parts, such as night, rain, wind, indoors or street.");
        changed = wordsInput("Not with", e.avoids, "rain") || changed;
        hint("It is not heard when the scene has one of these parts.");
        ImGui::TreePop();
    }
    return changed;
}

void SoundViews::renderPartMaker() {
    const auto pickStart = [&](const char* button) {
        if (ImGui::Button(button)) ImGui::OpenPopup("##startpart");
        if (!ImGui::BeginPopup("##startpart")) return;
        if (ImGui::MenuItem("Something simple")) usePart(state::newScenePart());
        ImGui::SeparatorText("One of Wauvio's parts");
        for (const auto& p : scenes::parts()) {
            if (p.elements.empty() || !ImGui::MenuItem(p.id.c_str(), p.kind.c_str())) continue;
            auto mine = p;
            mine.id = "my_" + p.id;
            mine.words.clear();         // these words already mean the other one
            usePart(std::move(mine));
        }
        ImGui::EndPopup();
    };
    const auto openButton = [&] { if (ImGui::Button("Open...")) studio_.dialogs.open(melovio::app::files::scene, [this](const std::string& f) { openPart(f); }); };
    if (!part_) {
        ImGui::TextWrapped("A part is a word of your own for scenes: a place, some weather, or a thing with its sounds. It is saved as a .wscene file, and works together with Wauvio's words.");
        ImGui::Spacing();
        if (primaryButton("New part")) usePart(state::newScenePart());
        ImGui::SameLine();
        pickStart("Start from one of Wauvio's");
        ImGui::SameLine();
        openButton();
        return;
    }

    if (part_changed_) ImGui::TextDisabled("%s, not saved yet", part_->id.c_str());
    else ImGui::TextDisabled("%s", part_path_.empty() ? part_->id.c_str() : part_path_.c_str());
    pickStart("New...");
    flow("Open...");
    openButton();
    flow("Save");
    const auto saveAs = [this] { studio_.dialogs.save(melovio::app::files::scene, [this](const std::string& f) { (void)savePart(f); }, part_ ? part_->id : std::string()); };
    ImGui::BeginDisabled(!part_error_.empty());
    if (ImGui::Button("Save")) { if (part_path_.empty()) saveAs(); else (void)savePart(part_path_); }
    flow("Save as...");
    if (ImGui::Button("Save as...")) saveAs();
    ImGui::EndDisabled();
    flow("As text     ", 16.0f);
    if (ImGui::Checkbox("As text", &part_as_text_) && !part_as_text_) {
        if (!part_error_.empty()) { part_as_text_ = true; studio_.complain("Fix the mistake in the text first."); }
        else if (const auto lost = state::scenePartExtras(part_text_); !lost.empty()) ImGui::OpenPopup("Use the controls?");
    }
    if (ImGui::BeginPopupModal("Use the controls?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("The text has %s, which the controls remove when you change something.", state::scenePartExtras(part_text_).c_str());
        if (primaryButton("Use the controls")) ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (ImGui::Button("Stay with the text")) { part_as_text_ = true; ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }

    // Hearing it
    const auto make = [&](bool place) {
        studio_.work("Rendering the scene", [this, place, part = *part_, words = part_with_, dir = partFolder(), seconds = static_cast<double>(place ? scene_seconds_ : std::min(scene_seconds_, 20.0f)),
                                             seed = scene_seed_, sr = studio_.sampleRate()]() -> melovio::app::Jobs::Then {
            const auto sc = state::sceneWithPart(part, words, dir);
            if (sc.elements.empty()) throw std::runtime_error("There is nothing to hear. Add a sound, or look at \"Only with\" and \"Not with\".");
            auto audio = scenes::render(sc, seconds, sr, static_cast<std::uint64_t>(seed));
            audio.provenance = static_cast<std::uint8_t>(audio.provenance | wauvio::PROVENANCE_USER);
            auto a = melovio::app::Studio::asset(std::move(audio), sr, part.id);
            return [this, a, place] {
                if (!place) { studio_.listen(a); return; }
                studio_.place(a);
                studio_.say("The scene is on the timeline");
            };
        });
    };
    const bool playing = studio_.engine.telemetry().preview_playing.load(std::memory_order_relaxed);
    ImGui::BeginDisabled(!part_error_.empty());
    if (primaryButton(playing ? "Stop###part" : "Listen###part")) playing ? studio_.engine.stopPreview() : make(false);
    hint("Plays the first 20 seconds");
    flow("Add to timeline");
    if (ImGui::Button("Add to timeline")) make(true);
    flow("Use in my scene");
    if (ImGui::Button("Use in my scene")) {
        if (part_path_.empty() || part_changed_) studio_.complain("Save the part first. Scenes read it from its file.");
        else {
            const std::string name = fileName(part_path_), dir = partFolder();
            if ((" " + scene_ + " ").find(" " + name + " ") == std::string::npos) scene_ += (scene_.empty() ? "" : " ") + name;
            scene_dir_ = dir;
            scene_read_ = "\n";
            show_scene_ = true;
        }
    }
    hint("Adds it to the words on the Scene page.");
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0f);
    inputText("##with", part_with_, "together with, such as: rainy night");
    hint("Other words that play along while you try it out. They are not saved.");
    ImGui::Separator();

    ImGui::BeginChild("##PartBody");
    bool changed = false;
    if (part_as_text_) {
        if (!part_error_.empty()) ImGui::TextColored(kWarn, "%s", part_error_.c_str());
        if (inputLines("##parttext", part_text_, ImVec2(-1.0f, -1.0f))) {
            part_changed_ = true;
            try {
                auto read = scenes::parse_part(part_text_, part_->id);
                part_ = std::move(read);
                part_error_.clear();
            } catch (const std::exception& e) { part_error_ = e.what(); }
        }
        ImGui::EndChild();
        return;
    }
    auto& p = *part_;
    ImGui::PushItemWidth(std::min(320.0f, ImGui::GetContentRegionAvail().x * 0.55f));
    static constexpr std::array<std::pair<const char*, const char*>, 5> kKinds = {{{"place", "Place"}, {"weather", "Weather"}, {"time", "Time of day"}, {"thing", "Thing"}, {"amount", "How much"}}};
    const auto kind = std::find_if(kKinds.begin(), kKinds.end(), [&](const auto& k) { return p.kind == k.first; });
    if (ImGui::BeginCombo("What it is", kind == kKinds.end() ? p.kind.c_str() : kind->second)) {
        for (const auto& [id, label] : kKinds) if (ImGui::Selectable(label, p.kind == id)) { p.kind = id; changed = true; }
        ImGui::EndCombo();
    }
    hint("A place brings its echo. A thing inside a room is heard without walls in between.");
    if (ImGui::TreeNode("Room and other parts")) {
        changed = ImGui::Checkbox("Indoors", &p.indoors) || changed;
        hint("Weather and traffic are then heard through the walls.");
        bool room = p.space_size > 0.0;
        if (ImGui::Checkbox("Has an echo of its own", &room)) { p.space_size = room ? 20.0 : 0.0; changed = true; }
        if (room) {
            changed = slider("Room size", p.space_size, 2.0f, 200.0f, "%.0f m", "How large the place is", ImGuiSliderFlags_Logarithmic) || changed;
            changed = slider("Echo length", p.space_t60, 0.05f, 10.0f, "%.2f s", "How long the echo takes to fade", ImGuiSliderFlags_Logarithmic) || changed;
            changed = slider("Softness", p.space_damp, 0.0f, 1.0f, "%.2f", "Soft walls and plants swallow the high sounds") || changed;
        }
        changed = slider("How busy", p.rate, 0.1f, 5.0f, "%.2f x", "Multiplies how often things happen in the whole scene", ImGuiSliderFlags_Logarithmic) || changed;
        changed = wordsInput("Brings along", p.implies, "wind rain") || changed;
        hint("Wauvio's parts that always come with this one.");
        ImGui::TreePop();
    }
    ImGui::PopItemWidth();

    ImGui::SeparatorText("Sounds");
    int remove = -1;
    for (std::size_t i = 0u; i < p.elements.size(); ++i) {
        auto& e = p.elements[i];
        ImGui::PushID(static_cast<int>(i));
        bool keep = true;
        const std::string title = (e.name.empty() ? "sound" : e.name) + (e.event ? "  (now and then)" : "  (all the time)") + "###element";
        if (ImGui::CollapsingHeader(title.c_str(), &keep, ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Indent();
            ImGui::PushItemWidth(std::min(320.0f, ImGui::GetContentRegionAvail().x * 0.55f));
            changed = renderPartElement(e, i) || changed;
            ImGui::PopItemWidth();
            ImGui::Unindent();
            ImGui::Spacing();
        }
        if (!keep) remove = static_cast<int>(i);
        ImGui::PopID();
    }
    if (remove >= 0) { p.elements.erase(p.elements.begin() + remove); changed = true; }
    const auto start = state::newScenePart();
    if (ImGui::Button("+ All the time")) { p.elements.push_back(start.elements[0]); changed = true; }
    hint("A sound that never stops, such as wind, rain or a fridge.");
    flow("+ Now and then");
    if (ImGui::Button("+ Now and then")) { p.elements.push_back(start.elements[1]); changed = true; }
    hint("A sound that comes and goes, such as birds, cars or steps.");
    if (changed) { part_text_ = state::scenePartText(p); part_changed_ = true; }
    ImGui::EndChild();
}

} // namespace melovio::ui

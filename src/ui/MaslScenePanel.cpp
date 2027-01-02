// Controls for the values in shaders and 3D files, and the handles in the 3D view.
#include "MaslStudioView.hpp"

#include "Widgets.hpp"

#include "../app/Theme.hpp"
#include "MaslGlState.hpp"
#include "../state/MaslSourcePatcher.hpp"
#include "../state/SceneEdit.hpp"
#include "../state/SourceParams.hpp"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace melovio::ui {

using melovio::state::SourceBlock;
using melovio::state::SourceField;

namespace {
/// How far one pixel of dragging goes: small values are changed finely.
float dragSpeed(const SourceField& f, float v) {
    if (f.name == "fov" || f.name == "rot") return 0.5f;
    return std::clamp(std::fabs(v) * 0.01f, 0.005f, 1.0f);
}
std::string capital(std::string s) {
    std::replace(s.begin(), s.end(), '_', ' ');
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}
std::string blockTitle(const SourceBlock& b) {
    const char* kind = b.kind == "param" ? "Values of the shader" : b.kind == "camera3d" ? "Camera" : b.kind == "place" ? "Object" : b.kind == "shape" || b.kind == "effect" ? "" : b.kind == "emitter" ? "Particles" : b.kind == "physics" ? "Gravity and ground" : nullptr;
    const std::string what = kind ? kind : capital(b.kind);
    return what.empty() ? capital(b.name) : b.name.empty() ? what : what + ": " + b.name;
}
std::string niceFieldName(const SourceBlock& block, const std::string& name) {
    if (name == "pos") return "Position";
    if (name == "rot") return "Turn";
    if (name == "dir") return "Direction";
    if (name == "fov") return "Field of view";
    if (name == "r") return block.kind == "shape" && block.name == "box" ? "Rounding" : "Radius";
    if (name == "h") return "Height";
    if (name == "k") return "Amount";
    if (name == "round") return "Rounding";
    if (name == "major") return "Ring size";
    if (name == "minor") return "Thickness";
    if (name == "r1") return "Radius below";
    if (name == "r2") return "Radius above";
    if (name == "scale") return "Size";
    if (name == "size" && block.kind == "place") return "Body size";
    if (name == "r" && block.kind == "place") return "Body radius";
    if (name == "body") return "Falls as a";
    if (name == "vel") return block.kind == "kick" ? "Push" : "First push";
    if (name == "freq") return "Stiffness";
    if (name == "rate") return "Per second";
    if (name == "burst") return "At once";
    if (name == "area") return "Area";
    if (name == "size_end") return "Size at the end";
    if (name == "color_end") return "Color at the end";
    return capital(name);
}
std::string niceWord(const std::string& w) {
    if (w == "pbr") return "Natural";
    if (w == "directional") return "Sun";
    if (w == "point") return "Lamp";
    if (w == "glow") return "Soft";
    if (w == "add") return "Shines";
    if (w == "normal") return "Covers";
    return capital(w);
}
} // namespace

bool MaslStudioView::renderSourceFields(MaslScriptTab& tab, const SourceBlock& block) {
    bool changed = false;
    int id = 0;
    ImGui::PushItemWidth(std::max(90.0f, ImGui::GetContentRegionAvail().x * 0.62f));
    for (const SourceField& f : block.fields) {
        if (f.name == "mat") continue;
        ImGui::PushID(id++);
        const std::string label = block.kind == "param" ? f.name : niceFieldName(block, f.name);
        if (f.kind == SourceField::Kind::Color) {
            auto c = f.color;
            if (ImGui::ColorEdit4(label.c_str(), c.data(), ImGuiColorEditFlags_NoInputs | (f.color[3] < 1.0f ? ImGuiColorEditFlags_AlphaBar : ImGuiColorEditFlags_NoAlpha))) {
                melovio::state::patchSource(tab.text, f.begin, f.end, melovio::state::sourceColor(c));
                changed = true;
            }
        } else if (f.kind == SourceField::Kind::Numbers) {
            const float width = ImGui::CalcItemWidth();
            const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
            const float each = (width - gap * static_cast<float>(f.parts.size() - 1u)) / static_cast<float>(f.parts.size());
            for (std::size_t p = 0u; p < f.parts.size() && !changed; ++p) {
                if (p) ImGui::SameLine(0.0f, gap);
                ImGui::PushID(static_cast<int>(p));
                ImGui::SetNextItemWidth(each);
                const auto& part = f.parts[p];
                float v = part.value;
                if (!part.number) {
                    ImGui::BeginDisabled();
                    ImGui::Button("moving", ImVec2(each, 0.0f));
                    ImGui::EndDisabled();
                    hint(tab.text.substr(part.begin, part.end - part.begin).c_str());
                } else if (f.ranged ? sliderFloat("##v", &v, f.low, f.high, "%.3g") : ImGui::DragFloat("##v", &v, dragSpeed(f, v), 0.0f, 0.0f, "%.3g")) {
                    melovio::state::patchSource(tab.text, part.begin, part.end, melovio::state::sourceNumber(v));
                    changed = true;
                }
                ImGui::PopID();
            }
            ImGui::SameLine(0.0f, gap);
            ImGui::TextUnformatted(label.c_str());
        } else if (const auto words = melovio::state::sceneWords(block, f); !words.empty()) {
            if (ImGui::BeginCombo(label.c_str(), niceWord(f.text).c_str())) {
                for (const auto& w : words) {
                    if (!ImGui::Selectable(niceWord(w).c_str(), w == f.text) || changed) continue;
                    std::string& text = tab.text;
                    if (block.kind == "light") {        // a sun has a direction, a lamp has a place
                        const auto* vec = block.field(w == "point" ? "dir" : "pos");
                        const auto at = vec ? text.rfind(vec->name, vec->begin) : std::string::npos;
                        if (at != std::string::npos && at > f.end) { text.replace(at, 3u, w == "point" ? "pos" : "dir"); melovio::state::patchSource(text, f.begin, f.end, w); }
                        else if (at != std::string::npos) { melovio::state::patchSource(text, f.begin, f.end, w); text.replace(at, 3u, w == "point" ? "pos" : "dir"); }
                        else melovio::state::patchSource(text, f.begin, f.end, w);
                    } else melovio::state::patchSource(text, f.begin, f.end, w);
                    changed = true;
                }
                ImGui::EndCombo();
            }
        } else {
            ImGui::TextDisabled("%s", label.c_str());
            ImGui::SameLine();
            ImGui::TextDisabled("%s", f.text.c_str());
            hint("Computed or a name: change it in the script.");
        }
        ImGui::PopID();
        if (changed) break;         // the places in the text are no longer right
    }
    ImGui::PopItemWidth();
    return changed;
}

bool MaslStudioView::renderSourceControls(MaslScriptTab& tab) {
    if (tab.too_large) return false;
    const auto lang = tabLanguage(tab);
    if (lang == CodeLanguage::MsScene3D) return renderSceneControls(tab);
    std::vector<SourceBlock> blocks;
    if (lang == CodeLanguage::MsObj3D) {
        for (auto& i : melovio::state::readScene(tab.text)) if (!i.fields.empty()) blocks.push_back(std::move(i));
    } else blocks = melovio::state::findSourceBlocks(tab.text);
    bool changed = false;
    for (std::size_t b = 0u; b < blocks.size() && !changed; ++b) {
        const SourceBlock& block = blocks[b];
        ImGui::PushID(static_cast<int>(b));
        const bool open = ImGui::CollapsingHeader((blockTitle(block) + "###block").c_str(), ImGuiTreeNodeFlags_DefaultOpen);
        if (ImGui::BeginPopupContextItem("##blockmenu")) {
            if (ImGui::MenuItem("Show it in the script")) { tab.editor.goToLine(block.line); ImGui::SetWindowFocus("###MASL Script Editor"); }
            ImGui::EndPopup();
        }
        if (open) changed = renderSourceFields(tab, block);
        ImGui::PopID();
    }
    if (blocks.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("Nothing to set yet. In a shader, \"param speed: 1.8 // 0..5\" gives a slider and \"color glow: #38D9C8\" a color.");
        ImGui::PopStyleColor();
    }
    if (changed) sourceChanged(tab);
    return changed;
}

void MaslStudioView::sourceChanged(MaslScriptTab& tab) {
    tab.dirty = true;
    tab.editor.reload();
    if (tabLanguage(tab) == CodeLanguage::Mssl) compileActiveMssl(tab);     // 3D files are compiled when they are shown
}

void MaslStudioView::renderLinkedShader(const std::string& line) {
    // shader_rect(..., "glow.mssl", ...): its values are here too.
    const auto end = line.find(".mssl\"");
    const auto begin = end == std::string::npos ? end : line.rfind('"', end);
    if (begin == std::string::npos) return;
    const std::string file = line.substr(begin + 1u, end + 5u - begin - 1u);
    const auto same = [&](const std::string& path) { return std::filesystem::path(path).filename() == std::filesystem::path(file).filename(); };
    ImGui::Spacing();
    ImGui::SeparatorText(file.c_str());
    for (auto& tab : tabs_) {
        if (!same(tab.path.empty() ? tab.title : tab.path)) continue;
        renderSourceControls(tab);
        if (!tab.path.empty() && tab.dirty) {
            if (primaryButton("Save the shader")) {
                const int was = active_tab_;
                active_tab_ = static_cast<int>(&tab - tabs_.data());
                saveCurrentScript();
                active_tab_ = was;
                compileCurrentScript();
            }
        }
        return;
    }
    const auto& entry = tabs_[static_cast<std::size_t>(entry_tab_)];
    const auto path = entry.path.empty() ? std::filesystem::path(file) : std::filesystem::path(entry.path).parent_path() / file;
    if (ImGui::Button("Open it to change its values")) {
        const int was = active_tab_;
        if (loadFileIntoTab(path.string(), false, false)) { active_tab_ = was; pending_select_tab_ = was; }
        else studio_.complain("Could not open " + file);
    }
}

// ---------------------------------------------------------------- Building a scene

using melovio::state::SceneItem;
using melovio::state::Vec3;

namespace {
const ImVec4& axisColor(int axis) {
    static const ImVec4* const colors[3] = {&melovio::app::palette::kAccentRose, &melovio::app::palette::kAccentEmerald, &melovio::app::palette::kAccentBlue};
    return *colors[axis];
}
float dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
constexpr float kSnapMove = 0.25f, kSnapTurn = 15.0f, kSnapSize = 0.1f;
constexpr int kMostLights = 8;

int countLights(const std::vector<SceneItem>& items) {
    return static_cast<int>(std::count_if(items.begin(), items.end(), [](const SceneItem& i) { return i.kind == "light"; }));
}
} // namespace

melovio::state::SceneClock MaslStudioView::sceneClock() const {
    melovio::state::SceneClock c;
    c.time = cam3d_animate_ ? last_eval_t_ : 0.0f;
    return c;
}

MaslScriptTab* MaslStudioView::shownScene() {
    if (sdf3d_tab_ < 0 || static_cast<std::size_t>(sdf3d_tab_) >= tabs_.size()) return nullptr;
    auto& tab = tabs_[static_cast<std::size_t>(sdf3d_tab_)];
    return tabLanguage(tab) == CodeLanguage::MsScene3D && !tab.too_large ? &tab : nullptr;
}

MaslScriptTab& MaslStudioView::sceneToBuildIn() {
    if (auto* shown = shownScene()) return *shown;
    for (int i = static_cast<int>(tabs_.size()) - 1; i >= 0; --i) {
        if (tabLanguage(tabs_[static_cast<std::size_t>(i)]) != CodeLanguage::MsScene3D || tabs_[static_cast<std::size_t>(i)].too_large) continue;
        sdf3d_selected_tab_ = sdf3d_tab_ = i;
        if (tabLanguage(tabs_[static_cast<std::size_t>(active_tab_)]) == CodeLanguage::MsObj3D) active_tab_ = pending_select_tab_ = i;
        return tabs_[static_cast<std::size_t>(i)];
    }
    newSceneTab();
    return tabs_.back();
}

void MaslStudioView::newSceneTab() {
    MaslScriptTab t;
    t.uid = next_tab_uid_++;
    const std::string name = "scene_" + std::to_string(untitled_counter_++);
    t.text = melovio::state::emptyScene(name);
    t.title = name + ".msscene";
    t.dirty = true;
    tabs_.push_back(std::move(t));
    active_tab_ = pending_select_tab_ = sdf3d_tab_ = sdf3d_selected_tab_ = static_cast<int>(tabs_.size()) - 1;
    selected_block_ = -1;
    node_graph_.setPreviewEnabled(false);
    status_msg_ = "New 3D scene. Add things to it in the 3D view.";
}

void MaslStudioView::selectSceneItem(const MaslScriptTab& tab, int item) {
    selected_block_uid_ = tab.uid;
    selected_block_ = item;
}

int MaslStudioView::selectedSceneItem(const MaslScriptTab& tab, std::size_t count) const {
    return selected_block_uid_ == tab.uid && selected_block_ >= 0 && static_cast<std::size_t>(selected_block_) < count ? selected_block_ : -1;
}

void MaslStudioView::addToScene(const std::function<int(std::string&, const Vec3&)>& add, const Vec3* at) {
    auto& tab = sceneToBuildIn();
    const auto items = melovio::state::readScene(tab.text);
    Vec3 where = at ? *at : Vec3{cam3d_target_[0], 0.0f, cam3d_target_[2]};
    for (Vec3& p = where; !at;) {                   // next to what is there, not inside it
        p = {std::round(p[0] * 4.0f) / 4.0f, 0.0f, std::round(p[2] * 4.0f) / 4.0f};
        bool taken = false;
        for (std::size_t i = 0u; i < items.size(); ++i) {
            if (items[i].kind != "place" || items[i].name.rfind("floor", 0) == 0) continue;
            const Vec3 q = melovio::state::scenePosition(tab.text, items, static_cast<int>(i), sceneClock());
            if (std::hypot(q[0] - p[0], q[2] - p[2]) < 0.9f) taken = true;
        }
        if (!taken) break;
        p[0] += 1.25f;
    }
    const int item = add(tab.text, where);
    if (item < 0) { studio_.complain("There is no scene { } in " + tab.title + " to add it to."); return; }
    selectSceneItem(tab, item);
    sourceChanged(tab);
}

void MaslStudioView::addSceneShape(std::size_t shape, const Vec3* at) {
    const auto& s = melovio::state::sceneShapes()[shape];
    const Vec3 middle{};
    if (!at && std::string_view(s.body).find("plane(") != std::string_view::npos) at = &middle;        // it is everywhere
    addToScene([&](std::string& text, const Vec3& p) { return melovio::state::addSceneShape(text, s, {p[0], p[1] + s.rest, p[2]}); }, at);
}

void MaslStudioView::renderSceneAddMenu() {
    const auto& shapes = melovio::state::sceneShapes();
    for (const char* group : {"Shapes", "Ready-made", "Ground"}) {
        if (!ImGui::BeginMenu(group)) continue;
        for (std::size_t i = 0u; i < shapes.size(); ++i) if (std::string_view(shapes[i].group) == group && ImGui::MenuItem(shapes[i].name)) addSceneShape(i, nullptr);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Light")) {
        auto* tab = shownScene();
        const bool room = !tab || countLights(melovio::state::readScene(tab->text)) < kMostLights;
        if (ImGui::MenuItem("Lamp", "shines from its place", false, room)) addToScene([](std::string& t, const Vec3& p) { return melovio::state::addSceneLight(t, true, {p[0], 2.0f, p[2] + 1.0f}); }, nullptr);
        if (ImGui::MenuItem("Sun", "shines from one side", false, room)) addToScene([](std::string& t, const Vec3& p) { return melovio::state::addSceneLight(t, false, p); }, nullptr);
        if (!room) ImGui::TextDisabled("A scene can have 8 lights.");
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Particles")) {
        for (const auto& e : melovio::state::sceneEmitters()) {
            if (ImGui::MenuItem(e.name)) addToScene([&](std::string& t, const Vec3& p) { return melovio::state::addSceneEmitter(t, e, p); }, nullptr);
            hint(e.about);
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Effects")) {
        struct Effect { const char* name; const char* code; const char* about; };
        static constexpr std::array<Effect, 7> kEffects = {{
            {"Glow", "bloom(threshold: 0.7, intensity: 0.8, radius: 12)", "Bright things glow"},
            {"Depth of field", "dof(focus: 5.0, range: 0.4, blur: 8)", "Sharp at one distance from the camera, soft before and behind it"},
            {"Glow in the distance", "depth_glow(strength: 0.6, near: 4, far: 14)", "Light that gets stronger with the distance, like mist"},
            {"Dark corners", "vignette(strength: 0.5)", "Darker towards the corners"},
            {"Color", "grade(sat: 1.1, hue: 0, contrast: 1.05, lift: 0)", "Strength, tint and contrast of all colors"},
            {"Film grain", "grain(amount: 0.05)", "Fine noise that moves"},
            {"Few colors", "posterize(levels: 6)", "Like a printed poster"}}};
        for (const auto& e : kEffects) {
            if (ImGui::MenuItem(e.name)) addToScene([&](std::string& t, const Vec3&) { return melovio::state::addSceneEffect(t, e.code); }, nullptr);
            hint(e.about);
        }
        ImGui::EndMenu();
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Object from a file (.msobj)...")) {
        studio_.dialogs.open(melovio::app::files::msobj, [this](const std::string& f) {
            std::ifstream in(f, std::ios::binary);
            const std::string text{std::istreambuf_iterator<char>(in), {}};
            const auto items = melovio::state::readScene(text);
            const auto object = std::find_if(items.begin(), items.end(), [](const SceneItem& i) { return i.kind == "object"; });
            if (object == items.end()) { studio_.complain("There is no object { } in " + fileName(f)); return; }
            const auto& scene = sceneToBuildIn();
            const std::string file = scriptReference(f, scene.path), name = object->name;
            const auto good = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
            if (name.empty() || !std::all_of(name.begin(), name.end(), good)) { studio_.complain("Give the object in " + fileName(f) + " a name without spaces first."); return; }
            addToScene([&](std::string& t, const Vec3& p) { return melovio::state::addSceneObject(t, file, name, {p[0], 0.5f, p[2]}); }, nullptr);
        });
    }
    ImGui::Separator();
    if (ImGui::MenuItem("New empty scene")) newSceneTab();
}

std::string MaslStudioView::scriptReference(const std::string& file, const std::string& from) const {
    std::error_code ec;
    const auto target = std::filesystem::absolute(file, ec);
    if (!from.empty()) {
        const auto near = std::filesystem::relative(target, std::filesystem::absolute(from, ec).parent_path(), ec);
        if (!ec && !near.empty()) return near.generic_string();
    }
    return target.generic_string();
}

void MaslStudioView::duplicateSelectedSceneItem(MaslScriptTab& tab) {
    const auto items = melovio::state::readScene(tab.text);
    const int chosen = selectedSceneItem(tab, items.size());
    if (chosen < 0) return;
    if (items[static_cast<std::size_t>(chosen)].kind == "light" && countLights(items) >= kMostLights) { studio_.complain("A scene can have 8 lights."); return; }
    const int copy = melovio::state::duplicateSceneItem(tab.text, chosen, {1.0f, 0.0f, 0.0f});
    if (copy < 0) { studio_.complain("Only objects, lights and particles can be duplicated here."); return; }
    selectSceneItem(tab, copy);
    sourceChanged(tab);
}

void MaslStudioView::removeSelectedSceneItem(MaslScriptTab& tab) {
    const auto items = melovio::state::readScene(tab.text);
    const int chosen = selectedSceneItem(tab, items.size());
    if (chosen < 0) return;
    const std::string& kind = items[static_cast<std::size_t>(chosen)].kind;
    if (kind == "scene" || kind == "object" || kind == "camera3d" || kind == "sky" || kind == "fog" || kind == "material") return;
    if (kind == "physics" && std::any_of(items.begin(), items.end(), [](const SceneItem& i) { return i.field("body") != nullptr; })) { studio_.complain("Objects of this scene still fall. Let them stand still first."); return; }
    if (!melovio::state::removeSceneItem(tab.text, chosen)) return;
    selected_block_ = -1;
    sourceChanged(tab);
}

void MaslStudioView::putSceneOnStage() {
    auto* tab = shownScene();
    if (!tab) return;
    if (tabs_.empty() || tabLanguage(tabs_[static_cast<std::size_t>(entry_tab_)]) != CodeLanguage::Masl) { studio_.complain("There is no .masl script to show it in."); return; }
    auto& entry = tabs_[static_cast<std::size_t>(entry_tab_)];
    const std::string name = tab->path.empty() ? tab->title : scriptReference(tab->path, entry.path);
    if (entry.text.find("\"" + name + "\"") == std::string::npos) {
        insertPresetIntoEntry("scene3d(0, 0, width, height, " + melovio::state::formatMaslStringLiteral(name) + ")");
        studio_.say(tab->title + " is on the stage, in the shot at the playhead");
    } else studio_.say(tab->title + " is on the stage already");
    ImGui::SetWindowFocus("###MASL Live Viewport");
}

void MaslStudioView::lookThroughSceneCamera(const MaslScriptTab& tab) {
    for (const auto& i : melovio::state::readScene(tab.text)) {
        if (i.kind != "camera3d") continue;
        const auto clock = sceneClock();
        const Vec3 pos = melovio::state::sceneVector(tab.text, i, "pos", {0.0f, 1.5f, 4.4f}, clock), to = melovio::state::sceneVector(tab.text, i, "target", {0.0f, 0.35f, 0.0f}, clock);
        const Vec3 d{pos[0] - to[0], pos[1] - to[1], pos[2] - to[2]};
        cam3d_dist_ = std::clamp(std::sqrt(dot(d, d)), 0.3f, 60.0f);
        cam3d_pitch_ = std::clamp(std::asin(std::clamp(d[1] / cam3d_dist_, -1.0f, 1.0f)), -1.45f, 1.45f);
        cam3d_yaw_ = std::atan2(d[0], d[2]);
        for (std::size_t c = 0u; c < 3u; ++c) cam3d_target_[c] = to[c];
        cam3d_fov_ = std::clamp(melovio::state::sceneVector(tab.text, i, "fov", {50.0f, 50.0f, 50.0f}, clock)[0], 15.0f, 120.0f);
        return;
    }
    studio_.complain("This scene has no camera yet. Choose \"Put the scene's camera here\" first.");
}

// ---------------------------------------------------------------- What is in the scene, in the Inspector

bool MaslStudioView::renderSceneControls(MaslScriptTab& tab) {
    const auto items = melovio::state::readScene(tab.text);
    int chosen = selectedSceneItem(tab, items.size());
    if (primaryButton("Add")) ImGui::OpenPopup("##AddToScene");
    if (ImGui::BeginPopup("##AddToScene")) {
        const auto before = tab.uid;
        const std::size_t size = tabs_.size();
        renderSceneAddMenu();
        ImGui::EndPopup();
        if (tabs_.size() != size || tab.uid != before || items.size() != melovio::state::readScene(tab.text).size()) return true;
    }
    const auto listed = [](const SceneItem& i) { return i.kind != "scene" && i.kind != "object" && i.kind != "post"; };
    const auto inside = [&](int i, std::string_view kind) { for (; i >= 0; i = items[static_cast<std::size_t>(i)].parent) if (items[static_cast<std::size_t>(i)].kind == kind) return true; return false; };
    const auto shown = [&](std::size_t i) { return listed(items[i]) && !inside(items[i].parent, "object") && !inside(items[i].parent, "shape"); };
    const auto rows = std::count_if(items.begin(), items.end(), [&](const SceneItem& i) { return shown(static_cast<std::size_t>(&i - items.data())); });
    const float row = ImGui::GetTextLineHeightWithSpacing();
    enum class Ask { Nothing, Copy, Remove } ask = Ask::Nothing;
    ImGui::BeginChild("##SceneList", ImVec2(0.0f, row * std::clamp(static_cast<float>(rows), 3.0f, 10.0f) + ImGui::GetStyle().WindowPadding.y * 2.0f), ImGuiChildFlags_Borders);
    for (std::size_t i = 0u; i < items.size(); ++i) {
        if (!shown(i)) continue;
        const auto& it = items[i];
        int depth = 0;
        for (int p = it.parent; p >= 0; p = items[static_cast<std::size_t>(p)].parent) depth += items[static_cast<std::size_t>(p)].kind == "group";
        ImGui::PushID(static_cast<int>(i));
        if (depth) ImGui::Indent(static_cast<float>(depth) * 12.0f);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const ImVec4 color = it.kind == "light" || it.kind == "emitter" ? melovio::app::palette::kAccentKeyframe : it.kind == "place" ? melovio::app::palette::kAccentPrimary
                           : it.kind == "camera3d" ? melovio::app::palette::kAccentAnimate : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
        const float h = ImGui::GetTextLineHeight();
        const std::string name = it.kind == "place" || it.kind == "light" || (it.kind == "emitter" && !it.name.empty()) ? capital(it.name.empty() ? it.kind : it.name) : blockTitle(it);
        if (ImGui::Selectable(("    " + name + "##row").c_str(), static_cast<int>(i) == chosen)) { chosen = static_cast<int>(i); selectSceneItem(tab, chosen); }
        ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(at.x + h * 0.4f, at.y + h * 0.5f), h * 0.22f, ImGui::ColorConvertFloat4ToU32(color));
        if (ImGui::BeginPopupContextItem("##rowmenu")) {
            selectSceneItem(tab, static_cast<int>(i));
            if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, it.kind == "place" || it.kind == "light" || it.kind == "emitter")) ask = Ask::Copy;
            if (ImGui::MenuItem("Delete", "Del", false, it.kind != "camera3d" && it.kind != "sky" && it.kind != "fog" && it.kind != "material")) ask = Ask::Remove;
            if (ImGui::MenuItem("Show it in the script")) { tab.editor.goToLine(it.line); ImGui::SetWindowFocus("###MASL Script Editor"); }
            ImGui::EndPopup();
        }
        if (depth) ImGui::Unindent(static_cast<float>(depth) * 12.0f);
        ImGui::PopID();
    }
    ImGui::EndChild();
    if (ask == Ask::Copy) { duplicateSelectedSceneItem(tab); return true; }
    if (ask == Ask::Remove) { removeSelectedSceneItem(tab); return true; }

    if (chosen < 0) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped(rows <= 4 ? "Add a cube, a ball or a tree, then drag it to where it should be." : "Click something in the 3D view or in this list to change it.");
        ImGui::PopStyleColor();
        return false;
    }
    const auto& it = items[static_cast<std::size_t>(chosen)];
    ImGui::PushID(chosen);
    ImGui::SeparatorText(blockTitle(it).c_str());
    bool changed = renderSourceFields(tab, it);
    bool added = false;
    const auto adds = [&](const char* field, const char* label, const char* value) {
        if (changed || it.field(field)) return;
        if (ImGui::SmallButton(label)) { melovio::state::setSceneField(tab.text, it, field, value); changed = true; }
        ImGui::SameLine();
        added = true;
    };
    if (it.kind == "place" || it.kind == "group") {
        adds("pos", "+ Position", "(0.0, 0.0, 0.0)");
        adds("rot", "+ Turn", "(0.0, 0.0, 0.0)");
        adds("scale", "+ Size", "(1.0, 1.0, 1.0)");
        if (it.kind == "place" && melovio::state::sceneObjectOf(items, chosen) < 0) { adds("color", "+ Color", "#38D9C8"); hint("One color for all of it, in place of its own."); }
        if (added) ImGui::NewLine();
        const bool body = it.field("body") != nullptr;
        if (it.kind == "place" && !inside(it.parent, "group")) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("Physics");
            bool next = !body;      // three buttons go below the word
            const auto does = [&](const char* label, const char* about, const std::function<bool()>& what) {
                if (next) ImGui::SameLine();
                next = true;
                if (ImGui::SmallButton(label) && !changed && what()) changed = true;
                hint(about);
            };
            if (!body) does("Falls", "Falls, bounces and pushes other things that fall. Where it stands now is where it starts.", [&] {
                if (melovio::state::makeSceneBody(tab.text, chosen, {}, sceneClock())) {
                    // The scene may have got gravity and a ground above it.
                    const auto now = melovio::state::readScene(tab.text).size();
                    selectSceneItem(tab, chosen + static_cast<int>(now) - static_cast<int>(items.size()));
                    return true;
                }
                studio_.complain("This can't fall: it is a floor without an end, or its place is computed.");
                return false;
            });
            else {
                does("Stands still", "No physics for this one any more", [&] { melovio::state::freeSceneBody(tab.text, chosen); return true; });
                does("On a spring", "Hangs from a point above it", [&] { const int made = melovio::state::addSceneSpring(tab.text, chosen); if (made >= 0) selectSceneItem(tab, made); return made >= 0; });
                does("Jumps", "Gets a push up with every bar", [&] { const int made = melovio::state::addSceneKick(tab.text, chosen); if (made >= 0) selectSceneItem(tab, made); return made >= 0; });
                ImGui::TextDisabled("Its place is where it starts.");
            }
        }
        if (!body) {
        using melovio::state::SceneMotion;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Movement");
        const auto moves = [&](const char* label, SceneMotion m, const char* about) {
            ImGui::SameLine();
            if (ImGui::SmallButton(label) && !changed) { melovio::state::setSceneMotion(tab.text, chosen, m, sceneClock()); changed = true; }
            hint(about);
        };
        moves("Spin", SceneMotion::Spin, "Turns around all the time");
        moves("Float", SceneMotion::Bob, "Goes up and down");
        moves("Bass", SceneMotion::Pulse, "Grows with the bass of the music");
        moves("Stop", SceneMotion::Still, "Stays the way it is at this moment");
        }
    }
    if (it.kind == "place" && !changed) {
        const int object = melovio::state::sceneObjectOf(items, chosen);
        const auto users = std::count_if(items.begin(), items.end(), [&](const SceneItem& i) { return i.kind == "place" && i.name == it.name; });
        if (object < 0) {
            if (ImGui::SmallButton("Open its file")) wanted_definition_ = it.name;
            hint("Its shape and colors are in a .msobj file.");
        } else {
            if (users > 1) ImGui::TextDisabled("Used %d times: this changes all of them", static_cast<int>(users));
            for (std::size_t i = static_cast<std::size_t>(object) + 1u; i < items.size() && !changed; ++i) {
                if (!inside(items[i].parent, "object") || items[i].begin >= items[static_cast<std::size_t>(object)].end) break;
                if (items[i].fields.empty()) continue;
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::CollapsingHeader((blockTitle(items[i]) + "###part").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) changed = renderSourceFields(tab, items[i]);
                ImGui::PopID();
            }
        }
    }
    ImGui::PopID();
    if (changed) sourceChanged(tab);
    return changed;
}

// ---------------------------------------------------------------- Clicking and dragging in the 3D view

int MaslStudioView::pickScenePlace(float u, float v, float eval_t) {
    // The view is drawn once more with numbers in place of colors. They say which object a pixel belongs to.
    if (!sdf3d_preview_engine_ || !sdf3d_gl_ || sdf3d_gl_w_ == 0u || sdf3d_gl_h_ == 0u) return -1;
    masl_set_sdf3d_preview_selection(sdf3d_preview_engine_, -1, nullptr);
    masl_set_sdf3d_preview_camera(sdf3d_preview_engine_, nullptr, nullptr, cam3d_fov_, false, 3);
    int found = -1;
    if (const void* pkt = masl_eval_frame(sdf3d_preview_engine_, eval_t)) {
        masl_gl_render(sdf3d_gl_, pkt);
        glBindTexture(GL_TEXTURE_2D, masl_gl_get_output_texture(sdf3d_gl_));
        std::vector<unsigned char> pixels(static_cast<std::size_t>(sdf3d_gl_w_) * sdf3d_gl_h_ * 4u);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        const int w = static_cast<int>(sdf3d_gl_w_), h = static_cast<int>(sdf3d_gl_h_);
        const int px = static_cast<int>(u * static_cast<float>(w)), py = static_cast<int>((1.0f - v) * static_cast<float>(h));
        // Thin things are easier to hit when the pixels next to the mouse count too.
        for (int r = 0; r <= 4 && found < 0; ++r)
            for (int y = py - r; y <= py + r && found < 0; ++y)
                for (int x = px - r; x <= px + r && found < 0; ++x) {
                    if (x < 0 || y < 0 || x >= w || y >= h || std::max(std::abs(x - px), std::abs(y - py)) != r) continue;
                    const unsigned char* p = &pixels[(static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4u];
                    found = (p[0] >> 4) * 256 + (p[1] >> 4) * 16 + (p[2] >> 4) - 1;
                }
        restoreGlStateAfterMasl();
    }
    masl_set_sdf3d_preview_camera(sdf3d_preview_engine_, nullptr, nullptr, cam3d_fov_, cam3d_show_grid_, cam3d_shading_);
    if (const void* pkt = masl_eval_frame(sdf3d_preview_engine_, eval_t)) {        // and back to the picture, which is shown this frame
        masl_gl_render(sdf3d_gl_, pkt);
        restoreGlStateAfterMasl();
    }
    return found;
}

bool MaslStudioView::renderSceneHandles(const SceneCamera& cam, ImVec2 image_min, ImVec2 image_max, float eval_t) {
    const bool hovered = ImGui::IsItemHovered();
    const ImGuiIO& io = ImGui::GetIO();
    const bool clicked = hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyShift;
    const float half_h = (image_max.y - image_min.y) * 0.5f;
    const ImVec2 mid((image_min.x + image_max.x) * 0.5f, image_min.y + half_h);
    const float focal = 1.0f / std::tan(cam.fov * 0.5f * 3.14159265f / 180.0f);
    const auto project = [&](const Vec3& p, ImVec2& out) {
        const Vec3 d{p[0] - cam.pos[0], p[1] - cam.pos[1], p[2] - cam.pos[2]};
        const float z = dot(d, cam.forward);
        if (z < 0.05f) return false;
        out = ImVec2(mid.x + dot(d, cam.right) * focal / z * half_h, mid.y - dot(d, cam.up) * focal / z * half_h);
        return true;
    };
    /// Where the line of sight through the mouse meets a plane.
    const auto meet = [&](const Vec3& on, const Vec3& normal, Vec3& out) {
        const float x = (io.MousePos.x - mid.x) / half_h, y = (mid.y - io.MousePos.y) / half_h;
        Vec3 ray;
        for (std::size_t c = 0u; c < 3u; ++c) ray[c] = cam.forward[c] * focal + cam.right[c] * x + cam.up[c] * y;
        const float along = dot(ray, normal);
        const Vec3 to{on[0] - cam.pos[0], on[1] - cam.pos[1], on[2] - cam.pos[2]};
        const float t = std::fabs(along) > 1e-5f ? dot(to, normal) / along : -1.0f;
        if (t <= 0.0f || t * focal > 200.0f) return false;
        for (std::size_t c = 0u; c < 3u; ++c) out[c] = cam.pos[c] + ray[c] * t;
        return true;
    };
    const auto distance = [&](ImVec2 p) { return std::hypot(io.MousePos.x - p.x, io.MousePos.y - p.y); };

    auto* tab = shownScene();
    // Building blocks from the list land where they are let go, on the ground.
    if (ImGui::BeginDragDropTarget()) {
        if (const auto* pl = ImGui::AcceptDragDropPayload("MSSCENE_SHAPE"); pl && pl->DataSize == sizeof(int)) {
            const int shape = *static_cast<const int*>(pl->Data);
            Vec3 at{cam3d_target_[0], 0.0f, cam3d_target_[2]};
            (void)meet({0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, at);
            at[1] = 0.0f;
            if (shape >= 0 && static_cast<std::size_t>(shape) < melovio::state::sceneShapes().size()) addSceneShape(static_cast<std::size_t>(shape), &at);
            ImGui::EndDragDropTarget();
            return true;
        }
        ImGui::EndDragDropTarget();
    }
    if (!tab) {
        scene_drag_.what = SceneDrag::None;
        if (clicked && sdf3d_tab_ < 0 && !node_graph_.previewEnabled()) status_msg_ = "This is an example. Press Add to build a scene of your own.";
        return false;
    }
    auto items = melovio::state::readScene(tab->text);
    int chosen = selectedSceneItem(*tab, items.size());
    const auto clock = sceneClock();
    auto& drag = scene_drag_;
    const bool snap = scene_snap_ != io.KeyCtrl;

    // ---- A drag that goes on
    if (drag.what != SceneDrag::None) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || drag.uid != tab->uid) {
            drag.what = SceneDrag::None;
            sdf3d_last_sig_.clear();                // the last position, which may have been left out while dragging
        } else {
            const ImVec2 by(io.MousePos.x - drag.mouse.x, io.MousePos.y - drag.mouse.y);
            if (drag.moved || std::hypot(by.x, by.y) > 3.0f) {
                drag.moved = true;
                std::string text = drag.text;
                const auto old = melovio::state::readScene(text);
                const auto& it = old[static_cast<std::size_t>(drag.item)];
                const auto axis = static_cast<std::size_t>(drag.axis);
                const float length2 = std::max(16.0f, drag.along.x * drag.along.x + drag.along.y * drag.along.y);
                const float along = (by.x * drag.along.x + by.y * drag.along.y) / length2;       // 1 = as long as the handle
                const auto grid = [&](float from, float move) { return snap ? std::round((from + move) / kSnapMove) * kSnapMove - from : move; };
                if (drag.what == SceneDrag::Plane || drag.what == SceneDrag::Axis) {
                    Vec3 move{};
                    bool good = true;
                    if (drag.what == SceneDrag::Axis) move[axis] = along * drag.reach;
                    else {
                        Vec3 now;
                        good = meet(drag.from, drag.normal, now);
                        if (good) for (std::size_t c = 0u; c < 3u; ++c) move[c] = now[c] - drag.hit[c];
                    }
                    if (good) {
                        for (std::size_t c = 0u; c < 3u; ++c) if (std::fabs(move[c]) > 1e-4f) move[c] = grid(drag.from[c], move[c]);
                        melovio::state::shiftSceneVector(text, it, "pos", melovio::state::sceneDirectionInside(text, old, drag.item, move, clock));
                        tab->text = std::move(text);
                    }
                } else if (drag.what == SceneDrag::Turn) {
                    const float angle = std::atan2(io.MousePos.y - drag.center.y, io.MousePos.x - drag.center.x) - std::atan2(drag.mouse.y - drag.center.y, drag.mouse.x - drag.center.x);
                    float degrees = std::remainder(angle, 6.2831853f) * 57.29578f * drag.sign;
                    if (snap) degrees = std::round(degrees / kSnapTurn) * kSnapTurn;
                    Vec3 turn{};
                    turn[axis] = degrees;
                    melovio::state::shiftSceneVector(text, it, "rot", turn);
                    tab->text = std::move(text);
                } else {
                    float grow = drag.axis < 0 ? std::exp((by.x - by.y) * 0.008f) : 1.0f + along;
                    if (snap) grow = std::round(grow / kSnapSize) * kSnapSize;
                    grow = std::clamp(grow, 0.05f, 50.0f);
                    Vec3 size{1.0f, 1.0f, 1.0f};
                    if (drag.axis < 0) size = {grow, grow, grow};
                    else size[axis] = grow;
                    melovio::state::growSceneItem(text, it, size);
                    tab->text = std::move(text);
                }
                sourceChanged(*tab);
                items = melovio::state::readScene(tab->text);
            }
        }
    }

    // ---- What can be seen and clicked
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(image_min, image_max, true);
    bool on_handle = false;
    const auto start = [&](SceneDrag::What what, int axis) {
        drag.what = what;
        drag.axis = axis;
        drag.uid = tab->uid;
        drag.item = chosen;
        drag.mouse = io.MousePos;
        drag.text = tab->text;
        drag.moved = false;
    };
    int lamp_hit = -1;
    float least = 14.0f;
    for (std::size_t i = 0u; i < items.size(); ++i) {
        if ((items[i].kind != "light" && items[i].kind != "emitter") || !items[i].field("pos")) continue;
        ImVec2 c;
        if (!project(melovio::state::scenePosition(tab->text, items, static_cast<int>(i), clock), c)) continue;
        const ImU32 gold = ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentKeyframe);
        dl->AddCircleFilled(c, 4.0f, gold);
        for (int r = 0; r < 8; ++r) {
            const float a = static_cast<float>(r) * 0.7853982f;
            dl->AddLine(ImVec2(c.x + std::cos(a) * 7.0f, c.y + std::sin(a) * 7.0f), ImVec2(c.x + std::cos(a) * 10.0f, c.y + std::sin(a) * 10.0f), gold, 1.5f);
        }
        if (distance(c) < least) { least = distance(c); lamp_hit = static_cast<int>(i); }
    }

    const bool movable = chosen >= 0 && (items[static_cast<std::size_t>(chosen)].kind == "place" || items[static_cast<std::size_t>(chosen)].kind == "group" ||
                                         ((items[static_cast<std::size_t>(chosen)].kind == "light" || items[static_cast<std::size_t>(chosen)].kind == "emitter") && items[static_cast<std::size_t>(chosen)].field("pos")));
    ImVec2 c;
    if (movable) {
        const auto& it = items[static_cast<std::size_t>(chosen)];
        const Vec3 at = melovio::state::scenePosition(tab->text, items, chosen, clock);
        const Vec3 to{at[0] - cam.pos[0], at[1] - cam.pos[1], at[2] - cam.pos[2]};
        const float reach = std::max(0.1f, dot(to, cam.forward)) * 0.2f;       // the same size on the screen from everywhere
        const int tool = it.kind == "light" || it.kind == "emitter" ? 0 : scene_tool_;
        if (project(at, c)) {
            const auto active = [&](SceneDrag::What what, int axis) { return drag.what == what && drag.axis == axis; };
            if (tool == 1) {
                const Vec3 rot = melovio::state::sceneVector(tab->text, it, "rot", {}, clock);
                for (int axis = 0; axis < 3; ++axis) {
                    // Each ring lies the way its turn works: around y first, then x, then z.
                    const Vec3 around = axis == 1 ? Vec3{} : axis == 0 ? Vec3{0.0f, rot[1], 0.0f} : Vec3{rot[0], rot[1], 0.0f};
                    const auto point = [&](float a, ImVec2& out) {
                        Vec3 p{};
                        p[static_cast<std::size_t>((axis + 1) % 3)] = std::cos(a) * reach;
                        p[static_cast<std::size_t>((axis + 2) % 3)] = std::sin(a) * reach;
                        p = melovio::state::sceneTurned(p, around);
                        return project({at[0] + p[0], at[1] + p[1], at[2] + p[2]}, out);
                    };
                    std::array<ImVec2, 49> ring;
                    bool all = true;
                    float near = 1e9f;
                    for (std::size_t k = 0u; k < ring.size(); ++k) {
                        all = point(static_cast<float>(k) * 6.2831853f / 48.0f, ring[k]) && all;
                        if (all) near = std::min(near, distance(ring[k]));
                    }
                    if (!all) continue;
                    const bool over = hovered && near < 7.0f && !on_handle;
                    on_handle = on_handle || over;
                    dl->AddPolyline(ring.data(), static_cast<int>(ring.size()), ImGui::ColorConvertFloat4ToU32(axisColor(axis)), 0, over || active(SceneDrag::Turn, axis) ? 4.0f : 2.0f);
                    if (!over || !clicked) continue;
                    start(SceneDrag::Turn, axis);
                    drag.center = c;
                    // Which way round on the screen makes the angle grow?
                    Vec3 a{}, b{};
                    a[static_cast<std::size_t>((axis + 1) % 3)] = b[static_cast<std::size_t>((axis + 1) % 3)] = reach;
                    Vec3 later = around;
                    later[static_cast<std::size_t>(axis)] += 5.0f;
                    a = melovio::state::sceneTurned(a, around);
                    b = melovio::state::sceneTurned(b, later);
                    ImVec2 pa, pb;
                    drag.sign = 1.0f;
                    if (project({at[0] + a[0], at[1] + a[1], at[2] + a[2]}, pa) && project({at[0] + b[0], at[1] + b[1], at[2] + b[2]}, pb))
                        drag.sign = (pa.x - c.x) * (pb.y - c.y) - (pa.y - c.y) * (pb.x - c.x) >= 0.0f ? 1.0f : -1.0f;
                }
            } else {
                const Vec3 rot = tool == 2 ? melovio::state::sceneVector(tab->text, it, "rot", {}, clock) : Vec3{};
                const auto what = tool == 2 ? SceneDrag::Size : SceneDrag::Axis;
                for (int axis = 0; axis < 3; ++axis) {
                    Vec3 tip{};
                    tip[static_cast<std::size_t>(axis)] = reach;
                    tip = melovio::state::sceneTurned(tip, rot);        // an object grows along its own sides
                    ImVec2 t;
                    if (!project({at[0] + tip[0], at[1] + tip[1], at[2] + tip[2]}, t)) continue;
                    const bool over = hovered && !on_handle && distance(t) < 11.0f;
                    on_handle = on_handle || over;
                    const ImU32 col = ImGui::ColorConvertFloat4ToU32(axisColor(axis));
                    const bool big = over || active(what, axis);
                    dl->AddLine(c, t, col, big ? 4.0f : 2.5f);
                    const float r = big ? 7.5f : 6.0f;
                    if (tool == 2) dl->AddRectFilled(ImVec2(t.x - r, t.y - r), ImVec2(t.x + r, t.y + r), col, 1.5f);
                    else dl->AddCircleFilled(t, r, col);
                    if (!over || !clicked) continue;
                    start(what, axis);
                    drag.along = ImVec2(t.x - c.x, t.y - c.y);
                    drag.reach = reach;
                    drag.from = at;
                }
                if (tool == 2) {
                    const bool over = hovered && !on_handle && distance(c) < 11.0f;
                    on_handle = on_handle || over;
                    dl->AddRectFilled(ImVec2(c.x - 6.0f, c.y - 6.0f), ImVec2(c.x + 6.0f, c.y + 6.0f), skin32(255, 255, 255, over ? 255 : 210), 1.5f);
                    if (over && clicked) start(SceneDrag::Size, -1);
                }
            }
            if (tool != 2) dl->AddCircleFilled(c, 4.0f, skin32(255, 255, 255, 230));
        }
    }
    dl->PopClipRect();

    // ---- A click on a thing chooses it, and holding it moves it over the ground
    if (clicked && !on_handle && drag.what == SceneDrag::None) {
        const float u = (io.MousePos.x - image_min.x) / std::max(1.0f, image_max.x - image_min.x), v = (io.MousePos.y - image_min.y) / std::max(1.0f, image_max.y - image_min.y);
        int hit = lamp_hit;
        if (hit < 0) {
            hit = melovio::state::scenePlaceAt(items, pickScenePlace(u, v, eval_t));
            // The floor is large. To look around, one can drag it like the empty space, unless it was chosen before.
            if (hit >= 0 && hit != chosen && items[static_cast<std::size_t>(hit)].name.rfind("floor", 0) == 0) { scene_floor_ = hit; hit = -1; }
            else scene_floor_ = -1;
        }
        if (hit >= 0) {
            chosen = hit;
            selectSceneItem(*tab, hit);
            const Vec3 at = melovio::state::scenePosition(tab->text, items, hit, clock);
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                for (std::size_t k = 0u; k < 3u; ++k) cam3d_target_[k] = at[k];
            } else {
                start(SceneDrag::Plane, 0);
                // Over the ground; seen from the side, or with Alt, up and down.
                Vec3 front{cam.forward[0], 0.0f, cam.forward[2]};
                const float flat = std::sqrt(dot(front, front));
                if (flat > 1e-4f) for (float& f : front) f /= flat;
                drag.normal = (std::fabs(cam.forward[1]) < 0.2f || io.KeyAlt) && flat > 0.1f ? front : Vec3{0.0f, 1.0f, 0.0f};
                drag.from = at;
                if (!meet(at, drag.normal, drag.hit)) drag.what = SceneDrag::None;
            }
            on_handle = true;
        } else scene_pressed_empty_ = true;
    }
    if (scene_pressed_empty_ && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const ImVec2 d = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, 0.0f);
        if (std::hypot(d.x, d.y) < 4.0f && io.MouseDragMaxDistanceSqr[0] < 16.0f) selectSceneItem(*tab, scene_floor_);
        scene_pressed_empty_ = false;
        scene_floor_ = -1;
    }

    if (hovered && !io.WantTextInput && drag.what == SceneDrag::None) {
        const auto key = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, false); };
        if (io.KeyCtrl) { if (key(ImGuiKey_D)) duplicateSelectedSceneItem(*tab); }
        else if (key(ImGuiKey_Delete) || key(ImGuiKey_Backspace)) removeSelectedSceneItem(*tab);
        else if (key(ImGuiKey_Escape)) selected_block_ = -1;
        else if (key(ImGuiKey_G)) scene_tool_ = 0;
        else if (key(ImGuiKey_R)) scene_tool_ = 1;
        else if (key(ImGuiKey_S)) scene_tool_ = 2;
        else if (key(ImGuiKey_F) && movable) {
            const Vec3 at = melovio::state::scenePosition(tab->text, items, chosen, clock);
            for (std::size_t k = 0u; k < 3u; ++k) cam3d_target_[k] = at[k];
        }
    }
    return on_handle || drag.what != SceneDrag::None;
}

} // namespace melovio::ui

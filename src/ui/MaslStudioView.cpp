#include "MaslStudioView.hpp"
#include "../app/Skin.hpp"

#include "../app/Theme.hpp"
#include "../state/MaslSourcePatcher.hpp"
#include "../state/MaslTimelineModel.hpp"
#include "DslDocs.hpp"
#include "MaslGlState.hpp"
#include "SliderWidgets.hpp"
#include "Widgets.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace melovio::ui {

namespace {
constexpr std::size_t kMaxScriptBytes = 2u * 1024u * 1024u; // 2 MB safety guard

std::string normalizePath(const std::string& p) {
    if (p.empty()) return {};
    std::error_code ec;
    auto abs = std::filesystem::weakly_canonical(p, ec);
    if (ec) return std::filesystem::path(p).lexically_normal().string();
    return abs.string();
}

constexpr const char* kStarterMaslTemplate = R"MASL(// Melovio Studio, MASL v1.0.0 animation script
canvas 1280x720 @ 60fps

palette {
  bg:     #0B0C0F
  slate:  #1A1C22
  cyan:   #38D9C8
  violet: #9678FF
  ink:    #ECEFF5
}

shot "01_intro" (4.0s) {
  let U = height / 720.0

  layer backdrop(cache: true) {
    gradient_rect(0, 0, width, height,
                  stops: (bg @ 0.0, slate @ 1.0),
                  angle: 135)
  }

  layer motion {
    let pop = spring(time - 0.15, 2.2, 0.48)
    let sweep = ease(clamp(time / 1.2, 0.0, 1.0), quint_out)

    circle(width * 0.5, height * 0.46, r: 150 * U * pop,
           fill: with_alpha(violet, 0.22),
           stroke: cyan, stroke_width: 3.0 * U)

    line(width * 0.22, height * 0.66, width * 0.78, height * 0.66,
         width: 3.0 * U, color: cyan, trim: (0.0, sweep))

    text("MELOVIO STUDIO", width * 0.5, height * 0.42,
         size: 72 * U, align: center, valign: middle, color: ink)
    text("Audio + MASL Motion Sync", width * 0.5, height * 0.71,
         size: 26 * U, align: center, color: with_alpha(ink, 0.78))
  }
}
)MASL";

constexpr const char* kStarterModuleTemplate = R"MASL(// Reusable MASL module — import it from your entry script:
//   import "this_file.masl"

fn pulse_ease(t, period) {
  return ease(clamp(fract(t / period), 0.0, 1.0), quint_out)
}

rig corner_badge(label, x, y, col) {
  rounded_rect(x, y, 180, 40, r: 8, fill: with_alpha(col, 0.2), stroke: col, stroke_width: 2)
  text(label, x + 90, y + 20, size: 18, align: center, valign: middle, color: col)
}
)MASL";

constexpr const char* kStarterMsslTemplate = R"MSSL(// MSSL (.mssl) — MASL-style shader language (transpiles to GLSL 330)
shader "neon_waves" (draw) {
  param speed: 1.8
  param density: 12.0
  color glow: #38D9C8
  color deep: #131418

  pixel {
    let wave = sin(uv.x * density + time * speed) * 0.5 + 0.5
    out mix(deep, glow, wave)
  }
}
)MSSL";

constexpr const char* kStarterMsObjTemplate = R"MSOBJ(// Procedural 3D SDF Object (.msobj) — MASL-style syntax
object "crystal_totem" {
  material accent { color: #9678FF, style: toon, glow: 0.45 }

  smooth_union(k: 0.18) {
    box(size: (0.8, 1.2, 0.8), round: 0.12)
    translate(0.0, 0.85, 0.0) {
      sphere(r: 0.45)
    }
  }
}
)MSOBJ";

constexpr const char* kStarterMsSceneTemplate = R"MSSCENE(// Procedural 3D SDF Scene (.msscene), MASL-style syntax
// Objects can also be in files of their own: import "totem.msobj"
object "crystal_totem" {
  material accent { color: #9678FF, style: toon, glow: 0.45 }

  smooth_union(k: 0.18) {
    box(size: (0.8, 1.2, 0.8), round: 0.12)
    translate(0.0, 0.85, 0.0) {
      sphere(r: 0.45)
    }
  }
}

scene "stage_01" {
  sky { top: #0B0C0F, bottom: #1A1C22 }
  fog { color: #131418, density: 0.06 }

  camera3d main { pos: (0, 1.6, 4.5), target: (0, 0.4, 0), fov: 50 }
  light key { kind: directional, dir: (-0.5, 0.8, 0.4), color: #ECEFF5 }
  light rim { kind: point, pos: (2.2, 1.4, -1.8), color: #38D9C8 }

  place crystal_totem {
    pos: (0, sin(time * 2.0) * 0.15, 0)
    rot: (0, time * 30, 0)
  }
}
)MSSCENE";

constexpr const char* kStarterPackTemplate = R"MSPRT(// A particle pack (.msprt): emitters that any script can use.
//   import "this_file.msprt"
//   emitter(width / 2, height / 2, like: embers)
// Pictures that it uses are put into the file when it is saved, so it can be shared as it is.

palette { warm: #FFB347, hot: #FF4D2E, star: #FFF1B8 }

emitter embers(rate: 40, life: (0.8, 1.6), speed: (60, 160), spread: 25, gravity: -40,
               size: (3, 8), size_end: 0, sway: 18, shape: glow, color: warm, color_end: hot)

emitter pop(burst: 60, every: 1 beat, life: (0.4, 0.9), speed: (200, 480), spread: 180, drag: 3,
            gravity: 260, size: (4, 10), size_end: 0, shape: circle, color: star, color_end: warm)
)MSPRT";

/// Particle packs are written in MASL, and know of themselves that they are packs by their ending.
bool isPack(const MaslScriptTab& tab) {
    const std::string& name = tab.path.empty() ? tab.title : tab.path;
    std::string end = std::filesystem::path(name).extension().string();
    std::transform(end.begin(), end.end(), end.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return end == ".msprt";
}

const char* languageEnding(CodeLanguage lang) noexcept {
    switch (lang) {
        case CodeLanguage::Mssl:      return ".mssl";
        case CodeLanguage::MsObj3D:   return ".msobj";
        case CodeLanguage::MsScene3D: return ".msscene";
        default:                      return ".masl";
    }
}

const char* languageBadge(CodeLanguage lang) noexcept {
    switch (lang) {
        case CodeLanguage::Mssl:      return ".mssl Shader";
        case CodeLanguage::MsObj3D:   return ".msobj 3D SDF";
        case CodeLanguage::MsScene3D: return ".msscene 3D Scene";
        case CodeLanguage::WauvioScore: return ".wscore";
        case CodeLanguage::Masl:
        default:                      return ".masl Script";
    }
}

} // namespace

MaslStudioView::MaslStudioView(melovio::app::Studio& studio)
    : studio_(studio)
    , project_(studio.project)
    , engine_(studio.engine)
    , export_(studio) {
    loadStarterTemplate();
}

MaslStudioView::~MaslStudioView() {
    shutdownGl();
    if (sdf3d_preview_engine_) {
        masl_destroy(sdf3d_preview_engine_);
        sdf3d_preview_engine_ = nullptr;
    }
    if (mssl_preview_engine_) {
        masl_destroy(mssl_preview_engine_);
        mssl_preview_engine_ = nullptr;
    }
    if (masl_engine_) {
        masl_destroy(masl_engine_);
        masl_engine_ = nullptr;
    }
}

void MaslStudioView::shutdownGl() {
    export_.shutdownGl();
    if (sdf3d_gl_) {
        masl_gl_destroy(sdf3d_gl_);
        sdf3d_gl_ = nullptr;
        sdf3d_gl_w_ = 0u;
        sdf3d_gl_h_ = 0u;
    }
    if (masl_gl_) {
        masl_gl_destroy(masl_gl_);
        masl_gl_ = nullptr;
        gl_w_ = 0u;
        gl_h_ = 0u;
    }
}

void MaslStudioView::ensureEngineReady() {
    if (!masl_engine_) {
        masl_engine_ = masl_create(8u * 1024u * 1024u);
        // Objects of a 3D scene are moved by hand here. Videos are made without this.
        masl_set_live_values(masl_engine_, true);
    }
    if (!mssl_preview_engine_) {
        mssl_preview_engine_ = masl_create(2u * 1024u * 1024u);
    }
    if (!sdf3d_preview_engine_) {
        sdf3d_preview_engine_ = masl_create(2u * 1024u * 1024u);
    }
    if (!masl_gl_) {
        const std::uint32_t w = static_cast<std::uint32_t>(std::clamp(project_.masl.preview_width, 320, 3840));
        const std::uint32_t h = static_cast<std::uint32_t>(std::clamp(project_.masl.preview_height, 180, 2160));
        masl_gl_ = masl_gl_create(w, h);
        gl_w_ = w;
        gl_h_ = h;
    }
    if (!sdf3d_gl_) {
        sdf3d_gl_ = masl_gl_create(960u, 540u);
        sdf3d_gl_w_ = 960u;
        sdf3d_gl_h_ = 540u;
    }
}

bool MaslStudioView::hasUnsavedWork() const noexcept {
    if (node_graph_.isDirty()) return true;
    for (const auto& t : tabs_) {
        if (t.dirty) return true;
    }
    return false;
}

melovio::app::Recovery::Work MaslStudioView::unsavedWithoutFile() const {
    melovio::app::Recovery::Work w;
    for (std::size_t i = 0u; i < tabs_.size(); ++i)
        if (const auto& t = tabs_[i]; t.dirty && t.path.empty()) w.scripts.push_back({t.title, t.text, static_cast<int>(i) == entry_tab_});
    if (node_graph_.isDirty() && node_graph_.filePath().empty()) w.graph = node_graph_.snapshot();
    return w;
}

void MaslStudioView::restore(const melovio::app::Recovery::Work& w) {
    for (const auto& s : w.scripts) {
        MaslScriptTab t;
        t.uid = next_tab_uid_++;
        t.title = s.title;
        t.text = s.text;
        t.dirty = true;
        if (s.entry && tabs_.size() == 1u && tabs_[0].path.empty() && !tabs_[0].dirty) { tabs_[0] = std::move(t); entry_tab_ = 0; }
        else { tabs_.push_back(std::move(t)); if (s.entry) entry_tab_ = static_cast<int>(tabs_.size()) - 1; }
    }
    if (!w.graph.empty()) { node_graph_.restore(w.graph); graph_preview_dirty_ = true; }
    compile_error_.clear();
    if (masl_engine_ && !tabs_.empty()) compileCurrentScript();
}

void MaslStudioView::updateTabTitle(MaslScriptTab& tab, int index) {
    if (!tab.path.empty()) {
        tab.title = std::filesystem::path(tab.path).filename().string();
    } else if (tab.title.empty()) {
        tab.title = "untitled_" + std::to_string(index + 1) + ".masl";
    }
}

void MaslStudioView::syncProjectPaths() {
    if (tabs_.empty()) {
        project_.masl.script_path.clear();
        project_.masl.open_scripts.clear();
        return;
    }
    entry_tab_ = std::clamp(entry_tab_, 0, static_cast<int>(tabs_.size()) - 1);
    active_tab_ = std::clamp(active_tab_, 0, static_cast<int>(tabs_.size()) - 1);
    project_.masl.script_path = tabs_[static_cast<std::size_t>(entry_tab_)].path;
    project_.masl.open_scripts.clear();
    for (const auto& t : tabs_) {
        if (!t.path.empty()) project_.masl.open_scripts.push_back(t.path);
    }
    loaded_entry_path_ = project_.masl.script_path;
}

void MaslStudioView::loadStarterTemplate() {
    tabs_.clear();
    MaslScriptTab t;
    t.uid = next_tab_uid_++;
    t.text = kStarterMaslTemplate;
    t.text.reserve(8192u);
    t.title = "main.masl";
    t.dirty = false;
    tabs_.push_back(std::move(t));
    active_tab_ = 0;
    entry_tab_ = 0;
    pending_select_tab_ = 0;
    compile_error_.clear();
    error_line_ = 0;
    error_file_.clear();
    imported_paths_.clear();
    loaded_entry_path_.clear();
    initial_compile_attempted_ = false;
    status_msg_ = "Loaded starter MASL template";
    syncProjectPaths();
    if (masl_engine_) compileCurrentScript();
}

void MaslStudioView::newStarterTab() {
    MaslScriptTab t;
    t.uid = next_tab_uid_++;
    t.text = kStarterMaslTemplate;
    t.title = "main_" + std::to_string(untitled_counter_++) + ".masl";
    t.dirty = true;
    tabs_.push_back(std::move(t));
    entry_tab_ = active_tab_ = pending_select_tab_ = static_cast<int>(tabs_.size()) - 1;
    syncProjectPaths();
    project_.markDirty();
    compileCurrentScript();
}

void MaslStudioView::newModuleTab() {
    MaslScriptTab t;
    t.uid = next_tab_uid_++;
    t.text = kStarterModuleTemplate;
    t.text.reserve(4096u);
    t.title = "module_" + std::to_string(untitled_counter_++) + ".masl";
    t.dirty = true;
    tabs_.push_back(std::move(t));
    active_tab_ = static_cast<int>(tabs_.size()) - 1;
    pending_select_tab_ = active_tab_;
    status_msg_ = "Created new module tab (save and import \"...\" from the main script)";
}

void MaslStudioView::newTemplateTab(CodeLanguage lang) {
    MaslScriptTab t;
    t.uid = next_tab_uid_++;
    switch (lang) {
        case CodeLanguage::Mssl:
            t.text = kStarterMsslTemplate;
            t.title = "shader_" + std::to_string(untitled_counter_++) + ".mssl";
            docs_lang_ = DslDocLang::Mssl;
            status_msg_ = "Created new MSSL shader tab (MASL-style GLSL wrapper)";
            break;
        case CodeLanguage::MsObj3D:
            t.text = kStarterMsObjTemplate;
            t.title = "object_" + std::to_string(untitled_counter_++) + ".msobj";
            docs_lang_ = DslDocLang::MsObj3D;
            status_msg_ = "Created new procedural 3D SDF object tab (.msobj)";
            break;
        case CodeLanguage::MsScene3D:
            t.text = kStarterMsSceneTemplate;
            t.title = "scene_" + std::to_string(untitled_counter_++) + ".msscene";
            docs_lang_ = DslDocLang::MsScene3D;
            status_msg_ = "Created new procedural 3D SDF scene tab (.msscene)";
            break;
        default:
            newModuleTab();
            return;
    }
    t.text.reserve(4096u);
    t.dirty = true;
    tabs_.push_back(std::move(t));
    active_tab_ = static_cast<int>(tabs_.size()) - 1;
    pending_select_tab_ = active_tab_;
}

CodeLanguage MaslStudioView::tabLanguage(const MaslScriptTab& tab) const {
    return detectCodeLanguageFromPath(!tab.path.empty() ? tab.path : tab.title);
}

void MaslStudioView::newPackTab() {
    MaslScriptTab t;
    t.uid = next_tab_uid_++;
    t.text = kStarterPackTemplate;
    t.title = "particles_" + std::to_string(untitled_counter_++) + ".msprt";
    t.dirty = true;
    tabs_.push_back(std::move(t));
    active_tab_ = pending_select_tab_ = static_cast<int>(tabs_.size()) - 1;
    status_msg_ = "Created a new particle pack (.msprt)";
}

bool MaslStudioView::packText(const MaslScriptTab& tab, std::string& out) {
    ensureEngineReady();
    const char* text = masl_make_pack(mssl_preview_engine_, tab.text.data(), tab.text.size(), tab.path.empty() ? nullptr : tab.path.c_str());
    if (!text) {
        const char* why = masl_get_error(mssl_preview_engine_);
        studio_.complain(std::string("This can't be a particle pack yet: ") + (why ? why : "unknown mistake"));
        return false;
    }
    out = text;
    return true;
}

void MaslStudioView::savePackOf(std::uint64_t uid) {
    studio_.dialogs.save(melovio::app::files::msprt, [this, uid](const std::string& chosen) {
        const auto tab = std::find_if(tabs_.begin(), tabs_.end(), [&](const MaslScriptTab& t) { return t.uid == uid; });
        std::string text;
        if (tab == tabs_.end() || !packText(*tab, text)) return;
        std::string path = chosen;
        if (std::filesystem::path(path).extension() != ".msprt") path += ".msprt";
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.close();
        if (!out) { studio_.complain("Could not write " + path); return; }
        studio_.say("Saved the particle pack " + std::filesystem::path(path).filename().string() + ". Scripts use it with import.");
    });
}

void MaslStudioView::compileActiveMssl(const MaslScriptTab& tab) {
    ensureEngineReady();
    if (!mssl_preview_engine_) {
        mssl_ok_ = false;
        mssl_error_ = "MSSL preview engine unavailable.";
        return;
    }
    mssl_last_uid_ = tab.uid;
    mssl_last_src_ = tab.text;
    const bool pack = isPack(tab);
    synced_engine_ = nullptr;
    const bool ok = pack ? masl_compile_with_path(mssl_preview_engine_, tab.text.data(), tab.text.size(), (tab.path.empty() ? tab.title : tab.path).c_str())
                         : masl_compile_mssl_preview(mssl_preview_engine_, tab.text.data(), tab.text.size());
    mssl_ok_ = ok;
    if (ok) {
        mssl_error_.clear();
        const char* g = pack ? nullptr : masl_get_transpiled_glsl(mssl_preview_engine_);
        mssl_glsl_ = g ? g : "";
        status_msg_ = pack ? "The particle pack is seen on the stage" : "The shader works and is seen on the stage";
    } else {
        const char* err = masl_get_error(mssl_preview_engine_);
        mssl_error_ = err ? err : "Unknown MSSL compilation error";
        mssl_glsl_.clear();
        status_msg_ = pack ? "The particle pack has a mistake" : "MSSL compile failed";
    }
}

void MaslStudioView::compileGraphMsslPreview() {
    ensureEngineReady();
    graph_preview_dirty_ = false;
    if (!mssl_preview_engine_) {
        graph_mssl_ok_ = false;
        graph_mssl_error_ = "Preview engine unavailable";
        return;
    }
    const std::string& src = node_graph_.compiledMssl();
    const bool ok = !src.empty() && masl_compile_mssl_preview(mssl_preview_engine_, src.data(), src.size());
    graph_mssl_ok_ = ok;
    if (ok) {
        graph_mssl_error_.clear();
    } else {
        const char* err = masl_get_error(mssl_preview_engine_);
        graph_mssl_error_ = err ? err : "Graph .mssl preview failed";
    }
}

bool MaslStudioView::openVisualGraphFromFile(const std::string& path) {
    const bool ok = node_graph_.openFromFile(path);
    if (ok) {
        graph_preview_dirty_ = true;
        status_msg_ = "Opened visual graph: " + std::filesystem::path(path).filename().string();
    } else {
        status_msg_ = "Failed to open visual graph: " + node_graph_.lastError();
    }
    return ok;
}

bool MaslStudioView::saveVisualGraphToFile(const std::string& path) {
    const bool ok = node_graph_.saveToFile(path);
    if (ok) {
        status_msg_ = "Saved the nodes: " + std::filesystem::path(path).filename().string();
    } else {
        status_msg_ = "Failed to save visual graph: " + node_graph_.lastError();
    }
    return ok;
}

void MaslStudioView::ejectMsslToTab(const std::string& name, const std::string& mssl_src) {
    MaslScriptTab t;
    t.uid = next_tab_uid_++;
    t.text = mssl_src;
    t.text.reserve(std::max<std::size_t>(4096u, mssl_src.size() + 1024u));
    t.title = (name.empty() ? "visual_shader" : name) + (node_graph_.is3D() ? ".msobj" : ".mssl");
    t.dirty = true;
    tabs_.push_back(std::move(t));
    active_tab_ = static_cast<int>(tabs_.size()) - 1;
    pending_select_tab_ = active_tab_;
    if (!node_graph_.is3D()) docs_lang_ = DslDocLang::Mssl;
    mssl_last_uid_ = 0u; // force fresh preview compile
    status_msg_ = "Made " + tabs_.back().title + " from the graph";
}

void MaslStudioView::parseErrorLine() {
    const auto at = melovio::state::parseMaslErrorPlace(compile_error_);
    error_line_ = at.line;
    error_file_ = at.file;
}

int MaslStudioView::errorLineFor(const MaslScriptTab& tab, bool is_entry) const {
    if (compile_error_.empty()) return 0;
    if (error_file_.empty()) return is_entry ? error_line_ : 0;
    const auto name = [](const std::string& p) { return std::filesystem::path(p).filename().string(); };
    return name(error_file_) == name(tab.path.empty() ? tab.title : tab.path) ? error_line_ : 0;
}

std::vector<std::string> MaslStudioView::collectOtherTabSymbols(int exclude_tab) const {
    std::vector<std::string> syms;
    std::unordered_set<std::string> seen;
    for (int i = 0; i < static_cast<int>(tabs_.size()); ++i) {
        if (i == exclude_tab) continue;
        const auto& t = tabs_[static_cast<std::size_t>(i)];
        for (auto& s : extractDeclaredSymbols(tabLanguage(t), t.text)) {
            if (seen.insert(s).second) syms.push_back(std::move(s));
        }
    }
    return syms;
}

void MaslStudioView::goToDefinition(const std::string& what) {
    if (what.size() > 2u && what.front() == '"') {
        const std::string file = what.substr(1u, what.size() - 2u);
        const auto lang = std::filesystem::path(file).extension();
        if (lang != ".masl" && lang != ".mssl" && lang != ".msobj" && lang != ".msscene" && lang != ".msprt") return;
        const auto wanted = std::filesystem::path(file).filename();
        for (int i = 0; i < static_cast<int>(tabs_.size()); ++i) {
            const auto& t = tabs_[static_cast<std::size_t>(i)];
            if (std::filesystem::path(t.path.empty() ? t.title : t.path).filename() == wanted) { active_tab_ = pending_select_tab_ = i; return; }
        }
        const auto& from = tabs_[static_cast<std::size_t>(active_tab_)];
        const auto path = from.path.empty() ? std::filesystem::path(file) : std::filesystem::path(from.path).parent_path() / file;
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec) || !loadFileIntoTab(path.string(), false, false)) status_msg_ = "There is no file " + file;
        return;
    }
    // This tab first, then the others.
    for (int i = -1; i < static_cast<int>(tabs_.size()); ++i) {
        const int at = i < 0 ? active_tab_ : i;
        auto& t = tabs_[static_cast<std::size_t>(at)];
        const int line = findDeclarationLine(tabLanguage(t), t.text, what);
        if (line == 0) continue;
        if (at != active_tab_) active_tab_ = pending_select_tab_ = at;
        t.editor.goToLine(line);
        status_msg_ = what + " is declared in line " + std::to_string(line) + " of " + t.title;
        return;
    }
    status_msg_ = what + " is built in, or declared in a file that is not open";
}

void MaslStudioView::stageError(const char* title, const std::string& error, const std::function<void()>& go) {
    const ImVec2 room = ImGui::GetContentRegionAvail();
    const float width = std::min(ImGui::GetFontSize() * 34.0f, room.x);
    const float left = ImGui::GetCursorPosX() + (room.x - width) * 0.5f;
    ImGui::SetCursorPos(ImVec2(left, ImGui::GetCursorPosY() + room.y * 0.36f));
    ImGui::BeginGroup();
    ImGui::TextColored(kBad, "%s", title);
    ImGui::PushTextWrapPos(left + width);
    ImGui::TextUnformatted(error.c_str());
    ImGui::PopTextWrapPos();
    if (go && ImGui::Button("Show it in the script")) go();
    ImGui::EndGroup();
}

void MaslStudioView::goToError() {
    const auto sameName = [this](const MaslScriptTab& t) { return std::filesystem::path(t.path.empty() ? t.title : t.path).filename() == std::filesystem::path(error_file_).filename(); };
    if (const auto open = std::find_if(tabs_.begin(), tabs_.end(), sameName); !error_file_.empty() && open != tabs_.end()) {
        active_tab_ = pending_select_tab_ = static_cast<int>(open - tabs_.begin());
    } else if (!error_file_.empty()) {
        std::string path = error_file_;
        for (const auto& p : imported_paths_)
            if (std::filesystem::path(p).filename() == std::filesystem::path(path).filename()) path = p;
        std::error_code ec;
        const auto& entry = tabs_[static_cast<std::size_t>(entry_tab_)];
        if (!std::filesystem::exists(path, ec) && !entry.path.empty())
            path = (std::filesystem::path(entry.path).parent_path() / path).string();
        if (std::filesystem::exists(path, ec)) loadFileIntoTab(path, false, false);
    } else {
        active_tab_ = pending_select_tab_ = entry_tab_;
    }
    tabs_[static_cast<std::size_t>(active_tab_)].editor.goToLine(error_line_);
}

void MaslStudioView::rebuildFramePickItems() {
    frame_pick_items_.clear();
    if (!masl_engine_ || !compiled_ok_ || tabs_.empty()) return;
    const int et = std::clamp(entry_tab_, 0, static_cast<int>(tabs_.size()) - 1);
    const std::string& entry_src = tabs_[static_cast<std::size_t>(et)].text;

    auto& index = index_.of(entry_src);
    const std::uint32_t count = masl_get_draw_cmd_count(masl_engine_);
    std::unordered_map<int, std::size_t> glyph_line_to_idx;

    auto primLabel = [](std::uint32_t pt) -> const char* {
        switch (pt) {
            case 1u:  return "rect";
            case 2u:  return "rounded_rect";
            case 3u:  return "circle";
            case 4u:  return "line";
            case 5u:  return "text";
            case 6u:  return "image";
            case 7u:  return "path";
            case 8u:  return "noise";
            case 12u: return "pattern";
            case 13u: return "shader_rect";
            default:  return "element";
        }
    };

    for (std::uint32_t i = 0u; i < count; ++i) {
        float bbox[4]{};
        std::uint32_t sline = 0u;
        std::uint32_t ptype = 0u;
        if (!masl_get_draw_cmd_bounds(masl_engine_, i, bbox, &sline, &ptype)) continue;
        if (sline == 0u || ptype == 9u || ptype == 10u || ptype == 11u) continue; // skip clip ops

        const int line = static_cast<int>(sline);
        const auto& parsed = index.call(line);
        // Letters of a text, and particles, belong together.
        if (ptype == 5u || (parsed.valid && (parsed.fn_name == "emitter" || parsed.fn_name == "particles"))) {
            auto it = glyph_line_to_idx.find(line);
            if (it != glyph_line_to_idx.end()) {
                auto& item = frame_pick_items_[it->second];
                item.bbox[0] = std::min(item.bbox[0], bbox[0]);
                item.bbox[1] = std::min(item.bbox[1], bbox[1]);
                item.bbox[2] = std::max(item.bbox[2], bbox[2]);
                item.bbox[3] = std::max(item.bbox[3], bbox[3]);
                continue;
            }
            glyph_line_to_idx[line] = frame_pick_items_.size();
        }

        ViewportPickItem item{};
        item.source_line = line;
        item.prim_type = ptype;
        item.bbox[0] = bbox[0];
        item.bbox[1] = bbox[1];
        item.bbox[2] = bbox[2];
        item.bbox[3] = bbox[3];
        (void)masl_get_draw_cmd_transform(masl_engine_, i, item.xform);
        (void)masl_get_draw_cmd_page(masl_engine_, i, item.page);
        item.label = parsed.valid ? melovio::state::elementName(parsed.fn_name) : primLabel(ptype);
        frame_pick_items_.push_back(std::move(item));
    }
}

std::string MaslStudioView::activeShotNameAt(float eval_t) const {
    if (!masl_engine_ || !compiled_ok_) return {};
    const std::uint32_t nshots = masl_get_shot_count(masl_engine_);
    for (std::uint32_t i = 0u; i < nshots; ++i) {
        const float st = masl_get_shot_start_sec(masl_engine_, i);
        const float du = masl_get_shot_duration_sec(masl_engine_, i);
        if (eval_t >= st && eval_t < st + du) {
            const char* nm = masl_get_shot_name(masl_engine_, i);
            return nm ? std::string(nm) : std::string{};
        }
    }
    return {};
}

void MaslStudioView::insertPresetIntoEntry(const std::string& statement) {
    if (tabs_.empty() || statement.empty()) return;
    entry_tab_ = std::clamp(entry_tab_, 0, static_cast<int>(tabs_.size()) - 1);
    auto& entry = tabs_[static_cast<std::size_t>(entry_tab_)];
    if (tabLanguage(entry) != CodeLanguage::Masl) { studio_.complain("Open a .masl script first. Things on the stage are written there."); return; }
    const auto res = melovio::state::insertMaslStatementInShot(
        entry.text, statement, activeShotNameAt(last_eval_t_));
    if (!res.inserted) { studio_.complain("There is no shot { } in " + entry.title + " to put it in."); return; }
    entry.dirty = true;
    entry.editor.reload();
    inside_group_ = 0;
    pickUnits({res.inserted_line});
    node_graph_.setPreviewEnabled(false);
    active_tab_ = entry_tab_;
    pending_select_tab_ = entry_tab_;
    compileCurrentScript();
    status_msg_ = "Inserted preset on line " + std::to_string(res.inserted_line);
}

std::string MaslStudioView::presetCode(std::size_t preset, float x, float y, float cw, float ch) {
    std::string code = melovio::state::formatMaslPreset(preset, x, y, cw, ch);
    // A shader or a 3D scene needs a file. One that is open is taken, and else there is a new one.
    for (const auto& [ending, lang] : {std::pair{".mssl\"", CodeLanguage::Mssl}, std::pair{".msscene\"", CodeLanguage::MsScene3D}}) {
        const auto end = code.find(ending);
        const auto begin = end == std::string::npos ? end : code.rfind('"', end);
        if (begin == std::string::npos) continue;
        int found = -1;
        for (int i = 0; i < static_cast<int>(tabs_.size()); ++i) if (tabLanguage(tabs_[static_cast<std::size_t>(i)]) == lang && (found < 0 || i == active_tab_)) found = i;
        if (found < 0) { newTemplateTab(lang); found = static_cast<int>(tabs_.size()) - 1; }
        const auto& tab = tabs_[static_cast<std::size_t>(found)];
        const std::string name = tab.path.empty() ? tab.title : scriptReference(tab.path, entryTab().path);
        code.replace(begin, end + std::strlen(ending) - begin, melovio::state::formatMaslStringLiteral(name));
    }
    return code;
}

std::string MaslStudioView::stageFiles(std::vector<std::pair<std::string, std::string>>* out) const {
    std::string sign;
    const std::string& script = tabs_[static_cast<std::size_t>(std::clamp(entry_tab_, 0, static_cast<int>(tabs_.size()) - 1))].text;
    const bool scenes = script.find(".msscene") != std::string::npos;
    for (const auto& t : tabs_) {
        const auto lang = tabLanguage(t);
        if (t.too_large || (lang != CodeLanguage::Mssl && lang != CodeLanguage::MsObj3D && lang != CodeLanguage::MsScene3D && !isPack(t))) continue;
        if (out) out->emplace_back(t.path.empty() ? t.title : t.path, t.text);
        // Only what the stage shows is worth another compilation.
        const std::string name = std::filesystem::path(t.path.empty() ? t.title : t.path).filename().string();
        if (lang == CodeLanguage::MsObj3D ? scenes : script.find(name) != std::string::npos) sign += name + ":" + std::to_string(std::hash<std::string>{}(t.text)) + ";";
    }
    return sign;
}

void MaslStudioView::applyGizmoDrag(ImVec2 cur_canvas, float canvas_w, float canvas_h, bool snap) {
    if (selected_source_line_ <= 0 || tabs_.empty() || gizmo_start_source_.empty()) return;
    entry_tab_ = std::clamp(entry_tab_, 0, static_cast<int>(tabs_.size()) - 1);
    auto& entry = tabs_[static_cast<std::size_t>(entry_tab_)];

    std::string patched = gizmo_start_source_;
    const auto call = melovio::state::parseMaslCallAtLine(patched, selected_source_line_);
    if (!call.valid) return;

    auto snapVal = [snap](float v) -> float {
        return snap ? std::round(v / 10.0f) * 10.0f : std::round(v);
    };

    // The numbers in the script count inside of the groups around it.
    const float* m = gizmo_xform_;
    const float det = m[0] * m[3] - m[1] * m[2];
    const auto inside = [&](ImVec2 p) {
        if (std::fabs(det) < 1e-6f) return p;
        const float x = p.x - m[4], y = p.y - m[5];
        return ImVec2((m[3] * x - m[2] * y) / det, (m[0] * y - m[1] * x) / det);
    };
    cur_canvas = inside(cur_canvas);
    const ImVec2 from = inside(gizmo_drag_start_canvas_);
    const float dx = cur_canvas.x - from.x;
    const float dy = cur_canvas.y - from.y;

    auto evalCoord = [&](const melovio::state::MaslParsedArg* arg, float axis_dim, float fallback) -> float {
        if (!arg) return fallback;
        if (arg->is_numeric) return arg->numeric_val;
        if (arg->is_dim_ratio) return arg->dim_ratio * axis_dim;
        if (const auto track = melovio::state::keyframesOf(gizmo_start_source_, *arg)) return melovio::state::evalMaslKeyframeTrack(*track, shot_time_);
        return fallback;
    };

    // What is animated gets a keyframe at this moment, and a formula goes on computing.
    std::vector<melovio::state::MaslArgPatch> patches;
    auto pushCoordPatch = [&](const melovio::state::MaslParsedArg* arg, float new_px, float old_px) {
        if (arg && new_px != old_px) patches.push_back(melovio::state::movedBy(gizmo_start_source_, *arg, old_px, new_px - old_px, shot_time_, canvas_w, canvas_h));
    };

    if (active_gizmo_ == GizmoHandle::CircleRadius && call.fn_name == "circle") {
        const auto* ar = call.namedOrPositional("r", 2);
        const ImVec2 c = inside(ImVec2((gizmo_start_bbox_[0] + gizmo_start_bbox_[2]) * 0.5f, (gizmo_start_bbox_[1] + gizmo_start_bbox_[3]) * 0.5f));
        const float new_r = std::max(4.0f, snapVal(std::hypot(cur_canvas.x - c.x, cur_canvas.y - c.y)));
        const float bigger = std::sqrt(std::max(1e-6f, std::fabs(det)));
        pushCoordPatch(ar, new_r, evalCoord(ar, canvas_h, (gizmo_start_bbox_[2] - gizmo_start_bbox_[0]) * 0.5f / bigger));
    } else if (active_gizmo_ == GizmoHandle::LineP0 && call.fn_name == "line") {
        pushCoordPatch(call.positional(0), snapVal(cur_canvas.x), evalCoord(call.positional(0), canvas_w, from.x));
        pushCoordPatch(call.positional(1), snapVal(cur_canvas.y), evalCoord(call.positional(1), canvas_h, from.y));
    } else if (active_gizmo_ == GizmoHandle::LineP1 && call.fn_name == "line") {
        pushCoordPatch(call.positional(2), snapVal(cur_canvas.x), evalCoord(call.positional(2), canvas_w, from.x));
        pushCoordPatch(call.positional(3), snapVal(cur_canvas.y), evalCoord(call.positional(3), canvas_h, from.y));
    } else if (call.fn_name == "text" && active_gizmo_ == GizmoHandle::ResizeSE) {
        if (const auto* as = call.named("size")) {
            const float old = evalCoord(as, canvas_h, 48.0f);
            pushCoordPatch(as, std::max(8.0f, snapVal(old + dy * 0.8f)), old);
        }
    } else if (active_gizmo_ == GizmoHandle::ResizeNW || active_gizmo_ == GizmoHandle::ResizeNE ||
               active_gizmo_ == GizmoHandle::ResizeSW || active_gizmo_ == GizmoHandle::ResizeSE) {
        const auto at = static_cast<std::size_t>(std::max(0, call.positionIndex()));
        const auto* ax = call.positional(at);
        const auto* ay = call.positional(at + 1u);
        const auto* aw = call.positional(at + 2u);
        const auto* ah = call.positional(at + 3u);
        float x0 = evalCoord(ax, canvas_w, gizmo_start_bbox_[0]);
        float y0 = evalCoord(ay, canvas_h, gizmo_start_bbox_[1]);
        float w = evalCoord(aw, canvas_w, gizmo_start_bbox_[2] - gizmo_start_bbox_[0]);
        float h = evalCoord(ah, canvas_h, gizmo_start_bbox_[3] - gizmo_start_bbox_[1]);
        float x1 = x0 + w;
        float y1 = y0 + h;
        const float old[4] = {x0, y0, w, h};
        if (active_gizmo_ == GizmoHandle::ResizeNW || active_gizmo_ == GizmoHandle::ResizeSW) {
            x0 = std::min(x1 - 12.0f, snapVal(x0 + dx));
        } else {
            x1 = std::max(x0 + 12.0f, snapVal(x1 + dx));
        }
        if (active_gizmo_ == GizmoHandle::ResizeNW || active_gizmo_ == GizmoHandle::ResizeNE) {
            y0 = std::min(y1 - 12.0f, snapVal(y0 + dy));
        } else {
            y1 = std::max(y0 + 12.0f, snapVal(y1 + dy));
        }
        // A turned element turns around its middle, which moves now. The corner across from the mouse is to stay.
        const float* g = gizmo_page_;
        if (const float d = g[0] * g[3] - g[1] * g[2]; std::fabs(d) > 1e-6f) {
            const float mx = (x0 + x1) * 0.5f - (old[0] + old[2] * 0.5f), my = (y0 + y1) * 0.5f - (old[1] + old[3] * 0.5f);
            const float wx = m[0] * mx + m[2] * my, wy = m[1] * mx + m[3] * my;
            const float by_x = (g[3] * wx - g[2] * wy) / d - mx, by_y = (g[0] * wy - g[1] * wx) / d - my;
            x0 += by_x; x1 += by_x;
            y0 += by_y; y1 += by_y;
        }
        pushCoordPatch(ax, x0, old[0]);
        pushCoordPatch(ay, y0, old[1]);
        pushCoordPatch(aw, x1 - x0, old[2]);
        pushCoordPatch(ah, y1 - y0, old[3]);
    }

    if (!patches.empty() && melovio::state::applyMaslPatches(patched, std::move(patches)) && patched != entry.text) {
        entry.text = std::move(patched);
        entry.dirty = true;
        entry.editor.reload();
        compileCurrentScript();
    }
}

void MaslStudioView::renderSelectedElementInspector(float canvas_w, float canvas_h) {
    if (!tabs_.empty() && selected_source_line_ <= 0 && !picked_.empty()) { renderPickedInspector(canvas_w, canvas_h); return; }
    if (selected_source_line_ <= 0 || tabs_.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("Click something on the stage to change it here. Shift-click, or drag around several things, to change them together.");
        ImGui::PopStyleColor();
        return;
    }
    entry_tab_ = std::clamp(entry_tab_, 0, static_cast<int>(tabs_.size()) - 1);
    auto& entry = tabs_[static_cast<std::size_t>(entry_tab_)];
    const auto call = melovio::state::parseMaslCallAtLine(entry.text, selected_source_line_);
    if (!call.valid) {
        ImGui::TextDisabled("Line %d is not a patchable draw call.", selected_source_line_);
        if (ImGui::SmallButton("Clear Selection")) selected_source_line_ = 0;
        return;
    }

    const ViewportPickItem* sel_item = nullptr;
    for (const auto& it : frame_pick_items_) {
        if (it.source_line == selected_source_line_) {
            sel_item = &it;
            break;
        }
    }

    ImGui::TextColored(melovio::app::palette::kAccentPrimary, "%s", melovio::state::elementName(call.fn_name).c_str());
    ImGui::SameLine(0.0f, 6.0f);
    ImGui::TextDisabled("Line %d", selected_source_line_);
    ImGui::SameLine(0.0f, 8.0f);
    if (ImGui::SmallButton("Clear")) {
        selected_source_line_ = 0;
        return;
    }
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::PushStyleColor(ImGuiCol_Button, skin4(0.45f, 0.14f, 0.20f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, skin4(0.62f, 0.18f, 0.26f, 1.0f));
    if (ImGui::SmallButton("Delete")) {
        deletePicked();
        ImGui::PopStyleColor(2);
        return;
    }
    ImGui::PopStyleColor(2);
    ImGui::Separator();

    bool changed = false;
    auto applySingle = [&](std::size_t s, std::size_t e, const std::string& rep) {
        if (melovio::state::applyMaslPatches(entry.text, {{s, e, rep}})) {
            entry.dirty = true;
            entry.editor.reload();
            compileCurrentScript();
            changed = true;
        }
    };
    auto applyUpsert = [&](const std::string& key, const std::string& val_expr) {
        if (melovio::state::upsertMaslNamedArg(entry.text, call, key, val_expr)) {
            entry.dirty = true;
            entry.editor.reload();
            compileCurrentScript();
            changed = true;
        }
    };

    if (const auto* txt_arg = call.fn_name == "text" ? call.positional(0) : nullptr; txt_arg && txt_arg->is_string) {
        char buf[512]{};
        std::snprintf(buf, sizeof(buf), "%s", txt_arg->string_val.c_str());
        if (ImGui::InputText("Text", buf, sizeof(buf), ImGuiInputTextFlags_EnterReturnsTrue) || ImGui::IsItemDeactivatedAfterEdit()) {
            if (txt_arg->string_val != buf) applySingle(txt_arg->value_start, txt_arg->value_end, melovio::state::formatMaslStringLiteral(buf));
        }
        if (changed) return;
    }
    if (renderElementValues(call, sel_item, canvas_w, canvas_h)) return;
    if (call.positionIndex() < 0) {
        ImGui::TextWrapped("This is drawn from a list of points. In a group it can be moved, too.");
        if (ImGui::Button("Put it in a group")) { groupPicked(); return; }
    }

    ImGui::Spacing();
    if (call.named("fill") || call.named("stroke") || call.named("color") || call.fn_name == "rect" || call.fn_name == "rounded_rect" || call.fn_name == "circle") ImGui::TextDisabled("Looks");

    auto editColorArg = [&](const char* key, const char* label, const char* default_hex) {
        if (changed) return;
        const auto* arg = call.named(key);
        if (!arg) return;
        ImGui::PushID(key);
        if (float rgba[4]; melovio::state::maslColorOf(entry.text, *arg, rgba)) {
            if (ImGui::ColorEdit4(label, rgba,
                                  ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf)) {
                const bool prefer_wa = arg->color_uses_with_alpha || rgba[3] < 0.995f;
                applySingle(arg->value_start, arg->value_end, melovio::state::formatMaslColor(rgba, prefer_wa));
            }
        } else {
            ImGui::Text("%s: %s", key, arg->raw_value.c_str());
            ImGui::SameLine(0.0f, 6.0f);
            if (ImGui::SmallButton("Choose a color")) {
                applySingle(arg->value_start, arg->value_end, default_hex);
            }
        }
        ImGui::PopID();
    };

    editColorArg("fill", "Fill", "#38D9C8");
    editColorArg("stroke", "Stroke", "#9678FF");
    editColorArg("color", "Color", "#ECEFF5");
    editColorArg("color_end", "Color at the end", "#FF6B9D");

    if (!changed && (call.fn_name == "rect" || call.fn_name == "rounded_rect" || call.fn_name == "circle")) {
        bool need_nl = false;
        if (!call.named("fill")) {
            if (ImGui::SmallButton("+ Fill")) applyUpsert("fill", "#38D9C8");
            need_nl = true;
        }
        if (!changed && !call.named("stroke")) {
            if (need_nl) ImGui::SameLine(0.0f, 4.0f);
            if (ImGui::SmallButton("+ Stroke")) applyUpsert("stroke", "#9678FF");
        }
    }

    if (changed) return;
    const auto more = [&](const char* label, const char* key, const ValueRange& range) { return call.named(key) && valueField(call, {label, key, 0u, 0.0f}, range); };
    if (more("Soft edge", "feather", {canvas_h, 0.1f, 0.0f, 64.0f, 1.0f})) return;
    if (call.fn_name == "gradient_rect" && more("Angle", "angle", {360.0f, 0.5f, -360.0f, 360.0f, 135.0f})) return;
    if (call.fn_name == "emitter") {
        const auto number = [&](const char* label, const char* key, const ValueRange& range) { const auto* a = call.named(key); return a && a->is_numeric && valueField(call, {label, key, 0u, 0.0f}, range); };
        if (number("Per second", "rate", {1.0f, 0.5f, 0.0f, 2000.0f}) || number("At once", "burst", {1.0f, 0.5f, 0.0f, 2000.0f}) || number("Direction", "angle", {1.0f, 0.5f, -360.0f, 360.0f}) ||
            number("Spread", "spread", {1.0f, 0.5f, 0.0f, 180.0f}) || number("Speed", "speed", {1.0f, 2.0f, 0.0f, 4000.0f}) || number("Gravity", "gravity", {1.0f, 4.0f, -4000.0f, 4000.0f}) ||
            number("Dot size", "size", {1.0f, 0.2f, 0.0f, 500.0f}) || number("Size at the end", "size_end", {1.0f, 0.2f, 0.0f, 500.0f}) || number("Sway", "sway", {1.0f, 0.5f, 0.0f, 500.0f}) || number("Air", "drag", {1.0f, 0.02f, 0.0f, 20.0f})) return;
        ImGui::TextDisabled("Pairs such as (1, 2) are changed in the script.");
    }
    if (call.fn_name == "shader_rect") for (const char* name : {"p0", "p1", "p2", "p3"}) if (more(name, name, {1.0f, 0.05f, -1000.0f, 1000.0f})) return;
}

void MaslStudioView::openVideoExport() {
    if (!masl_engine_ || !compiled_ok_ || tabs_.empty()) {
        studio_.complain("The main script has a mistake. Fix it before making a video.");
        return;
    }
    const auto& entry = tabs_[static_cast<std::size_t>(std::clamp(entry_tab_, 0, static_cast<int>(tabs_.size()) - 1))];
    VideoExportPanel::Script script;
    script.text = entry.text;
    script.path = entry.path;
    (void)stageFiles(&script.files);
    for (std::uint32_t i = 0u; i < masl_get_shot_count(masl_engine_); ++i) {
        const char* name = masl_get_shot_name(masl_engine_, i);
        script.shots.push_back({name ? name : "shot", masl_get_shot_start_sec(masl_engine_, i), masl_get_shot_duration_sec(masl_engine_, i)});
    }
    export_.open(std::move(script));
}

void MaslStudioView::compileSdf3DPreview() {
    ensureEngineReady();
    if (!sdf3d_preview_engine_) return;

    // Pick active tab if it's .msobj/.msscene, otherwise fall back to last 3D tab or starter scene
    int src_tab = -1;
    if (!tabs_.empty()) {
        const int act = std::clamp(active_tab_, 0, static_cast<int>(tabs_.size()) - 1);
        const auto al = tabLanguage(tabs_[static_cast<std::size_t>(act)]);
        if (al == CodeLanguage::MsObj3D || al == CodeLanguage::MsScene3D) {
            src_tab = act;
            sdf3d_selected_tab_ = act;
        } else if (sdf3d_selected_tab_ >= 0 && static_cast<std::size_t>(sdf3d_selected_tab_) < tabs_.size()) {
            const auto sl = tabLanguage(tabs_[static_cast<std::size_t>(sdf3d_selected_tab_)]);
            if (sl == CodeLanguage::MsObj3D || sl == CodeLanguage::MsScene3D) src_tab = sdf3d_selected_tab_;
        }
        if (src_tab < 0) {
            for (int i = 0; i < static_cast<int>(tabs_.size()); ++i) {
                const auto tl = tabLanguage(tabs_[static_cast<std::size_t>(i)]);
                if (tl == CodeLanguage::MsScene3D || tl == CodeLanguage::MsObj3D) {
                    src_tab = i;
                    break;
                }
            }
        }
    }

    // Build signature covering selected 3D source + all open .msobj tabs for instant hot-reload
    std::string sig;
    std::vector<const char*> mem_names;
    std::vector<const char*> mem_sources;
    std::vector<std::string> mem_name_store;
    for (const auto& t : tabs_) {
        const auto tl = tabLanguage(t);
        if (tl == CodeLanguage::MsObj3D) {
            const std::string nm = t.path.empty() ? t.title : t.path;
            mem_name_store.push_back(nm);
            mem_sources.push_back(t.text.c_str());
            sig += "|OBJ:" + nm + ":" + std::to_string(t.text.size()) + ":" + t.text;
        }
    }
    mem_names.reserve(mem_name_store.size());
    for (const auto& s : mem_name_store) mem_names.push_back(s.c_str());

    const char* src_ptr = kStarterMsObjTemplate;
    std::size_t src_len = std::strlen(kStarterMsObjTemplate);
    bool is_scene = false;
    std::string base_dir;
    if (node_graph_.previewEnabled() && node_graph_.is3D()) {
        src_tab = -1;
        src_ptr = node_graph_.compiledMssl().data();
        src_len = node_graph_.compiledMssl().size();
        sig = "GRAPH:" + node_graph_.compiledMssl();
    } else if (src_tab >= 0) {
        const auto& t = tabs_[static_cast<std::size_t>(src_tab)];
        src_ptr = t.text.data();
        src_len = t.text.size();
        is_scene = (tabLanguage(t) == CodeLanguage::MsScene3D);
        if (!t.path.empty()) base_dir = std::filesystem::path(t.path).parent_path().string();
        sig = "TAB:" + std::to_string(t.uid) + ":" + (is_scene ? "S" : "O") + ":" + t.text + sig;
    } else {
        sig = "STARTER" + sig;
    }
    // The text that one copies has the numbers in it. While it is not shown they stay out, so that changing one needs no new shader.
    const bool live = !show_sdf3d_glsl_;
    sig += live ? "|L" : "|G";

    sdf3d_tab_ = src_tab;
    if (sig == sdf3d_last_sig_) return;
    // A new shader takes a while. If dragging something needs one each time, a few pictures a second have to be enough.
    if (sdf3d_new_shader_ && ImGui::IsMouseDown(ImGuiMouseButton_Left) && ImGui::GetTime() - sdf3d_compiled_at_ < 0.12) return;
    sdf3d_compiled_at_ = ImGui::GetTime();
    sdf3d_last_sig_ = std::move(sig);

    masl_set_live_values(sdf3d_preview_engine_, live);
    sdf3d_ok_ = masl_compile_sdf3d_preview(
        sdf3d_preview_engine_, src_ptr, src_len, is_scene,
        base_dir.empty() ? nullptr : base_dir.c_str(),
        mem_names.empty() ? nullptr : mem_names.data(),
        mem_sources.empty() ? nullptr : mem_sources.data(),
        static_cast<std::uint32_t>(mem_names.size()));
    if (sdf3d_ok_) {
        sdf3d_error_.clear();
        const char* g = masl_get_transpiled_glsl(sdf3d_preview_engine_);
        sdf3d_new_shader_ = sdf3d_glsl_ != (g ? g : "");
        sdf3d_glsl_ = g ? g : "";
    } else {
        const char* e = masl_get_error(sdf3d_preview_engine_);
        sdf3d_error_ = e ? e : "Unknown 3D SDF compilation error";
    }
}

void MaslStudioView::render3DViewport(float eval_t) {
    scene_shown_ = ImGui::Begin("3D###MASL 3D Viewport");
    if (!scene_shown_) {
        scene_drag_.what = SceneDrag::None;
        ImGui::End();
        return;
    }

    ensureEngineReady();
    compileSdf3DPreview();

    // Compute camera basis vectors
    const float cy = std::cos(cam3d_yaw_), sy = std::sin(cam3d_yaw_);
    const float cp = std::cos(cam3d_pitch_), sp = std::sin(cam3d_pitch_);
    const float cam_pos[3] = {
        cam3d_target_[0] + cam3d_dist_ * cp * sy,
        cam3d_target_[1] + cam3d_dist_ * sp,
        cam3d_target_[2] + cam3d_dist_ * cp * cy,
    };
    auto norm3 = [](float v[3]) {
        const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (l > 1e-6f) { v[0] /= l; v[1] /= l; v[2] /= l; }
    };
    float fwd[3] = {cam3d_target_[0] - cam_pos[0], cam3d_target_[1] - cam_pos[1], cam3d_target_[2] - cam_pos[2]};
    norm3(fwd);
    // right = normalize(cross(fwd, (0,1,0)))
    float rgt[3] = {-fwd[2], 0.0f, fwd[0]};
    norm3(rgt);
    // up = cross(rgt, fwd)
    float upv[3] = {
        rgt[1] * fwd[2] - rgt[2] * fwd[1],
        rgt[2] * fwd[0] - rgt[0] * fwd[2],
        rgt[0] * fwd[1] - rgt[1] * fwd[0],
    };

    // ==================== TOOLBAR ====================
    if (primaryButton("Add")) ImGui::OpenPopup("##Add3D");
    hint("Cubes, balls, trees, lights and more. They join the scene that is shown, or a new one.");
    if (ImGui::BeginPopup("##Add3D")) { renderSceneAddMenu(); ImGui::EndPopup(); }
    if (shownScene()) {
        static constexpr std::array<std::pair<const char*, const char*>, 3> kTools = {{{"Move", "Drag an arrow, or the object itself over the ground. With Alt it goes up and down. (G)"}, {"Turn", "Drag a ring. (R)"}, {"Size", "Drag a handle, or the middle for all sides. (S)"}}};
        for (int i = 0; i < 3; ++i) {
            const auto& [name, about] = kTools[static_cast<std::size_t>(i)];
            flow(name, i == 0 ? 12.0f : 3.0f);
            const bool on = scene_tool_ == i;
            if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            if (ImGui::Button(name)) scene_tool_ = i;
            if (on) ImGui::PopStyleColor();
            hint(about);
        }
        flow("Snap     ", 8.0f);
        ImGui::Checkbox("Snap", &scene_snap_);
        hint("Moves in quarters, turns in steps of 15 degrees. Ctrl does the opposite while it is held.");
        flow("Put on stage", 12.0f);
        if (ImGui::Button("Put on stage")) putSceneOnStage();
        hint("Draws this scene in the .masl script, where videos are made.");
    }
    flow("Camera", 12.0f);
    if (ImGui::Button("Camera")) ImGui::OpenPopup("##Camera3D");
    if (ImGui::BeginPopup("##Camera3D")) {
        auto* scene = shownScene();
        if (ImGui::MenuItem("Look through the scene's camera", nullptr, false, scene != nullptr)) lookThroughSceneCamera(*scene);
        if (ImGui::MenuItem("Put the scene's camera here", nullptr, false, scene != nullptr)) {
            melovio::state::setSceneCamera(scene->text, {cam_pos[0], cam_pos[1], cam_pos[2]}, {cam3d_target_[0], cam3d_target_[1], cam3d_target_[2]}, cam3d_fov_);
            sourceChanged(*scene);
            studio_.say("The stage and videos now see the scene from here");
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Start position")) {
            cam3d_yaw_ = 0.55f;
            cam3d_pitch_ = 0.32f;
            cam3d_dist_ = 4.6f;
            cam3d_target_[0] = 0.0f; cam3d_target_[1] = 0.35f; cam3d_target_[2] = 0.0f;
            cam3d_fov_ = 50.0f;
        }
        if (ImGui::MenuItem("Copy as text")) {
            char buf[160];
            std::snprintf(buf, sizeof(buf),
                          "camera3d main { pos: (%.2f, %.2f, %.2f), target: (%.2f, %.2f, %.2f), fov: %.0f }",
                          cam_pos[0], cam_pos[1], cam_pos[2],
                          cam3d_target_[0], cam3d_target_[1], cam3d_target_[2], cam3d_fov_);
            ImGui::SetClipboardText(buf);
            studio_.say("Copied the camera");
        }
        ImGui::EndPopup();
    }
    flow("View", 4.0f);
    if (ImGui::Button("View")) ImGui::OpenPopup("##View3D");
    if (ImGui::BeginPopup("##View3D")) {
        ImGui::RadioButton("Lit", &cam3d_shading_, 0);
        ImGui::RadioButton("Clay", &cam3d_shading_, 2);
        ImGui::RadioButton("Normals", &cam3d_shading_, 1);
        ImGui::Separator();
        ImGui::Checkbox("Grid", &cam3d_show_grid_);
        ImGui::Checkbox("Animate", &cam3d_animate_);
        hint("Follows the playhead. Off: the scene as it is at the start.");
        ImGui::Separator();
        // Less to compute for small graphics chips. Videos are always made in full size.
        static constexpr std::array<const char*, 4> kScales = {"Half size", "Three quarters", "Full size", "1.5x"};
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9.0f);
        combo("Drawn in", cam3d_scale_, kScales);
        hint("How finely the 3D view is drawn. Smaller is faster.");
        ImGui::EndPopup();
    }
    {
        static constexpr std::array<std::uint32_t, 4> kHeights = {360u, 540u, 720u, 1080u};
        const std::uint32_t want = kHeights[static_cast<std::size_t>(std::clamp(cam3d_scale_, 0, 3))];
        if (sdf3d_gl_ && sdf3d_gl_h_ != want) {
            sdf3d_gl_w_ = want * 16u / 9u;
            sdf3d_gl_h_ = want;
            masl_gl_resize(sdf3d_gl_, sdf3d_gl_w_, sdf3d_gl_h_);
            restoreGlStateAfterMasl();
        }
    }
    ImGui::Separator();

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float vp_w = std::max(80.0f, avail.x);
    const float vp_h = std::max(80.0f, avail.y);

    if (!sdf3d_ok_) {
        const int at = sdf3d_tab_;
        stageError("The 3D file has a mistake", sdf3d_error_, at < 0 ? std::function<void()>{} : [this, at] {
            active_tab_ = pending_select_tab_ = at;
            if (const auto place = melovio::state::parseMaslErrorPlace(sdf3d_error_); place.line > 0) tabs_[static_cast<std::size_t>(at)].editor.goToLine(place.line);
            ImGui::SetWindowFocus("###MASL Script Editor");
        });
        ImGui::End();
        return;
    }

    if (sdf3d_preview_engine_ && sdf3d_gl_) {
        masl_set_sdf3d_preview_camera(sdf3d_preview_engine_, cam_pos, cam3d_target_,
                                      cam3d_fov_, cam3d_show_grid_, cam3d_shading_);
        masl_set_sdf3d_preview_size(sdf3d_preview_engine_, sdf3d_gl_w_, sdf3d_gl_h_);
        masl_set_sdf3d_preview_bpm(sdf3d_preview_engine_, static_cast<float>(std::max(20.0, project_.bpm)));
        const float t_eval = cam3d_animate_ ? eval_t : 0.0f;
        int outlined = -1;
        if (const auto* scene = shownScene()) {
            const auto items = melovio::state::readScene(scene->text);
            const int chosen = selectedSceneItem(*scene, items.size());
            outlined = melovio::state::scenePlaceNumber(items, chosen);
            // A floor without an end has no outline but the horizon.
            if (const int object = outlined < 0 ? -1 : melovio::state::sceneObjectOf(items, chosen); object >= 0)
                for (const auto& i : items) if (i.kind == "shape" && i.name == "plane" && i.begin > items[static_cast<std::size_t>(object)].begin && i.begin < items[static_cast<std::size_t>(object)].end) outlined = -1;
        }
        const auto& accent = melovio::app::palette::kAccentPrimary;
        const float outline[3] = {accent.x, accent.y, accent.z};
        masl_set_sdf3d_preview_selection(sdf3d_preview_engine_, outlined, outline);
        const void* pkt = masl_eval_frame(sdf3d_preview_engine_, t_eval);
        if (pkt) {
            masl_gl_render(sdf3d_gl_, pkt);
            restoreGlStateAfterMasl();
        }

        const std::uint32_t tex = masl_gl_get_output_texture(sdf3d_gl_);
        if (tex != 0u) {
            const float aspect = static_cast<float>(sdf3d_gl_w_) / static_cast<float>(std::max<std::uint32_t>(1u, sdf3d_gl_h_));
            float dw = vp_w;
            float dh = dw / aspect;
            if (dh > vp_h) {
                dh = vp_h;
                dw = dh * aspect;
            }
            const float px = std::max(0.0f, (vp_w - dw) * 0.5f);
            const float py = std::max(0.0f, (vp_h - dh) * 0.5f);
            ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + px, ImGui::GetCursorPosY() + py));
            ImGui::Image(static_cast<ImTextureID>(static_cast<std::uintptr_t>(tex)),
                         ImVec2(dw, dh), ImVec2(0.0f, 1.0f), ImVec2(1.0f, 0.0f));

            const ImVec2 img_min = ImGui::GetItemRectMin();
            const ImVec2 img_max = ImGui::GetItemRectMax();
            ImGui::SetCursorScreenPos(img_min);
            ImGui::InvisibleButton("##Masl3DViewportInteract", ImVec2(dw, dh));
            const ImGuiIO& io = ImGui::GetIO();
            SceneCamera scene_cam;
            for (std::size_t c = 0u; c < 3u; ++c) {
                scene_cam.pos[c] = cam_pos[c];
                scene_cam.forward[c] = fwd[c];
                scene_cam.right[c] = rgt[c];
                scene_cam.up[c] = upv[c];
            }
            scene_cam.fov = cam3d_fov_;
            const bool on_handles = renderSceneHandles(scene_cam, img_min, img_max, t_eval);
            const bool hov = ImGui::IsItemHovered() && !on_handles;

            if (hov) {
                if (std::fabs(io.MouseWheel) > 0.001f) {
                    cam3d_dist_ = std::clamp(cam3d_dist_ * std::pow(0.88f, io.MouseWheel), 0.8f, 30.0f);
                }
                const bool pan_drag = (ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f)) ||
                                      (io.KeyShift && (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f) ||
                                                       ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f)));
                const bool orbit_drag = !pan_drag && (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f) ||
                                                      ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f));
                if (orbit_drag) {
                    cam3d_yaw_   -= io.MouseDelta.x * 0.008f;
                    cam3d_pitch_ = std::clamp(cam3d_pitch_ + io.MouseDelta.y * 0.008f, -1.45f, 1.45f);
                } else if (pan_drag) {
                    const float pscale = cam3d_dist_ * 0.0022f;
                    for (int c = 0; c < 3; ++c) {
                        cam3d_target_[c] += (-rgt[c] * io.MouseDelta.x + upv[c] * io.MouseDelta.y) * pscale;
                    }
                }
            }

            // Live RGB orientation triad (top-right corner)
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 triad_c(img_max.x - 48.0f, img_min.y + 48.0f);
            dl->AddCircleFilled(triad_c, 36.0f, skin32(13, 15, 20, 175));
            dl->AddCircle(triad_c, 36.0f, skin32(60, 68, 86, 160));
            struct AxisDef { float v[3]; ImVec4 col; const char* lbl; };
            const AxisDef axes[3] = {
                {{1.0f, 0.0f, 0.0f}, melovio::app::palette::kAccentRose,    "X"},
                {{0.0f, 1.0f, 0.0f}, melovio::app::palette::kAccentEmerald, "Y"},
                {{0.0f, 0.0f, 1.0f}, melovio::app::palette::kAccentBlue,    "Z"},
            };
            for (const auto& ax : axes) {
                const float sx = ax.v[0] * rgt[0] + ax.v[1] * rgt[1] + ax.v[2] * rgt[2];
                const float sy_p = ax.v[0] * upv[0] + ax.v[1] * upv[1] + ax.v[2] * upv[2];
                const ImVec2 tip(triad_c.x + sx * 26.0f, triad_c.y - sy_p * 26.0f);
                const ImU32 c32 = ImGui::ColorConvertFloat4ToU32(ax.col);
                dl->AddLine(triad_c, tip, c32, 2.0f);
                dl->AddText(ImVec2(tip.x + 3.0f, tip.y - 7.0f), c32, ax.lbl);
            }

            // What the mouse does
            const auto pill = [&](const char* text, float y) {
                const ImVec2 size = ImGui::CalcTextSize(text);
                const ImVec2 at(img_min.x + 10.0f, y);
                if (size.x + 24.0f > img_max.x - img_min.x) return;
                dl->AddRectFilled(ImVec2(at.x - 5.0f, at.y - 3.0f), ImVec2(at.x + size.x + 6.0f, at.y + size.y + 3.0f), skin32(13, 15, 20, 185), 3.0f);
                dl->AddText(at, skin32(190, 198, 214, 235), text);
            };
            const float line = ImGui::GetTextLineHeight();
            pill(shownScene() ? "Drag an object to move it · Drag elsewhere to look around · Right drag to shift · Wheel to zoom" : "Drag to look around · Right drag to shift · Wheel to zoom", img_max.y - line - 12.0f);
            if (sdf3d_tab_ < 0 && !node_graph_.previewEnabled()) pill("This is an example. Press Add to start a scene of your own.", img_min.y + 10.0f);
        } else {
            ImGui::TextDisabled("3D SDF OpenGL texture unavailable.");
        }
    }

    ImGui::End();
}

bool MaslStudioView::compileCurrentScript() {
    initial_compile_attempted_ = true;
    ensureEngineReady();
    if (!masl_engine_ || tabs_.empty()) {
        compiled_ok_ = false;
        compile_error_ = "Failed to initialize MASL engine.";
        error_line_ = 0;
        status_msg_ = "MASL engine unavailable";
        return false;
    }

    entry_tab_ = std::clamp(entry_tab_, 0, static_cast<int>(tabs_.size()) - 1);
    const auto& entry = tabs_[static_cast<std::size_t>(entry_tab_)];
    std::vector<std::pair<std::string, std::string>> files;
    stage_files_ = stageFiles(&files);
    std::vector<const char*> names, sources;
    for (const auto& [name, text] : files) { names.push_back(name.c_str()); sources.push_back(text.c_str()); }
    masl_set_open_files(masl_engine_, names.data(), sources.data(), static_cast<std::uint32_t>(names.size()));
    const bool ok = !entry.path.empty()
        ? masl_compile_with_path(masl_engine_, entry.text.data(), entry.text.size(), entry.path.c_str())
        : masl_compile(masl_engine_, entry.text.data(), entry.text.size());

    compiled_ok_ = ok;
    imported_paths_.clear();
    if (!ok) {
        const char* err = masl_get_error(masl_engine_);
        compile_error_ = err ? err : "Unknown MASL compilation error";
        parseErrorLine();
        status_msg_ = "Compile failed";
        return false;
    }

    compile_error_.clear();
    error_line_ = 0;
    error_file_.clear();

    const std::uint32_t imp_n = masl_get_import_count(masl_engine_);
    imported_paths_.reserve(imp_n);
    for (std::uint32_t i = 0u; i < imp_n; ++i) {
        if (const char* ip = masl_get_import_path(masl_engine_, i); ip && ip[0] != '\0') {
            imported_paths_.emplace_back(ip);
        }
    }

    const masl_info_t info = masl_get_info(masl_engine_);
    const std::uint32_t target_w = std::clamp(info.width > 0u ? info.width : 1280u, 320u, 3840u);
    const std::uint32_t target_h = std::clamp(info.height > 0u ? info.height : 720u, 180u, 2160u);
    project_.masl.preview_width = static_cast<int>(target_w);
    project_.masl.preview_height = static_cast<int>(target_h);

    if (masl_gl_) {
        if (target_w != gl_w_ || target_h != gl_h_) {
            masl_gl_resize(masl_gl_, target_w, target_h);
            gl_w_ = target_w;
            gl_h_ = target_h;
        }
        masl_gl_sync_assets(masl_gl_, masl_engine_);
        synced_engine_ = masl_engine_;
        restoreGlStateAfterMasl();
    }

    char buf[192];
    std::snprintf(buf, sizeof(buf), "Compiled OK (%ux%u @ %.0f fps, %.2fs, %u shots%s)",
                  info.width, info.height, info.fps, info.total_duration_sec, info.shot_count,
                  imported_paths_.empty() ? "" : ", imports linked");
    status_msg_ = buf;
    return true;
}

bool MaslStudioView::loadFileIntoTab(const std::string& path, bool make_entry, bool compile_after) {
    const std::string norm = normalizePath(path);
    for (int i = 0; i < static_cast<int>(tabs_.size()); ++i) {
        if (!tabs_[static_cast<std::size_t>(i)].path.empty() &&
            normalizePath(tabs_[static_cast<std::size_t>(i)].path) == norm) {
            active_tab_ = i;
            pending_select_tab_ = i;
            if (make_entry) entry_tab_ = i;
            syncProjectPaths();
            if (compile_after) compileCurrentScript();
            return true;
        }
    }

    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        // Scripts can name tabs that have no file yet.
        for (int i = 0; i < static_cast<int>(tabs_.size()); ++i) {
            const auto& t = tabs_[static_cast<std::size_t>(i)];
            if (!t.path.empty() || t.title != std::filesystem::path(path).filename().string()) continue;
            active_tab_ = pending_select_tab_ = i;
            return true;
        }
        status_msg_ = "Failed to open .masl: " + path;
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    std::string content = oss.str();

    MaslScriptTab tab;
    tab.uid = next_tab_uid_++;
    tab.path = path;
    tab.title = std::filesystem::path(path).filename().string();
    tab.dirty = false;
    if (content.size() > kMaxScriptBytes) {
        tab.too_large = true;
        tab.text.clear();
        compile_error_ = "Script exceeds 2 MB editor limit (" +
            std::to_string(content.size() / 1024u) + " KB). Refusing to truncate.";
        status_msg_ = "File too large to edit (>2 MB)";
        return false;
    }
    tab.text = std::move(content);
    tab.text.reserve(std::max<std::size_t>(4096u, tab.text.size() + 1024u));

    // Replace unmodified starter tab when opening the first file
    if (tabs_.size() == 1u && tabs_[0].path.empty() && !tabs_[0].dirty && make_entry) {
        tabs_[0] = std::move(tab);
        active_tab_ = 0;
        entry_tab_ = 0;
        pending_select_tab_ = 0;
    } else {
        tabs_.push_back(std::move(tab));
        active_tab_ = static_cast<int>(tabs_.size()) - 1;
        pending_select_tab_ = active_tab_;
        if (make_entry) entry_tab_ = active_tab_;
    }

    project_.markDirty();
    syncProjectPaths();
    if (compile_after) compileCurrentScript();
    return true;
}

bool MaslStudioView::openScriptFromFile(const std::string& path, bool set_as_entry) {
    if (!loadFileIntoTab(path, set_as_entry, true)) return false;
    const CodeLanguage lang = detectCodeLanguageFromPath(path);
    bring_forward_ = lang == CodeLanguage::MsObj3D || lang == CodeLanguage::MsScene3D ? "###MASL 3D Viewport"
                   : lang == CodeLanguage::Mssl || !set_as_entry ? "###MASL Script Editor" : "###MASL Live Viewport";
    bring_forward_in_ = 10;         // after the tab has arranged its screens
    return true;
}

bool MaslStudioView::saveScriptToFile(const std::string& path) {
    if (tabs_.empty()) return false;
    auto& tab = tabs_[static_cast<std::size_t>(active_tab_)];
    if (tab.too_large) {
        status_msg_ = "Refusing to overwrite oversized script";
        return false;
    }
    const CodeLanguage lang = tabLanguage(tab);
    std::string out_path = path;
    const bool pack = isPack(tab), ends_as_pack = std::filesystem::path(path).extension() == ".msprt";
    if (pack) { if (!ends_as_pack) out_path += ".msprt"; }
    else if (detectCodeLanguageFromPath(path) != lang || ends_as_pack || std::filesystem::path(path).extension().empty()) out_path += languageEnding(lang);
    // A pack is one file: its pictures go into it.
    if (std::string whole; pack && packText(tab, whole)) { if (whole != tab.text) { tab.text = std::move(whole); tab.editor.reload(); } }
    else if (pack) status_msg_ = "Saved with a mistake in it";

    std::ofstream ofs(out_path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        status_msg_ = "Could not save: " + out_path;
        return false;
    }
    ofs.write(tab.text.data(), static_cast<std::streamsize>(tab.text.size()));
    ofs.close();
    if (!ofs) {
        status_msg_ = "Could not write: " + out_path;
        return false;
    }

    const bool path_changed = (tab.path != out_path);
    const std::string old_name = tab.path.empty() ? tab.title : std::string{};
    tab.path = out_path;
    // Other open files may name this one as it was called before it had a file, and this one may name files by their whole path.
    const auto rename = [](MaslScriptTab& t, const std::string& from, const std::string& to) {
        for (std::size_t k = 0u; from != to && (k = t.text.find(from, k)) != std::string::npos; k += to.size()) { t.text.replace(k, from.size(), to); t.dirty = true; t.editor.reload(); }
    };
    for (auto& t : tabs_) {
        if (&t == &tab) continue;
        if (!old_name.empty()) rename(t, "\"" + old_name + "\"", "\"" + scriptReference(out_path, t.path) + "\"");
        if (path_changed && !t.path.empty()) rename(tab, "\"" + scriptReference(t.path, {}) + "\"", "\"" + scriptReference(t.path, out_path) + "\"");
    }
    if (tab.dirty && path_changed) {
        std::ofstream again(out_path, std::ios::binary | std::ios::trunc);
        again.write(tab.text.data(), static_cast<std::streamsize>(tab.text.size()));
        again.close();
        if (!again) { status_msg_ = "Could not write: " + out_path; return false; }
    }
    tab.dirty = false;
    updateTabTitle(tab, active_tab_);
    syncProjectPaths();
    if (path_changed) project_.markDirty();
    // Always recompile entry script when saving any tab so imported modules update immediately
    compileCurrentScript();
    status_msg_ = "Saved " + tab.title;
    return true;
}

bool MaslStudioView::saveCurrentScript() {
    if (tabs_.empty()) return false;
    const auto& tab = tabs_[static_cast<std::size_t>(active_tab_)];
    if (tab.path.empty()) return false;
    return saveScriptToFile(tab.path);
}

bool MaslStudioView::saveAllScripts() {
    bool all_saved = true;
    bool any_written = false;
    for (int i = 0; i < static_cast<int>(tabs_.size()); ++i) {
        auto& tab = tabs_[static_cast<std::size_t>(i)];
        if (!tab.dirty) continue;
        if (tab.path.empty()) {
            all_saved = false;
            continue;
        }
        if (tab.too_large) {
            all_saved = false;
            continue;
        }
        if (std::string whole; isPack(tab) && packText(tab, whole) && whole != tab.text) { tab.text = std::move(whole); tab.editor.reload(); }
        std::ofstream ofs(tab.path, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            status_msg_ = "Could not save: " + tab.path;
            all_saved = false;
            continue;
        }
        ofs.write(tab.text.data(), static_cast<std::streamsize>(tab.text.size()));
        ofs.close();
        if (!ofs) {
            all_saved = false;
            continue;
        }
        tab.dirty = false;
        any_written = true;
    }
    if (node_graph_.isDirty() && !node_graph_.saveCurrent()) all_saved = false;
    if (any_written) compileCurrentScript();
    return all_saved;
}

melovio::app::FileFilters MaslStudioView::scriptFilters() const {
    namespace files = melovio::app::files;
    if (tabs_.empty()) return files::masl;
    switch (tabLanguage(tabs_[static_cast<std::size_t>(std::clamp(active_tab_, 0, static_cast<int>(tabs_.size()) - 1))])) {
        case CodeLanguage::Mssl:      return files::mssl;
        case CodeLanguage::MsObj3D:   return files::msobj;
        case CodeLanguage::MsScene3D: return files::msscene;
        default:                      return isPack(tabs_[static_cast<std::size_t>(std::clamp(active_tab_, 0, static_cast<int>(tabs_.size()) - 1))]) ? files::msprt : files::masl;
    }
}

bool MaslStudioView::saveNewBeside(const std::string& project_path) {
    namespace fs = std::filesystem;
    const auto work = unsavedWithoutFile();
    const auto& entry = tabs_.empty() ? std::string() : entryTab().path;
    const fs::path project = fs::path(std::u8string(project_path.begin(), project_path.end()));
    fs::path folder = fs::path(entry).parent_path();
    std::error_code ec;
    const auto text = [](const fs::path& p) { const auto u = p.u8string(); return std::string(u.begin(), u.end()); };
    if (entry.empty()) {
        folder = project.parent_path() / project.stem();
        folder += " animation";
    }
    const auto free = [&](const std::string& name) {
        const fs::path wanted = folder / fs::path(name).filename();
        fs::path p = wanted;
        for (int n = 2; fs::exists(p, ec) && n < 1000; ++n) {
            fs::path other = wanted.stem();
            other += "_" + std::to_string(n);
            other += wanted.extension();
            p = folder / other;
        }
        return text(p);
    };
    const int shown = active_tab_;
    bool all = true;
    for (int i = 0; i < static_cast<int>(tabs_.size()); ++i) {
        const auto& t = tabs_[static_cast<std::size_t>(i)];
        if (!t.dirty || !t.path.empty() || t.too_large) continue;
        fs::create_directories(folder, ec);
        active_tab_ = i;
        all = saveScriptToFile(free(t.title)) && all;
    }
    active_tab_ = pending_select_tab_ = shown;
    if (node_graph_.isDirty() && node_graph_.filePath().empty()) {
        fs::create_directories(folder, ec);
        all = saveVisualGraphToFile(free("nodes.msvsm")) && all;
    }
    if (!all) studio_.complain(status_msg_);
    return saveAllScripts() && all;        // a new name changes the scripts that use it
}

void MaslStudioView::saveAllThen(std::function<void()> then) {
    if (saveAllScripts()) {
        if (then) then();
        return;
    }
    for (int i = 0; i < static_cast<int>(tabs_.size()); ++i) {
        const auto& t = tabs_[static_cast<std::size_t>(i)];
        if (!t.dirty) continue;
        if (!t.path.empty()) { studio_.complain("Could not save " + t.path); return; }
        active_tab_ = pending_select_tab_ = i;
        studio_.say("Choose a name for " + t.title);
        studio_.dialogs.save(scriptFilters(), [this, uid = t.uid, then = std::move(then)](const std::string& p) mutable {
            for (int k = 0; k < static_cast<int>(tabs_.size()); ++k)
                if (tabs_[static_cast<std::size_t>(k)].uid == uid) active_tab_ = pending_select_tab_ = k;
            if (saveScriptToFile(p)) saveAllThen(std::move(then));
        }, t.title);
        return;
    }
    if (!node_graph_.filePath().empty()) { studio_.complain(node_graph_.lastError()); return; }
    studio_.say("Choose a name for the node graph");
    studio_.dialogs.save(melovio::app::files::msvsm, [this, then = std::move(then)](const std::string& p) mutable {
        if (saveVisualGraphToFile(p)) saveAllThen(std::move(then));
    }, studio_.song_name);
}

// ---- Undo ----
namespace {
constexpr std::uint64_t kGraphDoc = 0u;      // tabs count from 1
}

void MaslStudioView::watchForUndo() {
    const bool dragging = ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseDown(ImGuiMouseButton_Right);
    for (const auto& t : tabs_) {
        // Typing becomes one step per pause.
        if (t.uid == typed_uid_ && ImGui::GetTime() - typed_at_ < 0.7) history_.watch(t.uid, t.text, true);
        else history_.watch(t.uid, t.text, dragging);
    }
    history_.watch(kGraphDoc, node_graph_.snapshot(), dragging || ImGui::IsAnyItemActive());
}

void MaslStudioView::undoRedo(bool redo) {
    // What was typed last may not be a step yet.
    for (const auto& t : tabs_) history_.watch(t.uid, t.text, false);
    history_.watch(kGraphDoc, node_graph_.snapshot(), false);
    const auto set = [this](std::uint64_t doc, const std::string& text) {
        if (doc == kGraphDoc) {
            node_graph_.restore(text);
            graph_preview_dirty_ = true;
            return;
        }
        for (int i = 0; i < static_cast<int>(tabs_.size()); ++i) {
            auto& t = tabs_[static_cast<std::size_t>(i)];
            if (t.uid != doc) continue;
            t.text = text;
            t.dirty = true;
            t.editor.reload();
            if (i != entry_tab_ && i != active_tab_) active_tab_ = pending_select_tab_ = i;
        }
        compileCurrentScript();
    };
    if (redo) history_.redo(set);
    else history_.undo(set);
}

void MaslStudioView::closeTab(int index) {
    if (tabs_.size() <= 1u || index < 0 || index >= static_cast<int>(tabs_.size())) return;
    history_.forget(tabs_[static_cast<std::size_t>(index)].uid);
    tabs_.erase(tabs_.begin() + index);
    if (entry_tab_ == index) entry_tab_ = 0;
    else if (entry_tab_ > index) --entry_tab_;
    if (active_tab_ >= static_cast<int>(tabs_.size())) active_tab_ = static_cast<int>(tabs_.size()) - 1;
    else if (active_tab_ > index) --active_tab_;
    pending_select_tab_ = active_tab_;
    syncProjectPaths();
    project_.markDirty();
}

void MaslStudioView::syncFromProject() {
    history_.clear();
    selected_stops_.clear();
    selected_source_line_ = 0;
    picked_.clear();
    inside_group_ = 0;
    if (node_graph_.isDirty() || !node_graph_.filePath().empty()) {
        node_graph_.loadStarterDraw();
        graph_preview_dirty_ = true;
    }
    if (std::error_code ec; !project_.masl.node_graph_path.empty() && std::filesystem::exists(project_.masl.node_graph_path, ec))
        openVisualGraphFromFile(project_.masl.node_graph_path);
    known_graph_path_ = node_graph_.filePath();
    if (project_.masl.script_path.empty() && project_.masl.open_scripts.empty()) {
        if (!loaded_entry_path_.empty() || hasUnsavedWork()) {
            loadStarterTemplate();
        }
        return;
    }
    if (project_.masl.script_path != loaded_entry_path_ || hasUnsavedWork()) {
        compile_error_.clear();
        tabs_.clear();
        active_tab_ = 0;
        entry_tab_ = 0;
        std::vector<std::string> extras = project_.masl.open_scripts;
        const std::string entry_path = project_.masl.script_path;

        if (!entry_path.empty()) {
            std::error_code ec;
            if (std::filesystem::exists(entry_path, ec)) {
                loadFileIntoTab(entry_path, true, false);
            } else {
                MaslScriptTab missing;
                missing.uid = next_tab_uid_++;
                missing.path = entry_path;
                missing.title = std::filesystem::path(entry_path).filename().string();
                tabs_.push_back(std::move(missing));
                compiled_ok_ = false;
                compile_error_ = "Linked .masl file not found on disk: " + entry_path;
                parseErrorLine();
                status_msg_ = "Linked .masl not found";
            }
        }
        for (const auto& extra : extras) {
            if (extra.empty()) continue;
            if (normalizePath(extra) == normalizePath(entry_path)) continue;
            std::error_code ec;
            if (std::filesystem::exists(extra, ec)) {
                loadFileIntoTab(extra, false, false);
            }
        }
        if (tabs_.empty()) {
            loadStarterTemplate();
            return;
        }
        entry_tab_ = 0;
        active_tab_ = 0;
        pending_select_tab_ = 0;
        syncProjectPaths();
        if (compile_error_.empty()) compileCurrentScript();
    }
}

MaslStudioActions MaslStudioView::render() {
    MaslStudioActions actions{};
    ensureEngineReady();

    if (tabs_.empty()) loadStarterTemplate();
    if (node_graph_.filePath() != known_graph_path_) {      // opened, saved under a name, or a new one
        known_graph_path_ = project_.masl.node_graph_path = node_graph_.filePath();
        project_.markDirty();
    }
    if (!compiled_ok_ && !initial_compile_attempted_ && compile_error_.empty()) {
        compileCurrentScript();
    }
    export_.render();

    const auto& tel = engine_.telemetry();
    const std::uint32_t sr = std::max<std::uint32_t>(1u, tel.sample_rate.load(std::memory_order_relaxed));
    const double playhead_sec =
        static_cast<double>(tel.playhead_samples.load(std::memory_order_relaxed)) / static_cast<double>(sr);
    const masl_info_t info = (masl_engine_ && compiled_ok_) ? masl_get_info(masl_engine_) : masl_info_t{};
    const float max_dur = std::max(1.0f, info.total_duration_sec);
    const float eval_t = sync_to_audio_
        ? std::max(0.0f, static_cast<float>(playhead_sec + project_.masl.time_offset_sec))
        : manual_time_sec_;
    last_eval_t_ = eval_t;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) shot_time_ = shotTime();
    followPicked();

    // ==================== 1. MASL SCRIPT EDITOR ====================
    if (ImGui::Begin("Script###MASL Script Editor")) {
        if (ImGui::Button("New")) ImGui::OpenPopup("##NewMaslPopup");
        if (ImGui::BeginPopup("##NewMaslPopup")) {
            if (ImGui::MenuItem("New script (.masl)")) newStarterTab();
            if (ImGui::MenuItem("Module (.masl)")) newModuleTab();
            if (ImGui::MenuItem("Particle pack (.msprt)")) newPackTab();
            ImGui::Separator();
            if (ImGui::MenuItem("Shader (.mssl)")) newTemplateTab(CodeLanguage::Mssl);
            if (ImGui::MenuItem("3D SDF Object (.msobj)")) newTemplateTab(CodeLanguage::MsObj3D);
            if (ImGui::MenuItem("3D SDF Scene (.msscene)")) newTemplateTab(CodeLanguage::MsScene3D);
            ImGui::EndPopup();
        }
        flow("Open...");
        if (ImGui::Button("Open...")) actions.request_open_masl = true;
        hint("Open .masl, .mssl, .msobj, .msscene or .msprt files side by side in tabs.");
        flow("Save");
        if (ImGui::Button("Save")) {
            if (!saveCurrentScript()) actions.request_save_masl_as = true;
        }
        flow("Save All");
        if (ImGui::Button("Save All")) saveAllThen({});
        flow("Save As...");
        if (ImGui::Button("Save As...")) actions.request_save_masl_as = true;
        if (active_tab_ != entry_tab_ && tabLanguage(tabs_[static_cast<std::size_t>(active_tab_)]) == CodeLanguage::Masl && !isPack(tabs_[static_cast<std::size_t>(active_tab_)])) {
            flow("Use as main script");
            if (ImGui::Button("Use as main script")) {
                entry_tab_ = active_tab_;
                syncProjectPaths();
                project_.markDirty();
                compileCurrentScript();
            }
            hint("The stage and the video show this script.");
        }
        flow("Compile", 12.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, skin4(0.122f, 0.431f, 0.416f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, skin4(0.157f, 0.537f, 0.518f, 1.0f));
        if (ImGui::Button("Compile")) {
            saveAllScripts();
            compileCurrentScript();
            if (!tabs_.empty()) {
                const auto& act = tabs_[static_cast<std::size_t>(std::clamp(active_tab_, 0, static_cast<int>(tabs_.size()) - 1))];
                if (tabLanguage(act) == CodeLanguage::Mssl || isPack(act)) compileActiveMssl(act);
            }
        }
        ImGui::PopStyleColor(2);
        flow("Auto");
        ImGui::Checkbox("Auto", &auto_compile_);

        // Multi-file tab bar
        int tab_to_close = -1;
        if (ImGui::BeginTabBar("##MaslScriptTabs", ImGuiTabBarFlags_AutoSelectNewTabs | ImGuiTabBarFlags_Reorderable | ImGuiTabBarFlags_FittingPolicyScroll)) {
            for (int i = 0; i < static_cast<int>(tabs_.size()); ++i) {
                auto& tab = tabs_[static_cast<std::size_t>(i)];
                bool keep_open = true;
                ImGuiTabItemFlags tflags = ImGuiTabItemFlags_None;
                if (tab.dirty) tflags |= ImGuiTabItemFlags_UnsavedDocument;
                if (pending_select_tab_ == i) {
                    tflags |= ImGuiTabItemFlags_SetSelected;
                    pending_select_tab_ = -1;
                }
                const std::string label =
                    (i == entry_tab_ ? "[Main] " : "") + tab.title + "###masl_tab_" + std::to_string(tab.uid);
                const bool can_close = tabs_.size() > 1u;
                if (ImGui::BeginTabItem(label.c_str(), can_close ? &keep_open : nullptr, tflags)) {
                    active_tab_ = i;
                    ImGui::EndTabItem();
                }
                if (ImGui::BeginPopupContextItem()) {
                    if (tabLanguage(tab) == CodeLanguage::Masl && !isPack(tab) && ImGui::MenuItem("Use as Main Script", nullptr, i == entry_tab_)) {
                        entry_tab_ = i;
                        syncProjectPaths();
                        project_.markDirty();
                        compileCurrentScript();
                    }
                    if (ImGui::MenuItem("Save")) {
                        active_tab_ = i;
                        if (!saveCurrentScript()) actions.request_save_masl_as = true;
                    }
                    if (ImGui::MenuItem("Save As...")) {
                        active_tab_ = i;
                        actions.request_save_masl_as = true;
                    }
                    if (tabLanguage(tab) == CodeLanguage::Masl && !isPack(tab)) {
                        if (ImGui::MenuItem("Save as a particle pack (.msprt)...")) savePackOf(tab.uid);
                        hint("For scripts that hold emitters and rigs and no shots. The pictures that they use go into the file.");
                    }
                    if (tabs_.size() > 1u && ImGui::MenuItem("Close Tab")) tab_to_close = i;
                    ImGui::EndPopup();
                }
                if (!keep_open) tab_to_close = i;
            }
            if (ImGui::TabItemButton("+", ImGuiTabItemFlags_Trailing | ImGuiTabItemFlags_NoTooltip)) {
                newModuleTab();
            }
            ImGui::EndTabBar();
        }
        if (tab_to_close >= 0) {
            if (tabs_[static_cast<std::size_t>(tab_to_close)].dirty) closing_uid_ = tabs_[static_cast<std::size_t>(tab_to_close)].uid;
            else closeTab(tab_to_close);
        }
        if (closing_uid_ != 0u && !ImGui::IsPopupOpen("Close the tab?")) ImGui::OpenPopup("Close the tab?");
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        if (ImGui::BeginPopupModal("Close the tab?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            int at = -1;
            for (int i = 0; i < static_cast<int>(tabs_.size()); ++i) if (tabs_[static_cast<std::size_t>(i)].uid == closing_uid_) at = i;
            bool done = at < 0;
            if (!done) {
                ImGui::Text("%s has changes that are not saved yet.", tabs_[static_cast<std::size_t>(at)].title.c_str());
                ImGui::Spacing();
                if (primaryButton("Save")) {
                    active_tab_ = pending_select_tab_ = at;
                    if (saveCurrentScript()) closeTab(at);
                    else actions.request_save_masl_as = true;
                    done = true;
                }
                ImGui::SameLine();
                if (ImGui::Button("Close without saving")) { closeTab(at); done = true; }
                ImGui::SameLine();
                if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) done = true;
            }
            if (done) { closing_uid_ = 0u; ImGui::CloseCurrentPopup(); }
            ImGui::EndPopup();
        }

        active_tab_ = std::clamp(active_tab_, 0, static_cast<int>(tabs_.size()) - 1);
        auto& cur = tabs_[static_cast<std::size_t>(active_tab_)];
        const CodeLanguage cur_lang = tabLanguage(cur);
        const auto other_syms = collectOtherTabSymbols(active_tab_);

        const bool cur_pack = isPack(cur);
        if ((cur_lang == CodeLanguage::Mssl || cur_pack) && !node_graph_.previewEnabled() &&
            (mssl_last_uid_ != cur.uid || (auto_compile_ && mssl_last_src_ != cur.text))) {
            compileActiveMssl(cur);
        }

        if (!cur.path.empty()) {
            ImGui::TextDisabled("[%s] %s%s", isPack(cur) ? "Particle pack" : languageBadge(cur_lang), cur.path.c_str(), cur.dirty ? "*" : "");
        } else {
            ImGui::TextDisabled("[%s] (Unsaved — save to link with .mvp & resolve relative imports)%s",
                                isPack(cur) ? "Particle pack" : languageBadge(cur_lang), cur.dirty ? "*" : "");
        }

        const bool is_sdf3d_tab = (cur_lang == CodeLanguage::MsObj3D || cur_lang == CodeLanguage::MsScene3D);
        const ImVec2 room = ImGui::GetContentRegionAvail();
        const float diag_h = ((cur_lang == CodeLanguage::Mssl && show_mssl_glsl_) ||
                              (is_sdf3d_tab && show_sdf3d_glsl_)) ? 196.0f : 98.0f;
        const float ed_h = std::max(120.0f, room.y - diag_h - ImGui::GetStyle().ItemSpacing.y);

        const int highlight_err = cur_pack && !mssl_ok_ ? melovio::state::parseMaslErrorPlace(mssl_error_).line : errorLineFor(cur, active_tab_ == entry_tab_);
        cur.editor.undoOutside();
        if (const int undo = cur.editor.takeUndoRequest(); undo != 0) undoRedo(undo > 0);
        const std::string editor_id = "##MaslCodeEditor_" + std::to_string(cur.uid);
        const bool editor_changed = cur.editor.render(editor_id.c_str(), cur.text, ImVec2(room.x, ed_h),
                              cur_lang, highlight_err, cur.too_large, other_syms);
        wanted_definition_ = cur.editor.takeDefinitionRequest();
        if (editor_changed) {
            cur.dirty = true;
            typed_uid_ = cur.uid;
            typed_at_ = ImGui::GetTime();
            if (cur_lang == CodeLanguage::Mssl || cur_pack) {
                if (auto_compile_) compileActiveMssl(cur);
            } else if (is_sdf3d_tab) {
                if (auto_compile_) compileSdf3DPreview();
            } else if (active_tab_ == entry_tab_) {
                if (auto_compile_) compileCurrentScript();
            } else if (auto_compile_) {
                status_msg_ = "Edited tab — Save (Ctrl+S) or click Compile to update preview";
            }
        }

        // Diagnostics & Imports / MSSL & SDF3D GLSL Footer
        ImGui::BeginChild("##MaslDiag", ImVec2(room.x, diag_h), ImGuiChildFlags_Borders);
        if (cur_lang == CodeLanguage::Mssl) {
            if (!mssl_ok_) {
                ImGui::TextColored(melovio::app::palette::kAccentRose, "The shader has a mistake:");
                ImGui::TextWrapped("%s", mssl_error_.c_str());
            } else {
                ImGui::TextColored(melovio::app::palette::kAccentEmerald, "The shader works");
                ImGui::SameLine(0.0f, 12.0f);
                if (ImGui::SmallButton(show_mssl_glsl_ ? "Hide GLSL" : "View GLSL")) show_mssl_glsl_ = !show_mssl_glsl_;
                if (!mssl_glsl_.empty()) {
                    ImGui::SameLine(0.0f, 6.0f);
                    if (ImGui::SmallButton("Copy GLSL")) ImGui::SetClipboardText(mssl_glsl_.c_str());
                }
                if (show_mssl_glsl_ && !mssl_glsl_.empty()) {
                    ImGui::PushStyleColor(ImGuiCol_ChildBg, skin4(0.055f, 0.059f, 0.075f, 1.0f));
                    ImGui::BeginChild("##MsslGlslView", ImVec2(-1.0f, -1.0f), ImGuiChildFlags_Borders,
                                      ImGuiWindowFlags_HorizontalScrollbar);
                    ImGui::PushFont(melovio::app::codeFont());
                    ImGui::TextUnformatted(mssl_glsl_.c_str());
                    ImGui::PopFont();
                    ImGui::EndChild();
                    ImGui::PopStyleColor();
                } else {
                    ImGui::TextDisabled("It is seen on the Stage tab.");
                }
            }
        } else if (cur_pack) {
            if (!mssl_ok_) {
                ImGui::TextColored(melovio::app::palette::kAccentRose, "The particle pack has a mistake:");
                ImGui::TextWrapped("%s", mssl_error_.c_str());
            } else {
                ImGui::TextColored(melovio::app::palette::kAccentEmerald, "The particle pack works");
                ImGui::SameLine(0.0f, 12.0f);
                const bool entry_is_script = tabLanguage(entryTab()) == CodeLanguage::Masl && !isPack(entryTab());
                ImGui::BeginDisabled(!entry_is_script);
                if (ImGui::SmallButton("Use it in the script")) {
                    auto& entry = entryTab();
                    const std::string line = "import " + melovio::state::formatMaslStringLiteral(cur.path.empty() ? cur.title : scriptReference(cur.path, entry.path));
                    if (entry.text.find(line) == std::string::npos) {
                        entry.text.insert(0u, line + "\n");
                        entry.dirty = true;
                        entry.editor.reload();
                        compileCurrentScript();
                        studio_.say("The main script imports this pack. Use an emitter of it with like: and its name.");
                    } else studio_.say("The main script imports this pack already");
                }
                ImGui::EndDisabled();
                ImGui::TextDisabled("It is seen on the Stage tab.");
            }
        } else if (is_sdf3d_tab) {
            if (!sdf3d_ok_) {
                ImGui::TextColored(melovio::app::palette::kAccentRose, "The 3D scene has a mistake:");
                ImGui::TextWrapped("%s", sdf3d_error_.c_str());
            } else {
                ImGui::TextColored(melovio::app::palette::kAccentEmerald, "The 3D scene works");
                ImGui::SameLine(0.0f, 12.0f);
                if (ImGui::SmallButton(show_sdf3d_glsl_ ? "Hide GLSL" : "View GLSL")) show_sdf3d_glsl_ = !show_sdf3d_glsl_;
                if (show_sdf3d_glsl_ && !sdf3d_glsl_.empty()) {
                    ImGui::SameLine(0.0f, 6.0f);
                    if (ImGui::SmallButton("Copy GLSL")) ImGui::SetClipboardText(sdf3d_glsl_.c_str());
                }
                if (show_sdf3d_glsl_ && !sdf3d_glsl_.empty()) {
                    ImGui::PushStyleColor(ImGuiCol_ChildBg, skin4(0.055f, 0.059f, 0.075f, 1.0f));
                    ImGui::BeginChild("##Sdf3dGlslView", ImVec2(-1.0f, -1.0f), ImGuiChildFlags_Borders,
                                      ImGuiWindowFlags_HorizontalScrollbar);
                    ImGui::PushFont(melovio::app::codeFont());
                    ImGui::TextUnformatted(sdf3d_glsl_.c_str());
                    ImGui::PopFont();
                    ImGui::EndChild();
                    ImGui::PopStyleColor();
                } else {
                    ImGui::TextDisabled("Look around it on the 3D tab. A script shows it with scene3d(...).");
                }
            }
        } else if (!compile_error_.empty()) {
            ImGui::TextColored(melovio::app::palette::kAccentRose, "The script has a mistake:");
            if (error_line_ > 0) {
                ImGui::SameLine(0.0f, 10.0f);
                if (ImGui::SmallButton("Go to the error")) goToError();
            }
            ImGui::TextWrapped("%s", compile_error_.c_str());
        } else {
            ImGui::TextColored(melovio::app::palette::kAccentEmerald, "%s", status_msg_.c_str());
            if (!imported_paths_.empty()) {
                ImGui::TextDisabled("Imports:");
                for (std::size_t i = 0u; i < imported_paths_.size(); ++i) {
                    ImGui::SameLine();
                    const std::string& ip = imported_paths_[i];
                    const std::string fname = std::filesystem::path(ip).filename().string();
                    const std::string btn = fname + "##imp" + std::to_string(i);
                    if (ImGui::SmallButton(btn.c_str())) {
                        loadFileIntoTab(ip, false, false);
                    }
                    hint(ip.c_str());
                }
            }
            if (masl_engine_ && compiled_ok_) {
                const std::uint32_t nshots = masl_get_shot_count(masl_engine_);
                if (nshots > 0u) {
                    ImGui::TextDisabled("Shots:");
                    for (std::uint32_t i = 0u; i < nshots; ++i) {
                        const char* sname = masl_get_shot_name(masl_engine_, i);
                        const float st = masl_get_shot_start_sec(masl_engine_, i);
                        char btn[96];
                        std::snprintf(btn, sizeof(btn), "%s (%.1fs)##sh%u", sname ? sname : "shot", st, i);
                        if (i > 0u) flow(btn, 4.0f);
                        else ImGui::SameLine();
                        if (ImGui::SmallButton(btn)) {
                            const double audio_t = std::max(0.0, static_cast<double>(st) - project_.masl.time_offset_sec);
                            engine_.seekSamples(static_cast<std::uint64_t>(std::llround(audio_t * static_cast<double>(sr))));
                            manual_time_sec_ = st;
                        }
                    }
                }
            }
        }
        ImGui::EndChild();
    }
    ImGui::End();

    // ==================== 2. MASL LIVE VIEWPORT ====================
    stage_shown_ = ImGui::Begin("Stage###MASL Live Viewport");
    if (stage_shown_) {
        // Shaders and 3D files that are open are seen as they are there, saved or not.
        if (auto_compile_ && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && ImGui::GetTime() - typed_at_ > 0.4 && stageFiles(nullptr) != stage_files_) compileCurrentScript();
        const bool is_pack_tab = !tabs_.empty() && isPack(tabs_[static_cast<std::size_t>(std::clamp(active_tab_, 0, static_cast<int>(tabs_.size()) - 1))]);
        const bool is_mssl_tab = is_pack_tab || (!tabs_.empty() &&
            tabLanguage(tabs_[static_cast<std::size_t>(std::clamp(active_tab_, 0, static_cast<int>(tabs_.size()) - 1))]) == CodeLanguage::Mssl);
        const bool use_graph_preview = node_graph_.previewEnabled() && !node_graph_.is3D() && mssl_preview_engine_;
        const bool use_mssl_preview = !use_graph_preview && is_mssl_tab && preview_active_mssl_ && mssl_preview_engine_;
        const bool is_masl_stage = !use_graph_preview && !use_mssl_preview;

        if (primaryButton("Add")) ImGui::OpenPopup("##AddToStage");
        hint("Shapes, text, pictures, effects and the words of the song.");
        if (ImGui::BeginPopup("##AddToStage")) {
            renderStageAddMenu(static_cast<float>(std::max<std::uint32_t>(1u, info.width > 0u ? info.width : gl_w_)), static_cast<float>(std::max<std::uint32_t>(1u, info.height > 0u ? info.height : gl_h_)));
            ImGui::EndPopup();
        }
        flow("Layout", 8.0f);
        if (ImGui::Button("Layout")) ImGui::OpenPopup("##Layouts");
        hint("Arranges the panels of this tab for one kind of work.");
        if (ImGui::BeginPopup("##Layouts")) {
            static constexpr const char* kLayouts[4][2] = {{"Stage", "Work with the mouse"}, {"Code", "Write MASL beside the picture"}, {"Nodes", "Build effects from blocks"}, {"3D", "Build 3D scenes"}};
            for (int i = 0; i < 4; ++i)
                if (ImGui::MenuItem(kLayouts[i][0], kLayouts[i][1])) actions.request_animate_layout = i;
            ImGui::EndPopup();
        }
        flow("Follow the song", 14.0f + ImGui::GetFrameHeight());
        ImGui::Checkbox("Follow the song", &sync_to_audio_);
        hint("The stage shows the moment that is playing. Without it, a slider chooses the time.");
        if (is_mssl_tab) {
            flow("Show this shader", 10.0f + ImGui::GetFrameHeight());
            ImGui::Checkbox(is_pack_tab ? "Show this pack###Preview .mssl" : "Show this shader###Preview .mssl", &preview_active_mssl_);
            hint("Shows the open file alone, in place of the animation.");
        }
        if (is_masl_stage) {
            flow("Handles", 10.0f + ImGui::GetFrameHeight());
            ImGui::Checkbox("Handles", &show_gizmos_);
            hint("Frames and grips for moving things on the stage.");
            flow("Snap", 8.0f + ImGui::GetFrameHeight());
            ImGui::Checkbox("Snap", &snap_to_grid_);
            hint("Things move in steps of 10 pixels. Shift does the same while you drag.");
        }
        flow("-00.00s  Offset", 10.0f + ImGui::GetFontSize());
        ImGui::SetNextItemWidth(76.0f);
        float off_f = static_cast<float>(project_.masl.time_offset_sec);
        if (ImGui::DragFloat("Offset", &off_f, 0.02f, -60.0f, 60.0f, "%.2fs")) {
            project_.masl.time_offset_sec = static_cast<double>(off_f);
            project_.markDirty();
        }
        hint("How long the animation runs before the song begins.");
        if (!sync_to_audio_) {
            flow("a slider for the time  Time", 10.0f);
            ImGui::SetNextItemWidth(150.0f);
            melovio::ui::sliderFloat("Time", &manual_time_sec_, 0.0f, max_dur, "%.2fs");
        } else {
            const bool over = is_masl_stage && compiled_ok_ && max_dur > 0.0f && eval_t > max_dur + 0.01f;
            char clock[64];
            if (over) std::snprintf(clock, sizeof(clock), "The animation ended at %.1fs", max_dur);
            else std::snprintf(clock, sizeof(clock), "%.2fs / %.2fs", eval_t, max_dur);
            flow(clock, 10.0f);
            if (over) {
                ImGui::TextColored(melovio::app::palette::kAccentKeyframe, "%s", clock);
                flow("Make it fit the song", 6.0f);
                if (ImGui::SmallButton("Make it fit the song")) fitToSong();
                hint("The last shot lasts until the song ends.");
            } else ImGui::TextDisabled("%s", clock);
        }

        ImGui::Separator();

        // Both previews use one engine, so the one that is seen again has to be compiled again.
        if (use_graph_preview && (graph_preview_dirty_ || mssl_last_uid_ != 0u)) {
            compileGraphMsslPreview();
            mssl_last_uid_ = 0u;
        } else if (use_mssl_preview && mssl_last_uid_ == 0u) {
            compileActiveMssl(tabs_[static_cast<std::size_t>(active_tab_)]);
        }
        masl_engine_t* active_eng = (use_graph_preview || use_mssl_preview) ? mssl_preview_engine_ : masl_engine_;
        const bool can_render = use_graph_preview ? graph_mssl_ok_
                              : (use_mssl_preview ? mssl_ok_ : compiled_ok_);

        if (use_graph_preview) {
            ImGui::TextColored(melovio::app::palette::kAccentAnimate, "This is the node graph");
            ImGui::SameLine(0.0f, 8.0f);
            if (ImGui::SmallButton("Stop")) node_graph_.setPreviewEnabled(false);
            if (!graph_mssl_ok_ && !graph_mssl_error_.empty()) {
                ImGui::SameLine(0.0f, 8.0f);
                ImGui::TextColored(melovio::app::palette::kAccentRose, "%s", graph_mssl_error_.c_str());
            }
        }

        if (active_eng && masl_gl_ && can_render) {
            if (synced_engine_ != active_eng) {         // the preview has pictures of its own
                masl_gl_sync_assets(masl_gl_, active_eng);
                synced_engine_ = active_eng;
            }
            // A pack shows itself for a few seconds, over and over.
            const float pack_len = is_pack_tab && use_mssl_preview ? masl_get_info(active_eng).total_duration_sec : 0.0f;
            const void* pkt = masl_eval_frame(active_eng, pack_len > 0.0f ? std::fmod(eval_t, pack_len) : eval_t);
            if (pkt) {
                masl_gl_render(masl_gl_, pkt);
                restoreGlStateAfterMasl();
            }

            const std::uint32_t tex = masl_gl_get_output_texture(masl_gl_);
            if (tex != 0u) {
                const ImVec2 avail = ImGui::GetContentRegionAvail();
                const float aspect = (gl_h_ > 0u) ? (static_cast<float>(gl_w_) / static_cast<float>(gl_h_)) : (16.0f / 9.0f);
                float disp_w = std::max(64.0f, avail.x);
                float disp_h = disp_w / aspect;
                if (disp_h > avail.y - 24.0f) {
                    disp_h = std::max(64.0f, avail.y - 24.0f);
                    disp_w = disp_h * aspect;
                }
                const float pad_x = std::max(0.0f, (avail.x - disp_w) * 0.5f);
                if (pad_x > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + pad_x);

                // MASL OpenGL FBO texture is bottom-up (uFlipY=0 in blit_to_screen), so UV=(0,1)->(1,0) displays right-side up
                ImGui::Image(static_cast<ImTextureID>(static_cast<std::uintptr_t>(tex)),
                             ImVec2(disp_w, disp_h), ImVec2(0.0f, 1.0f), ImVec2(1.0f, 0.0f));

                if (is_masl_stage) {
                    rebuildFramePickItems();
                    const ImVec2 img_min = ImGui::GetItemRectMin();
                    const float cw = static_cast<float>(std::max<std::uint32_t>(1u, info.width > 0u ? info.width : gl_w_));
                    const float ch = static_cast<float>(std::max<std::uint32_t>(1u, info.height > 0u ? info.height : gl_h_));
                    const float sx = disp_w / cw;
                    const float sy = disp_h / ch;

                    auto toScreen = [&](float cx, float cy) -> ImVec2 {
                        return ImVec2(img_min.x + cx * sx, img_min.y + cy * sy);
                    };
                    auto toCanvas = [&](ImVec2 sp) -> ImVec2 {
                        return ImVec2((sp.x - img_min.x) / sx, (sp.y - img_min.y) / sy);
                    };

                    // Interactive overlay matching image bounds
                    ImGui::SetCursorScreenPos(img_min);
                    ImGui::InvisibleButton("##MaslViewportInteract", ImVec2(disp_w, disp_h));
                    const bool vp_hovered = ImGui::IsItemHovered();
                    const bool vp_clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    const ImGuiIO& io = ImGui::GetIO();
                    const ImVec2 mouse_c = toCanvas(io.MousePos);

                    // Drag-and-drop targets for presets & .mssl shaders
                    if (ImGui::BeginDragDropTarget()) {
                        auto drawPlacementPreview = [&](float box_w, float box_h, bool full, const char* lbl) {
                            const float px = std::round(std::clamp(mouse_c.x, 0.0f, cw));
                            const float py = std::round(std::clamp(mouse_c.y, 0.0f, ch));
                            const ImVec2 g0 = full ? toScreen(0.0f, 0.0f)
                                                   : toScreen(px - box_w * 0.5f, py - box_h * 0.5f);
                            const ImVec2 g1 = full ? toScreen(cw, ch)
                                                   : toScreen(px + box_w * 0.5f, py + box_h * 0.5f);
                            const ImU32 mint = ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentPrimary);
                            dl->AddRectFilled(g0, g1, skin32(56, 217, 200, 32), 4.0f);
                            dl->AddRect(g0, g1, mint, 4.0f, 0, 2.0f);
                            if (!full) {
                                const ImVec2 cs = toScreen(px, py);
                                dl->AddLine(ImVec2(cs.x - 10.0f, cs.y), ImVec2(cs.x + 10.0f, cs.y), mint, 1.5f);
                                dl->AddLine(ImVec2(cs.x, cs.y - 10.0f), ImVec2(cs.x, cs.y + 10.0f), mint, 1.5f);
                            }
                            char tag[96];
                            std::snprintf(tag, sizeof(tag), "%s (%.0f, %.0f)", lbl, px, py);
                            dl->AddText(ImVec2(g0.x + 6.0f, g0.y + 4.0f), mint, tag);
                        };

                        if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload(
                                "MASL_PRESET", ImGuiDragDropFlags_AcceptBeforeDelivery)) {
                            if (pl->DataSize == sizeof(int)) {
                                const int idx = *static_cast<const int*>(pl->Data);
                                const auto& cat = melovio::state::maslPresetCatalog();
                                if (idx >= 0 && static_cast<std::size_t>(idx) < cat.size()) {
                                    const auto& pr = cat[static_cast<std::size_t>(idx)];
                                    float bw = 240.0f, bh = 140.0f;
                                    const std::string_view pid = pr.id;
                                    if (pid == "accent_card") { bw = 280.0f; bh = 140.0f; }
                                    else if (pid == "solid_rect") { bw = 220.0f; bh = 120.0f; }
                                    else if (pid == "shader_layer") { bw = 400.0f; bh = 260.0f; }
                                    else if (pid == "accent_line") { bw = 240.0f; bh = 16.0f; }
                                    drawPlacementPreview(bw, bh, pr.full_canvas, pr.name);
                                    if (pl->IsDelivery()) {
                                        insertPresetIntoEntry(presetCode(static_cast<std::size_t>(idx), mouse_c.x, mouse_c.y, cw, ch));
                                    }
                                }
                            }
                        }
                        if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload(
                                "MASL_SHADER_FILE", ImGuiDragDropFlags_AcceptBeforeDelivery)) {
                            if (pl->Data && pl->DataSize > 1) {
                                const char* fname = static_cast<const char*>(pl->Data);
                                drawPlacementPreview(400.0f, 260.0f, false, fname);
                                if (pl->IsDelivery()) {
                                    const std::string code = melovio::state::formatMaslShaderDrop(
                                        fname, mouse_c.x, mouse_c.y, cw, ch);
                                    insertPresetIntoEntry(code);
                                }
                            }
                        }
                        ImGui::EndDragDropTarget();
                    }

                    if (show_gizmos_) renderStageHandles(img_min, ImVec2(sx, sy), cw, ch, vp_hovered, vp_clicked);
                }
            } else {
                ImGui::TextDisabled("MASL OpenGL output texture unavailable (verify OpenGL 3.3 Core context).");
            }

            const char* cap = masl_get_active_caption(active_eng);
            if (cap && cap[0] != '\0') {
                ImGui::TextColored(melovio::app::palette::kAccentKeyframe, "Caption: %s", cap);
            }
        } else if (use_graph_preview) {
            stageError("The graph has a mistake", graph_mssl_error_, {});
        } else if (use_mssl_preview) {
            stageError(is_pack_tab ? "The particle pack has a mistake" : "The shader has a mistake", mssl_error_, {});
        } else {
            stageError("The script has a mistake", compile_error_, [&] { goToError(); ImGui::SetWindowFocus("###MASL Script Editor"); });
        }
    }
    ImGui::End();

    if (bring_forward_in_ > 0 && --bring_forward_in_ == 0) ImGui::SetWindowFocus(bring_forward_);

    // ==================== 3. MASL REFERENCE DOCS ====================
    if (ImGui::Begin("Reference###MASL Reference Docs")) {
        const ImVec2 room = ImGui::GetContentRegionAvail();
        renderUnifiedDslDocs("##UnifiedMaslDocs", docs_lang_, room, doc_search_,
                             [&](const char* snippet) {
                                 if (!tabs_.empty()) {
                                     active_tab_ = std::clamp(active_tab_, 0, static_cast<int>(tabs_.size()) - 1);
                                     tabs_[static_cast<std::size_t>(active_tab_)].editor.requestInsert(std::string(snippet) + "\n");
                                 }
                             });
    }
    ImGui::End();

    // ==================== 4. MASL TIMELINE ====================
    renderMaslTimeline(eval_t, max_dur, sr, actions);

    // ==================== 5. MASL PRESETS & ASSETS ====================
    if (ImGui::Begin("Files & Presets###MASL Presets & Assets")) {
        if (ImGui::CollapsingHeader("Open Files", ImGuiTreeNodeFlags_DefaultOpen)) {
            for (int i = 0; i < static_cast<int>(tabs_.size()); ++i) {
                const auto& t = tabs_[static_cast<std::size_t>(i)];
                const bool sel = (i == active_tab_);
                const std::string lbl = t.title + (t.dirty ? " *" : "") + (i == entry_tab_ && tabs_.size() > 1u ? "  (main script)" : "") + "##pf_" + std::to_string(t.uid);
                if (ImGui::Selectable(lbl.c_str(), sel)) {
                    active_tab_ = i;
                    pending_select_tab_ = i;
                }
                if (tabLanguage(t) == CodeLanguage::Mssl && ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
                    const std::string fname = t.path.empty() ? t.title : std::filesystem::path(t.path).filename().string();
                    ImGui::SetDragDropPayload("MASL_SHADER_FILE", fname.c_str(), fname.size() + 1u);
                    ImGui::Text("Drop shader: %s", fname.c_str());
                    ImGui::EndDragDropSource();
                }
            }
        }
        const auto presets = [&] {
        if (ImGui::CollapsingHeader("Presets", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::TextWrapped("Click to insert, or drag onto the stage.");
            ImGui::PopStyleColor();
            const auto& catalog = melovio::state::maslPresetCatalog();
            const float cw = static_cast<float>(std::max<std::uint32_t>(1u, info.width > 0u ? info.width : gl_w_));
            const float ch = static_cast<float>(std::max<std::uint32_t>(1u, info.height > 0u ? info.height : gl_h_));
            const char* prev_cat = nullptr;
            for (std::size_t i = 0u; i < catalog.size(); ++i) {
                const auto& pr = catalog[i];
                if (!prev_cat || std::strcmp(prev_cat, pr.category) != 0) {
                    if (prev_cat) ImGui::Spacing();
                    ImGui::TextColored(melovio::app::palette::kAccentAnimate, "%s", pr.category);
                    prev_cat = pr.category;
                }
                if (ImGui::Button(pr.name, ImVec2(-1.0f, 0.0f))) {
                    insertPresetIntoEntry(presetCode(i, cw * 0.5f, ch * 0.5f, cw, ch));
                }
                if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
                    const int idx_i = static_cast<int>(i);
                    ImGui::SetDragDropPayload("MASL_PRESET", &idx_i, sizeof(idx_i));
                    ImGui::Text("Drop %s on the stage", pr.name);
                    ImGui::EndDragDropSource();
                }
                hint(pr.description);
            }
        }
        };
        const auto blocks = [&] {
        if (ImGui::CollapsingHeader("3D building blocks", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::TextWrapped("Click to add to the 3D scene, or drag into the 3D view.");
            ImGui::PopStyleColor();
            const auto& shapes = melovio::state::sceneShapes();
            const float width = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
            const char* group = "";
            bool second = false;
            for (std::size_t i = 0u; i < shapes.size(); ++i) {
                if (std::strcmp(group, shapes[i].group) != 0) {
                    group = shapes[i].group;
                    ImGui::TextColored(melovio::app::palette::kAccentAnimate, "%s", group);
                    second = false;
                }
                if (second) ImGui::SameLine();
                second = !second;
                ImGui::PushID(shapes[i].id);
                if (ImGui::Button(shapes[i].name, ImVec2(width, 0.0f))) {
                    addSceneShape(i, nullptr);
                    ImGui::SetWindowFocus("###MASL 3D Viewport");
                }
                if (ImGui::BeginDragDropSource()) {
                    const int idx = static_cast<int>(i);
                    ImGui::SetDragDropPayload("MSSCENE_SHAPE", &idx, sizeof(idx));
                    ImGui::Text("Drop %s into the 3D view", shapes[i].name);
                    ImGui::EndDragDropSource();
                }
                ImGui::PopID();
            }
        }
        };
        if (scene_shown_) { blocks(); presets(); }        // what fits the view comes first
        else { presets(); blocks(); }
        if (!imported_paths_.empty() && ImGui::CollapsingHeader("Linked Imports", ImGuiTreeNodeFlags_DefaultOpen)) {
            for (std::size_t i = 0u; i < imported_paths_.size(); ++i) {
                const std::string fname = std::filesystem::path(imported_paths_[i]).filename().string();
                if (ImGui::Selectable((fname + "##imp_side_" + std::to_string(i)).c_str())) {
                    loadFileIntoTab(imported_paths_[i], false, false);
                }
            }
        }
    }
    ImGui::End();

    // ==================== 6. MASL INSPECTOR ====================
    if (ImGui::Begin("Inspector###MASL Inspector")) {
        const float cw = static_cast<float>(std::max<std::uint32_t>(1u, info.width > 0u ? info.width : gl_w_));
        const float ch = static_cast<float>(std::max<std::uint32_t>(1u, info.height > 0u ? info.height : gl_h_));

        // What is being worked on comes first: a node, a shader or a 3D file.
        if (nodes_shown_) {
            if (node_graph_.hasSelectedNode()) {
                if (node_graph_.renderSelectedNodeInspector()) graph_preview_dirty_ = true;
            } else {
                ImGui::TextDisabled("Click a node to change it here.");
            }
            ImGui::Spacing();
        } else if (!tabs_.empty()) {
            auto* open = &tabs_[static_cast<std::size_t>(std::clamp(active_tab_, 0, static_cast<int>(tabs_.size()) - 1))];
            const bool in_3d = scene_shown_ && tabLanguage(*open) != CodeLanguage::Mssl;
            if (in_3d && sdf3d_tab_ >= 0 && static_cast<std::size_t>(sdf3d_tab_) < tabs_.size()) open = &tabs_[static_cast<std::size_t>(sdf3d_tab_)];
            else if (in_3d && sdf3d_tab_ < 0) {
                if (primaryButton("Add")) ImGui::OpenPopup("##FirstInScene");
                if (ImGui::BeginPopup("##FirstInScene")) { renderSceneAddMenu(); ImGui::EndPopup(); open = &tabs_[static_cast<std::size_t>(std::clamp(active_tab_, 0, static_cast<int>(tabs_.size()) - 1))]; }
                ImGui::SameLine();
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("starts a 3D scene");
            }
            auto& open_tab = *open;
            const auto lang = tabLanguage(open_tab);
            if (lang == CodeLanguage::Mssl || lang == CodeLanguage::MsObj3D || lang == CodeLanguage::MsScene3D) {
                ImGui::TextColored(melovio::app::palette::kAccentPrimary, "%s", open_tab.title.c_str());
                ImGui::Separator();
                renderSourceControls(open_tab);
                ImGui::Spacing();
            }
        }
        if (stage_shown_ || !scene_shown_) {
        followPicked();
        renderElementList();
        followPicked();
        ImGui::TextColored(melovio::app::palette::kAccentPrimary, "Selected on the stage");
        ImGui::Separator();
        renderSelectedElementInspector(cw, ch);
        if (selected_source_line_ > 0 && !tabs_.empty()) {
            std::istringstream lines(tabs_[static_cast<std::size_t>(std::clamp(entry_tab_, 0, static_cast<int>(tabs_.size()) - 1))].text);
            std::string line;
            for (int i = 0; i < selected_source_line_ && std::getline(lines, line); ++i) {}
            renderLinkedShader(line);
        }

        ImGui::Spacing();
        renderEffects();
        }

        ImGui::Spacing();
        if (ImGui::CollapsingHeader("Project & Canvas")) {
            if (compiled_ok_) {
                ImGui::Text("Resolution: %ux%u", info.width, info.height);
                ImGui::Text("Frame Rate: %.0f fps", info.fps);
                ImGui::Text("Duration:   %.2fs", info.total_duration_sec);
                ImGui::Text("Shots:      %u", info.shot_count);
                ImGui::Text("Assets:     %u", info.asset_count);
            } else {
                ImGui::TextColored(melovio::app::palette::kAccentRose, "Not compiled");
            }
            if (!tabs_.empty()) {
                const auto& cur = tabs_[static_cast<std::size_t>(std::clamp(active_tab_, 0, static_cast<int>(tabs_.size()) - 1))];
                ImGui::Separator();
                ImGui::Text("File: %s", cur.title.c_str());
                ImGui::Text("Format: %s", isPack(cur) ? "Particle pack" : languageBadge(tabLanguage(cur)));
                ImGui::Text("Size: %zu bytes", cur.text.size());
            }
        }
    }
    ImGui::End();

    // ==================== 7. MASL NODE GRAPH (.msvsm) ====================
    nodes_shown_ = ImGui::Begin("Nodes###MASL Node Graph");
    if (nodes_shown_) {
        const NodeGraphActions ng = node_graph_.renderCanvas();
        if (ng.request_open) actions.request_open_msvsm = true;
        if (ng.request_save_as) actions.request_save_msvsm_as = true;
        if (ng.request_eject_mssl) ejectMsslToTab(node_graph_.graphName(), node_graph_.compiledMssl());
        if (ng.graph_changed) graph_preview_dirty_ = true;
    }
    ImGui::End();

    // ==================== 8. MASL 3D VIEWPORT (.msobj / .msscene) ====================
    render3DViewport(eval_t);

    if (!wanted_definition_.empty()) goToDefinition(std::exchange(wanted_definition_, {}));
    watchForUndo();
    return actions;
}

} // namespace melovio::ui

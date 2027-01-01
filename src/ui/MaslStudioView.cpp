#include "MaslStudioView.hpp"

#include "DslDocs.hpp"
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
#include <unordered_set>

namespace melovio::ui {

namespace {
constexpr std::size_t kMaxScriptBytes = 2u * 1024u * 1024u; // 2 MB safety guard

void restoreGlStateAfterMasl() noexcept {
    using ActiveTexFn = void (APIENTRY*)(GLenum);
    using BindVaoFn = void (APIENTRY*)(GLuint);
    using UseProgFn = void (APIENTRY*)(GLuint);
    static auto fn_active_tex = reinterpret_cast<ActiveTexFn>(SDL_GL_GetProcAddress("glActiveTexture"));
    static auto fn_bind_vao = reinterpret_cast<BindVaoFn>(SDL_GL_GetProcAddress("glBindVertexArray"));
    static auto fn_use_prog = reinterpret_cast<UseProgFn>(SDL_GL_GetProcAddress("glUseProgram"));
    if (fn_active_tex) fn_active_tex(0x84C0u /* GL_TEXTURE0 */);
    glBindTexture(GL_TEXTURE_2D, 0);
    if (fn_bind_vao) fn_bind_vao(0);
    if (fn_use_prog) fn_use_prog(0);
}

std::string normalizePath(const std::string& p) {
    if (p.empty()) return {};
    std::error_code ec;
    auto abs = std::filesystem::weakly_canonical(p, ec);
    if (ec) return std::filesystem::path(p).lexically_normal().string();
    return abs.string();
}

constexpr const char* kStarterMaslTemplate = R"MASL(// Melovio Studio — MASL v0.7.1 Animation Script
canvas 1280x720 @ 60fps

palette {
  bg:     #0B0D14
  slate:  #141A29
  cyan:   #48E8D2
  rose:   #E86098
  ink:    #F2F5FA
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
           fill: with_alpha(rose, 0.22),
           stroke: cyan, stroke_width: 3.0 * U)

    line(width * 0.22, height * 0.66, width * 0.78, height * 0.66,
         width: 3.0 * U, color: cyan, trim: (0.0, sweep))

    text("MELOVIO STUDIO", width * 0.5, height * 0.42,
         size: 72 * U, align: center, valign: middle, color: ink)
    text("Audio + MASL v0.7.1 Motion Sync", width * 0.5, height * 0.71,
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

} // namespace

MaslStudioView::MaslStudioView(melovio::state::Project& project,
                               melovio::engine::EngineBridge& engine)
    : project_(project)
    , engine_(engine) {
    loadStarterTemplate();
}

MaslStudioView::~MaslStudioView() {
    shutdownGl();
    if (masl_engine_) {
        masl_destroy(masl_engine_);
        masl_engine_ = nullptr;
    }
}

void MaslStudioView::shutdownGl() {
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
    }
    if (!masl_gl_) {
        const std::uint32_t w = static_cast<std::uint32_t>(std::clamp(project_.masl.preview_width, 320, 3840));
        const std::uint32_t h = static_cast<std::uint32_t>(std::clamp(project_.masl.preview_height, 180, 2160));
        masl_gl_ = masl_gl_create(w, h);
        gl_w_ = w;
        gl_h_ = h;
    }
}

bool MaslStudioView::hasUnsavedScript() const noexcept {
    for (const auto& t : tabs_) {
        if (t.dirty) return true;
    }
    return false;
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
    status_msg_ = "Loaded starter MASL v0.7.1 template";
    syncProjectPaths();
    if (masl_engine_) compileCurrentScript();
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
    status_msg_ = "Created new module tab (save and import \"...\" from entry script)";
}

void MaslStudioView::parseErrorLine() {
    error_line_ = 0;
    error_file_.clear();
    if (compile_error_.empty()) return;
    if (const auto at = compile_error_.find("line "); at != std::string::npos) {
        error_line_ = std::atoi(compile_error_.c_str() + at + 5u);
    } else {
        // Fallback: look for ":<number>" pattern
        for (std::size_t i = 0u; i + 1u < compile_error_.size(); ++i) {
            if (compile_error_[i] == ':' && std::isdigit(static_cast<unsigned char>(compile_error_[i + 1u]))) {
                error_line_ = std::atoi(compile_error_.c_str() + i + 1u);
                break;
            }
        }
    }
}

std::vector<std::string> MaslStudioView::collectOtherTabSymbols(int exclude_tab) const {
    std::vector<std::string> syms;
    std::unordered_set<std::string> seen;
    for (int i = 0; i < static_cast<int>(tabs_.size()); ++i) {
        if (i == exclude_tab) continue;
        for (auto& s : extractDeclaredSymbols(CodeLanguage::Masl, tabs_[static_cast<std::size_t>(i)].text)) {
            if (seen.insert(s).second) syms.push_back(std::move(s));
        }
    }
    return syms;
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
    return loadFileIntoTab(path, set_as_entry, true);
}

bool MaslStudioView::saveScriptToFile(const std::string& path) {
    if (tabs_.empty()) return false;
    auto& tab = tabs_[static_cast<std::size_t>(active_tab_)];
    if (tab.too_large) {
        status_msg_ = "Refusing to overwrite oversized script";
        return false;
    }
    std::string out_path = path;
    if (std::filesystem::path(out_path).extension() != ".masl") out_path += ".masl";

    std::ofstream ofs(out_path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        status_msg_ = "Failed to save .masl: " + out_path;
        return false;
    }
    ofs.write(tab.text.data(), static_cast<std::streamsize>(tab.text.size()));
    ofs.close();
    if (!ofs) {
        status_msg_ = "Write error saving .masl: " + out_path;
        return false;
    }

    const bool path_changed = (tab.path != out_path);
    tab.path = out_path;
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
        std::ofstream ofs(tab.path, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            status_msg_ = "Failed to save .masl: " + tab.path;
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
    if (any_written) compileCurrentScript();
    return all_saved;
}

void MaslStudioView::closeTab(int index) {
    if (tabs_.size() <= 1u || index < 0 || index >= static_cast<int>(tabs_.size())) return;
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
    if (project_.masl.script_path.empty() && project_.masl.open_scripts.empty()) {
        if (!loaded_entry_path_.empty() || hasUnsavedScript()) {
            loadStarterTemplate();
        }
        return;
    }
    if (project_.masl.script_path != loaded_entry_path_) {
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
    if (!compiled_ok_ && !initial_compile_attempted_ && compile_error_.empty()) {
        compileCurrentScript();
    }

    const auto& tel = engine_.telemetry();
    const std::uint32_t sr = std::max<std::uint32_t>(1u, tel.sample_rate.load(std::memory_order_relaxed));
    const double playhead_sec =
        static_cast<double>(tel.playhead_samples.load(std::memory_order_relaxed)) / static_cast<double>(sr);

    // ==================== LEFT PANEL: MASL SCRIPT EDITOR ====================
    if (ImGui::Begin("MASL Script Editor")) {
        if (ImGui::Button("New")) ImGui::OpenPopup("##NewMaslPopup");
        if (ImGui::BeginPopup("##NewMaslPopup")) {
            if (ImGui::MenuItem("Starter entry script")) {
                loadStarterTemplate();
                project_.markDirty();
            }
            if (ImGui::MenuItem("New module tab")) newModuleTab();
            ImGui::EndPopup();
        }
        flow("Open...");
        if (ImGui::Button("Open...")) actions.request_open_masl = true;
        hint("Open one or more .masl scripts as tabs (imported modules can be edited side by side).");
        flow("Save");
        if (ImGui::Button("Save")) {
            if (!saveCurrentScript()) actions.request_save_masl_as = true;
        }
        flow("Save All");
        if (ImGui::Button("Save All")) {
            if (!saveAllScripts()) actions.request_save_masl_as = true;
        }
        flow("Save As...");
        if (ImGui::Button("Save As...")) actions.request_save_masl_as = true;
        if (active_tab_ != entry_tab_) {
            flow("Set as Entry");
            if (ImGui::Button("Set as Entry")) {
                entry_tab_ = active_tab_;
                syncProjectPaths();
                project_.markDirty();
                compileCurrentScript();
            }
            hint("Compile and preview this tab as the main entry script.");
        }
        flow("Compile", 12.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.52f, 0.42f, 1.0f));
        if (ImGui::Button("Compile")) {
            saveAllScripts();
            compileCurrentScript();
        }
        ImGui::PopStyleColor();
        flow("Auto");
        ImGui::Checkbox("Auto", &auto_compile_);
        flow("Docs", 12.0f);
        ImGui::Checkbox("Docs", &show_docs_);
        hint("Toggle in-app MASL v0.7.1 language reference.");

        // Multi-script tab bar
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
                    (i == entry_tab_ ? "[Entry] " : "") + tab.title + "###masl_tab_" + std::to_string(tab.uid);
                const bool can_close = tabs_.size() > 1u;
                if (ImGui::BeginTabItem(label.c_str(), can_close ? &keep_open : nullptr, tflags)) {
                    active_tab_ = i;
                    ImGui::EndTabItem();
                }
                if (ImGui::BeginPopupContextItem()) {
                    if (ImGui::MenuItem("Set as Entry Script", nullptr, i == entry_tab_)) {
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
        if (tab_to_close >= 0) closeTab(tab_to_close);

        active_tab_ = std::clamp(active_tab_, 0, static_cast<int>(tabs_.size()) - 1);
        auto& cur = tabs_[static_cast<std::size_t>(active_tab_)];
        const auto other_syms = collectOtherTabSymbols(active_tab_);

        if (!cur.path.empty()) {
            ImGui::TextDisabled("%s: %s%s", (active_tab_ == entry_tab_) ? "Entry" : "Module",
                                cur.path.c_str(), cur.dirty ? "*" : "");
        } else {
            ImGui::TextDisabled("%s: (Unsaved — save to link with .mvp & resolve relative imports)%s",
                                (active_tab_ == entry_tab_) ? "Entry" : "Module", cur.dirty ? "*" : "");
        }

        const ImVec2 room = ImGui::GetContentRegionAvail();
        const float docs_w = show_docs_ ? std::min(360.0f, room.x * 0.38f) : 0.0f;
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        const float left_w = std::max(160.0f, room.x - (show_docs_ ? docs_w + gap : 0.0f));
        const float diag_h = 112.0f;
        const float ed_h = std::max(140.0f, room.y - diag_h - ImGui::GetStyle().ItemSpacing.y);

        ImGui::BeginGroup();
        const int highlight_err = (active_tab_ == entry_tab_) ? error_line_ : 0;
        const std::string editor_id = "##MaslCodeEditor_" + std::to_string(cur.uid);
        if (cur.editor.render(editor_id.c_str(), cur.text, ImVec2(left_w, ed_h),
                              CodeLanguage::Masl, highlight_err, cur.too_large, other_syms)) {
            cur.dirty = true;
            if (active_tab_ == entry_tab_) {
                if (auto_compile_) compileCurrentScript();
            } else if (auto_compile_) {
                status_msg_ = "Edited module — Save (Ctrl+S) or click Compile to update preview";
            }
        }

        // Diagnostics, Shots & Clickable Imports Box
        ImGui::BeginChild("##MaslDiag", ImVec2(left_w, diag_h), ImGuiChildFlags_Borders);
        if (!compile_error_.empty()) {
            ImGui::TextColored(ImVec4(0.96f, 0.38f, 0.38f, 1.0f), "MASL Diagnostic:");
            ImGui::TextWrapped("%s", compile_error_.c_str());
        } else {
            ImGui::TextColored(ImVec4(0.38f, 0.88f, 0.68f, 1.0f), "%s", status_msg_.c_str());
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
                    ImGui::Spacing();
                    ImGui::TextDisabled("Shots (click to seek audio):");
                    for (std::uint32_t i = 0u; i < nshots; ++i) {
                        const char* sname = masl_get_shot_name(masl_engine_, i);
                        const float st = masl_get_shot_start_sec(masl_engine_, i);
                        char btn[96];
                        std::snprintf(btn, sizeof(btn), "%s (%.1fs)##sh%u", sname ? sname : "shot", st, i);
                        if (i > 0u && i % 4u != 0u) ImGui::SameLine();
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
        ImGui::EndGroup();

        if (show_docs_) {
            ImGui::SameLine();
            renderDslDocs("##MaslDocs", DslDocLang::Masl, ImVec2(docs_w, room.y), doc_search_,
                          [&](const char* snippet) {
                              tabs_[static_cast<std::size_t>(active_tab_)].editor.requestInsert(std::string(snippet) + "\n");
                          });
        }
    }
    ImGui::End();

    // ==================== RIGHT PANEL: MASL LIVE VIEWPORT ====================
    if (ImGui::Begin("MASL Live Viewport")) {
        ImGui::Checkbox("Sync to Audio Playhead", &sync_to_audio_);
        ImGui::SameLine(0.0f, 14.0f);
        ImGui::SetNextItemWidth(90.0f);
        float off_f = static_cast<float>(project_.masl.time_offset_sec);
        if (ImGui::DragFloat("Offset (s)", &off_f, 0.02f, -60.0f, 60.0f, "%.2fs")) {
            project_.masl.time_offset_sec = static_cast<double>(off_f);
            project_.markDirty();
        }

        const masl_info_t info = (masl_engine_ && compiled_ok_) ? masl_get_info(masl_engine_) : masl_info_t{};
        const float max_dur = std::max(1.0f, info.total_duration_sec);
        if (!sync_to_audio_) {
            ImGui::SameLine(0.0f, 12.0f);
            ImGui::SetNextItemWidth(180.0f);
            melovio::ui::sliderFloat("Time", &manual_time_sec_, 0.0f, max_dur, "%.2fs");
        } else {
            ImGui::SameLine(0.0f, 12.0f);
            ImGui::TextDisabled("Playhead: %.2fs / %.2fs", playhead_sec + project_.masl.time_offset_sec, max_dur);
        }

        ImGui::Separator();

        if (masl_engine_ && masl_gl_ && compiled_ok_) {
            const float eval_t = sync_to_audio_
                ? std::max(0.0f, static_cast<float>(playhead_sec + project_.masl.time_offset_sec))
                : manual_time_sec_;

            const void* pkt = masl_eval_frame(masl_engine_, eval_t);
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
                if (disp_h > avail.y - 28.0f) {
                    disp_h = std::max(64.0f, avail.y - 28.0f);
                    disp_w = disp_h * aspect;
                }
                const float pad_x = std::max(0.0f, (avail.x - disp_w) * 0.5f);
                if (pad_x > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + pad_x);

                // MASL OpenGL FBO texture is bottom-up (uFlipY=0 in blit_to_screen), so UV=(0,1)->(1,0) displays right-side up
                ImGui::Image(static_cast<ImTextureID>(static_cast<std::uintptr_t>(tex)),
                             ImVec2(disp_w, disp_h), ImVec2(0.0f, 1.0f), ImVec2(1.0f, 0.0f));
            } else {
                ImGui::TextDisabled("MASL OpenGL output texture unavailable (verify OpenGL 3.3 Core context).");
            }

            const char* cap = masl_get_active_caption(masl_engine_);
            if (cap && cap[0] != '\0') {
                ImGui::TextColored(ImVec4(0.95f, 0.90f, 0.65f, 1.0f), "Caption: %s", cap);
            }
        } else {
            ImGui::TextDisabled("Fix MASL script errors on the left to preview live animation.");
        }
    }
    ImGui::End();

    return actions;
}

} // namespace melovio::ui

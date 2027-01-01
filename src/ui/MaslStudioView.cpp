#include "MaslStudioView.hpp"

#include "../app/Theme.hpp"
#include "../engine/OfflineExporter.hpp"
#include "../state/MaslSourcePatcher.hpp"
#include "../state/MaslTimelineModel.hpp"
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
#include <unordered_map>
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

constexpr const char* kStarterMaslTemplate = R"MASL(// Melovio Studio 1.3 — MASL v1.0.0 Animation Script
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
    text("Audio + MASL v1.0.0 Motion Sync", width * 0.5, height * 0.71,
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

constexpr const char* kStarterMsSceneTemplate = R"MSSCENE(// Procedural 3D SDF Scene (.msscene) — MASL-style syntax
import "crystal_totem.msobj"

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

MaslStudioView::MaslStudioView(melovio::state::Project& project,
                               melovio::engine::EngineBridge& engine)
    : project_(project)
    , engine_(engine) {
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
    cancelMp4Export();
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
    status_msg_ = "Loaded starter MASL v1.0.0 template";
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

void MaslStudioView::compileActiveMssl(const MaslScriptTab& tab) {
    ensureEngineReady();
    if (!mssl_preview_engine_) {
        mssl_ok_ = false;
        mssl_error_ = "MSSL preview engine unavailable.";
        return;
    }
    mssl_last_uid_ = tab.uid;
    mssl_last_src_ = tab.text;
    const bool ok = masl_compile_mssl_preview(mssl_preview_engine_, tab.text.data(), tab.text.size());
    mssl_ok_ = ok;
    if (ok) {
        mssl_error_.clear();
        const char* g = masl_get_transpiled_glsl(mssl_preview_engine_);
        mssl_glsl_ = g ? g : "";
        status_msg_ = "MSSL compiled OK -> GLSL 330 preview active";
    } else {
        const char* err = masl_get_error(mssl_preview_engine_);
        mssl_error_ = err ? err : "Unknown MSSL compilation error";
        mssl_glsl_.clear();
        status_msg_ = "MSSL compile failed";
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
        status_msg_ = "Saved visual graph (Cask v1): " + std::filesystem::path(path).filename().string();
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
    t.title = (name.empty() ? "visual_shader" : name) + ".mssl";
    t.dirty = true;
    tabs_.push_back(std::move(t));
    active_tab_ = static_cast<int>(tabs_.size()) - 1;
    pending_select_tab_ = active_tab_;
    docs_lang_ = DslDocLang::Mssl;
    mssl_last_uid_ = 0u; // force fresh preview compile
    status_msg_ = "Ejected visual graph to .mssl tab";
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
        const auto& t = tabs_[static_cast<std::size_t>(i)];
        for (auto& s : extractDeclaredSymbols(tabLanguage(t), t.text)) {
            if (seen.insert(s).second) syms.push_back(std::move(s));
        }
    }
    return syms;
}

void MaslStudioView::rebuildFramePickItems() {
    frame_pick_items_.clear();
    if (!masl_engine_ || !compiled_ok_ || tabs_.empty()) return;
    const int et = std::clamp(entry_tab_, 0, static_cast<int>(tabs_.size()) - 1);
    const std::string& entry_src = tabs_[static_cast<std::size_t>(et)].text;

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
        if (ptype == 5u) {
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
        const auto parsed = melovio::state::parseMaslCallAtLine(entry_src, line);
        item.label = parsed.valid ? parsed.fn_name : primLabel(ptype);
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
    const auto res = melovio::state::insertMaslStatementInShot(
        entry.text, statement, activeShotNameAt(last_eval_t_));
    if (!res.inserted) return;
    entry.dirty = true;
    selected_source_line_ = res.inserted_line;
    node_graph_.setPreviewEnabled(false);
    active_tab_ = entry_tab_;
    pending_select_tab_ = entry_tab_;
    compileCurrentScript();
    status_msg_ = "Inserted preset on line " + std::to_string(res.inserted_line);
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

    const float dx = cur_canvas.x - gizmo_drag_start_canvas_.x;
    const float dy = cur_canvas.y - gizmo_drag_start_canvas_.y;

    auto evalCoord = [&](const melovio::state::MaslParsedArg* arg, float axis_dim, float fallback) -> float {
        if (!arg) return fallback;
        if (arg->is_numeric) return arg->numeric_val;
        if (arg->is_dim_ratio) return arg->dim_ratio * axis_dim;
        return fallback;
    };

    std::vector<melovio::state::MaslArgPatch> patches;
    auto pushCoordPatch = [&](const melovio::state::MaslParsedArg* arg, float new_px) {
        if (!arg || (!arg->is_numeric && !arg->is_dim_ratio)) return;
        patches.push_back({arg->value_start, arg->value_end,
                           melovio::state::formatMaslCoordForArg(*arg, new_px, canvas_w, canvas_h)});
    };

    if (active_gizmo_ == GizmoHandle::Move) {
        if (call.fn_name == "line") {
            const auto* x0 = call.positional(0);
            const auto* y0 = call.positional(1);
            const auto* x1 = call.positional(2);
            const auto* y1 = call.positional(3);
            pushCoordPatch(x0, snapVal(evalCoord(x0, canvas_w, gizmo_start_bbox_[0]) + dx));
            pushCoordPatch(y0, snapVal(evalCoord(y0, canvas_h, gizmo_start_bbox_[1]) + dy));
            pushCoordPatch(x1, snapVal(evalCoord(x1, canvas_w, gizmo_start_bbox_[2]) + dx));
            pushCoordPatch(y1, snapVal(evalCoord(y1, canvas_h, gizmo_start_bbox_[3]) + dy));
        } else if (call.fn_name == "text") {
            const auto* ax = call.positional(1);
            const auto* ay = call.positional(2);
            const float fx = (gizmo_start_bbox_[0] + gizmo_start_bbox_[2]) * 0.5f;
            const float fy = (gizmo_start_bbox_[1] + gizmo_start_bbox_[3]) * 0.5f;
            pushCoordPatch(ax, snapVal(evalCoord(ax, canvas_w, fx) + dx));
            pushCoordPatch(ay, snapVal(evalCoord(ay, canvas_h, fy) + dy));
        } else if (call.fn_name == "circle") {
            const auto* ax = call.positional(0);
            const auto* ay = call.positional(1);
            const float fx = (gizmo_start_bbox_[0] + gizmo_start_bbox_[2]) * 0.5f;
            const float fy = (gizmo_start_bbox_[1] + gizmo_start_bbox_[3]) * 0.5f;
            pushCoordPatch(ax, snapVal(evalCoord(ax, canvas_w, fx) + dx));
            pushCoordPatch(ay, snapVal(evalCoord(ay, canvas_h, fy) + dy));
        } else {
            const auto* ax = call.positional(0);
            const auto* ay = call.positional(1);
            pushCoordPatch(ax, snapVal(evalCoord(ax, canvas_w, gizmo_start_bbox_[0]) + dx));
            pushCoordPatch(ay, snapVal(evalCoord(ay, canvas_h, gizmo_start_bbox_[1]) + dy));
        }
    } else if (active_gizmo_ == GizmoHandle::CircleRadius && call.fn_name == "circle") {
        const auto* ar = call.namedOrPositional("r", 2);
        const float cx = (gizmo_start_bbox_[0] + gizmo_start_bbox_[2]) * 0.5f;
        const float cy = (gizmo_start_bbox_[1] + gizmo_start_bbox_[3]) * 0.5f;
        const float new_r = std::max(4.0f, snapVal(std::hypot(cur_canvas.x - cx, cur_canvas.y - cy)));
        pushCoordPatch(ar, new_r);
    } else if (active_gizmo_ == GizmoHandle::LineP0 && call.fn_name == "line") {
        pushCoordPatch(call.positional(0), snapVal(cur_canvas.x));
        pushCoordPatch(call.positional(1), snapVal(cur_canvas.y));
    } else if (active_gizmo_ == GizmoHandle::LineP1 && call.fn_name == "line") {
        pushCoordPatch(call.positional(2), snapVal(cur_canvas.x));
        pushCoordPatch(call.positional(3), snapVal(cur_canvas.y));
    } else if (call.fn_name == "text" && active_gizmo_ == GizmoHandle::ResizeSE) {
        const auto* as = call.named("size");
        if (as && as->is_numeric) {
            const float new_sz = std::max(8.0f, snapVal(as->numeric_val + dy * 0.8f));
            pushCoordPatch(as, new_sz);
        }
    } else if (active_gizmo_ == GizmoHandle::ResizeNW || active_gizmo_ == GizmoHandle::ResizeNE ||
               active_gizmo_ == GizmoHandle::ResizeSW || active_gizmo_ == GizmoHandle::ResizeSE) {
        const auto* ax = call.positional(0);
        const auto* ay = call.positional(1);
        const auto* aw = call.positional(2);
        const auto* ah = call.positional(3);
        float x0 = evalCoord(ax, canvas_w, gizmo_start_bbox_[0]);
        float y0 = evalCoord(ay, canvas_h, gizmo_start_bbox_[1]);
        float w = evalCoord(aw, canvas_w, gizmo_start_bbox_[2] - gizmo_start_bbox_[0]);
        float h = evalCoord(ah, canvas_h, gizmo_start_bbox_[3] - gizmo_start_bbox_[1]);
        float x1 = x0 + w;
        float y1 = y0 + h;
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
        pushCoordPatch(ax, x0);
        pushCoordPatch(ay, y0);
        pushCoordPatch(aw, x1 - x0);
        pushCoordPatch(ah, y1 - y0);
    }

    if (!patches.empty() && melovio::state::applyMaslPatches(patched, std::move(patches))) {
        entry.text = std::move(patched);
        entry.dirty = true;
        compileCurrentScript();
    }
}

void MaslStudioView::nudgeSelectedElement(float dx, float dy, float canvas_w, float canvas_h) {
    if (selected_source_line_ <= 0 || tabs_.empty()) return;
    entry_tab_ = std::clamp(entry_tab_, 0, static_cast<int>(tabs_.size()) - 1);
    auto& entry = tabs_[static_cast<std::size_t>(entry_tab_)];
    const auto call = melovio::state::parseMaslCallAtLine(entry.text, selected_source_line_);
    if (!call.valid) return;

    std::vector<melovio::state::MaslArgPatch> patches;
    auto nudgeArg = [&](const melovio::state::MaslParsedArg* arg, float delta, float axis_dim) {
        if (!arg || delta == 0.0f || (!arg->is_numeric && !arg->is_dim_ratio)) return;
        const float cur = arg->is_numeric ? arg->numeric_val : arg->dim_ratio * axis_dim;
        patches.push_back({arg->value_start, arg->value_end,
                           melovio::state::formatMaslCoordForArg(*arg, cur + delta, canvas_w, canvas_h)});
    };

    if (call.fn_name == "line") {
        nudgeArg(call.positional(0), dx, canvas_w);
        nudgeArg(call.positional(1), dy, canvas_h);
        nudgeArg(call.positional(2), dx, canvas_w);
        nudgeArg(call.positional(3), dy, canvas_h);
    } else if (call.fn_name == "text") {
        nudgeArg(call.positional(1), dx, canvas_w);
        nudgeArg(call.positional(2), dy, canvas_h);
    } else {
        nudgeArg(call.positional(0), dx, canvas_w);
        nudgeArg(call.positional(1), dy, canvas_h);
    }

    if (!patches.empty() && melovio::state::applyMaslPatches(entry.text, std::move(patches))) {
        entry.dirty = true;
        compileCurrentScript();
    }
}

void MaslStudioView::renderSelectedElementInspector(float canvas_w, float canvas_h) {
    if (selected_source_line_ <= 0 || tabs_.empty()) {
        ImGui::TextDisabled("Click an element in MASL Live Viewport to inspect & patch its .masl properties.");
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

    ImGui::TextColored(melovio::app::palette::kAccentPrimary, "%s", call.fn_name.c_str());
    ImGui::SameLine(0.0f, 6.0f);
    ImGui::TextDisabled("Line %d", selected_source_line_);
    ImGui::SameLine(0.0f, 8.0f);
    if (ImGui::SmallButton("Clear")) {
        selected_source_line_ = 0;
        return;
    }
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.45f, 0.14f, 0.20f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.62f, 0.18f, 0.26f, 1.0f));
    if (ImGui::SmallButton("Delete")) {
        if (melovio::state::deleteMaslCallAtLine(entry.text, selected_source_line_)) {
            entry.dirty = true;
            selected_source_line_ = 0;
            compileCurrentScript();
        }
        ImGui::PopStyleColor(2);
        return;
    }
    ImGui::PopStyleColor(2);
    ImGui::Separator();

    bool changed = false;
    auto applySingle = [&](std::size_t s, std::size_t e, const std::string& rep) {
        if (melovio::state::applyMaslPatches(entry.text, {{s, e, rep}})) {
            entry.dirty = true;
            compileCurrentScript();
            changed = true;
        }
    };
    auto applyUpsert = [&](const std::string& key, const std::string& val_expr) {
        if (melovio::state::upsertMaslNamedArg(entry.text, call, key, val_expr)) {
            entry.dirty = true;
            compileCurrentScript();
            changed = true;
        }
    };

    auto editCoordArg = [&](const char* label, const melovio::state::MaslParsedArg* arg,
                            float axis_dim, float speed, float min_v, float max_v, float bake_val) {
        if (!arg || changed) return;
        ImGui::PushID(label);
        if (arg->is_numeric || arg->is_dim_ratio) {
            float val = arg->is_numeric ? arg->numeric_val : arg->dim_ratio * axis_dim;
            if (ImGui::DragFloat(label, &val, speed, min_v, max_v, arg->is_dim_ratio ? "%.1f px (ratio)" : "%.2f")) {
                applySingle(arg->value_start, arg->value_end,
                            melovio::state::formatMaslCoordForArg(*arg, val, canvas_w, canvas_h));
            }
        } else {
            char buf[256]{};
            std::snprintf(buf, sizeof(buf), "%s", arg->raw_value.c_str());
            ImGui::SetNextItemWidth(std::max(80.0f, ImGui::GetContentRegionAvail().x - 108.0f));
            const bool enter = ImGui::InputText(label, buf, sizeof(buf), ImGuiInputTextFlags_EnterReturnsTrue);
            if (enter || ImGui::IsItemDeactivatedAfterEdit()) {
                if (arg->raw_value != buf) applySingle(arg->value_start, arg->value_end, buf);
            }
            if (!changed) {
                ImGui::SameLine(0.0f, 4.0f);
                if (ImGui::SmallButton("Bake")) {
                    applySingle(arg->value_start, arg->value_end, melovio::state::formatMaslNumber(bake_val));
                }
                hint("Replace dynamic expression with evaluated pixel value");
            }
        }
        ImGui::PopID();
    };

    const float bb_x = sel_item ? sel_item->bbox[0] : canvas_w * 0.5f;
    const float bb_y = sel_item ? sel_item->bbox[1] : canvas_h * 0.5f;
    const float bb_w = sel_item ? std::max(1.0f, sel_item->bbox[2] - sel_item->bbox[0]) : 100.0f;
    const float bb_h = sel_item ? std::max(1.0f, sel_item->bbox[3] - sel_item->bbox[1]) : 100.0f;

    ImGui::TextDisabled("Transform");
    if (call.fn_name == "circle") {
        editCoordArg("CX", call.positional(0), canvas_w, 1.0f, -4000.0f, 8000.0f, bb_x + bb_w * 0.5f);
        editCoordArg("CY", call.positional(1), canvas_h, 1.0f, -4000.0f, 8000.0f, bb_y + bb_h * 0.5f);
        editCoordArg("Radius", call.namedOrPositional("r", 2), canvas_h, 0.5f, 1.0f, 4000.0f, bb_w * 0.5f);
    } else if (call.fn_name == "line") {
        editCoordArg("X1", call.positional(0), canvas_w, 1.0f, -4000.0f, 8000.0f, bb_x);
        editCoordArg("Y1", call.positional(1), canvas_h, 1.0f, -4000.0f, 8000.0f, bb_y);
        editCoordArg("X2", call.positional(2), canvas_w, 1.0f, -4000.0f, 8000.0f, bb_x + bb_w);
        editCoordArg("Y2", call.positional(3), canvas_h, 1.0f, -4000.0f, 8000.0f, bb_y + bb_h);
    } else if (call.fn_name == "text") {
        if (const auto* txt_arg = call.positional(0); txt_arg && txt_arg->is_string && !changed) {
            char buf[512]{};
            std::snprintf(buf, sizeof(buf), "%s", txt_arg->string_val.c_str());
            if (ImGui::InputText("Text", buf, sizeof(buf), ImGuiInputTextFlags_EnterReturnsTrue) ||
                ImGui::IsItemDeactivatedAfterEdit()) {
                if (txt_arg->string_val != buf) {
                    applySingle(txt_arg->value_start, txt_arg->value_end,
                                melovio::state::formatMaslStringLiteral(buf));
                }
            }
        }
        editCoordArg("X", call.positional(1), canvas_w, 1.0f, -4000.0f, 8000.0f, bb_x + bb_w * 0.5f);
        editCoordArg("Y", call.positional(2), canvas_h, 1.0f, -4000.0f, 8000.0f, bb_y + bb_h * 0.5f);
        if (const auto* sz = call.named("size")) {
            editCoordArg("Size", sz, canvas_h, 0.5f, 4.0f, 512.0f, 48.0f);
        } else if (!changed && ImGui::SmallButton("+ Size")) {
            applyUpsert("size", "48");
        }
    } else {
        editCoordArg("X", call.positional(0), canvas_w, 1.0f, -4000.0f, 8000.0f, bb_x);
        editCoordArg("Y", call.positional(1), canvas_h, 1.0f, -4000.0f, 8000.0f, bb_y);
        editCoordArg("W", call.positional(2), canvas_w, 1.0f, 1.0f, 8000.0f, bb_w);
        editCoordArg("H", call.positional(3), canvas_h, 1.0f, 1.0f, 8000.0f, bb_h);
        if (call.fn_name == "rounded_rect") {
            editCoordArg("Corner R", call.namedOrPositional("r", 4), canvas_h, 0.5f, 0.0f, 1000.0f, 16.0f);
        }
    }

    if (changed) return;

    ImGui::Spacing();
    ImGui::TextDisabled("Appearance & Params");

    auto editColorArg = [&](const char* key, const char* label, const char* default_hex) {
        if (changed) return;
        const auto* arg = call.named(key);
        if (!arg) return;
        ImGui::PushID(key);
        if (arg->is_color) {
            float rgba[4] = {arg->rgba[0], arg->rgba[1], arg->rgba[2], arg->rgba[3]};
            if (ImGui::ColorEdit4(label, rgba,
                                  ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf)) {
                const bool prefer_wa = arg->color_uses_with_alpha || rgba[3] < 0.995f;
                applySingle(arg->value_start, arg->value_end, melovio::state::formatMaslColor(rgba, prefer_wa));
            }
        } else {
            ImGui::Text("%s: %s", key, arg->raw_value.c_str());
            ImGui::SameLine(0.0f, 6.0f);
            if (ImGui::SmallButton("Override #hex")) {
                applySingle(arg->value_start, arg->value_end, default_hex);
            }
        }
        ImGui::PopID();
    };

    editColorArg("fill", "Fill", "#38D9C8");
    editColorArg("stroke", "Stroke", "#9678FF");
    editColorArg("color", "Color", "#ECEFF5");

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
    if (call.fn_name == "line") {
        editCoordArg("Stroke W", call.named("width"), canvas_h, 0.2f, 0.5f, 128.0f, 3.0f);
    } else if (call.fn_name != "gradient_rect" && call.fn_name != "shader_rect") {
        editCoordArg("Stroke W", call.named("stroke_width"), canvas_h, 0.2f, 0.0f, 128.0f, 2.0f);
    }
    editCoordArg("Feather", call.named("feather"), canvas_h, 0.1f, 0.0f, 64.0f, 1.0f);
    if (call.fn_name == "gradient_rect") {
        editCoordArg("Angle", call.named("angle"), 360.0f, 0.5f, -360.0f, 360.0f, 135.0f);
    }
    if (call.fn_name == "shader_rect") {
        static constexpr const char* kPNames[4] = {"p0", "p1", "p2", "p3"};
        for (const char* pn : kPNames) {
            if (const auto* pa = call.named(pn)) {
                editCoordArg(pn, pa, 1.0f, 0.05f, -1000.0f, 1000.0f, 0.0f);
            }
        }
    }
}

bool MaslStudioView::startMp4Export(const std::string& output_mp4_path) {
    ensureEngineReady();
    if (!masl_engine_ || !masl_gl_ || !compiled_ok_) {
        status_msg_ = "Compile a valid MASL script before exporting MP4.";
        return false;
    }
    if (mp4_exporting_) cancelMp4Export();

    std::string out_path = output_mp4_path;
    if (std::filesystem::path(out_path).extension() != ".mp4") out_path += ".mp4";

    const masl_info_t info = masl_get_info(masl_engine_);
    const std::uint32_t w = std::clamp(info.width > 0u ? info.width : 1280u, 320u, 3840u);
    const std::uint32_t h = std::clamp(info.height > 0u ? info.height : 720u, 180u, 2160u);
    const float fps = std::clamp(info.fps > 0.0f ? info.fps : 60.0f, 1.0f, 120.0f);
    const float dur = std::max(0.25f, info.total_duration_sec);

    if (w != gl_w_ || h != gl_h_) {
        masl_gl_resize(masl_gl_, w, h);
        gl_w_ = w;
        gl_h_ = h;
    }
    masl_gl_sync_assets(masl_gl_, masl_engine_);

    melovio::engine::VideoExportConfig cfg{};
    cfg.output_mp4 = out_path;
    cfg.width = w;
    cfg.height = h;
    cfg.fps = fps;
    cfg.metadata = project_.export_metadata;

    if (mp4_include_audio_) {
        const char* masl_audio = masl_get_audio_path(masl_engine_);
        std::error_code ec;
        if (masl_audio && masl_audio[0] != '\0' && std::filesystem::exists(masl_audio, ec)) {
            cfg.audio_path = masl_audio;
        } else if (!project_.tracks.empty()) {
            const std::filesystem::path tmp_wav = std::filesystem::path(out_path).replace_extension(".tmp_audio.wav");
            melovio::engine::ExportOptions eopt{};
            eopt.output_path = tmp_wav.string();
            eopt.sample_rate = 48000u;
            eopt.bit_depth = 16;
            eopt.apply_mastering = false;
            std::string aerr;
            if (melovio::engine::OfflineExporter::exportSync(project_, eopt, nullptr, &aerr)) {
                cfg.audio_path = tmp_wav.string();
                cfg.delete_audio_on_close = true;
            }
        }
    }

    std::string err;
    if (!mp4_pipe_.open(cfg, err)) {
        status_msg_ = "MP4 export failed: " + err;
        return false;
    }

    mp4_rgba_buf_.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
    mp4_output_path_ = out_path;
    mp4_fps_ = fps;
    mp4_frame_idx_ = 0u;
    mp4_total_frames_ = std::max<std::uint32_t>(1u, static_cast<std::uint32_t>(std::ceil(dur * fps)));
    mp4_exporting_ = true;
    status_msg_ = "Exporting MP4 (" + std::to_string(mp4_total_frames_) + " frames)...";
    return true;
}

void MaslStudioView::stepMp4Export() {
    if (!mp4_exporting_ || !masl_engine_ || !masl_gl_) return;

    std::string err;
    constexpr int kFramesPerTick = 6;
    for (int b = 0; b < kFramesPerTick && mp4_frame_idx_ < mp4_total_frames_; ++b) {
        const float t = static_cast<float>(mp4_frame_idx_) / mp4_fps_;
        const void* pkt = masl_eval_frame(masl_engine_, t);
        if (pkt) masl_gl_render(masl_gl_, pkt);

        if (mp4_frame_idx_ == 0u) {
            if (!masl_gl_readback_rgba_pipelined(masl_gl_, nullptr, true, false)) {
                err = "GL pipelined readback failed on frame 0";
                break;
            }
        } else {
            if (!masl_gl_readback_rgba_pipelined(masl_gl_, mp4_rgba_buf_.data(), true, true)) {
                err = "GL pipelined readback failed";
                break;
            }
            if (!mp4_pipe_.writeRgbaFrame(mp4_rgba_buf_.data(), mp4_rgba_buf_.size(), err)) break;
        }
        ++mp4_frame_idx_;
    }

    if (!err.empty()) {
        std::string close_err;
        mp4_pipe_.close(close_err);
        mp4_exporting_ = false;
        status_msg_ = "MP4 export error: " + err;
        restoreGlStateAfterMasl();
        return;
    }

    if (mp4_frame_idx_ >= mp4_total_frames_) {
        if (masl_gl_readback_rgba_pipelined(masl_gl_, mp4_rgba_buf_.data(), false, true)) {
            mp4_pipe_.writeRgbaFrame(mp4_rgba_buf_.data(), mp4_rgba_buf_.size(), err);
        }
        std::string close_err;
        const bool ok = mp4_pipe_.close(close_err);
        mp4_exporting_ = false;
        if (ok && err.empty()) {
            status_msg_ = "Exported MP4: " + std::filesystem::path(mp4_output_path_).filename().string();
        } else {
            status_msg_ = "MP4 export failed: " + (!err.empty() ? err : close_err);
        }
    }
    restoreGlStateAfterMasl();
}

void MaslStudioView::cancelMp4Export() {
    if (!mp4_exporting_ && !mp4_pipe_.isOpen()) return;
    std::string ignored;
    mp4_pipe_.close(ignored);
    mp4_exporting_ = false;
    status_msg_ = "MP4 export cancelled.";
}

void MaslStudioView::renderMaslTimeline(float eval_t, float max_dur, std::uint32_t sr, MaslStudioActions& actions) {
    if (!ImGui::Begin("MASL Timeline")) {
        ImGui::End();
        return;
    }

    if (tabs_.empty()) {
        ImGui::TextDisabled("No script open.");
        ImGui::End();
        return;
    }
    entry_tab_ = std::clamp(entry_tab_, 0, static_cast<int>(tabs_.size()) - 1);
    auto& entry = tabs_[static_cast<std::size_t>(entry_tab_)];

    auto seekTo = [&](float t_sec) {
        const float clamped = std::max(0.0f, t_sec);
        manual_time_sec_ = clamped;
        const double audio_t = std::max(0.0, static_cast<double>(clamped) - project_.masl.time_offset_sec);
        engine_.seekSamples(static_cast<std::uint64_t>(std::llround(audio_t * static_cast<double>(sr))));
    };

    const float bpm = static_cast<float>(std::max(20.0, project_.bpm));
    const float beat_sec = 60.0f / bpm;
    auto maybeSnapBeat = [&](float t) -> float {
        if (!timeline_snap_beat_ || beat_sec <= 0.001f) return std::max(0.0f, t);
        return std::max(0.0f, std::round(t / beat_sec) * beat_sec);
    };

    // ==================== TOOLBAR ====================
    auto modeBtn = [&](const char* lbl, int mode) {
        const bool active = (timeline_mode_ == mode);
        if (active) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.38f, 0.30f, 0.68f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.46f, 0.37f, 0.78f, 1.0f));
        }
        if (ImGui::SmallButton(lbl)) timeline_mode_ = mode;
        if (active) ImGui::PopStyleColor(2);
    };
    modeBtn("Dope Sheet", 0);
    ImGui::SameLine(0.0f, 4.0f);
    modeBtn("Curves", 1);

    ImGui::SameLine(0.0f, 10.0f);
    if (ImGui::SmallButton("+ Shot")) {
        const auto cur_shots = melovio::state::parseMaslShots(entry.text);
        const std::string sname = "shot_" + std::to_string(cur_shots.size() + 1u);
        if (melovio::state::appendMaslShot(entry.text, sname, 2.0f)) {
            entry.dirty = true;
            compileCurrentScript();
        }
    }
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGui::SmallButton("+ Keyframes")) {
        const auto cur_kfs = melovio::state::parseMaslKeyframeTracks(entry.text);
        const std::string vname = "kf_" + std::to_string(cur_kfs.size() + 1u);
        if (melovio::state::insertStarterKeyframeTrack(entry.text, vname, activeShotNameAt(eval_t)).inserted) {
            entry.dirty = true;
            selected_kf_track_ = static_cast<int>(cur_kfs.size());
            selected_bezier_idx_ = -1;
            selected_kf_stop_ = 0;
            compileCurrentScript();
        }
    }
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGui::SmallButton("+ Bezier")) {
        const auto cur_bz = melovio::state::parseMaslBezierCalls(entry.text);
        const std::string vname = "curve_" + std::to_string(cur_bz.size() + 1u);
        if (melovio::state::insertStarterBezier(entry.text, vname, activeShotNameAt(eval_t)).inserted) {
            entry.dirty = true;
            selected_bezier_idx_ = static_cast<int>(cur_bz.size());
            timeline_mode_ = 1;
            compileCurrentScript();
        }
    }

    ImGui::SameLine(0.0f, 12.0f);
    ImGui::Checkbox("Snap Beat", &timeline_snap_beat_);
    ImGui::SameLine(0.0f, 6.0f);
    ImGui::TextDisabled("%.0f BPM", bpm);

    ImGui::SameLine(0.0f, 14.0f);
    if (mp4_exporting_) {
        const float prog = (mp4_total_frames_ > 0u)
            ? static_cast<float>(mp4_frame_idx_) / static_cast<float>(mp4_total_frames_)
            : 0.0f;
        char pbuf[64];
        std::snprintf(pbuf, sizeof(pbuf), "Exporting %u/%u", mp4_frame_idx_, mp4_total_frames_);
        ImGui::ProgressBar(prog, ImVec2(150.0f, 18.0f), pbuf);
        ImGui::SameLine(0.0f, 4.0f);
        if (ImGui::SmallButton("Cancel")) cancelMp4Export();
    } else {
        ImGui::Checkbox("Audio", &mp4_include_audio_);
        hint("Mux script audio track (or project mixdown) into MP4");
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.122f, 0.431f, 0.416f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.157f, 0.537f, 0.518f, 1.0f));
        if (ImGui::SmallButton("Export MP4...")) actions.request_export_mp4 = true;
        ImGui::PopStyleColor(2);
    }
    ImGui::Separator();

    const auto shots = melovio::state::parseMaslShots(entry.text);
    const auto kf_tracks = melovio::state::parseMaslKeyframeTracks(entry.text);
    const auto bezier_calls = melovio::state::parseMaslBezierCalls(entry.text);

    float total_t = std::max(1.0f, max_dur);
    if (!shots.empty()) {
        const auto& last = shots.back();
        total_t = std::max(total_t, last.start_sec + last.duration_sec);
    }
    const auto& ease_names = melovio::state::maslEaseNames();

    auto renderSelectedStopBar = [&](int t_idx, int s_idx) {
        if (t_idx < 0 || static_cast<std::size_t>(t_idx) >= kf_tracks.size()) return;
        const auto& tr = kf_tracks[static_cast<std::size_t>(t_idx)];
        if (s_idx < 0 || static_cast<std::size_t>(s_idx) >= tr.stops.size()) return;
        auto stops = tr.stops;
        auto& st = stops[static_cast<std::size_t>(s_idx)];
        ImGui::Separator();
        ImGui::TextColored(melovio::app::palette::kAccentKeyframe, "%s[%d]", tr.label.c_str(), s_idx);
        ImGui::SameLine(0.0f, 8.0f);
        ImGui::SetNextItemWidth(78.0f);
        bool mod = ImGui::DragFloat("Time (s)##kf_t", &st.time_sec, 0.02f, 0.0f, 3600.0f, "%.2fs");
        ImGui::SameLine(0.0f, 8.0f);
        ImGui::SetNextItemWidth(78.0f);
        mod |= ImGui::DragFloat("Value##kf_v", &st.value, 0.1f, -10000.0f, 10000.0f, "%.2f");
        if (s_idx > 0) {
            ImGui::SameLine(0.0f, 8.0f);
            ImGui::SetNextItemWidth(116.0f);
            if (ImGui::BeginCombo("Ease##kf_e", st.ease.c_str())) {
                for (const char* en : ease_names) {
                    const bool sel = (st.ease == en);
                    if (ImGui::Selectable(en, sel)) {
                        st.ease = en;
                        mod = true;
                    }
                    if (sel) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
        }
        if (stops.size() > 2u) {
            ImGui::SameLine(0.0f, 8.0f);
            if (ImGui::SmallButton("Delete Stop")) {
                stops.erase(stops.begin() + s_idx);
                if (melovio::state::patchMaslKeyframeTrack(entry.text, tr, std::move(stops))) {
                    entry.dirty = true;
                    selected_kf_stop_ = std::max(0, s_idx - 1);
                    compileCurrentScript();
                }
                return;
            }
        }
        if (mod && melovio::state::patchMaslKeyframeTrack(entry.text, tr, std::move(stops))) {
            entry.dirty = true;
            compileCurrentScript();
        }
    };

    if (timeline_mode_ == 0) {
        // ==================== DOPE SHEET MODE ====================
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const float gutter_w = 138.0f;
        const float footer_h = (selected_kf_stop_ >= 0 && selected_kf_track_ >= 0 &&
                                static_cast<std::size_t>(selected_kf_track_) < kf_tracks.size()) ? 32.0f : 0.0f;
        const float body_h = std::max(92.0f, avail.y - footer_h - 2.0f);
        const float canvas_w = std::max(120.0f, avail.x - gutter_w - 4.0f);

        ImGui::BeginChild("##MaslDopeBody", ImVec2(avail.x, body_h), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar);
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 tl_p0(origin.x + gutter_w + 4.0f, origin.y);
        const ImVec2 tl_p1(tl_p0.x + canvas_w, origin.y + body_h);
        const float ruler_h = 22.0f;
        const float shot_y0 = tl_p0.y + ruler_h + 6.0f;
        const float shot_y1 = shot_y0 + 34.0f;
        const float kf_row_h = 24.0f;

        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(origin, ImVec2(origin.x + gutter_w, origin.y + body_h), IM_COL32(19, 21, 27, 255), 4.0f);
        dl->AddRectFilled(tl_p0, tl_p1, IM_COL32(15, 17, 22, 255), 4.0f);
        dl->AddRect(tl_p0, tl_p1, IM_COL32(42, 46, 57, 220), 4.0f);
        dl->AddRectFilled(tl_p0, ImVec2(tl_p1.x, tl_p0.y + ruler_h), IM_COL32(22, 25, 33, 255), 4.0f);

        // Gutter labels
        dl->AddText(ImVec2(origin.x + 8.0f, origin.y + 4.0f), IM_COL32(138, 146, 166, 220), "TIMELINE");
        dl->AddText(ImVec2(origin.x + 8.0f, shot_y0 + 9.0f), IM_COL32(210, 216, 230, 240), "Shots");

        // Beat grid & time ruler
        if (beat_sec >= 0.08f && (total_t / beat_sec) <= 400.0f) {
            for (float bt = 0.0f; bt <= total_t + 0.001f; bt += beat_sec) {
                const float bx = tl_p0.x + (bt / total_t) * canvas_w;
                dl->AddLine(ImVec2(bx, tl_p0.y + ruler_h), ImVec2(bx, tl_p1.y), IM_COL32(242, 184, 75, 22));
            }
        }
        const float step_s = (total_t <= 10.0f) ? 1.0f : (total_t <= 30.0f ? 2.0f : 5.0f);
        for (float t = 0.0f; t <= total_t + 0.001f; t += step_s) {
            const float x = tl_p0.x + (t / total_t) * canvas_w;
            dl->AddLine(ImVec2(x, tl_p0.y + ruler_h - 8.0f), ImVec2(x, tl_p1.y), IM_COL32(55, 62, 78, 95));
            char lbl[24];
            std::snprintf(lbl, sizeof(lbl), "%.0fs", t);
            dl->AddText(ImVec2(x + 3.0f, tl_p0.y + 3.0f), IM_COL32(138, 146, 166, 220), lbl);
        }

        // Single interactive overlay for ruler scrub + shot bars/trim + keyframe diamonds
        ImGui::SetCursorScreenPos(tl_p0);
        ImGui::InvisibleButton("##MaslDopeInteract", ImVec2(canvas_w, body_h));
        const ImGuiIO& io = ImGui::GetIO();
        const bool any_hovered = ImGui::IsItemHovered();
        const bool clicked_l = ImGui::IsItemClicked(ImGuiMouseButton_Left);
        const bool clicked_r = ImGui::IsItemClicked(ImGuiMouseButton_Right);
        int ctx_shot_idx = -1;

        auto timeToX = [&](float t) -> float { return tl_p0.x + (t / total_t) * canvas_w; };
        auto xToTime = [&](float x) -> float { return std::clamp((x - tl_p0.x) / canvas_w, 0.0f, 1.0f) * total_t; };

        // Draw Shots lane
        for (std::size_t i = 0u; i < shots.size(); ++i) {
            const auto& sh = shots[i];
            const float sx0 = timeToX(sh.start_sec) + 1.0f;
            const float sx1 = std::max(sx0 + 10.0f, timeToX(sh.start_sec + sh.duration_sec) - 1.0f);
            const bool inside = (eval_t >= sh.start_sec && eval_t < sh.start_sec + sh.duration_sec);
            const ImU32 fill = inside ? IM_COL32(150, 120, 255, 95) : IM_COL32(56, 217, 200, 48);
            const ImU32 bord = inside ? IM_COL32(150, 120, 255, 220) : IM_COL32(56, 217, 200, 160);
            dl->AddRectFilled(ImVec2(sx0, shot_y0), ImVec2(sx1, shot_y1), fill, 4.0f);
            dl->AddRect(ImVec2(sx0, shot_y0), ImVec2(sx1, shot_y1), bord, 4.0f);
            // Right trim edge highlight
            const bool hover_trim = any_hovered && io.MousePos.y >= shot_y0 && io.MousePos.y <= shot_y1 &&
                                    std::fabs(io.MousePos.x - sx1) <= 7.0f;
            if (hover_trim || drag_shot_trim_idx_ == static_cast<int>(i)) {
                dl->AddRectFilled(ImVec2(sx1 - 5.0f, shot_y0 + 1.0f), ImVec2(sx1, shot_y1 - 1.0f),
                                  ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentKeyframe), 2.0f);
            }
            if (sx1 - sx0 > 40.0f) {
                char slbl[96];
                std::snprintf(slbl, sizeof(slbl), "%s · %.1fs", sh.name.c_str(), sh.duration_sec);
                dl->AddText(ImVec2(sx0 + 6.0f, shot_y0 + 9.0f), IM_COL32(236, 239, 245, 240), slbl);
            }
            if (clicked_l && hover_trim) {
                drag_shot_trim_idx_ = static_cast<int>(i);
                drag_shot_start_dur_ = sh.duration_sec;
                drag_start_mouse_x_ = io.MousePos.x;
                timeline_drag_start_source_ = entry.text;
            } else if (clicked_l && any_hovered && io.MousePos.y >= shot_y0 && io.MousePos.y <= shot_y1 &&
                       io.MousePos.x >= sx0 && io.MousePos.x < sx1 - 7.0f) {
                seekTo(sh.start_sec);
            }
            if (clicked_r && any_hovered && io.MousePos.y >= shot_y0 && io.MousePos.y <= shot_y1 &&
                io.MousePos.x >= sx0 && io.MousePos.x <= sx1) {
                ctx_shot_idx = static_cast<int>(i);
            }
        }
        if (ctx_shot_idx >= 0) {
            ImGui::OpenPopup("##ShotContext");
            ImGui::GetStateStorage()->SetInt(ImGui::GetID("ctx_shot"), ctx_shot_idx);
        }
        if (ImGui::BeginPopup("##ShotContext")) {
            const int si = ImGui::GetStateStorage()->GetInt(ImGui::GetID("ctx_shot"), -1);
            if (si >= 0 && static_cast<std::size_t>(si) < shots.size()) {
                if (si > 0 && ImGui::MenuItem("Move Left")) {
                    if (melovio::state::swapMaslShots(entry.text, static_cast<std::size_t>(si), static_cast<std::size_t>(si - 1))) {
                        entry.dirty = true;
                        compileCurrentScript();
                    }
                }
                if (static_cast<std::size_t>(si + 1) < shots.size() && ImGui::MenuItem("Move Right")) {
                    if (melovio::state::swapMaslShots(entry.text, static_cast<std::size_t>(si), static_cast<std::size_t>(si + 1))) {
                        entry.dirty = true;
                        compileCurrentScript();
                    }
                }
                if (ImGui::MenuItem("Duplicate Shot")) {
                    if (melovio::state::duplicateMaslShot(entry.text, static_cast<std::size_t>(si))) {
                        entry.dirty = true;
                        compileCurrentScript();
                    }
                }
                if (shots.size() > 1u && ImGui::MenuItem("Delete Shot")) {
                    if (melovio::state::deleteMaslShot(entry.text, static_cast<std::size_t>(si))) {
                        entry.dirty = true;
                        compileCurrentScript();
                    }
                }
            }
            ImGui::EndPopup();
        }

        // Draw Keyframe track lanes
        for (std::size_t ti = 0u; ti < kf_tracks.size(); ++ti) {
            const auto& tr = kf_tracks[ti];
            const float ry0 = shot_y1 + 6.0f + static_cast<float>(ti) * kf_row_h;
            const float ry_mid = ry0 + kf_row_h * 0.5f;
            if (ry0 > tl_p1.y - 4.0f) break;

            const float sh_start = (tr.shot_index >= 0 && static_cast<std::size_t>(tr.shot_index) < shots.size())
                ? shots[static_cast<std::size_t>(tr.shot_index)].start_sec : 0.0f;

            dl->AddLine(ImVec2(tl_p0.x, ry0 + kf_row_h - 1.0f), ImVec2(tl_p1.x, ry0 + kf_row_h - 1.0f),
                        IM_COL32(36, 40, 50, 140));
            const bool is_sel_tr = (static_cast<int>(ti) == selected_kf_track_);
            dl->AddText(ImVec2(origin.x + 8.0f, ry0 + 4.0f),
                        is_sel_tr ? ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentKeyframe)
                                  : IM_COL32(180, 188, 206, 230),
                        tr.label.c_str());

            // Small +K button in gutter to add stop at playhead
            ImGui::SetCursorScreenPos(ImVec2(origin.x + gutter_w - 30.0f, ry0 + 2.0f));
            if (ImGui::SmallButton(("+K##addk_" + std::to_string(ti)).c_str())) {
                const float local_t = maybeSnapBeat(std::max(0.0f, eval_t - sh_start));
                const float interp_v = melovio::state::evalMaslKeyframeTrack(tr, local_t);
                auto stops = tr.stops;
                stops.push_back({local_t, interp_v, "linear"});
                if (melovio::state::patchMaslKeyframeTrack(entry.text, tr, std::move(stops))) {
                    entry.dirty = true;
                    selected_kf_track_ = static_cast<int>(ti);
                    compileCurrentScript();
                }
            }

            // Amber-Gold diamond markers
            for (std::size_t si = 0u; si < tr.stops.size(); ++si) {
                const auto& st = tr.stops[si];
                const float dx = timeToX(sh_start + st.time_sec);
                const bool sel = is_sel_tr && (selected_kf_stop_ == static_cast<int>(si));
                const float rad = sel ? 6.5f : 5.0f;
                const ImU32 fill = sel ? ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentPrimary)
                                       : ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentKeyframe);
                dl->AddQuadFilled(ImVec2(dx, ry_mid - rad), ImVec2(dx + rad, ry_mid),
                                  ImVec2(dx, ry_mid + rad), ImVec2(dx - rad, ry_mid), fill);
                dl->AddQuad(ImVec2(dx, ry_mid - rad), ImVec2(dx + rad, ry_mid),
                            ImVec2(dx, ry_mid + rad), ImVec2(dx - rad, ry_mid), IM_COL32(15, 17, 22, 240), 1.5f);
                if (clicked_l && any_hovered &&
                    std::fabs(io.MousePos.x - dx) <= 8.0f && std::fabs(io.MousePos.y - ry_mid) <= 9.0f) {
                    selected_kf_track_ = static_cast<int>(ti);
                    selected_kf_stop_ = static_cast<int>(si);
                    drag_kf_track_ = static_cast<int>(ti);
                    drag_kf_stop_ = static_cast<int>(si);
                    timeline_drag_start_source_ = entry.text;
                }
            }
        }

        // Handle active drags (from snapshot!)
        if (drag_shot_trim_idx_ >= 0) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                const float dt = ((io.MousePos.x - drag_start_mouse_x_) / canvas_w) * total_t;
                const float new_dur = std::max(0.25f, maybeSnapBeat(drag_shot_start_dur_ + dt));
                std::string patched = timeline_drag_start_source_;
                if (melovio::state::patchMaslShotDuration(patched, static_cast<std::size_t>(drag_shot_trim_idx_), new_dur)) {
                    entry.text = std::move(patched);
                    entry.dirty = true;
                    compileCurrentScript();
                }
            } else {
                drag_shot_trim_idx_ = -1;
            }
        } else if (drag_kf_track_ >= 0 && drag_kf_stop_ >= 0) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                std::string patched = timeline_drag_start_source_;
                const auto pshots = melovio::state::parseMaslShots(patched);
                const auto pkfs = melovio::state::parseMaslKeyframeTracks(patched);
                if (static_cast<std::size_t>(drag_kf_track_) < pkfs.size()) {
                    const auto& ptr = pkfs[static_cast<std::size_t>(drag_kf_track_)];
                    if (static_cast<std::size_t>(drag_kf_stop_) < ptr.stops.size()) {
                        const float sh_start = (ptr.shot_index >= 0 && static_cast<std::size_t>(ptr.shot_index) < pshots.size())
                            ? pshots[static_cast<std::size_t>(ptr.shot_index)].start_sec : 0.0f;
                        auto stops = ptr.stops;
                        stops[static_cast<std::size_t>(drag_kf_stop_)].time_sec =
                            maybeSnapBeat(std::max(0.0f, xToTime(io.MousePos.x) - sh_start));
                        if (melovio::state::patchMaslKeyframeTrack(patched, ptr, std::move(stops))) {
                            entry.text = std::move(patched);
                            entry.dirty = true;
                            compileCurrentScript();
                        }
                    }
                }
            } else {
                drag_kf_track_ = -1;
                drag_kf_stop_ = -1;
            }
        } else if (any_hovered && io.MousePos.y <= tl_p0.y + ruler_h + 4.0f && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            seekTo(maybeSnapBeat(xToTime(io.MousePos.x)));
        }

        // Playhead line
        const float px = timeToX(std::clamp(eval_t, 0.0f, total_t));
        dl->AddLine(ImVec2(px, tl_p0.y), ImVec2(px, tl_p1.y),
                    ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentPrimary), 2.0f);
        dl->AddTriangleFilled(ImVec2(px - 5.0f, tl_p0.y), ImVec2(px + 5.0f, tl_p0.y), ImVec2(px, tl_p0.y + 8.0f),
                              ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentPrimary));
        ImGui::EndChild();

        if (footer_h > 0.0f) renderSelectedStopBar(selected_kf_track_, selected_kf_stop_);
    } else {
        // ==================== CURVES MODE ====================
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const float side_w = 172.0f;
        const float footer_h = 34.0f;
        const float body_h = std::max(100.0f, avail.y - footer_h - 4.0f);

        ImGui::BeginChild("##MaslCurveList", ImVec2(side_w, body_h), ImGuiChildFlags_Borders);
        ImGui::TextColored(melovio::app::palette::kAccentKeyframe, "Keyframe Tracks");
        for (std::size_t i = 0u; i < kf_tracks.size(); ++i) {
            const bool sel = (selected_bezier_idx_ < 0 && selected_kf_track_ == static_cast<int>(i));
            if (ImGui::Selectable((kf_tracks[i].label + "##ct_" + std::to_string(i)).c_str(), sel)) {
                selected_kf_track_ = static_cast<int>(i);
                selected_bezier_idx_ = -1;
            }
        }
        ImGui::Spacing();
        ImGui::TextColored(melovio::app::palette::kAccentAnimate, "Cubic Beziers");
        for (std::size_t i = 0u; i < bezier_calls.size(); ++i) {
            const bool sel = (selected_bezier_idx_ == static_cast<int>(i));
            if (ImGui::Selectable((bezier_calls[i].label + "##cb_" + std::to_string(i)).c_str(), sel)) {
                selected_bezier_idx_ = static_cast<int>(i);
            }
        }
        if (kf_tracks.empty() && bezier_calls.empty()) {
            ImGui::TextDisabled("Click + Keyframes or + Bezier above to add a curve.");
        }
        ImGui::EndChild();

        ImGui::SameLine();
        ImGui::BeginChild("##MaslCurveCanvas", ImVec2(std::max(140.0f, avail.x - side_w - 8.0f), body_h),
                          ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar);
        const ImVec2 cp = ImGui::GetCursorScreenPos();
        const ImVec2 csz = ImGui::GetContentRegionAvail();
        const float cw = std::max(100.0f, csz.x - 4.0f);
        const float ch = std::max(80.0f, csz.y - 4.0f);
        ImGui::InvisibleButton("##CurvePlot", ImVec2(cw, ch));
        const ImGuiIO& io = ImGui::GetIO();
        const bool chov = ImGui::IsItemHovered();
        const bool cclk = ImGui::IsItemClicked(ImGuiMouseButton_Left);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float pad = 18.0f;
        const ImVec2 p0(cp.x + pad, cp.y + pad);
        const ImVec2 p1(cp.x + cw - pad, cp.y + ch - pad);
        dl->AddRectFilled(cp, ImVec2(cp.x + cw, cp.y + ch), IM_COL32(13, 15, 20, 255), 4.0f);
        dl->AddRect(p0, p1, IM_COL32(48, 54, 68, 200));

        if (selected_bezier_idx_ >= 0 && static_cast<std::size_t>(selected_bezier_idx_) < bezier_calls.size()) {
            const auto& bz = bezier_calls[static_cast<std::size_t>(selected_bezier_idx_)];
            const float y_min = -0.35f, y_max = 1.35f;
            auto toScr = [&](float u, float v) -> ImVec2 {
                return ImVec2(p0.x + u * (p1.x - p0.x), p1.y - ((v - y_min) / (y_max - y_min)) * (p1.y - p0.y));
            };
            auto fromScr = [&](ImVec2 s, float& u, float& v) {
                u = std::clamp((s.x - p0.x) / std::max(1.0f, p1.x - p0.x), 0.0f, 1.0f);
                v = std::clamp(y_min + ((p1.y - s.y) / std::max(1.0f, p1.y - p0.y)) * (y_max - y_min), -0.5f, 1.5f);
            };
            // Reference 0/1 box & diagonal
            const ImVec2 b0 = toScr(0.0f, 1.0f), b1 = toScr(1.0f, 0.0f);
            dl->AddRect(b0, b1, IM_COL32(60, 68, 86, 150));
            dl->AddLine(toScr(0.0f, 0.0f), toScr(1.0f, 1.0f), IM_COL32(90, 98, 120, 110), 1.0f);

            const ImVec2 sP0 = toScr(0.0f, 0.0f);
            const ImVec2 sP1 = toScr(bz.x1, bz.y1);
            const ImVec2 sP2 = toScr(bz.x2, bz.y2);
            const ImVec2 sP3 = toScr(1.0f, 1.0f);
            dl->AddLine(sP0, sP1, ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentAnimate), 1.5f);
            dl->AddLine(sP3, sP2, ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentKeyframe), 1.5f);

            const ImU32 mint = ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentPrimary);
            ImVec2 prev = sP0;
            for (int k = 1; k <= 48; ++k) {
                const float u = static_cast<float>(k) / 48.0f;
                const ImVec2 cur = toScr(u, melovio::state::evalCubicBezierCurve(u, bz.x1, bz.y1, bz.x2, bz.y2));
                dl->AddLine(prev, cur, mint, 2.5f);
                prev = cur;
            }
            dl->AddCircleFilled(sP1, 7.0f, ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentAnimate));
            dl->AddCircleFilled(sP2, 7.0f, ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentKeyframe));
            dl->AddText(ImVec2(sP1.x + 9.0f, sP1.y - 8.0f), IM_COL32(220, 210, 255, 240), "P1");
            dl->AddText(ImVec2(sP2.x + 9.0f, sP2.y - 8.0f), IM_COL32(255, 224, 150, 240), "P2");

            if (cclk && chov) {
                if (std::hypot(io.MousePos.x - sP1.x, io.MousePos.y - sP1.y) <= 12.0f) {
                    drag_bezier_handle_ = 1;
                    timeline_drag_start_source_ = entry.text;
                } else if (std::hypot(io.MousePos.x - sP2.x, io.MousePos.y - sP2.y) <= 12.0f) {
                    drag_bezier_handle_ = 2;
                    timeline_drag_start_source_ = entry.text;
                }
            }
            if (drag_bezier_handle_ != 0) {
                if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    float nu = 0.0f, nv = 0.0f;
                    fromScr(io.MousePos, nu, nv);
                    std::string patched = timeline_drag_start_source_;
                    const auto pbz = melovio::state::parseMaslBezierCalls(patched);
                    if (static_cast<std::size_t>(selected_bezier_idx_) < pbz.size()) {
                        const auto& b = pbz[static_cast<std::size_t>(selected_bezier_idx_)];
                        const float x1 = (drag_bezier_handle_ == 1) ? nu : b.x1;
                        const float y1 = (drag_bezier_handle_ == 1) ? nv : b.y1;
                        const float x2 = (drag_bezier_handle_ == 2) ? nu : b.x2;
                        const float y2 = (drag_bezier_handle_ == 2) ? nv : b.y2;
                        if (melovio::state::patchMaslBezierCall(patched, b, x1, y1, x2, y2)) {
                            entry.text = std::move(patched);
                            entry.dirty = true;
                            compileCurrentScript();
                        }
                    }
                } else {
                    drag_bezier_handle_ = 0;
                }
            }
            ImGui::EndChild();

            // Bezier preset pills & numeric bar
            ImGui::Separator();
            struct BzPreset { const char* name; float x1, y1, x2, y2; };
            static constexpr BzPreset kPresets[] = {
                {"Ease Out",   0.22f, 1.00f, 0.36f, 1.00f},
                {"Ease InOut", 0.45f, 0.00f, 0.55f, 1.00f},
                {"Snap",       0.12f, 0.90f, 0.16f, 1.00f},
                {"Overshoot",  0.34f, 1.40f, 0.64f, 1.00f},
                {"Linear",     0.00f, 0.00f, 1.00f, 1.00f},
            };
            for (const auto& bp : kPresets) {
                if (ImGui::SmallButton(bp.name)) {
                    if (melovio::state::patchMaslBezierCall(entry.text, bz, bp.x1, bp.y1, bp.x2, bp.y2)) {
                        entry.dirty = true;
                        compileCurrentScript();
                    }
                }
                ImGui::SameLine(0.0f, 4.0f);
            }
            ImGui::TextDisabled("P1(%.2f, %.2f) P2(%.2f, %.2f)", bz.x1, bz.y1, bz.x2, bz.y2);
        } else if (selected_kf_track_ >= 0 && static_cast<std::size_t>(selected_kf_track_) < kf_tracks.size()) {
            const auto& tr = kf_tracks[static_cast<std::size_t>(selected_kf_track_)];
            const float sh_start = (tr.shot_index >= 0 && static_cast<std::size_t>(tr.shot_index) < shots.size())
                ? shots[static_cast<std::size_t>(tr.shot_index)].start_sec : 0.0f;
            float max_t = 1.0f;
            float min_v = tr.stops.front().value, max_v = tr.stops.front().value;
            for (const auto& st : tr.stops) {
                max_t = std::max(max_t, st.time_sec);
                min_v = std::min(min_v, st.value);
                max_v = std::max(max_v, st.value);
            }
            if (max_v - min_v < 0.1f) { min_v -= 0.5f; max_v += 0.5f; }
            const float pad_v = (max_v - min_v) * 0.15f;
            min_v -= pad_v; max_v += pad_v;

            auto toScr = [&](float lt, float v) -> ImVec2 {
                return ImVec2(p0.x + (lt / max_t) * (p1.x - p0.x),
                              p1.y - ((v - min_v) / (max_v - min_v)) * (p1.y - p0.y));
            };
            auto fromScr = [&](ImVec2 s, float& lt, float& v) {
                lt = std::clamp((s.x - p0.x) / std::max(1.0f, p1.x - p0.x), 0.0f, 1.0f) * max_t;
                v = min_v + ((p1.y - s.y) / std::max(1.0f, p1.y - p0.y)) * (max_v - min_v);
            };

            const ImU32 mint = ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentPrimary);
            ImVec2 prev = toScr(0.0f, melovio::state::evalMaslKeyframeTrack(tr, 0.0f));
            for (int k = 1; k <= 80; ++k) {
                const float lt = (static_cast<float>(k) / 80.0f) * max_t;
                const ImVec2 cur = toScr(lt, melovio::state::evalMaslKeyframeTrack(tr, lt));
                dl->AddLine(prev, cur, mint, 2.2f);
                prev = cur;
            }
            const float local_play = eval_t - sh_start;
            if (local_play >= 0.0f && local_play <= max_t) {
                const float phx = toScr(local_play, min_v).x;
                dl->AddLine(ImVec2(phx, p0.y), ImVec2(phx, p1.y), IM_COL32(56, 217, 200, 120), 1.5f);
            }
            for (std::size_t si = 0u; si < tr.stops.size(); ++si) {
                const ImVec2 sp = toScr(tr.stops[si].time_sec, tr.stops[si].value);
                const bool sel = (selected_kf_stop_ == static_cast<int>(si));
                const float r = sel ? 7.0f : 5.5f;
                const ImU32 col = sel ? mint : ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentKeyframe);
                dl->AddQuadFilled(ImVec2(sp.x, sp.y - r), ImVec2(sp.x + r, sp.y),
                                  ImVec2(sp.x, sp.y + r), ImVec2(sp.x - r, sp.y), col);
                if (cclk && chov && std::hypot(io.MousePos.x - sp.x, io.MousePos.y - sp.y) <= 10.0f) {
                    selected_kf_stop_ = static_cast<int>(si);
                    drag_kf_track_ = selected_kf_track_;
                    drag_kf_stop_ = static_cast<int>(si);
                    timeline_drag_start_source_ = entry.text;
                }
            }
            if (drag_kf_track_ >= 0 && drag_kf_stop_ >= 0) {
                if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    float nlt = 0.0f, nv = 0.0f;
                    fromScr(io.MousePos, nlt, nv);
                    std::string patched = timeline_drag_start_source_;
                    const auto pkfs = melovio::state::parseMaslKeyframeTracks(patched);
                    if (static_cast<std::size_t>(drag_kf_track_) < pkfs.size()) {
                        const auto& ptr = pkfs[static_cast<std::size_t>(drag_kf_track_)];
                        if (static_cast<std::size_t>(drag_kf_stop_) < ptr.stops.size()) {
                            auto stops = ptr.stops;
                            stops[static_cast<std::size_t>(drag_kf_stop_)].time_sec = maybeSnapBeat(nlt);
                            stops[static_cast<std::size_t>(drag_kf_stop_)].value = std::round(nv * 100.0f) * 0.01f;
                            if (melovio::state::patchMaslKeyframeTrack(patched, ptr, std::move(stops))) {
                                entry.text = std::move(patched);
                                entry.dirty = true;
                                compileCurrentScript();
                            }
                        }
                    }
                } else {
                    drag_kf_track_ = -1;
                    drag_kf_stop_ = -1;
                }
            }
            ImGui::EndChild();
            renderSelectedStopBar(selected_kf_track_, selected_kf_stop_);
        } else {
            dl->AddText(ImVec2(p0.x + 12.0f, p0.y + 12.0f), IM_COL32(138, 146, 166, 220),
                        "Select a keyframes() track or cubic_bezier() curve from the left list.");
            ImGui::EndChild();
        }
    }

    ImGui::End();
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
    if (src_tab >= 0) {
        const auto& t = tabs_[static_cast<std::size_t>(src_tab)];
        src_ptr = t.text.data();
        src_len = t.text.size();
        is_scene = (tabLanguage(t) == CodeLanguage::MsScene3D);
        if (!t.path.empty()) base_dir = std::filesystem::path(t.path).parent_path().string();
        sig = "TAB:" + std::to_string(t.uid) + ":" + (is_scene ? "S" : "O") + ":" + t.text + sig;
    } else {
        sig = "STARTER" + sig;
    }

    if (sig == sdf3d_last_sig_) return;
    sdf3d_last_sig_ = std::move(sig);

    sdf3d_ok_ = masl_compile_sdf3d_preview(
        sdf3d_preview_engine_, src_ptr, src_len, is_scene,
        base_dir.empty() ? nullptr : base_dir.c_str(),
        mem_names.empty() ? nullptr : mem_names.data(),
        mem_sources.empty() ? nullptr : mem_sources.data(),
        static_cast<std::uint32_t>(mem_names.size()));
    if (sdf3d_ok_) {
        sdf3d_error_.clear();
        const char* g = masl_get_transpiled_glsl(sdf3d_preview_engine_);
        sdf3d_glsl_ = g ? g : "";
    } else {
        const char* e = masl_get_error(sdf3d_preview_engine_);
        sdf3d_error_ = e ? e : "Unknown 3D SDF compilation error";
    }
}

void MaslStudioView::render3DViewport(float eval_t) {
    if (!ImGui::Begin("MASL 3D Viewport")) {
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
    auto shadeBtn = [&](const char* lbl, int mode) {
        const bool active = (cam3d_shading_ == mode);
        if (active) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.42f, 0.72f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.28f, 0.50f, 0.84f, 1.0f));
        }
        if (ImGui::SmallButton(lbl)) cam3d_shading_ = mode;
        if (active) ImGui::PopStyleColor(2);
    };
    shadeBtn("Lit", 0);
    ImGui::SameLine(0.0f, 3.0f);
    shadeBtn("Normals", 1);
    ImGui::SameLine(0.0f, 3.0f);
    shadeBtn("Clay", 2);

    ImGui::SameLine(0.0f, 10.0f);
    ImGui::Checkbox("Grid", &cam3d_show_grid_);
    ImGui::SameLine(0.0f, 8.0f);
    ImGui::Checkbox("Animate", &cam3d_animate_);
    ImGui::SameLine(0.0f, 8.0f);
    if (ImGui::SmallButton("Reset Cam")) {
        cam3d_yaw_ = 0.55f;
        cam3d_pitch_ = 0.32f;
        cam3d_dist_ = 4.6f;
        cam3d_target_[0] = 0.0f; cam3d_target_[1] = 0.35f; cam3d_target_[2] = 0.0f;
        cam3d_fov_ = 50.0f;
    }
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGui::SmallButton("Copy camera3d")) {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "camera3d main { pos: (%.2f, %.2f, %.2f), target: (%.2f, %.2f, %.2f), fov: %.0f }",
                      cam_pos[0], cam_pos[1], cam_pos[2],
                      cam3d_target_[0], cam3d_target_[1], cam3d_target_[2], cam3d_fov_);
        ImGui::SetClipboardText(buf);
        status_msg_ = "Copied camera3d block to clipboard";
    }
    ImGui::SameLine(0.0f, 10.0f);
    if (ImGui::SmallButton("+ .msobj")) newTemplateTab(CodeLanguage::MsObj3D);
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGui::SmallButton("+ .msscene")) newTemplateTab(CodeLanguage::MsScene3D);

    ImGui::Separator();

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float vp_w = std::max(80.0f, avail.x);
    const float vp_h = std::max(80.0f, avail.y);

    if (!sdf3d_ok_) {
        ImGui::TextColored(melovio::app::palette::kAccentRose, "3D SDF Compile Error:");
        ImGui::TextWrapped("%s", sdf3d_error_.c_str());
        ImGui::End();
        return;
    }

    if (sdf3d_preview_engine_ && sdf3d_gl_) {
        masl_set_sdf3d_preview_camera(sdf3d_preview_engine_, cam_pos, cam3d_target_,
                                      cam3d_fov_, cam3d_show_grid_, cam3d_shading_);
        const float t_eval = cam3d_animate_ ? eval_t : 0.0f;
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
            const bool hov = ImGui::IsItemHovered();
            const ImGuiIO& io = ImGui::GetIO();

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
            dl->AddCircleFilled(triad_c, 36.0f, IM_COL32(13, 15, 20, 175));
            dl->AddCircle(triad_c, 36.0f, IM_COL32(60, 68, 86, 160));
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

            // Bottom-left camera HUD pill
            char hud[160];
            std::snprintf(hud, sizeof(hud),
                          "Pos (%.1f, %.1f, %.1f) · Target (%.1f, %.1f, %.1f) · Drag=Orbit · Shift/Right=Pan · Wheel=Zoom",
                          cam_pos[0], cam_pos[1], cam_pos[2],
                          cam3d_target_[0], cam3d_target_[1], cam3d_target_[2]);
            const ImVec2 hsz = ImGui::CalcTextSize(hud);
            const ImVec2 hp(img_min.x + 10.0f, img_max.y - hsz.y - 12.0f);
            dl->AddRectFilled(ImVec2(hp.x - 5.0f, hp.y - 3.0f), ImVec2(hp.x + hsz.x + 6.0f, hp.y + hsz.y + 3.0f),
                              IM_COL32(13, 15, 20, 185), 3.0f);
            dl->AddText(hp, IM_COL32(190, 198, 214, 235), hud);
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
    if (mp4_exporting_) {
        stepMp4Export();
    }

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

    // ==================== 1. MASL SCRIPT EDITOR ====================
    if (ImGui::Begin("MASL Script Editor")) {
        if (ImGui::Button("New")) ImGui::OpenPopup("##NewMaslPopup");
        if (ImGui::BeginPopup("##NewMaslPopup")) {
            if (ImGui::MenuItem("Starter entry script (.masl)")) {
                loadStarterTemplate();
                project_.markDirty();
            }
            if (ImGui::MenuItem("Module (.masl)")) newModuleTab();
            ImGui::Separator();
            if (ImGui::MenuItem("Shader (.mssl)")) newTemplateTab(CodeLanguage::Mssl);
            if (ImGui::MenuItem("3D SDF Object (.msobj)")) newTemplateTab(CodeLanguage::MsObj3D);
            if (ImGui::MenuItem("3D SDF Scene (.msscene)")) newTemplateTab(CodeLanguage::MsScene3D);
            ImGui::EndPopup();
        }
        flow("Open...");
        if (ImGui::Button("Open...")) actions.request_open_masl = true;
        hint("Open .masl, .mssl, .msobj, or .msscene files side by side in tabs.");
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
        if (active_tab_ != entry_tab_ && tabLanguage(tabs_[static_cast<std::size_t>(active_tab_)]) == CodeLanguage::Masl) {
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
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.122f, 0.431f, 0.416f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.157f, 0.537f, 0.518f, 1.0f));
        if (ImGui::Button("Compile")) {
            saveAllScripts();
            compileCurrentScript();
            if (!tabs_.empty()) {
                const auto& act = tabs_[static_cast<std::size_t>(std::clamp(active_tab_, 0, static_cast<int>(tabs_.size()) - 1))];
                if (tabLanguage(act) == CodeLanguage::Mssl) compileActiveMssl(act);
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
                    (i == entry_tab_ ? "[Entry] " : "") + tab.title + "###masl_tab_" + std::to_string(tab.uid);
                const bool can_close = tabs_.size() > 1u;
                if (ImGui::BeginTabItem(label.c_str(), can_close ? &keep_open : nullptr, tflags)) {
                    active_tab_ = i;
                    ImGui::EndTabItem();
                }
                if (ImGui::BeginPopupContextItem()) {
                    if (tabLanguage(tab) == CodeLanguage::Masl && ImGui::MenuItem("Set as Entry Script", nullptr, i == entry_tab_)) {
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
        const CodeLanguage cur_lang = tabLanguage(cur);
        const auto other_syms = collectOtherTabSymbols(active_tab_);

        if (cur_lang == CodeLanguage::Mssl &&
            (mssl_last_uid_ != cur.uid || (auto_compile_ && mssl_last_src_ != cur.text))) {
            compileActiveMssl(cur);
        }

        if (!cur.path.empty()) {
            ImGui::TextDisabled("[%s] %s%s", languageBadge(cur_lang), cur.path.c_str(), cur.dirty ? "*" : "");
        } else {
            ImGui::TextDisabled("[%s] (Unsaved — save to link with .mvp & resolve relative imports)%s",
                                languageBadge(cur_lang), cur.dirty ? "*" : "");
        }

        const bool is_sdf3d_tab = (cur_lang == CodeLanguage::MsObj3D || cur_lang == CodeLanguage::MsScene3D);
        const ImVec2 room = ImGui::GetContentRegionAvail();
        const float diag_h = ((cur_lang == CodeLanguage::Mssl && show_mssl_glsl_) ||
                              (is_sdf3d_tab && show_sdf3d_glsl_)) ? 196.0f : 98.0f;
        const float ed_h = std::max(120.0f, room.y - diag_h - ImGui::GetStyle().ItemSpacing.y);

        const int highlight_err = (active_tab_ == entry_tab_) ? error_line_ : 0;
        const std::string editor_id = "##MaslCodeEditor_" + std::to_string(cur.uid);
        if (cur.editor.render(editor_id.c_str(), cur.text, ImVec2(room.x, ed_h),
                              cur_lang, highlight_err, cur.too_large, other_syms)) {
            cur.dirty = true;
            if (cur_lang == CodeLanguage::Mssl) {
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
                ImGui::TextColored(melovio::app::palette::kAccentRose, "MSSL Diagnostic:");
                ImGui::TextWrapped("%s", mssl_error_.c_str());
            } else {
                ImGui::TextColored(melovio::app::palette::kAccentEmerald, "MSSL compiled OK -> GLSL 330");
                ImGui::SameLine(0.0f, 12.0f);
                if (ImGui::SmallButton(show_mssl_glsl_ ? "Hide GLSL" : "View GLSL")) show_mssl_glsl_ = !show_mssl_glsl_;
                if (!mssl_glsl_.empty()) {
                    ImGui::SameLine(0.0f, 6.0f);
                    if (ImGui::SmallButton("Copy GLSL")) ImGui::SetClipboardText(mssl_glsl_.c_str());
                }
                if (show_mssl_glsl_ && !mssl_glsl_.empty()) {
                    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.055f, 0.059f, 0.075f, 1.0f));
                    ImGui::BeginChild("##MsslGlslView", ImVec2(-1.0f, -1.0f), ImGuiChildFlags_Borders,
                                      ImGuiWindowFlags_HorizontalScrollbar);
                    ImGui::PushFont(melovio::app::codeFont());
                    ImGui::TextUnformatted(mssl_glsl_.c_str());
                    ImGui::PopFont();
                    ImGui::EndChild();
                    ImGui::PopStyleColor();
                } else {
                    ImGui::TextDisabled("Live shader preview runs in MASL Live Viewport (toggle \"Preview .mssl\").");
                }
            }
        } else if (is_sdf3d_tab) {
            if (!sdf3d_ok_) {
                ImGui::TextColored(melovio::app::palette::kAccentRose, "3D SDF Diagnostic:");
                ImGui::TextWrapped("%s", sdf3d_error_.c_str());
            } else {
                ImGui::TextColored(melovio::app::palette::kAccentEmerald, "SDF3D compiled OK -> GLSL 330 raymarcher");
                ImGui::SameLine(0.0f, 12.0f);
                if (ImGui::SmallButton(show_sdf3d_glsl_ ? "Hide GLSL" : "View GLSL")) show_sdf3d_glsl_ = !show_sdf3d_glsl_;
                if (!sdf3d_glsl_.empty()) {
                    ImGui::SameLine(0.0f, 6.0f);
                    if (ImGui::SmallButton("Copy GLSL")) ImGui::SetClipboardText(sdf3d_glsl_.c_str());
                }
                if (show_sdf3d_glsl_ && !sdf3d_glsl_.empty()) {
                    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.055f, 0.059f, 0.075f, 1.0f));
                    ImGui::BeginChild("##Sdf3dGlslView", ImVec2(-1.0f, -1.0f), ImGuiChildFlags_Borders,
                                      ImGuiWindowFlags_HorizontalScrollbar);
                    ImGui::PushFont(melovio::app::codeFont());
                    ImGui::TextUnformatted(sdf3d_glsl_.c_str());
                    ImGui::PopFont();
                    ImGui::EndChild();
                    ImGui::PopStyleColor();
                } else {
                    ImGui::TextDisabled("Orbit, pan, and zoom live in MASL 3D Viewport. Reference from .masl with scene3d(...).");
                }
            }
        } else if (!compile_error_.empty()) {
            ImGui::TextColored(melovio::app::palette::kAccentRose, "MASL Diagnostic:");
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
    if (ImGui::Begin("MASL Live Viewport")) {
        const bool is_mssl_tab = (!tabs_.empty() &&
            tabLanguage(tabs_[static_cast<std::size_t>(std::clamp(active_tab_, 0, static_cast<int>(tabs_.size()) - 1))]) == CodeLanguage::Mssl);
        const bool use_graph_preview = node_graph_.previewEnabled() && mssl_preview_engine_;
        const bool use_mssl_preview = !use_graph_preview && is_mssl_tab && preview_active_mssl_ && mssl_preview_engine_;
        const bool is_masl_stage = !use_graph_preview && !use_mssl_preview;

        // 1-click workspace preset pills
        static constexpr const char* kPresets[4] = {"Stage", "Code", "Nodes", "3D"};
        ImGui::TextDisabled("Layout:");
        for (int i = 0; i < 4; ++i) {
            ImGui::SameLine(0.0f, 4.0f);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.145f, 0.161f, 0.204f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.26f, 0.22f, 0.42f, 1.0f));
            if (ImGui::SmallButton(kPresets[i])) actions.request_animate_layout = i;
            ImGui::PopStyleColor(2);
        }
        ImGui::SameLine(0.0f, 14.0f);
        ImGui::Checkbox("Sync Audio", &sync_to_audio_);
        if (is_mssl_tab) {
            ImGui::SameLine(0.0f, 10.0f);
            ImGui::Checkbox("Preview .mssl", &preview_active_mssl_);
        }
        if (is_masl_stage) {
            ImGui::SameLine(0.0f, 10.0f);
            ImGui::Checkbox("Gizmos", &show_gizmos_);
            ImGui::SameLine(0.0f, 8.0f);
            ImGui::Checkbox("Snap", &snap_to_grid_);
            hint("Snap drag/resize to 10px grid (also hold Shift while dragging)");
        }
        ImGui::SameLine(0.0f, 10.0f);
        ImGui::SetNextItemWidth(76.0f);
        float off_f = static_cast<float>(project_.masl.time_offset_sec);
        if (ImGui::DragFloat("Offset", &off_f, 0.02f, -60.0f, 60.0f, "%.2fs")) {
            project_.masl.time_offset_sec = static_cast<double>(off_f);
            project_.markDirty();
        }
        if (!sync_to_audio_) {
            ImGui::SameLine(0.0f, 10.0f);
            ImGui::SetNextItemWidth(150.0f);
            melovio::ui::sliderFloat("Time", &manual_time_sec_, 0.0f, max_dur, "%.2fs");
        } else {
            ImGui::SameLine(0.0f, 10.0f);
            ImGui::TextDisabled("%.2fs / %.2fs", eval_t, max_dur);
        }

        ImGui::Separator();

        if (use_graph_preview && graph_preview_dirty_) {
            compileGraphMsslPreview();
        }
        masl_engine_t* active_eng = (use_graph_preview || use_mssl_preview) ? mssl_preview_engine_ : masl_engine_;
        const bool can_render = use_graph_preview ? graph_mssl_ok_
                              : (use_mssl_preview ? mssl_ok_ : compiled_ok_);

        if (use_graph_preview) {
            ImGui::TextColored(melovio::app::palette::kAccentAnimate, "Previewing .msvsm graph");
            ImGui::SameLine(0.0f, 8.0f);
            if (ImGui::SmallButton("Stop")) node_graph_.setPreviewEnabled(false);
            if (!graph_mssl_ok_ && !graph_mssl_error_.empty()) {
                ImGui::SameLine(0.0f, 8.0f);
                ImGui::TextColored(melovio::app::palette::kAccentRose, "%s", graph_mssl_error_.c_str());
            }
        }

        if (active_eng && masl_gl_ && can_render) {
            const void* pkt = masl_eval_frame(active_eng, eval_t);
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
                    const ImVec2 img_max = ImGui::GetItemRectMax();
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
                            dl->AddRectFilled(g0, g1, IM_COL32(56, 217, 200, 32), 4.0f);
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
                                        const std::string code = melovio::state::formatMaslPreset(
                                            static_cast<std::size_t>(idx), mouse_c.x, mouse_c.y, cw, ch);
                                        insertPresetIntoEntry(code);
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

                    // Hover, click picking, and 2D gizmo overlays
                    if (show_gizmos_) {
                        auto pointInBox = [](ImVec2 p, const float b[4], float pad) -> bool {
                            return p.x >= b[0] - pad && p.x <= b[2] + pad &&
                                   p.y >= b[1] - pad && p.y <= b[3] + pad;
                        };
                        auto hitHandle = [&](ImVec2 sp) -> bool {
                            return std::fabs(io.MousePos.x - sp.x) <= 9.0f &&
                                   std::fabs(io.MousePos.y - sp.y) <= 9.0f;
                        };
                        auto drawSquareHandle = [&](ImVec2 sp, ImU32 col) {
                            dl->AddRectFilled(ImVec2(sp.x - 5.0f, sp.y - 5.0f), ImVec2(sp.x + 5.0f, sp.y + 5.0f),
                                              IM_COL32(19, 20, 24, 240), 1.5f);
                            dl->AddRect(ImVec2(sp.x - 5.0f, sp.y - 5.0f), ImVec2(sp.x + 5.0f, sp.y + 5.0f),
                                        col, 1.5f, 0, 1.8f);
                        };

                        const int et = std::clamp(entry_tab_, 0, static_cast<int>(tabs_.size()) - 1);
                        const std::string& entry_src = tabs_[static_cast<std::size_t>(et)].text;

                        const ViewportPickItem* sel_item = nullptr;
                        for (const auto& it : frame_pick_items_) {
                            if (it.source_line == selected_source_line_) {
                                sel_item = &it;
                                break;
                            }
                        }

                        // Compute handles for currently selected item
                        struct HandlePt { GizmoHandle h; ImVec2 sp; };
                        std::vector<HandlePt> handles;
                        if (sel_item) {
                            const auto parsed = melovio::state::parseMaslCallAtLine(entry_src, sel_item->source_line);
                            const float bx0 = sel_item->bbox[0], by0 = sel_item->bbox[1];
                            const float bx1 = sel_item->bbox[2], by1 = sel_item->bbox[3];
                            if (parsed.valid && parsed.fn_name == "circle") {
                                const float cx = (bx0 + bx1) * 0.5f;
                                const float cy = (by0 + by1) * 0.5f;
                                handles.push_back({GizmoHandle::CircleRadius, toScreen(bx1, cy)});
                                const ImVec2 cs = toScreen(cx, cy);
                                const ImU32 mint = ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentPrimary);
                                dl->AddLine(ImVec2(cs.x - 7.0f, cs.y), ImVec2(cs.x + 7.0f, cs.y), mint, 1.5f);
                                dl->AddLine(ImVec2(cs.x, cs.y - 7.0f), ImVec2(cs.x, cs.y + 7.0f), mint, 1.5f);
                            } else if (parsed.valid && parsed.fn_name == "line") {
                                auto evalP = [&](const melovio::state::MaslParsedArg* a, float dim, float fb) {
                                    if (!a) return fb;
                                    if (a->is_numeric) return a->numeric_val;
                                    if (a->is_dim_ratio) return a->dim_ratio * dim;
                                    return fb;
                                };
                                const float lx0 = evalP(parsed.positional(0), cw, bx0);
                                const float ly0 = evalP(parsed.positional(1), ch, by0);
                                const float lx1 = evalP(parsed.positional(2), cw, bx1);
                                const float ly1 = evalP(parsed.positional(3), ch, by1);
                                handles.push_back({GizmoHandle::LineP0, toScreen(lx0, ly0)});
                                handles.push_back({GizmoHandle::LineP1, toScreen(lx1, ly1)});
                            } else if (parsed.valid && parsed.fn_name == "text") {
                                handles.push_back({GizmoHandle::ResizeSE, toScreen(bx1, by1)});
                            } else {
                                handles.push_back({GizmoHandle::ResizeNW, toScreen(bx0, by0)});
                                handles.push_back({GizmoHandle::ResizeNE, toScreen(bx1, by0)});
                                handles.push_back({GizmoHandle::ResizeSW, toScreen(bx0, by1)});
                                handles.push_back({GizmoHandle::ResizeSE, toScreen(bx1, by1)});
                            }
                        }

                        // Click handling (handles first, then topmost item)
                        if (vp_clicked) {
                            GizmoHandle hit_h = GizmoHandle::None;
                            for (const auto& hp : handles) {
                                if (hitHandle(hp.sp)) {
                                    hit_h = hp.h;
                                    break;
                                }
                            }
                            if (hit_h != GizmoHandle::None && sel_item) {
                                active_gizmo_ = hit_h;
                                gizmo_drag_start_canvas_ = mouse_c;
                                std::memcpy(gizmo_start_bbox_, sel_item->bbox, sizeof(gizmo_start_bbox_));
                                gizmo_start_source_ = entry_src;
                                gizmo_drag_moved_ = false;
                            } else {
                                const ViewportPickItem* picked = nullptr;
                                for (auto it = frame_pick_items_.rbegin(); it != frame_pick_items_.rend(); ++it) {
                                    if (pointInBox(mouse_c, it->bbox, 6.0f / std::max(0.1f, sx))) {
                                        picked = &(*it);
                                        break;
                                    }
                                }
                                if (picked) {
                                    selected_source_line_ = picked->source_line;
                                    active_gizmo_ = GizmoHandle::Move;
                                    gizmo_drag_start_canvas_ = mouse_c;
                                    std::memcpy(gizmo_start_bbox_, picked->bbox, sizeof(gizmo_start_bbox_));
                                    gizmo_start_source_ = entry_src;
                                    gizmo_drag_moved_ = false;
                                } else {
                                    selected_source_line_ = 0;
                                    active_gizmo_ = GizmoHandle::None;
                                }
                            }
                        }

                        // Active gizmo drag
                        if (active_gizmo_ != GizmoHandle::None) {
                            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                                const float dist = std::hypot(mouse_c.x - gizmo_drag_start_canvas_.x,
                                                              mouse_c.y - gizmo_drag_start_canvas_.y);
                                if (gizmo_drag_moved_ || dist > 1.5f) {
                                    gizmo_drag_moved_ = true;
                                    applyGizmoDrag(mouse_c, cw, ch, snap_to_grid_ || io.KeyShift);
                                }
                            } else {
                                active_gizmo_ = GizmoHandle::None;
                                gizmo_drag_moved_ = false;
                            }
                        }

                        // Hover highlight (when not dragging)
                        if (vp_hovered && active_gizmo_ == GizmoHandle::None) {
                            for (auto it = frame_pick_items_.rbegin(); it != frame_pick_items_.rend(); ++it) {
                                if (pointInBox(mouse_c, it->bbox, 6.0f / std::max(0.1f, sx))) {
                                    if (it->source_line != selected_source_line_) {
                                        const ImVec2 h0 = toScreen(it->bbox[0], it->bbox[1]);
                                        const ImVec2 h1 = toScreen(it->bbox[2], it->bbox[3]);
                                        const ImU32 violet = ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentAnimate);
                                        dl->AddRect(h0, h1, violet, 2.0f, 0, 1.5f);
                                        char lbl[64];
                                        std::snprintf(lbl, sizeof(lbl), "%s · L%d", it->label.c_str(), it->source_line);
                                        dl->AddText(ImVec2(h0.x + 2.0f, std::max(img_min.y, h0.y - 16.0f)), violet, lbl);
                                    }
                                    break;
                                }
                            }
                        }

                        // Selection box, header pill & handles
                        if (sel_item) {
                            const ImVec2 s0 = toScreen(sel_item->bbox[0], sel_item->bbox[1]);
                            const ImVec2 s1 = toScreen(sel_item->bbox[2], sel_item->bbox[3]);
                            const ImU32 mint = ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentPrimary);
                            dl->AddRectFilled(s0, s1, IM_COL32(56, 217, 200, 18), 2.0f);
                            dl->AddRect(s0, s1, mint, 2.0f, 0, 2.0f);
                            char pill[64];
                            std::snprintf(pill, sizeof(pill), "%s · L%d", sel_item->label.c_str(), sel_item->source_line);
                            const ImVec2 ts = ImGui::CalcTextSize(pill);
                            const ImVec2 pill_pos(s0.x, std::max(img_min.y + 2.0f, s0.y - ts.y - 6.0f));
                            dl->AddRectFilled(pill_pos, ImVec2(pill_pos.x + ts.x + 10.0f, pill_pos.y + ts.y + 4.0f),
                                              IM_COL32(19, 20, 24, 235), 3.0f);
                            dl->AddRect(pill_pos, ImVec2(pill_pos.x + ts.x + 10.0f, pill_pos.y + ts.y + 4.0f), mint, 3.0f);
                            dl->AddText(ImVec2(pill_pos.x + 5.0f, pill_pos.y + 2.0f), mint, pill);
                            for (const auto& hp : handles) drawSquareHandle(hp.sp, mint);
                        }

                        // Keyboard shortcuts while viewport is focused/hovered and not typing in text inputs
                        if (selected_source_line_ > 0 && !io.WantTextInput &&
                            (vp_hovered || ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows))) {
                            if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                                selected_source_line_ = 0;
                                active_gizmo_ = GizmoHandle::None;
                            } else if (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace)) {
                                auto& entry = tabs_[static_cast<std::size_t>(et)];
                                if (melovio::state::deleteMaslCallAtLine(entry.text, selected_source_line_)) {
                                    entry.dirty = true;
                                    selected_source_line_ = 0;
                                    active_gizmo_ = GizmoHandle::None;
                                    compileCurrentScript();
                                }
                            } else {
                                const float step = io.KeyShift ? 10.0f : 1.0f;
                                float ndx = 0.0f, ndy = 0.0f;
                                if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow))  ndx -= step;
                                if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) ndx += step;
                                if (ImGui::IsKeyPressed(ImGuiKey_UpArrow))    ndy -= step;
                                if (ImGui::IsKeyPressed(ImGuiKey_DownArrow))  ndy += step;
                                if (ndx != 0.0f || ndy != 0.0f) nudgeSelectedElement(ndx, ndy, cw, ch);
                            }
                        }
                    }
                    // Keep cursor positioned cleanly below the viewport image for captions
                    ImGui::SetCursorScreenPos(ImVec2(img_min.x, img_max.y + ImGui::GetStyle().ItemSpacing.y));
                }
            } else {
                ImGui::TextDisabled("MASL OpenGL output texture unavailable (verify OpenGL 3.3 Core context).");
            }

            const char* cap = masl_get_active_caption(active_eng);
            if (cap && cap[0] != '\0') {
                ImGui::TextColored(melovio::app::palette::kAccentKeyframe, "Caption: %s", cap);
            }
        } else if (use_graph_preview) {
            ImGui::TextDisabled("Fix visual graph errors to preview live output.");
        } else if (use_mssl_preview) {
            ImGui::TextDisabled("Fix MSSL shader errors to preview live shader output.");
        } else {
            ImGui::TextDisabled("Fix MASL script errors to preview live animation.");
        }
    }
    ImGui::End();

    // ==================== 3. MASL REFERENCE DOCS ====================
    if (ImGui::Begin("MASL Reference Docs")) {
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
    if (ImGui::Begin("MASL Presets & Assets")) {
        if (ImGui::CollapsingHeader("Open Files", ImGuiTreeNodeFlags_DefaultOpen)) {
            for (int i = 0; i < static_cast<int>(tabs_.size()); ++i) {
                const auto& t = tabs_[static_cast<std::size_t>(i)];
                const bool sel = (i == active_tab_);
                const std::string lbl = (i == entry_tab_ ? "* " : "  ") + t.title + "##pf_" + std::to_string(t.uid);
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
        if (ImGui::CollapsingHeader("Presets (Drag to Viewport)", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::TextDisabled("Drag onto viewport to place, or click to insert:");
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
                    const std::string code = melovio::state::formatMaslPreset(i, cw * 0.5f, ch * 0.5f, cw, ch);
                    if (!tabs_.empty() && tabLanguage(tabs_[static_cast<std::size_t>(std::clamp(entry_tab_, 0, static_cast<int>(tabs_.size()) - 1))]) == CodeLanguage::Masl &&
                        active_tab_ == entry_tab_) {
                        insertPresetIntoEntry(code);
                    } else if (!tabs_.empty()) {
                        active_tab_ = std::clamp(active_tab_, 0, static_cast<int>(tabs_.size()) - 1);
                        tabs_[static_cast<std::size_t>(active_tab_)].editor.requestInsert(code + "\n");
                    }
                }
                if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
                    const int idx_i = static_cast<int>(i);
                    ImGui::SetDragDropPayload("MASL_PRESET", &idx_i, sizeof(idx_i));
                    ImGui::Text("Drop %s onto MASL Live Viewport", pr.name);
                    ImGui::EndDragDropSource();
                }
                hint(pr.description);
            }
        }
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
    if (ImGui::Begin("MASL Inspector")) {
        const float cw = static_cast<float>(std::max<std::uint32_t>(1u, info.width > 0u ? info.width : gl_w_));
        const float ch = static_cast<float>(std::max<std::uint32_t>(1u, info.height > 0u ? info.height : gl_h_));

        ImGui::TextColored(melovio::app::palette::kAccentPrimary, "Selected Element");
        ImGui::Separator();
        renderSelectedElementInspector(cw, ch);

        ImGui::Spacing();
        if (ImGui::CollapsingHeader("Frame Elements", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (frame_pick_items_.empty()) {
                ImGui::TextDisabled("No pickable draw commands in current frame.");
            } else {
                for (int i = static_cast<int>(frame_pick_items_.size()) - 1; i >= 0; --i) {
                    const auto& it = frame_pick_items_[static_cast<std::size_t>(i)];
                    char lbl[96];
                    std::snprintf(lbl, sizeof(lbl), "%s · L%d##fe_%d", it.label.c_str(), it.source_line, i);
                    if (ImGui::Selectable(lbl, it.source_line == selected_source_line_)) {
                        selected_source_line_ = it.source_line;
                    }
                }
            }
        }

        if (node_graph_.hasSelectedNode()) {
            ImGui::Spacing();
            ImGui::Separator();
            if (node_graph_.renderSelectedNodeInspector()) {
                graph_preview_dirty_ = true;
            }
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
                ImGui::Text("Format: %s", languageBadge(tabLanguage(cur)));
                ImGui::Text("Size: %zu bytes", cur.text.size());
            }
        }
    }
    ImGui::End();

    // ==================== 7. MASL NODE GRAPH (.msvsm) ====================
    if (ImGui::Begin("MASL Node Graph")) {
        const NodeGraphActions ng = node_graph_.renderCanvas();
        if (ng.request_open) actions.request_open_msvsm = true;
        if (ng.request_save_as) actions.request_save_msvsm_as = true;
        if (ng.request_eject_mssl) ejectMsslToTab(node_graph_.graphName(), node_graph_.compiledMssl());
        if (ng.graph_changed) graph_preview_dirty_ = true;
    }
    ImGui::End();

    // ==================== 8. MASL 3D VIEWPORT (.msobj / .msscene) ====================
    render3DViewport(eval_t);

    return actions;
}

} // namespace melovio::ui

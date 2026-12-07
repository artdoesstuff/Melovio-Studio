#include "MaslStudioView.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace melovio::ui {

namespace {
constexpr std::size_t kEditorBufCapacity = 262144u; // 256 KB .masl script buffer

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

constexpr const char* kStarterMaslTemplate = R"MASL(// Melovio Studio — MASL Animation Script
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
         size: 64 * U, align: center, color: ink)
    text("Audio + MASL Motion Sync", width * 0.5, height * 0.70,
         size: 26 * U, align: center, color: with_alpha(ink, 0.78))
  }
}
)MASL";
} // namespace

MaslStudioView::MaslStudioView(melovio::state::Project& project,
                               melovio::engine::EngineBridge& engine)
    : project_(project)
    , engine_(engine)
    , editor_buf_(kEditorBufCapacity, '\0') {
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

void MaslStudioView::loadStarterTemplate() {
    std::memset(editor_buf_.data(), 0, editor_buf_.size());
    std::strncpy(editor_buf_.data(), kStarterMaslTemplate, editor_buf_.size() - 1u);
    script_dirty_ = false;
    script_too_large_ = false;
    loaded_path_.clear();
    compile_error_.clear();
    initial_compile_attempted_ = false;
    status_msg_ = "Loaded starter MASL template";
    if (masl_engine_) compileCurrentScript();
}

bool MaslStudioView::compileCurrentScript() {
    initial_compile_attempted_ = true;
    ensureEngineReady();
    if (!masl_engine_) {
        compiled_ok_ = false;
        compile_error_ = "Failed to initialize MASL engine.";
        status_msg_ = "MASL engine unavailable";
        return false;
    }

    const std::size_t len = std::strlen(editor_buf_.data());
    const bool ok = !project_.masl.script_path.empty()
        ? masl_compile_with_path(masl_engine_, editor_buf_.data(), len, project_.masl.script_path.c_str())
        : masl_compile(masl_engine_, editor_buf_.data(), len);

    compiled_ok_ = ok;
    if (!ok) {
        const char* err = masl_get_error(masl_engine_);
        compile_error_ = err ? err : "Unknown MASL compilation error";
        status_msg_ = "Compile failed";
        return false;
    }

    compile_error_.clear();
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

    char buf[160];
    std::snprintf(buf, sizeof(buf), "Compiled OK (%ux%u @ %.0f fps, %.2fs, %u shots)",
                  info.width, info.height, info.fps, info.total_duration_sec, info.shot_count);
    status_msg_ = buf;
    return true;
}

bool MaslStudioView::openScriptFromFile(const std::string& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        status_msg_ = "Failed to open .masl: " + path;
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    const std::string content = oss.str();

    if (content.size() >= editor_buf_.size()) {
        script_too_large_ = true;
        compiled_ok_ = false;
        compile_error_ = "Script exceeds 256 KB editor buffer limit (" +
            std::to_string(content.size() / 1024u) + " KB). Refusing to truncate to prevent data loss.";
        status_msg_ = "File too large to edit (>256 KB)";
        return false;
    }

    script_too_large_ = false;
    std::memset(editor_buf_.data(), 0, editor_buf_.size());
    std::memcpy(editor_buf_.data(), content.data(), content.size());

    project_.masl.script_path = path;
    project_.markDirty();
    loaded_path_ = path;
    script_dirty_ = false;
    compileCurrentScript();
    return true;
}

bool MaslStudioView::saveScriptToFile(const std::string& path) {
    if (script_too_large_) {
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
    const std::size_t len = std::strlen(editor_buf_.data());
    ofs.write(editor_buf_.data(), static_cast<std::streamsize>(len));
    ofs.close();
    if (!ofs) {
        status_msg_ = "Write error saving .masl: " + out_path;
        return false;
    }

    const bool path_changed = (project_.masl.script_path != out_path);
    project_.masl.script_path = out_path;
    loaded_path_ = out_path;
    script_dirty_ = false;
    if (path_changed) {
        project_.markDirty();
        compileCurrentScript(); // Re-resolve relative asset/data paths against new script directory
    }
    status_msg_ = "Saved " + std::filesystem::path(out_path).filename().string();
    return true;
}

bool MaslStudioView::saveCurrentScript() {
    if (project_.masl.script_path.empty()) return false;
    return saveScriptToFile(project_.masl.script_path);
}

void MaslStudioView::syncFromProject() {
    if (project_.masl.script_path.empty()) {
        if (!loaded_path_.empty() || script_dirty_) {
            loadStarterTemplate();
        }
        return;
    }
    if (project_.masl.script_path != loaded_path_) {
        std::error_code ec;
        if (std::filesystem::exists(project_.masl.script_path, ec)) {
            std::ifstream ifs(project_.masl.script_path, std::ios::binary);
            if (ifs) {
                std::ostringstream oss;
                oss << ifs.rdbuf();
                const std::string content = oss.str();
                if (content.size() < editor_buf_.size()) {
                    script_too_large_ = false;
                    std::memset(editor_buf_.data(), 0, editor_buf_.size());
                    std::memcpy(editor_buf_.data(), content.data(), content.size());
                    loaded_path_ = project_.masl.script_path;
                    script_dirty_ = false;
                    compileCurrentScript();
                    return;
                }
                script_too_large_ = true;
                std::memset(editor_buf_.data(), 0, editor_buf_.size());
                compiled_ok_ = false;
                compile_error_ = "Linked .masl exceeds 256 KB editor limit.";
                status_msg_ = "Linked .masl too large (>256 KB)";
                loaded_path_ = project_.masl.script_path;
                script_dirty_ = false;
                return;
            }
        }
        // Clear stale editor state when linked file is missing so previous project's script isn't shown
        std::memset(editor_buf_.data(), 0, editor_buf_.size());
        compiled_ok_ = false;
        script_dirty_ = false;
        script_too_large_ = false;
        compile_error_ = "Linked .masl file not found on disk: " + project_.masl.script_path;
        status_msg_ = "Linked .masl not found";
        loaded_path_ = project_.masl.script_path;
    }
}

MaslStudioActions MaslStudioView::render() {
    MaslStudioActions actions{};
    ensureEngineReady();

    if (!compiled_ok_ && !initial_compile_attempted_ && compile_error_.empty()) {
        compileCurrentScript();
    }

    const auto& tel = engine_.telemetry();
    const std::uint32_t sr = std::max<std::uint32_t>(1u, tel.sample_rate.load(std::memory_order_relaxed));
    const double playhead_sec =
        static_cast<double>(tel.playhead_samples.load(std::memory_order_relaxed)) / static_cast<double>(sr);

    // ==================== LEFT PANEL: MASL SCRIPT EDITOR ====================
    if (ImGui::Begin("MASL Script Editor")) {
        if (ImGui::Button("New Template")) {
            project_.masl.script_path.clear();
            project_.markDirty();
            loadStarterTemplate();
        }
        ImGui::SameLine();
        if (ImGui::Button("Open .masl...")) actions.request_open_masl = true;
        ImGui::SameLine();
        if (ImGui::Button("Save .masl")) {
            if (!saveCurrentScript()) actions.request_save_masl_as = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Save As...")) actions.request_save_masl_as = true;
        ImGui::SameLine(0.0f, 12.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.52f, 0.42f, 1.0f));
        if (ImGui::Button("Compile")) compileCurrentScript();
        ImGui::PopStyleColor();
        ImGui::SameLine();
        ImGui::Checkbox("Auto", &auto_compile_);
        ImGui::SameLine(0.0f, 12.0f);
        if (ImGui::Button("Docs")) {
            constexpr const char* kMaslDocsUrl = "https://artdoesstuff.github.io/MASL/";
            if (!SDL_OpenURL(kMaslDocsUrl)) {
                ImGui::SetClipboardText(kMaslDocsUrl);
                status_msg_ = "Copied MASL docs URL to clipboard: https://artdoesstuff.github.io/MASL/";
            }
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Open MASL documentation in browser\nhttps://artdoesstuff.github.io/MASL/");
        }

        if (!project_.masl.script_path.empty()) {
            ImGui::TextDisabled("File: %s%s",
                                std::filesystem::path(project_.masl.script_path).filename().string().c_str(),
                                script_dirty_ ? "*" : "");
        } else {
            ImGui::TextDisabled("File: (Unsaved .masl — save to link with .mvp)%s", script_dirty_ ? "*" : "");
        }

        ImGui::Separator();

        const float diag_h = 104.0f;
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const float ed_h = std::max(140.0f, avail.y - diag_h - 8.0f);

        const ImGuiInputTextFlags ed_flags =
            ImGuiInputTextFlags_AllowTabInput | (script_too_large_ ? ImGuiInputTextFlags_ReadOnly : 0);
        if (ImGui::InputTextMultiline("##MaslCodeEditor", editor_buf_.data(), editor_buf_.size(),
                                      ImVec2(-1.0f, ed_h), ed_flags)) {
            script_dirty_ = true;
            if (auto_compile_) compileCurrentScript();
        }

        // Diagnostics & Status Box
        ImGui::BeginChild("##MaslDiag", ImVec2(-1.0f, diag_h), true);
        if (!compile_error_.empty()) {
            ImGui::TextColored(ImVec4(0.96f, 0.38f, 0.38f, 1.0f), "MASL Diagnostic:");
            ImGui::TextWrapped("%s", compile_error_.c_str());
        } else {
            ImGui::TextColored(ImVec4(0.38f, 0.88f, 0.68f, 1.0f), "%s", status_msg_.c_str());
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
            ImGui::SliderFloat("Time", &manual_time_sec_, 0.0f, max_dur, "%.2fs");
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

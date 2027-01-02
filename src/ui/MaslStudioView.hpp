#pragma once

#include "../app/Studio.hpp"
#include "CodeEditor.hpp"
#include "DslDocs.hpp"
#include "EditHistory.hpp"
#include "NodeGraphView.hpp"
#include "VideoExportPanel.hpp"

#include <masl.h>

#include <array>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace melovio::ui {

struct MaslStudioActions {
    bool request_open_masl = false;
    bool request_save_masl_as = false;
    bool request_open_msvsm = false;
    bool request_save_msvsm_as = false;
    bool request_export_mp4 = false;
    int request_animate_layout = -1; ///< -1 none, 0..3 = Stage/Code/Nodes/Scene3D
};

struct MaslScriptTab {
    std::uint64_t uid = 0u;  ///< Stable ImGui widget/tab ID across reorder & close
    std::string path;        ///< Empty until saved to disk
    std::string text;
    std::string title;       ///< Tab display name
    bool dirty = false;
    bool too_large = false;
    CodeEditor editor;
};

class MaslStudioView {
public:
    explicit MaslStudioView(melovio::app::Studio& studio);
    ~MaslStudioView();

    MaslStudioView(const MaslStudioView&) = delete;
    MaslStudioView& operator=(const MaslStudioView&) = delete;

    /// Releases OpenGL resources before SDL_GL_DestroyContext is called.
    void shutdownGl();

    /// Renders both the MASL Script Editor (multi-tab + in-app docs) and MASL Live Viewport panels.
    MaslStudioActions render();

    /// Opens a .masl script from disk into a tab (or focuses it if already open).
    /// When `set_as_entry` is true, also links it as Project::masl.script_path and compiles it.
    bool openScriptFromFile(const std::string& path, bool set_as_entry = true);

    /// Opens a new empty module tab in the editor.
    void newModuleTab();

    /// Opens a new template tab for a MASL-family format (.mssl, .msobj, .msscene).
    void newTemplateTab(CodeLanguage lang);

    /// Saves the active tab to disk. If it's the entry script, links it to Project::masl.
    bool saveScriptToFile(const std::string& path);

    /// Opens / saves a `.msvsm` (Cask v1) visual shader graph.
    bool openVisualGraphFromFile(const std::string& path);
    bool saveVisualGraphToFile(const std::string& path);

    /// Opens generated `.mssl` code in a new editor tab and selects it.
    void ejectMsslToTab(const std::string& name, const std::string& mssl_src);

    /// Saves the active tab in-place if it has a path; returns false if Save As is needed.
    bool saveCurrentScript();

    /// Saves all dirty tabs that already have disk paths; returns false if any dirty tab still needs Save As.
    bool saveAllScripts();

    /// Synchronizes the editor tabs & engine when a .mvp project is loaded or created.
    void syncFromProject();

    /// Compiles the entry script tab into the MASL VM and syncs GL assets.
    bool compileCurrentScript();

    /// Opens the dialog for making a video.
    void openVideoExport();
    bool isExportingVideo() const noexcept { return export_.busy(); }

    /// Scripts and the node graph.
    bool hasUnsavedWork() const noexcept;
    /// Saves everything, asking for names one after the other. `then` runs only once all is saved.
    void saveAllThen(std::function<void()> then);
    /// The endings that fit the tab in front.
    melovio::app::FileFilters scriptFilters() const;

    bool canUndo() const noexcept { return history_.canUndo(); }
    bool canRedo() const noexcept { return history_.canRedo(); }
    void undoRedo(bool redo);

    const std::string& statusMessage() const noexcept { return status_msg_; }

private:
    void ensureEngineReady();
    void loadStarterTemplate();
    void syncProjectPaths();
    void updateTabTitle(MaslScriptTab& tab, int index);
    bool loadFileIntoTab(const std::string& path, bool make_entry, bool compile_after);
    void closeTab(int index);
    void parseErrorLine();
    int errorLineFor(const MaslScriptTab& tab, bool is_entry) const;
    void goToError();
    void stageError(const char* title, const std::string& error, const std::function<void()>& go);
    void newStarterTab();
    void watchForUndo();
    void compileActiveMssl(const MaslScriptTab& tab);
    void compileGraphMsslPreview();
    void rebuildFramePickItems();
    std::string activeShotNameAt(float eval_t) const;
    void insertPresetIntoEntry(const std::string& statement);
    void applyGizmoDrag(ImVec2 cur_canvas, float canvas_w, float canvas_h, bool snap);
    void nudgeSelectedElement(float dx, float dy, float canvas_w, float canvas_h);
    void renderSelectedElementInspector(float canvas_w, float canvas_h);
    void renderMaslTimeline(float eval_t, float max_dur, std::uint32_t sr, MaslStudioActions& actions);
    void compileSdf3DPreview();
    void render3DViewport(float eval_t);

    struct SceneCamera {
        std::array<float, 3> pos, forward, right, up;
        float fov = 50.0f;
    };
    /// Controls for what is written in an .mssl, .msobj or .msscene file. True if something was changed.
    bool renderSourceControls(MaslScriptTab& tab);
    void sourceChanged(MaslScriptTab& tab);
    /// Shows where a name is declared, in any open tab, or opens a file that the script names.
    void goToDefinition(const std::string& what);
    /// The values of the shader that a line of the script uses.
    void renderLinkedShader(const std::string& line);
    /// Marks what the scene places, with handles for the chosen one. True while the mouse is theirs.
    bool renderSceneHandles(const SceneCamera& cam, ImVec2 image_min, ImVec2 image_max);
    CodeLanguage tabLanguage(const MaslScriptTab& tab) const;
    std::vector<std::string> collectOtherTabSymbols(int exclude_tab) const;

    struct ViewportPickItem {
        int source_line = 0;
        std::uint32_t prim_type = 0u;
        float bbox[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        std::string label;
    };

    enum class GizmoHandle {
        None,
        Move,
        ResizeNW,
        ResizeNE,
        ResizeSW,
        ResizeSE,
        CircleRadius,
        LineP0,
        LineP1
    };

    melovio::app::Studio& studio_;
    melovio::state::Project& project_;
    melovio::engine::EngineBridge& engine_;
    VideoExportPanel export_;

    EditHistory history_;
    std::uint64_t typed_uid_ = 0u;      ///< the tab that was typed in last, and when
    double typed_at_ = -10.0;
    std::uint64_t closing_uid_ = 0u;    ///< a tab with changes that is to be closed

    masl_engine_t* masl_engine_ = nullptr;
    masl_engine_t* mssl_preview_engine_ = nullptr;
    masl_gl_renderer_t* masl_gl_ = nullptr;
    std::uint32_t gl_w_ = 0u;
    std::uint32_t gl_h_ = 0u;

    // Phase 5: Procedural 3D SDF preview engine & orbit camera
    masl_engine_t* sdf3d_preview_engine_ = nullptr;
    masl_gl_renderer_t* sdf3d_gl_ = nullptr;
    std::uint32_t sdf3d_gl_w_ = 0u;
    std::uint32_t sdf3d_gl_h_ = 0u;
    float cam3d_yaw_ = 0.55f;
    float cam3d_pitch_ = 0.32f;
    float cam3d_dist_ = 4.6f;
    float cam3d_target_[3] = {0.0f, 0.35f, 0.0f};
    float cam3d_fov_ = 50.0f;
    bool cam3d_show_grid_ = true;
    int cam3d_shading_ = 0; // 0 = Lit, 1 = Normals, 2 = Clay
    bool cam3d_animate_ = true;
    bool sdf3d_ok_ = false;
    bool show_sdf3d_glsl_ = false;
    std::string sdf3d_error_;
    std::string sdf3d_glsl_;
    std::string sdf3d_last_sig_;
    int sdf3d_selected_tab_ = -1;
    int sdf3d_tab_ = -1;                 ///< the file that the 3D view shows; -1 = the example
    double sdf3d_compiled_at_ = 0.0;
    int cam3d_scale_ = 2;                ///< which of the sizes that the 3D view is drawn in
    std::uint64_t selected_block_uid_ = 0u;
    int selected_block_ = -1;
    int handle_axis_ = -1;
    std::string wanted_definition_;
    std::array<float, 3> curve_range_{0.0f, 1.0f, 1.0f};     ///< lowest and highest value, and length, of the curve that is shown
    bool nodes_shown_ = false;           ///< the node graph is open, so its node is in the Inspector

    NodeGraphView node_graph_;
    bool graph_preview_dirty_ = true;
    bool graph_mssl_ok_ = false;
    std::string graph_mssl_error_;

    bool show_gizmos_ = true;
    bool snap_to_grid_ = false;
    int selected_source_line_ = 0;
    float last_eval_t_ = 0.0f;
    std::vector<ViewportPickItem> frame_pick_items_;
    GizmoHandle active_gizmo_ = GizmoHandle::None;
    ImVec2 gizmo_drag_start_canvas_{0.0f, 0.0f};
    float gizmo_start_bbox_[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    std::string gizmo_start_source_;
    bool gizmo_drag_moved_ = false;

    // Phase 4: Timeline, Dope Sheet, Curve Editor & pipelined MP4 export
    int timeline_mode_ = 0; // 0 = Dope Sheet, 1 = Curves
    bool timeline_snap_beat_ = false;
    int selected_kf_track_ = 0;
    int selected_kf_stop_ = -1;
    int selected_bezier_idx_ = -1;
    bool timeline_follow_ = true;
    bool timeline_scrub_ = false;
    float timeline_zoom_ = 1.0f;            ///< 1 = everything is seen
    float timeline_scroll_ = 0.0f;          ///< seconds at the left edge
    float timeline_row_scroll_ = 0.0f;
    std::set<std::pair<int, int>> selected_stops_;  ///< keyframes as {track, stop}
    std::set<std::pair<int, int>> drag_stops_;
    float drag_anchor_time_ = 0.0f;
    bool marquee_ = false;
    ImVec2 marquee_start_{0.0f, 0.0f};
    int context_shot_ = -1;
    int drag_shot_body_ = -1;
    bool drag_shot_moved_ = false;
    int drag_shot_trim_idx_ = -1;
    float drag_start_mouse_x_ = 0.0f;
    int drag_kf_track_ = -1;
    int drag_kf_stop_ = -1;
    int drag_bezier_handle_ = 0; // 0 = none, 1 = P1, 2 = P2
    std::string timeline_drag_start_source_;

    std::vector<MaslScriptTab> tabs_;
    int active_tab_ = 0;
    int entry_tab_ = 0;
    int pending_select_tab_ = -1;
    int untitled_counter_ = 1;
    std::uint64_t next_tab_uid_ = 1u;

    bool compiled_ok_ = false;
    bool initial_compile_attempted_ = false;
    bool auto_compile_ = true;
    bool sync_to_audio_ = true;
    bool show_docs_ = false;
    bool preview_active_mssl_ = true;
    bool mssl_ok_ = false;
    bool show_mssl_glsl_ = false;
    std::string mssl_error_;
    std::string mssl_glsl_;
    std::uint64_t mssl_last_uid_ = 0u;
    std::string mssl_last_src_;
    DslDocLang docs_lang_ = DslDocLang::Masl;
    std::string doc_search_;
    float manual_time_sec_ = 0.0f;
    const char* bring_forward_ = "";     ///< a screen to show once the tab is arranged
    int bring_forward_in_ = 0;
    std::string compile_error_;
    int error_line_ = 0;
    std::string error_file_;
    std::string status_msg_;
    std::string loaded_entry_path_;
    std::vector<std::string> imported_paths_;
};

} // namespace melovio::ui

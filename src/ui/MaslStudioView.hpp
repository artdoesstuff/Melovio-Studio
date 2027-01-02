#pragma once

#include "../app/Recovery.hpp"
#include "../app/Studio.hpp"
#include "CodeEditor.hpp"
#include "DslDocs.hpp"
#include "EditHistory.hpp"
#include "NodeGraphView.hpp"
#include "VideoExportPanel.hpp"
#include "../state/MaslArrange.hpp"
#include "../state/MaslMotion.hpp"
#include "../state/SceneEdit.hpp"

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

    /// A picture on the stage, named in the script's assets { }.
    void openPicture(const std::string& path) { addPicture(path); }

    /// Opens a new empty module tab in the editor.
    void newModuleTab();
    void newPackTab();
    /// The script of a tab as a particle pack, with its pictures inside. Says what is wrong if it can't be one.
    bool packText(const MaslScriptTab& tab, std::string& out);
    void savePackOf(std::uint64_t uid);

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
    /// Scripts and the graph that have no file yet, and putting them back after a crash.
    melovio::app::Recovery::Work unsavedWithoutFile() const;
    void restore(const melovio::app::Recovery::Work& work);
    /// Saves everything, asking for names one after the other. `then` runs only once all is saved.
    void saveAllThen(std::function<void()> then);
    /// Gives each new script and a new node graph a file of its own, beside the animation or, if that is new too, in a folder
    /// beside the project. Nothing that exists is overwritten. False = something could not be written.
    bool saveNewBeside(const std::string& project_path);
    std::string scriptName() const { return tabs_.empty() ? std::string() : tabs_[static_cast<std::size_t>(std::clamp(active_tab_, 0, static_cast<int>(tabs_.size()) - 1))].title; }
    /// The endings that fit the tab in front.
    melovio::app::FileFilters scriptFilters() const;

    bool takesSpace() const noexcept { return nodes_shown_ && node_graph_.takesSpace(); }
    bool canUndo() const noexcept { return history_.canUndo(); }
    bool canRedo() const noexcept { return history_.canRedo(); }
    void undoRedo(bool redo);

    const std::string& statusMessage() const noexcept { return status_msg_; }

private:
    struct ViewportPickItem {
        int source_line = 0;
        std::uint32_t prim_type = 0u;
        float bbox[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        float xform[6] = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
        float page[6] = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};     ///< xform without the rotation and scale of the element itself
        std::string label;
    };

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

    // Several elements at once, groups and the order of drawing (MaslStagePanel.cpp). A unit is the line of an element or group.
    MaslScriptTab& entryTab();
    void followPicked();                                            ///< keeps the selection on its lines when the text changes
    void pickUnits(std::vector<int> units);
    bool isPicked(int unit) const;
    int unitUnderMouse(int line, bool inside) const;                ///< the group that the element of a line belongs to, or the line
    bool unitBounds(int unit, float out[4]) const;
    /// Changes the script. If it doesn't work any more then, everything stays as it was and the reason is shown.
    bool editEntry(const char* what, const std::function<bool(std::string&)>& change);
    bool shiftPicked(const std::string& from, float dx, float dy, bool snap);
    void groupPicked();
    void ungroupPicked();
    void duplicatePicked();
    void deletePicked();
    void alignPicked(int how);                                      ///< 0..5: left, center, right, top, middle, bottom; 6, 7: spread out
    void renderPickedInspector(float canvas_w, float canvas_h);     ///< for a group or several elements
    void renderElementList();
    void stageKeys();

    // Animating without writing code (MaslMotionPanel.cpp).
    /// Seconds since the shot that is seen began. While the mouse is held it stays, so that a drag makes one keyframe.
    float shotTime() const;
    struct ValueRange {
        float side = 1.0f;              ///< of the canvas, for `width * 0.5`
        float speed = 1.0f, low = 0.0f, high = 0.0f;
        float now = 0.0f;               ///< what a formula gives at this moment
        float shown = 1.0f;             ///< 100 for a share that is shown in percent
        const char* format = "%.2f";
    };
    /// One number with its keyframe button. True once the script was changed: what was read from it is out of date then.
    bool valueField(const melovio::state::ParsedMaslCall& call, const melovio::state::MotionValue& value, const ValueRange& range);
    bool putValue(const melovio::state::ParsedMaslCall& call, const melovio::state::MotionValue& value, float v, bool as_key);
    bool renderElementValues(const melovio::state::ParsedMaslCall& call, const ViewportPickItem* item, float canvas_w, float canvas_h);
    void renderEffects();
    void renderEffectMenu();
    void renderStageAddMenu(float canvas_w, float canvas_h);
    void renderKeyframeMenu();
    void addPicture(const std::string& path);
    void addLyrics(const melovio::state::Track& track);
    void fitToSong();
    void scriptChanged();
    /// What a formula in a call gives at this moment.
    float formulaNow(const melovio::state::ParsedMaslCall& call, const melovio::state::MaslParsedArg& arg, float otherwise);
    void seekStage(float time_sec);

    void applyGizmoDrag(ImVec2 cur_canvas, float canvas_w, float canvas_h, bool snap);
    /// Everything that the mouse and the keys do on the stage. `scale`: pixels of the screen for one of the canvas.
    void renderStageHandles(ImVec2 image_min, ImVec2 scale, float canvas_w, float canvas_h, bool hovered, bool clicked);
    /// The code of a preset, with the shader or 3D scene that it needs.
    std::string presetCode(std::size_t preset, float x, float y, float canvas_w, float canvas_h);
    /// The open shaders and 3D files, and a text that changes when one that the script uses does.
    std::string stageFiles(std::vector<std::pair<std::string, std::string>>* out) const;
    void renderSelectedElementInspector(float canvas_w, float canvas_h);
    void renderMaslTimeline(float eval_t, float max_dur, std::uint32_t sr, MaslStudioActions& actions);
    void compileSdf3DPreview();
    void render3DViewport(float eval_t);

    struct SceneCamera {
        std::array<float, 3> pos, forward, right, up;
        float fov = 50.0f;
    };
    // Building 3D scenes (MaslScenePanel.cpp). An item is an index into readScene() of the tab.
    melovio::state::SceneClock sceneClock() const;
    MaslScriptTab* shownScene();                        ///< the .msscene in the 3D view
    MaslScriptTab& sceneToBuildIn();                    ///< the same, or another open one, or a new one
    void newSceneTab();
    void selectSceneItem(const MaslScriptTab& tab, int item);
    int selectedSceneItem(const MaslScriptTab& tab, std::size_t count) const;
    void addToScene(const std::function<int(std::string&, const melovio::state::Vec3&)>& add, const melovio::state::Vec3* at);
    void addSceneShape(std::size_t shape, const melovio::state::Vec3* at);
    void renderSceneAddMenu();
    void duplicateSelectedSceneItem(MaslScriptTab& tab);
    void removeSelectedSceneItem(MaslScriptTab& tab);
    void putSceneOnStage();
    void lookThroughSceneCamera(const MaslScriptTab& tab);
    bool renderSceneControls(MaslScriptTab& tab);
    /// The `place` at a point of the 3D view, counted from 0, or -1.
    int pickScenePlace(float u, float v, float eval_t);
    /// How a script at `from` names a file.
    std::string scriptReference(const std::string& file, const std::string& from) const;

    bool renderSourceFields(MaslScriptTab& tab, const melovio::state::SourceBlock& block);
    /// Controls for what is written in an .mssl, .msobj or .msscene file. True if something was changed.
    bool renderSourceControls(MaslScriptTab& tab);
    void sourceChanged(MaslScriptTab& tab);
    /// Shows where a name is declared, in any open tab, or opens a file that the script names.
    void goToDefinition(const std::string& what);
    /// The values of the shader that a line of the script uses.
    void renderLinkedShader(const std::string& line);
    /// Clicking and dragging in the 3D view, and the handles of what is chosen. True while the mouse is theirs.
    bool renderSceneHandles(const SceneCamera& cam, ImVec2 image_min, ImVec2 image_max, float eval_t);
    CodeLanguage tabLanguage(const MaslScriptTab& tab) const;
    std::vector<std::string> collectOtherTabSymbols(int exclude_tab) const;

    enum class GizmoHandle {
        None,
        Move,
        ResizeNW,
        ResizeNE,
        ResizeSW,
        ResizeSE,
        CircleRadius,
        LineP0,
        LineP1,
        GroupSize,
        GroupTurn,
        Marquee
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
    const masl_engine_t* synced_engine_ = nullptr;     ///< whose pictures masl_gl_ has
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
    bool sdf3d_new_shader_ = false;      ///< the last change was more than a number
    int cam3d_scale_ = 2;                ///< which of the sizes that the 3D view is drawn in
    std::uint64_t selected_block_uid_ = 0u;
    int selected_block_ = -1;
    struct SceneDrag {
        enum What { None, Plane, Axis, Turn, Size } what = None;
        int axis = 0;                           ///< -1: all three
        int item = -1;
        std::uint64_t uid = 0u;
        ImVec2 mouse{}, along{}, center{};
        float reach = 1.0f, sign = 1.0f;
        melovio::state::Vec3 from{}, hit{}, normal{};
        std::string text;                       ///< the scene before it
        bool moved = false;
    } scene_drag_;
    int scene_tool_ = 0;                        ///< 0 move, 1 turn, 2 size
    bool scene_snap_ = false;
    bool scene_pressed_empty_ = false;
    int scene_floor_ = -1;                      ///< a floor that the mouse went down on
    bool scene_shown_ = false;                  ///< the 3D view is open, so its scene is in the Inspector
    std::string wanted_definition_;
    std::array<float, 3> curve_range_{0.0f, 1.0f, 1.0f};     ///< lowest and highest value, and length, of the curve that is shown
    bool nodes_shown_ = false;           ///< the node graph is open, so its node is in the Inspector

    NodeGraphView node_graph_;
    std::string known_graph_path_;     ///< What the project was told last
    bool graph_preview_dirty_ = true;
    bool graph_mssl_ok_ = false;
    std::string graph_mssl_error_;

    bool show_gizmos_ = true;
    bool snap_to_grid_ = false;
    int selected_source_line_ = 0;
    float last_eval_t_ = 0.0f;
    float shot_time_ = 0.0f;
    float gizmo_page_[6] = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
    std::vector<ViewportPickItem> frame_pick_items_;
    melovio::state::MaslIndex index_;                   ///< of the script that is on the stage
    GizmoHandle active_gizmo_ = GizmoHandle::None;
    ImVec2 gizmo_drag_start_canvas_{0.0f, 0.0f};
    float gizmo_start_bbox_[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float gizmo_xform_[6] = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
    std::string gizmo_start_source_;
    bool gizmo_drag_moved_ = false;
    bool stage_shown_ = false;
    std::uint64_t picked_uid_ = 0u;             ///< the tab that the next ones are in
    std::vector<int> picked_;                   ///< units; with one element, selected_source_line_ is the same
    std::string picked_text_;                   ///< the script that these lines belong to
    std::vector<melovio::state::MaslGroup> groups_;     ///< of that script
    int inside_group_ = 0;                      ///< a group that was double-clicked: its elements are picked one by one
    int pick_on_release_ = 0;                   ///< one of several was clicked: it stays alone unless they are dragged
    melovio::state::MaslGroup drag_group_;      ///< how the group was when its handle was taken
    std::string stage_files_;                   ///< what the open shaders and 3D files were when the stage was compiled
    std::string group_name_;
    int group_name_of_ = 0;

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

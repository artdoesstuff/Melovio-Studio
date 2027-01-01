#pragma once

#include "../engine/EngineBridge.hpp"
#include "../state/ProjectState.hpp"
#include "CodeEditor.hpp"

#include <masl.h>

#include <cstdint>
#include <string>
#include <vector>

namespace melovio::ui {

struct MaslStudioActions {
    bool request_open_masl = false;
    bool request_save_masl_as = false;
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
    MaslStudioView(melovio::state::Project& project,
                   melovio::engine::EngineBridge& engine);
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

    /// Saves the active tab to disk. If it's the entry script, links it to Project::masl.
    bool saveScriptToFile(const std::string& path);

    /// Saves the active tab in-place if it has a path; returns false if Save As is needed.
    bool saveCurrentScript();

    /// Saves all dirty tabs that already have disk paths; returns false if any dirty tab still needs Save As.
    bool saveAllScripts();

    /// Synchronizes the editor tabs & engine when a .mvp project is loaded or created.
    void syncFromProject();

    /// Compiles the entry script tab into the MASL VM and syncs GL assets.
    bool compileCurrentScript();

    bool hasUnsavedScript() const noexcept;
    const std::string& statusMessage() const noexcept { return status_msg_; }

private:
    void ensureEngineReady();
    void loadStarterTemplate();
    void syncProjectPaths();
    void updateTabTitle(MaslScriptTab& tab, int index);
    bool loadFileIntoTab(const std::string& path, bool make_entry, bool compile_after);
    void closeTab(int index);
    void parseErrorLine();
    std::vector<std::string> collectOtherTabSymbols(int exclude_tab) const;

    melovio::state::Project& project_;
    melovio::engine::EngineBridge& engine_;

    masl_engine_t* masl_engine_ = nullptr;
    masl_gl_renderer_t* masl_gl_ = nullptr;
    std::uint32_t gl_w_ = 0u;
    std::uint32_t gl_h_ = 0u;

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
    std::string doc_search_;
    float manual_time_sec_ = 0.0f;
    std::string compile_error_;
    int error_line_ = 0;
    std::string error_file_;
    std::string status_msg_;
    std::string loaded_entry_path_;
    std::vector<std::string> imported_paths_;
};

} // namespace melovio::ui

#pragma once

#include "../engine/EngineBridge.hpp"
#include "../state/ProjectState.hpp"

#include <masl.h>

#include <cstdint>
#include <string>
#include <vector>

namespace melovio::ui {

struct MaslStudioActions {
    bool request_open_masl = false;
    bool request_save_masl_as = false;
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

    /// Renders both the MASL Script Editor and MASL Live Viewport panels.
    MaslStudioActions render();

    /// Loads a .masl script from disk, links it to Project::masl, and compiles it.
    bool openScriptFromFile(const std::string& path);

    /// Saves the current script editor buffer to disk and links it to Project::masl.
    bool saveScriptToFile(const std::string& path);

    /// Saves in-place if a script_path is already set; returns false if Save As is needed.
    bool saveCurrentScript();

    /// Synchronizes the editor & engine when a .mvp project is loaded or created.
    void syncFromProject();

    /// Compiles the current editor buffer into the MASL VM and syncs GL assets.
    bool compileCurrentScript();

    bool hasUnsavedScript() const noexcept { return script_dirty_; }
    const std::string& statusMessage() const noexcept { return status_msg_; }

private:
    void ensureEngineReady();
    void loadStarterTemplate();

    melovio::state::Project& project_;
    melovio::engine::EngineBridge& engine_;

    masl_engine_t* masl_engine_ = nullptr;
    masl_gl_renderer_t* masl_gl_ = nullptr;
    std::uint32_t gl_w_ = 0u;
    std::uint32_t gl_h_ = 0u;

    std::vector<char> editor_buf_;
    bool compiled_ok_ = false;
    bool initial_compile_attempted_ = false;
    bool script_too_large_ = false;
    bool script_dirty_ = false;
    bool auto_compile_ = true;
    bool sync_to_audio_ = true;
    float manual_time_sec_ = 0.0f;
    std::string compile_error_;
    std::string status_msg_;
    std::string loaded_path_;
};

} // namespace melovio::ui

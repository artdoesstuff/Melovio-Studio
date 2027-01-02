#pragma once

#include "../app/Studio.hpp"
#include "../engine/MaslVideoExporter.hpp"

#include <masl.h>

#include <chrono>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace melovio::ui {

/// The dialog for video export, and the export itself. It draws with an engine and a renderer of its own, so the script can
/// be edited and played on while a video is made.
class VideoExportPanel {
public:
    struct Shot {
        std::string name;
        float start = 0.0f;
        float length = 0.0f;
    };
    struct Script {
        std::string text;
        std::string path;
        float length = 0.0f;
        std::vector<Shot> shots;
        std::vector<std::pair<std::string, std::string>> files;     ///< open shaders and 3D files: names and texts
        std::string shot_now;       ///< chosen in the list at first
    };

    explicit VideoExportPanel(melovio::app::Studio& studio) : studio_(studio) {}
    ~VideoExportPanel() { shutdownGl(); }

    void open(Script script);
    /// The dialog, and the next few frames of a running export.
    void render();
    bool busy() const noexcept { return static_cast<bool>(run_); }
    float progress() const noexcept;
    std::string progressText() const;
    void cancel();
    /// Before the window's OpenGL context goes.
    void shutdownGl();

private:
    struct Run {
        ~Run();
        melovio::engine::VideoExportConfig cfg;
        melovio::engine::MaslVideoPipe pipe;
        masl_engine_t* engine = nullptr;
        masl_gl_renderer_t* gl = nullptr;
        std::vector<std::uint8_t> rgba;
        std::uint32_t frame = 0u, frames = 0u;
        float start = 0.0f;
        bool mixing = false;
        bool finishing = false;
        std::atomic<float> mix_progress{0.0f};
        std::chrono::steady_clock::time_point began{};
    };

    void dialog();
    void begin(const std::string& path);
    void openPipe();
    void step();
    void fail(const std::string& why);

    melovio::app::Studio& studio_;
    Script script_;
    bool open_ = false;
    std::shared_ptr<Run> run_;

    // What was chosen last time stays chosen.
    int size_ = 0;
    int rate_ = 0;
    int codec_ = 0;
    int quality_ = 1;
    int sound_ = 0;
    int range_ = 0;                 ///< 0 = everything, else a shot
};

} // namespace melovio::ui

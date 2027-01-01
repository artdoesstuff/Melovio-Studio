#pragma once

#include "../app/Studio.hpp"
#include "../engine/ScoreBridge.hpp"
#include "CodeEditor.hpp"

#include <imgui.h>

#include <chrono>
#include <string>
#include <vector>

namespace melovio::ui {

/// The .wscore page of the project: write it, hear it, turn it into tracks.
class ScoreView {
public:
    explicit ScoreView(melovio::app::Studio& studio) : studio_(studio) {}

    void render();
    void openFile(const std::string& path);
    void setText(std::string text, std::string dir = {});

private:
    enum class Into { Listen, Tracks, Replace, Stems };

    void toolbar();
    void editor(ImVec2 size);
    void messages(ImVec2 size);
    void check();
    void use(Into into);
    void fail(const std::string& error);
    void ensureInstrumentNames();

    melovio::app::Studio& studio_;
    CodeEditor code_editor_;
    std::string path_;
    std::string error_;
    int error_line_ = 0;
    std::vector<std::string> warnings_;
    std::string facts_;
    std::string checked_text_;
    std::chrono::steady_clock::time_point edited_{};
    bool show_help_ = true;
    std::string doc_search_;
    std::vector<std::string> instrument_names_;
};

} // namespace melovio::ui

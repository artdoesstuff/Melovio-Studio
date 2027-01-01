#pragma once

#include "Studio.hpp"

#include <imgui.h>

#include <array>
#include <string>
#include <vector>

namespace melovio::app {

/// What the menus and the keyboard ask for.
enum class Command {
    None, New, Open, Save, SaveAs, ImportAudio, ImportMidi, OpenScore, SongToScore,
    ExportAudio, ExportMidi, ExportScore, ExportWauvio, AudioSettings, Undo, Redo, Quit
};

/// Presets for the 4-zone Animate studio layout.
enum class AnimateLayout { Stage, Code, Nodes, Scene3D };

/// The frame around the screens: menus, the eight tabs, the line of messages, and where each screen sits in its tab.
class Dockspace {
public:
    explicit Dockspace(Studio& studio) : studio_(studio) {}

    Tab tab() const noexcept { return tab_; }
    void go(Tab tab) noexcept { next_ = tab; }

    AnimateLayout animateLayout() const noexcept { return animate_layout_; }
    void setAnimateLayout(AnimateLayout layout);

    /// Call before ImGui::NewFrame(): changes the tab. Every tab keeps the sizes that its screens were given.
    void beginFrame();

    /// `file` names the project; `unsaved` marks it.
    Command renderBars(const std::string& file, bool unsaved);
    /// Call after everything that takes space at the edges.
    void renderSpace();

private:
    void renderTabs();
    void buildLayout(ImGuiID space, Tab tab);

    Studio& studio_;
    Tab tab_ = Tab::Arrange;
    Tab next_ = Tab::Arrange;
    AnimateLayout animate_layout_ = AnimateLayout::Stage;
    bool build_ = true;
    int raise_ = 0;                     ///< frames until front_ is brought to the front
    std::vector<std::string> front_;
    struct Layout {
        std::string ini;                ///< ImGui's own description; empty until the tab was open once
        std::vector<std::string> front; ///< which of the screens that share a place is in front
    };
    std::array<Layout, kTabs> layouts_;
};

} // namespace melovio::app

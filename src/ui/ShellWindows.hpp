#pragma once

#include "ThemePanel.hpp"

#include "../app/DiscordPresence.hpp"
#include "../app/Settings.hpp"

#include <functional>
#include <string>
#include <vector>

namespace melovio::ui {

/// Something that Studio can do, for the command palette and the list of shortcuts.
struct Action {
    std::string name;
    std::string keys;                   ///< "Ctrl+S"; may be empty
    std::string group;
    std::function<void()> run;          ///< empty for a shortcut that is only listed
};

/// The windows that belong to no tab: welcome, command palette, shortcuts and preferences.
class ShellWindows {
public:
    struct Template {
        std::string name, about;
        std::function<void()> run;
    };

    ShellWindows(melovio::app::Settings& settings, ThemePanel& themes, melovio::app::DiscordPresence& discord)
        : settings_(settings), themes_(themes), discord_(discord) {}

    /// Called once: what there is to do.
    std::vector<Action> actions;
    std::vector<Template> templates;
    /// Called when the palette opens, for things that change, such as the tracks.
    std::function<std::vector<Action>()> more_actions;
    std::function<void()> open_project;
    std::function<void(const std::string&)> open_recent;
    std::function<void(float)> set_scale;

    void openPalette();
    void openWelcome() noexcept { welcome_ = true; }
    void closeWelcome() noexcept { welcome_ = false; }
    void openShortcuts() noexcept { shortcuts_ = true; }
    void openPreferences() noexcept { preferences_ = true; }

    void render();

private:
    void renderPalette();
    void renderWelcome();
    void renderShortcuts();
    void renderPreferences();

    melovio::app::Settings& settings_;
    ThemePanel& themes_;
    melovio::app::DiscordPresence& discord_;
    bool palette_ = false, palette_opening_ = false, welcome_ = false, shortcuts_ = false, preferences_ = false;
    std::string query_, shown_query_ = "\n", shortcut_query_;
    std::vector<Action> offered_;
    std::vector<std::size_t> found_;
    int chosen_ = 0;
    float scale_ = 0.0f;
};

} // namespace melovio::ui

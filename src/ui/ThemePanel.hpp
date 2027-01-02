#pragma once

#include "CodeEditor.hpp"

#include "../app/Settings.hpp"
#include "../app/Studio.hpp"
#include "../state/ThemeSpec.hpp"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace melovio::ui {

/// Finds, applies and edits themes. A theme that can't be read never replaces the one in use.
class ThemePanel {
public:
    /// `folder` holds the themes that were opened or made here.
    ThemePanel(melovio::app::Studio& studio, melovio::app::Settings& settings, std::filesystem::path folder);

    /// Applies the theme of last time. `safe` starts with Studio's own look and leaves the choice as it is.
    void start(bool safe);
    /// Back to Studio's own look, whatever the theme did.
    void reset();
    /// An .mtheme is copied to the themes; an .mstyle is used where it is and followed while it changes.
    void openFile(const std::filesystem::path& path);
    /// Looks now and then whether the file of the theme has changed.
    void poll();

    /// Entries for a menu.
    void renderMenu();
    /// A list to choose from, for the preferences.
    void renderPicker();
    /// The editor, while it is open.
    void render();
    void openEditor();

    struct Choice {
        std::string name;
        std::string key;                ///< "built-in:..." or "file:..."
    };
    const std::vector<Choice>& choices() const noexcept { return choices_; }
    void choose(const Choice& c);

private:
    void rescan();
    bool use(std::shared_ptr<const melovio::theme::Theme> theme, const std::string& key);
    bool reload(bool tell);
    void startNew(const std::string& name, bool copy);
    void exportTheme();
    void renderColors();

    melovio::app::Studio& studio_;
    melovio::app::Settings& settings_;
    std::filesystem::path folder_;
    std::vector<Choice> choices_;
    std::string key_;                   ///< the theme in use
    std::shared_ptr<const melovio::theme::Theme> theme_;

    std::filesystem::path file_;        ///< of the theme in use; empty for a built-in one
    std::filesystem::file_time_type seen_{};
    double next_look_ = 0.0;

    bool open_ = false, was_writing_ = false;
    bool editable_ = false;             ///< the theme in use is an .mstyle
    CodeEditor editor_;
    std::string text_;
    double write_at_ = -1.0;            ///< a moment after the last key, the text goes to its file
    std::string error_;
    int error_line_ = 0;
    std::string new_name_;
    std::string color_search_;
};

} // namespace melovio::ui

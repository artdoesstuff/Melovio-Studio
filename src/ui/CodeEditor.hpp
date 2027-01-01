#pragma once

#include "CodeEditorModel.hpp"

#include <imgui.h>

#include <cstddef>
#include <string>
#include <vector>

namespace melovio::ui {

/// Multiline code editor with line numbers, error highlight, syntax highlighting, and autocomplete popup.
class CodeEditor {
public:
    CodeEditor() = default;

    /// Returns true if `text` was modified (including accepting a completion).
    bool render(const char* id,
                std::string& text,
                ImVec2 size,
                CodeLanguage lang,
                int error_line = 0,
                bool read_only = false,
                const std::vector<std::string>& extra_symbols = {},
                const std::vector<std::string>& instrument_names = {});

    /// Appends or inserts a snippet (e.g. from the in-app documentation panel).
    void requestInsert(std::string snippet);

    /// Resets transient popup/cursor state when switching document buffers.
    void resetViewState();

    int cursorLine() const noexcept { return cursor_line_; }
    int cursorCol() const noexcept { return cursor_col_; }
    void dismissPopup() noexcept { popup_open_ = false; }

private:
    static int inputCallback(ImGuiInputTextCallbackData* data);

    CodeLanguage lang_ = CodeLanguage::Masl;
    std::string* bound_text_ = nullptr;
    const std::vector<std::string>* extra_syms_ = nullptr;
    const std::vector<std::string>* inst_names_ = nullptr;

    int cursor_pos_ = 0;
    int last_cursor_pos_ = -1;
    int cursor_line_ = 1;
    int cursor_col_ = 1;
    bool edited_this_frame_ = false;
    bool popup_open_ = false;
    bool popup_forced_ = false;
    int selected_item_ = 0;
    std::vector<CompletionItem> items_;
    std::string pending_insert_;
    bool pending_accept_completion_ = false;
    bool pending_replace_completion_ = false;
    int pending_replace_start_ = 0;
    int pending_replace_end_ = 0;
    bool pending_unindent_ = false;
    char pending_auto_close_ = '\0';
    bool pending_step_over_ = false;
    bool pending_smart_enter_ = false;
    bool pending_pair_backspace_ = false;
    int pending_bs_pos_ = 0;
    char pending_bs_close_ = '\0';
    int last_sel_start_ = 0;
    int last_sel_end_ = 0;
    bool request_refocus_ = false;
    std::string last_widget_id_;
};

} // namespace melovio::ui

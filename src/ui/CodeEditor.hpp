#pragma once

#include "CodeEditorModel.hpp"

#include <imgui.h>

#include <cstddef>
#include <string>
#include <utility>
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

    /// Call after changing the text from outside, so that an editor that is being typed in takes it over.
    void reload() noexcept { reload_ = true; }
    /// For a text whose owner keeps the undo steps; else the text field keeps its own.
    void undoOutside() noexcept { undo_outside_ = true; }
    void goToLine(int line) noexcept { go_to_line_ = line; }
    /// What the keyboard asked for since the last call: -1 undo, 1 redo, 0 nothing. The owner of the text keeps the steps.
    int takeUndoRequest() noexcept { return std::exchange(undo_request_, 0); }

    /// The name or quoted file that F12 or Ctrl+click asked for since the last call, or nothing.
    std::string takeDefinitionRequest() noexcept { return std::exchange(definition_request_, {}); }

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
    bool reload_ = false;
    bool undo_outside_ = false;
    int go_to_line_ = 0;
    int undo_request_ = 0;
    std::string definition_request_;
    int definition_pos_ = -1;           ///< where in the text F12 was pressed
    std::size_t color_begin_ = 0u, color_end_ = 0u;     ///< the color that the picker changes
    std::string last_widget_id_;
};

} // namespace melovio::ui

#include "CodeEditor.hpp"
#include "../app/Skin.hpp"

#include "../app/Theme.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace melovio::ui {

namespace {

ImU32 colorForToken(TokenKind kind) noexcept {
    using melovio::theme::Token;
    const auto of = [](Token t) { return ImGui::ColorConvertFloat4ToU32(melovio::app::themeColor(t)); };
    switch (kind) {
        case TokenKind::Comment:   return of(Token::CodeComment);
        case TokenKind::String:    return of(Token::CodeString);
        case TokenKind::Color:     return of(Token::CodeColor);
        case TokenKind::Number:    return of(Token::CodeNumber);
        case TokenKind::Keyword:   return of(Token::CodeKeyword);
        case TokenKind::Control:   return of(Token::CodeControl);
        case TokenKind::Builtin:   return of(Token::CodeBuiltin);
        case TokenKind::Function:  return of(Token::CodeFunction);
        case TokenKind::NoteChord: return of(Token::CodeNote);
        case TokenKind::DrumHit:   return of(Token::CodeDrum);
        case TokenKind::Param:     return of(Token::CodeParam);
        case TokenKind::Operator:  return of(Token::CodeOperator);
        default:                   return of(Token::CodeText);
    }
}

void computeLineCol(const std::string& text, int pos, int& out_line, int& out_col) noexcept {
    const int clamped = std::clamp(pos, 0, static_cast<int>(text.size()));
    int line = 1;
    int col = 1;
    for (int i = 0; i < clamped; ++i) {
        if (text[static_cast<std::size_t>(i)] == '\n') {
            ++line;
            col = 1;
        } else {
            ++col;
        }
    }
    out_line = line;
    out_col = col;
}

} // namespace

void CodeEditor::requestInsert(std::string snippet) {
    pending_insert_ = std::move(snippet);
    request_refocus_ = true;
}

void CodeEditor::resetViewState() {
    popup_open_ = false;
    popup_forced_ = false;
    selected_item_ = 0;
    items_.clear();
    cursor_pos_ = 0;
    last_cursor_pos_ = -1;
    cursor_line_ = 1;
    cursor_col_ = 1;
    pending_accept_completion_ = false;
    pending_replace_completion_ = false;
    pending_unindent_ = false;
    pending_auto_close_ = '\0';
    pending_step_over_ = false;
    pending_smart_enter_ = false;
    pending_pair_backspace_ = false;
    last_sel_start_ = 0;
    last_sel_end_ = 0;
}

int CodeEditor::inputCallback(ImGuiInputTextCallbackData* d) {
    auto* self = static_cast<CodeEditor*>(d->UserData);
    if (d->EventFlag == ImGuiInputTextFlags_CallbackResize) {
        auto* s = self->bound_text_;
        s->resize(static_cast<std::size_t>(d->BufTextLen));
        d->Buf = s->data();
        return 0;
    }
    if (d->EventFlag == ImGuiInputTextFlags_CallbackCharFilter) {
        if (self->bound_text_ && d->EventChar > 0u && d->EventChar < 128u) {
            const char ch = static_cast<char>(d->EventChar);
            const bool no_sel = (self->last_sel_start_ == self->last_sel_end_);
            const std::size_t cur = static_cast<std::size_t>(std::max(0, self->cursor_pos_));
            if (no_sel && (ch == '}' || ch == ')' || ch == ']' || ch == '"') &&
                cur < self->bound_text_->size() && (*self->bound_text_)[cur] == ch) {
                self->pending_step_over_ = true;
                return 1; // Overtype existing closing delimiter
            }
            if (no_sel) {
                const char close_ch = matchingCloseChar(ch);
                if (close_ch != '\0' && shouldAutoClose(ch, *self->bound_text_, cur)) {
                    self->pending_auto_close_ = close_ch;
                }
            }
        }
        return 0;
    }
    if (d->EventFlag == ImGuiInputTextFlags_CallbackCompletion) {
        if (self->popup_open_ && !self->items_.empty() && !d->HasSelection()) {
            const std::string_view sv(d->Buf, static_cast<std::size_t>(d->BufTextLen));
            const int cur = std::clamp(d->CursorPos, 0, d->BufTextLen);
            const std::size_t pstart = completionPrefixStart(self->lang_, sv, static_cast<std::size_t>(cur));
            const int idx = std::clamp(self->selected_item_, 0, static_cast<int>(self->items_.size()) - 1);
            const std::string& ins = self->items_[static_cast<std::size_t>(idx)].insert_text;
            d->DeleteChars(static_cast<int>(pstart), cur - static_cast<int>(pstart));
            d->InsertChars(static_cast<int>(pstart), ins.c_str());
            self->popup_open_ = false;
            self->popup_forced_ = false;
            self->edited_this_frame_ = true;
        } else if (d->HasSelection()) {
            const std::string_view sv(d->Buf, static_cast<std::size_t>(d->BufTextLen));
            const auto res = indentLines(sv, d->SelectionStart, d->SelectionEnd, d->CursorPos, 4);
            if (res.changed) {
                d->DeleteChars(0, d->BufTextLen);
                d->InsertChars(0, res.text.c_str());
                d->SelectionStart = res.sel_start;
                d->SelectionEnd = res.sel_end;
                d->CursorPos = res.cursor;
                self->edited_this_frame_ = true;
            }
        } else {
            d->InsertChars(d->CursorPos, "    ");
            self->edited_this_frame_ = true;
        }
        return 0;
    }
    if (d->EventFlag == ImGuiInputTextFlags_CallbackAlways) {
        if (self->pending_unindent_) {
            self->pending_unindent_ = false;
            const std::string_view sv(d->Buf, static_cast<std::size_t>(d->BufTextLen));
            const auto res = unindentLines(sv, d->SelectionStart, d->SelectionEnd, d->CursorPos, 4);
            if (res.changed) {
                d->DeleteChars(0, d->BufTextLen);
                d->InsertChars(0, res.text.c_str());
                d->SelectionStart = res.sel_start;
                d->SelectionEnd = res.sel_end;
                d->CursorPos = res.cursor;
                self->edited_this_frame_ = true;
            }
        } else if (self->pending_step_over_) {
            self->pending_step_over_ = false;
            d->CursorPos = std::min(d->BufTextLen, d->CursorPos + 1);
            d->ClearSelection();
        } else if (self->pending_auto_close_ != '\0') {
            const char close_str[2] = {self->pending_auto_close_, '\0'};
            self->pending_auto_close_ = '\0';
            const int ins_pos = d->CursorPos;
            d->InsertChars(ins_pos, close_str);
            d->CursorPos = ins_pos;
            d->ClearSelection();
            self->edited_this_frame_ = true;
        } else if (self->pending_pair_backspace_) {
            self->pending_pair_backspace_ = false;
            if (d->CursorPos == self->pending_bs_pos_ &&
                d->CursorPos < d->BufTextLen &&
                d->Buf[d->CursorPos] == self->pending_bs_close_) {
                d->DeleteChars(d->CursorPos, 1);
                self->edited_this_frame_ = true;
            }
        } else if (self->pending_smart_enter_) {
            self->pending_smart_enter_ = false;
            if (d->CursorPos > 0 && d->Buf[d->CursorPos - 1] == '\n') {
                const int nl_pos = d->CursorPos - 1;
                int line_st = nl_pos;
                while (line_st > 0 && d->Buf[line_st - 1] != '\n') --line_st;
                std::string indent;
                for (int i = line_st; i < nl_pos && (d->Buf[i] == ' ' || d->Buf[i] == '\t'); ++i)
                    indent.push_back(d->Buf[i]);
                int prev_non_ws = nl_pos - 1;
                while (prev_non_ws >= line_st && (d->Buf[prev_non_ws] == ' ' || d->Buf[prev_non_ws] == '\t'))
                    --prev_non_ws;
                const bool after_brace = (prev_non_ws >= line_st && d->Buf[prev_non_ws] == '{');
                const bool before_close_brace = (d->CursorPos < d->BufTextLen && d->Buf[d->CursorPos] == '}');
                if (after_brace && before_close_brace) {
                    const std::string inner_indent = indent + "    ";
                    const std::string ins = inner_indent + "\n" + indent;
                    const int cur = d->CursorPos;
                    d->InsertChars(cur, ins.c_str());
                    d->CursorPos = cur + static_cast<int>(inner_indent.size());
                    d->ClearSelection();
                    self->edited_this_frame_ = true;
                } else if (after_brace) {
                    const std::string ins = indent + "    ";
                    d->InsertChars(d->CursorPos, ins.c_str());
                    self->edited_this_frame_ = true;
                } else if (!indent.empty()) {
                    d->InsertChars(d->CursorPos, indent.c_str());
                    self->edited_this_frame_ = true;
                }
            }
        }

        if (self->pending_replace_completion_) {
            self->pending_replace_completion_ = false;
            const int s = std::clamp(self->pending_replace_start_, 0, d->BufTextLen);
            const int e = std::clamp(self->pending_replace_end_, s, d->BufTextLen);
            d->DeleteChars(s, e - s);
            d->InsertChars(s, self->pending_insert_.c_str());
            self->pending_insert_.clear();
            self->edited_this_frame_ = true;
        } else if (!self->pending_insert_.empty()) {
            d->InsertChars(d->CursorPos, self->pending_insert_.c_str());
            self->pending_insert_.clear();
            self->edited_this_frame_ = true;
        }
        self->cursor_pos_ = d->CursorPos;
        self->last_sel_start_ = d->SelectionStart;
        self->last_sel_end_ = d->SelectionEnd;
    }
    return 0;
}

bool CodeEditor::render(const char* id,
                        std::string& text,
                        ImVec2 size,
                        CodeLanguage lang,
                        int error_line,
                        bool read_only,
                        const std::vector<std::string>& extra_symbols,
                        const std::vector<std::string>& instrument_names) {
    lang_ = lang;
    bound_text_ = &text;
    extra_syms_ = &extra_symbols;
    inst_names_ = &instrument_names;
    edited_this_frame_ = false;
    last_widget_id_ = id;

    ImFont* font = melovio::app::codeFont();
    ImGui::PushFont(font);
    const float font_size = ImGui::GetFontSize();
    const float line_h = font_size;
    const ImGuiStyle& style = ImGui::GetStyle();
    const float gutter_w = ImGui::CalcTextSize("0000 ").x + 6.0f;

    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float ed_w = std::max(40.0f, size.x - gutter_w);
    const float ed_h = std::max(60.0f, size.y);

    // Handle keyboard shortcuts BEFORE InputText consumes them
    const ImGuiIO& io = ImGui::GetIO();
    const ImGuiID input_id = ImGui::GetID(id);
    const bool is_active = (ImGui::GetActiveID() == input_id);

    pending_unindent_ = false;
    pending_pair_backspace_ = false;
    pending_smart_enter_ = false;
    pending_auto_close_ = '\0';
    pending_step_over_ = false;

    if (reload_) {
        // ImGui has no copy of a text that can't be changed: it reads the text itself at every frame. Asked to reload one,
        // it would compare the new text with a copy that isn't there, and crash.
        if (ImGuiInputTextState* state = ImGui::GetInputTextState(input_id); state && !read_only && !(state->Flags & ImGuiInputTextFlags_ReadOnly))
            state->ReloadUserBufAndKeepSelection();
        reload_ = false;
    }
    if (is_active && !read_only) {
        if (undo_outside_ && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, true)) undo_request_ = io.KeyShift ? 1 : -1;
        if (undo_outside_ && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y, true)) undo_request_ = 1;
        if (ImGui::Shortcut(ImGuiKey_Tab | ImGuiMod_Shift, ImGuiInputFlags_Repeat, input_id)) {
            pending_unindent_ = true;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Backspace, true) && last_sel_start_ == last_sel_end_ &&
            cursor_pos_ > 0 && static_cast<std::size_t>(cursor_pos_) < text.size()) {
            const char close_ch = matchingCloseChar(text[static_cast<std::size_t>(cursor_pos_ - 1)]);
            if (close_ch != '\0' && text[static_cast<std::size_t>(cursor_pos_)] == close_ch) {
                pending_pair_backspace_ = true;
                pending_bs_pos_ = cursor_pos_ - 1;
                pending_bs_close_ = close_ch;
            }
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Enter, true) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, true)) {
            pending_smart_enter_ = true;
        }
    }

    if (is_active && ImGui::IsKeyPressed(ImGuiKey_F12, false) && !io.KeyCtrl) definition_pos_ = cursor_pos_;

    if (is_active && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
        popup_forced_ = true;
        popup_open_ = true;
        selected_item_ = 0;
        items_ = collectCompletions(lang_, text, static_cast<std::size_t>(std::max(0, cursor_pos_)),
                                    extra_symbols, instrument_names);
    }
    if (popup_open_ && is_active) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            popup_open_ = false;
            popup_forced_ = false;
        }
        if ((io.KeyCtrl || io.KeyAlt) && ImGui::IsKeyPressed(ImGuiKey_DownArrow, true) && !items_.empty()) {
            selected_item_ = (selected_item_ + 1) % static_cast<int>(items_.size());
        }
        if ((io.KeyCtrl || io.KeyAlt) && ImGui::IsKeyPressed(ImGuiKey_UpArrow, true) && !items_.empty()) {
            selected_item_ = (selected_item_ + static_cast<int>(items_.size()) - 1) % static_cast<int>(items_.size());
        }
    }

    // Reserve gutter background
    ImDrawList* parent_dl = ImGui::GetWindowDrawList();
    parent_dl->AddRectFilled(at, ImVec2(at.x + gutter_w, at.y + ed_h), skin32(16, 18, 24, 255));
    parent_dl->AddLine(ImVec2(at.x + gutter_w - 1.0f, at.y), ImVec2(at.x + gutter_w - 1.0f, at.y + ed_h),
                       skin32(42, 48, 62, 255), 1.0f);

    if (request_refocus_) {
        ImGui::SetKeyboardFocusHere();
        request_refocus_ = false;
    }

    // Position InputTextMultiline to the right of the gutter with transparent foreground text
    ImGui::SetCursorScreenPos(ImVec2(at.x + gutter_w, at.y));
    ImGui::PushStyleColor(ImGuiCol_Text, skin4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, melovio::app::themeColor(melovio::theme::Token::CodeBackground));
    ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, melovio::app::themeColor(melovio::theme::Token::Selection));

    ImGuiInputTextFlags flags =
        ImGuiInputTextFlags_CallbackResize |
        ImGuiInputTextFlags_CallbackAlways |
        ImGuiInputTextFlags_CallbackCompletion |
        ImGuiInputTextFlags_CallbackCharFilter |
        (undo_outside_ ? ImGuiInputTextFlags_NoUndoRedo : ImGuiInputTextFlags_None);
    if (read_only) flags |= ImGuiInputTextFlags_ReadOnly;

    bool changed = ImGui::InputTextMultiline(
        id, text.data(), text.capacity() + 1u, ImVec2(ed_w, ed_h),
        flags, &CodeEditor::inputCallback, this);

    ImGui::PopStyleColor(3);
    if (edited_this_frame_) changed = true;

    // Look up the internal scrolling child window of InputTextMultiline so text renders ON TOP of its opaque ChildBg
    char inner_name[256];
    const ImGuiWindow* self_win = ImGui::GetCurrentWindow();
    std::snprintf(inner_name, sizeof(inner_name), "%s/%s_%08X", self_win->Name, id, input_id);
    ImGuiWindow* inner_win = ImGui::FindWindowByName(inner_name);
    const float scroll_x = inner_win ? inner_win->Scroll.x : 0.0f;
    if (go_to_line_ > 0 && inner_win) {
        ImGui::SetScrollY(inner_win, std::max(0.0f, static_cast<float>(go_to_line_ - 1) * line_h - ed_h * 0.4f));
        go_to_line_ = 0;
    }
    const float scroll_y = inner_win ? inner_win->Scroll.y : 0.0f;

    computeLineCol(text, cursor_pos_, cursor_line_, cursor_col_);

    // Update live autocomplete list when typing
    const bool cursor_moved = (cursor_pos_ != last_cursor_pos_);
    if (changed || (cursor_moved && popup_open_)) {
        const std::string_view sv(text);
        const std::size_t cur = static_cast<std::size_t>(std::clamp(cursor_pos_, 0, static_cast<int>(sv.size())));
        const std::size_t pstart = completionPrefixStart(lang_, sv, cur);
        const std::size_t plen = cur - pstart;
        const bool trigger_sym = (lang_ == CodeLanguage::WauvioScore && plen >= 1u && (sv[pstart] == '@' || sv[pstart] == '!'));
        if (changed && (plen >= 2u || trigger_sym || popup_forced_)) {
            items_ = collectCompletions(lang_, sv, cur, extra_symbols, instrument_names);
            popup_open_ = !items_.empty();
            selected_item_ = 0;
        } else if (popup_open_ && (plen >= 1u || popup_forced_)) {
            items_ = collectCompletions(lang_, sv, cur, extra_symbols, instrument_names);
            if (items_.empty()) {
                popup_open_ = false;
                popup_forced_ = false;
            } else {
                selected_item_ = std::clamp(selected_item_, 0, static_cast<int>(items_.size()) - 1);
            }
        } else {
            popup_open_ = false;
            popup_forced_ = false;
        }
    }
    last_cursor_pos_ = cursor_pos_;

    // Draw line numbers on parent window, and syntax-highlighted text/highlights/caret on inner_win->DrawList
    const float text_x0 = at.x + gutter_w + style.FramePadding.x - scroll_x;
    const float text_y0 = at.y + style.FramePadding.y - scroll_y;
    const ImVec2 clip_min = inner_win ? inner_win->InnerClipRect.Min : ImVec2(at.x + gutter_w, at.y);
    const ImVec2 clip_max = inner_win ? inner_win->InnerClipRect.Max : ImVec2(at.x + gutter_w + ed_w, at.y + ed_h);

    ImDrawList* text_dl = inner_win ? inner_win->DrawList : parent_dl;
    bool in_block_comment = false;
    bool pick_color = false;
    const bool over_text = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(clip_min, clip_max, false);
    int line_idx = 0;
    std::size_t pos = 0u;
    const std::size_t n = text.size();

    ImVec2 caret_screen(text_x0, text_y0);
    bool have_caret = false;
    const int cur_line_0 = cursor_line_ - 1;

    // Walk lines (block-comment state carries across lines even above viewport)
    parent_dl->PushClipRect(at, ImVec2(at.x + gutter_w, at.y + ed_h), true);
    text_dl->PushClipRect(clip_min, clip_max, true);
    for (;;) {
        const std::size_t nl = text.find('\n', pos);
        const std::size_t line_end = (nl == std::string::npos) ? n : nl;
        // A picture inside of a script is one line of a million characters. Its start is enough to see what it is.
        const std::string_view line(text.data() + pos, std::min<std::size_t>(line_end - pos, 4096u));
        const float y = text_y0 + static_cast<float>(line_idx) * line_h;
        const bool visible = (y + line_h >= at.y) && (y <= at.y + ed_h);

        // Track caret screen position for popup anchoring & caret rendering
        if (line_idx == cur_line_0) {
            const std::size_t col_bytes = std::min(line.size(), static_cast<std::size_t>(std::max(0, cursor_col_ - 1)));
            const float cx = text_x0 + font->CalcTextSizeA(font_size, 1e6f, 0.0f,
                                                           line.data(), line.data() + col_bytes).x;
            caret_screen = ImVec2(cx, y);
            have_caret = true;
        }

        // Tokenize (always run for MASL if in block comment or line might open/close one)
        std::vector<TokenSpan> tokens;
        const bool need_tokens = visible || (lang_ != CodeLanguage::WauvioScore &&
                                             (in_block_comment || line.find("/*") != std::string_view::npos));
        if (need_tokens) {
            tokens = tokenizeLine(lang_, line, in_block_comment);
        }

        if (visible) {
            // Gutter background & line number
            const bool is_err = (line_idx + 1 == error_line);
            const bool is_cur = (is_active && line_idx == cur_line_0);
            if (is_err) {
                parent_dl->AddRectFilled(ImVec2(at.x, y), ImVec2(at.x + gutter_w - 2.0f, y + line_h),
                                         skin32(204, 58, 62, 180), 2.0f);
                text_dl->AddRectFilled(ImVec2(clip_min.x, y), ImVec2(clip_max.x, y + line_h),
                                       skin32(200, 54, 60, 28));
            } else if (is_cur) {
                text_dl->AddRectFilled(ImVec2(clip_min.x, y), ImVec2(clip_max.x, y + line_h),
                                       skin32(130, 165, 220, 22));
            }
            char num[16];
            std::snprintf(num, sizeof(num), "%d", line_idx + 1);
            const float nw = ImGui::CalcTextSize(num).x;
            parent_dl->AddText(font, font_size, ImVec2(at.x + gutter_w - 8.0f - nw, y),
                               is_err ? skin32(255, 240, 240, 255)
                               : is_cur ? skin32(210, 222, 242, 255)
                                        : skin32(106, 118, 140, 255),
                               num);

            // Clipped syntax-highlighted line text drawn onto inner_win->DrawList
            std::size_t cursor = 0u;
            const auto drawSlice = [&](std::size_t s, std::size_t len, ImU32 col) {
                if (len == 0u || s >= line.size()) return;
                const std::size_t clamped_len = std::min(len, line.size() - s);
                const float x = text_x0 + font->CalcTextSizeA(font_size, 1e6f, 0.0f,
                                                              line.data(), line.data() + s).x;
                text_dl->AddText(font, font_size, ImVec2(x, y), col, line.data() + s, line.data() + s + clamped_len);
            };
            const ImU32 def_col = colorForToken(TokenKind::Default);
            for (const auto& tok : tokens) {
                if (tok.start > cursor) drawSlice(cursor, tok.start - cursor, def_col);
                drawSlice(tok.start, tok.len, colorForToken(tok.kind));
                cursor = tok.start + tok.len;
            }
            if (cursor < line.size()) drawSlice(cursor, line.size() - cursor, def_col);

            bool swatch = false;
            for (const auto& tok : tokens) {
                const std::string_view word = line.substr(tok.start, tok.len);
                const float x0 = text_x0 + font->CalcTextSizeA(font_size, 1e6f, 0.0f, line.data(), word.data()).x;
                const float x1 = x0 + font->CalcTextSizeA(font_size, 1e6f, 0.0f, word.data(), word.data() + word.size()).x;
                const bool over = over_text && io.MousePos.x >= x0 && io.MousePos.x < x1 && io.MousePos.y >= y && io.MousePos.y < y + line_h;

                // Colors are underlined with themselves, and the first of a line is beside its number. Ctrl+click changes them.
                float rgba[4];
                if (tok.kind == TokenKind::Color && parseHexColor(word, rgba)) {
                    const ImU32 c = ImGui::ColorConvertFloat4ToU32(ImVec4(rgba[0], rgba[1], rgba[2], rgba[3]));
                    text_dl->AddRectFilled(ImVec2(x0, y + line_h - 2.0f), ImVec2(x1, y + line_h), c);
                    const ImVec2 s0(at.x + 3.0f, y + line_h * 0.25f), s1(at.x + 3.0f + line_h * 0.5f, y + line_h * 0.75f);
                    if (!swatch) {
                        parent_dl->AddRectFilled(s0, s1, c, 2.0f);
                        parent_dl->AddRect(s0, s1, skin32(255, 255, 255, 70), 2.0f);
                    }
                    const bool over_swatch = !swatch && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(s0, s1, false);
                    swatch = true;
                    if (over_swatch || (over && io.KeyCtrl)) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    if (!read_only && (over_swatch || (over && io.KeyCtrl)) && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                        color_begin_ = pos + tok.start;
                        color_end_ = color_begin_ + tok.len;
                        pick_color = true;
                    }
                    continue;
                }

                // Ctrl+click or F12 on a name goes to where it is declared, on a file opens it.
                const bool name = !word.empty() && code_model_detail::isIdentStart(word.front()) &&
                                  tok.kind != TokenKind::Keyword && tok.kind != TokenKind::Control && tok.kind != TokenKind::Comment;
                const bool file = tok.kind == TokenKind::String && word.size() > 4u && word.find('.') != std::string_view::npos;
                if (!name && !file) continue;
                const std::size_t wanted = static_cast<std::size_t>(std::max(0, definition_pos_));
                bool go = definition_pos_ >= 0 && wanted >= pos + tok.start && wanted <= pos + tok.start + tok.len;
                if (over && io.KeyCtrl) {
                    text_dl->AddLine(ImVec2(x0, y + line_h - 1.0f), ImVec2(x1, y + line_h - 1.0f), colorForToken(tok.kind), 1.0f);
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    go |= ImGui::IsMouseClicked(ImGuiMouseButton_Left);
                }
                if (go) { definition_request_ = word; definition_pos_ = -1; }
            }
        }

        if (nl == std::string::npos) break;
        pos = nl + 1u;
        ++line_idx;
    }

    definition_pos_ = -1;

    // Crisp blinking vertical caret inside editor text area
    if (is_active && have_caret && !read_only) {
        const double blink = std::fmod(ImGui::GetTime(), 1.0);
        if (blink < 0.6) {
            text_dl->AddLine(ImVec2(caret_screen.x, caret_screen.y),
                             ImVec2(caret_screen.x, caret_screen.y + line_h),
                             skin32(236, 244, 255, 255), 1.5f);
        }
    }
    text_dl->PopClipRect();
    parent_dl->PopClipRect();

    const std::string picker = std::string("##ColorPicker") + id;
    if (pick_color) ImGui::OpenPopup(picker.c_str());
    if (ImGui::BeginPopup(picker.c_str())) {
        float rgba[4];
        if (color_end_ <= text.size() && parseHexColor(std::string_view(text).substr(color_begin_, color_end_ - color_begin_), rgba)) {
            const bool alpha = color_end_ - color_begin_ == 9u;
            if (ImGui::ColorPicker4("##picker", rgba, ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_NoSmallPreview |
                                                      (alpha ? ImGuiColorEditFlags_AlphaBar : ImGuiColorEditFlags_NoAlpha))) {
                const auto byte = [](float v) { return static_cast<unsigned>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
                char hex[16];
                if (alpha) std::snprintf(hex, sizeof(hex), "#%02X%02X%02X%02X", byte(rgba[0]), byte(rgba[1]), byte(rgba[2]), byte(rgba[3]));
                else std::snprintf(hex, sizeof(hex), "#%02X%02X%02X", byte(rgba[0]), byte(rgba[1]), byte(rgba[2]));
                text.replace(color_begin_, color_end_ - color_begin_, hex);
                color_end_ = color_begin_ + std::strlen(hex);
                reload_ = true;
                changed = true;
            }
        } else {
            ImGui::CloseCurrentPopup();     // the text has changed since
        }
        ImGui::EndPopup();
    }

    // Floating Autocomplete / IntelliSense popup
    if (popup_open_ && !items_.empty()) {
        const ImVec2 popup_pos(
            std::clamp(caret_screen.x, at.x + gutter_w, std::max(at.x + gutter_w, at.x + size.x - 280.0f)),
            std::min(caret_screen.y + line_h + 2.0f, ImGui::GetMainViewport()->Pos.y + ImGui::GetMainViewport()->Size.y - 200.0f));
        ImGui::SetNextWindowPos(popup_pos, ImGuiCond_Always);
        ImGui::SetNextWindowSizeConstraints(ImVec2(240.0f, 0.0f), ImVec2(440.0f, 220.0f));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, skin4(0.085f, 0.098f, 0.135f, 0.98f));
        ImGui::PushStyleColor(ImGuiCol_Border, skin4(0.28f, 0.56f, 0.72f, 0.9f));
        constexpr ImGuiWindowFlags pflags =
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing |
            ImGuiWindowFlags_NoNav;
        const std::string pwin = std::string("##AutoComplete_") + id;
        if (ImGui::Begin(pwin.c_str(), nullptr, pflags)) {
            ImGui::TextDisabled("Suggestions (Tab: accept | Alt+Up/Down: move | Esc: close)");
            ImGui::Separator();
            for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
                const auto& it = items_[static_cast<std::size_t>(i)];
                const bool sel = (i == selected_item_);
                ImGui::PushID(i);
                const std::string row_label = "[" + it.kind + "] " + it.label;
                if (ImGui::Selectable(row_label.c_str(), sel, ImGuiSelectableFlags_AllowDoubleClick)) {
                    const std::string_view sv(text);
                    const std::size_t cur = static_cast<std::size_t>(std::clamp(cursor_pos_, 0, static_cast<int>(sv.size())));
                    const std::size_t pstart = completionPrefixStart(lang_, sv, cur);
                    pending_replace_start_ = static_cast<int>(pstart);
                    pending_replace_end_ = static_cast<int>(cur);
                    pending_insert_ = it.insert_text;
                    pending_replace_completion_ = true;
                    popup_open_ = false;
                    popup_forced_ = false;
                    request_refocus_ = true;
                    changed = true;
                }
                if (sel && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY();
                if (!it.detail.empty()) {
                    ImGui::SameLine(0.0f, 10.0f);
                    ImGui::TextDisabled("%s", it.detail.c_str());
                }
                ImGui::PopID();
            }
        }
        ImGui::End();
        ImGui::PopStyleColor(2);
    }

    ImGui::PopFont();
    return changed;
}

} // namespace melovio::ui

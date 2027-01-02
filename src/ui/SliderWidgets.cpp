#include "SliderWidgets.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace melovio::ui {

namespace {

constexpr float kDragThresholdPx = 4.0f;
constexpr double kHoldToSlideSec = 0.16;

struct PendingClickState {
    ImGuiID id = 0;
    ImVec2 press_pos{0.0f, 0.0f};
    double press_time = 0.0;
    bool sliding = false;
};

PendingClickState& pendingState() {
    static PendingClickState s;
    return s;
}

const char* numericEditFormat(ImGuiDataType data_type, const char* format) {
    if (!format || format[0] == '\0' || std::strchr(format, '%') == nullptr) {
        return ImGui::DataTypeGetInfo(data_type)->PrintFmt;
    }
    return format;
}

float dataToFloat(ImGuiDataType data_type, const void* p) {
    switch (data_type) {
        case ImGuiDataType_Float:  return *static_cast<const float*>(p);
        case ImGuiDataType_Double: return static_cast<float>(*static_cast<const double*>(p));
        case ImGuiDataType_S32:    return static_cast<float>(*static_cast<const int*>(p));
        case ImGuiDataType_U32:    return static_cast<float>(*static_cast<const unsigned int*>(p));
        default:                   return 0.0f;
    }
}

float valueRatio(ImGuiDataType data_type, const void* p_val, const void* p_min, const void* p_max, ImGuiSliderFlags flags) {
    const float v = dataToFloat(data_type, p_val);
    const float lo = dataToFloat(data_type, p_min);
    const float hi = dataToFloat(data_type, p_max);
    if (std::fabs(hi - lo) <= 1e-12f) return 0.0f;
    const bool is_log = (flags & ImGuiSliderFlags_Logarithmic) != 0;
    if (is_log && lo >= 0.0f && hi > lo) {
        const float eps = std::max(1e-6f, (hi - lo) * 1e-4f);
        const float lv = std::log(std::max(eps, v));
        const float llo = std::log(std::max(eps, lo));
        const float lhi = std::log(std::max(eps, hi));
        if (std::fabs(lhi - llo) > 1e-12f) return std::clamp((lv - llo) / (lhi - llo), 0.0f, 1.0f);
    }
    return std::clamp((v - lo) / (hi - lo), 0.0f, 1.0f);
}

ImRect computeGrabRect(const ImRect& frame_bb,
                       ImGuiDataType data_type,
                       const void* p_val,
                       const void* p_min,
                       const void* p_max,
                       ImGuiSliderFlags flags,
                       bool vertical) {
    const ImGuiStyle& style = ImGui::GetStyle();
    const float grab_pad = 2.0f;
    const float t = valueRatio(data_type, p_val, p_min, p_max, flags);
    if (vertical) {
        const float inner_h = std::max(1.0f, frame_bb.GetHeight() - grab_pad * 2.0f);
        const float grab_sz = std::min(std::max(style.GrabMinSize, 10.0f), inner_h);
        const float usable = std::max(0.0f, inner_h - grab_sz);
        const float y = frame_bb.Max.y - grab_pad - grab_sz - t * usable;
        return ImRect(frame_bb.Min.x + grab_pad, y, frame_bb.Max.x - grab_pad, y + grab_sz);
    }
    const float inner_w = std::max(1.0f, frame_bb.GetWidth() - grab_pad * 2.0f);
    const float grab_sz = std::min(std::max(style.GrabMinSize, 10.0f), inner_w);
    const float usable = std::max(0.0f, inner_w - grab_sz);
    const float x = frame_bb.Min.x + grab_pad + t * usable;
    return ImRect(x, frame_bb.Min.y + grab_pad, x + grab_sz, frame_bb.Max.y - grab_pad);
}

ImRect widenedVerticalInputRect(const ImRect& frame_bb, ImGuiWindow* window) {
    const float min_w = std::max(68.0f, ImGui::GetFontSize() * 4.5f);
    const float h = ImGui::GetFrameHeight();
    const float cx = frame_bb.GetCenter().x;
    const float cy = frame_bb.GetCenter().y;
    const float w = std::max(frame_bb.GetWidth(), min_w);
    float x0 = cx - w * 0.5f;
    float x1 = cx + w * 0.5f;
    if (window) {
        const float win_min_x = window->Pos.x + 2.0f;
        const float win_max_x = window->Pos.x + window->Size.x - 2.0f;
        if (x0 < win_min_x) { x1 += (win_min_x - x0); x0 = win_min_x; }
        if (x1 > win_max_x) { x0 -= (x1 - win_max_x); x1 = win_max_x; }
        x0 = std::max(win_min_x, x0);
        x1 = std::min(win_max_x, x1);
    }
    return ImRect(x0, cy - h * 0.5f, std::max(x0 + 24.0f, x1), cy + h * 0.5f);
}

bool sliderImpl(const char* label,
                const ImRect& frame_bb,
                const ImRect& total_bb,
                ImGuiID id,
                ImGuiDataType data_type,
                void* p_data,
                const void* p_min,
                const void* p_max,
                const char* format,
                ImGuiSliderFlags flags,
                bool vertical) {
    using namespace ImGui;
    ImGuiWindow* window = GetCurrentWindow();
    ImGuiContext& g = *GImGui;
    const ImGuiStyle& style = g.Style;

    const char* label_end = FindRenderedTextEnd(label);
    const ImVec2 label_size = CalcTextSize(label, label_end, false);
    const bool temp_input_allowed = (flags & ImGuiSliderFlags_NoInput) == 0;

    if (!format) format = DataTypeGetInfo(data_type)->PrintFmt;

    const bool hovered = ItemHoverable(frame_bb, id, g.LastItemData.ItemFlags);
    bool temp_input_is_active = temp_input_allowed && TempInputIsActive(id);
    PendingClickState& ps = pendingState();

    if (!temp_input_is_active) {
        const bool clicked = hovered && IsMouseClicked(0, ImGuiInputFlags_None, id);
        const bool make_active = (clicked || g.NavActivateId == id);
        if (make_active && clicked) SetKeyOwner(ImGuiKey_MouseLeft, id);
        if (make_active && temp_input_allowed) {
            if ((clicked && g.IO.KeyCtrl) ||
                (g.NavActivateId == id && (g.NavActivateFlags & ImGuiActivateFlags_PreferInput))) {
                temp_input_is_active = true;
            }
        }
        if (make_active) {
            std::memcpy(&g.ActiveIdValueOnActivation, p_data, DataTypeGetInfo(data_type)->Size);
        }
        if (make_active && !temp_input_is_active) {
            SetActiveID(id, window);
            SetFocusID(id, window);
            FocusWindow(window);
            if (vertical)
                g.ActiveIdUsingNavDirMask |= (1 << ImGuiDir_Up) | (1 << ImGuiDir_Down);
            else
                g.ActiveIdUsingNavDirMask |= (1 << ImGuiDir_Left) | (1 << ImGuiDir_Right);
            if (clicked && temp_input_allowed) {
                ps.id = id;
                ps.press_pos = g.IO.MousePos;
                ps.press_time = g.Time;
                ps.sliding = false;
            } else {
                ps.id = 0;
                ps.sliding = true;
            }
        } else if (g.ActiveId == id && ps.id == id && !ps.sliding && temp_input_allowed) {
            const float dx = g.IO.MousePos.x - ps.press_pos.x;
            const float dy = g.IO.MousePos.y - ps.press_pos.y;
            const float dist = std::sqrt(dx * dx + dy * dy);
            const double held = g.Time - ps.press_time;
            if (g.IO.MouseDown[0]) {
                if (dist >= kDragThresholdPx || held >= kHoldToSlideSec) {
                    ps.sliding = true;
                }
            } else {
                // Released quickly without dragging -> open numeric input box!
                ps.id = 0;
                temp_input_is_active = true;
            }
        }
    }

    if (temp_input_is_active) {
        const bool clamp_enabled = (flags & ImGuiSliderFlags_ClampOnInput) != 0;
        const ImRect input_bb = vertical ? widenedVerticalInputRect(frame_bb, window) : frame_bb;
        const char* edit_fmt = numericEditFormat(data_type, format);
        return TempInputScalar(input_bb, id, label, data_type, p_data, edit_fmt,
                               clamp_enabled ? p_min : nullptr,
                               clamp_enabled ? p_max : nullptr);
    }

    // Draw frame
    const ImU32 frame_col = GetColorU32(g.ActiveId == id ? ImGuiCol_FrameBgActive
                                        : hovered        ? ImGuiCol_FrameBgHovered
                                                         : ImGuiCol_FrameBg);
    RenderNavCursor(frame_bb, id);
    RenderFrame(frame_bb.Min, frame_bb.Max, frame_col, vertical, style.FrameRounding);
    if (!vertical) RenderFrameBorder(frame_bb.Min, frame_bb.Max, style.FrameRounding);

    // Wait before invoking SliderBehavior while deciding between click vs hold/drag
    bool value_changed = false;
    ImRect grab_bb;
    if (g.ActiveId == id && ps.id == id && !ps.sliding) {
        grab_bb = computeGrabRect(frame_bb, data_type, p_data, p_min, p_max, flags, vertical);
    } else {
        const ImGuiSliderFlags behavior_flags = vertical ? (flags | ImGuiSliderFlags_Vertical) : flags;
        value_changed = SliderBehavior(frame_bb, id, data_type, p_data, p_min, p_max, format, behavior_flags, &grab_bb);
        if (value_changed) MarkItemEdited(id);
    }

    if ((vertical && grab_bb.Max.y > grab_bb.Min.y) || (!vertical && grab_bb.Max.x > grab_bb.Min.x)) {
        const ImGuiCol grab_col = g.ActiveId == id ? ImGuiCol_SliderGrabActive : ImGuiCol_SliderGrab;
        if (vertical) {
            window->DrawList->AddRectFilled(grab_bb.Min, grab_bb.Max, GetColorU32(grab_col), style.GrabRounding);
        } else {
            // The bar is filled up to the value, and the number on it stays readable.
            const float x = ImLerp(frame_bb.Min.x, frame_bb.Max.x, (grab_bb.Min.x - frame_bb.Min.x - 2.0f) / std::max(1.0f, frame_bb.GetWidth() - grab_bb.GetWidth() - 4.0f));
            const float line = std::max(2.0f, std::floor(GetFontSize() / 7.0f));
            const float at = ImClamp(x, frame_bb.Min.x + line, frame_bb.Max.x);
            window->DrawList->PushClipRect(frame_bb.Min, ImVec2(at, frame_bb.Max.y), true);
            window->DrawList->AddRectFilled(frame_bb.Min, frame_bb.Max, GetColorU32(grab_col, hovered || g.ActiveId == id ? 0.34f : 0.24f), style.FrameRounding);
            window->DrawList->PopClipRect();
            window->DrawList->AddRectFilled(ImVec2(at - line, frame_bb.Min.y + 2.0f), ImVec2(at, frame_bb.Max.y - 2.0f), GetColorU32(grab_col), 1.0f);
        }
    }

    const bool is_mixed = (g.LastItemData.ItemFlags & ImGuiItemFlags_MixedValue) != 0;
    char value_buf[64];
    const char* value_buf_end = value_buf + DataTypeFormatString(
        value_buf, IM_COUNTOF(value_buf), data_type, p_data,
        (is_mixed && g.MixedValueLabel != nullptr) ? g.MixedValueLabel : format);
    if (is_mixed) PushStyleColor(ImGuiCol_Text, g.Style.Colors[ImGuiCol_TextMixedValue]);
    if (vertical)
        RenderTextClipped(ImVec2(frame_bb.Min.x, frame_bb.Min.y + style.FramePadding.y), frame_bb.Max, value_buf, value_buf_end, nullptr, ImVec2(0.5f, 0.0f));
    else
        RenderTextClipped(frame_bb.Min, frame_bb.Max, value_buf, value_buf_end, nullptr, ImVec2(0.5f, 0.5f));
    if (is_mixed) PopStyleColor();

    if (label_size.x > 0.0f) {
        RenderText(ImVec2(frame_bb.Max.x + style.ItemInnerSpacing.x, frame_bb.Min.y + style.FramePadding.y),
                   label, label_end, false);
    }

    // Ensure subsequent IsItemHovered() / hint() reflects the full slider widget cleanly
    (void)total_bb;
    return value_changed;
}

} // namespace

bool sliderScalar(const char* label,
                  ImGuiDataType data_type,
                  void* p_data,
                  const void* p_min,
                  const void* p_max,
                  const char* format,
                  ImGuiSliderFlags flags) {
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return false;

    const ImGuiStyle& style = ImGui::GetStyle();
    const ImGuiID id = window->GetID(label);
    const float w = ImGui::CalcItemWidth();
    const char* label_end = ImGui::FindRenderedTextEnd(label);
    const ImVec2 label_size = ImGui::CalcTextSize(label, label_end, false);
    const ImRect frame_bb(window->DC.CursorPos, window->DC.CursorPos + ImVec2(w, label_size.y + style.FramePadding.y * 2.0f));
    const ImRect total_bb(frame_bb.Min, frame_bb.Max + ImVec2(label_size.x > 0.0f ? style.ItemInnerSpacing.x + label_size.x : 0.0f, 0.0f));

    const bool temp_input_allowed = (flags & ImGuiSliderFlags_NoInput) == 0;
    ImGui::ItemSize(total_bb, style.FramePadding.y);
    if (!ImGui::ItemAdd(total_bb, id, &frame_bb, temp_input_allowed ? ImGuiItemFlags_Inputable : 0))
        return false;

    return sliderImpl(label, frame_bb, total_bb, id, data_type, p_data, p_min, p_max, format, flags, false);
}

bool sliderFloat(const char* label, float* v, float v_min, float v_max, const char* format, ImGuiSliderFlags flags) {
    return sliderScalar(label, ImGuiDataType_Float, v, &v_min, &v_max, format, flags);
}

bool sliderInt(const char* label, int* v, int v_min, int v_max, const char* format, ImGuiSliderFlags flags) {
    return sliderScalar(label, ImGuiDataType_S32, v, &v_min, &v_max, format, flags);
}

bool vSliderScalar(const char* label,
                   const ImVec2& size,
                   ImGuiDataType data_type,
                   void* p_data,
                   const void* p_min,
                   const void* p_max,
                   const char* format,
                   ImGuiSliderFlags flags) {
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return false;

    const ImGuiStyle& style = ImGui::GetStyle();
    const ImGuiID id = window->GetID(label);
    const char* label_end = ImGui::FindRenderedTextEnd(label);
    const ImVec2 label_size = ImGui::CalcTextSize(label, label_end, false);
    const ImRect frame_bb(window->DC.CursorPos, window->DC.CursorPos + size);
    const ImRect total_bb(frame_bb.Min, frame_bb.Max + ImVec2(label_size.x > 0.0f ? style.ItemInnerSpacing.x + label_size.x : 0.0f, 0.0f));

    const bool temp_input_allowed = (flags & ImGuiSliderFlags_NoInput) == 0;
    ImGui::ItemSize(total_bb, style.FramePadding.y);
    if (!ImGui::ItemAdd(frame_bb, id, &frame_bb, temp_input_allowed ? ImGuiItemFlags_Inputable : 0))
        return false;

    return sliderImpl(label, frame_bb, total_bb, id, data_type, p_data, p_min, p_max, format, flags, true);
}

bool vSliderFloat(const char* label, const ImVec2& size, float* v, float v_min, float v_max, const char* format, ImGuiSliderFlags flags) {
    return vSliderScalar(label, size, ImGuiDataType_Float, v, &v_min, &v_max, format, flags);
}

} // namespace melovio::ui

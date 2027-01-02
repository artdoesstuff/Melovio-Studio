#pragma once

// Small controls that several screens use.

#include <imgui.h>
#include "SliderWidgets.hpp"
#include "../app/Skin.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <string>
#include <vector>

namespace melovio::ui {

// These change with the theme.
inline ImVec4 kGood{0.42f, 0.86f, 0.68f, 1.0f};
inline ImVec4 kWarn{0.95f, 0.76f, 0.32f, 1.0f};
inline ImVec4 kBad{0.96f, 0.42f, 0.40f, 1.0f};

inline void hint(const char* text) {
    if (text && text[0] && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 24.0f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

inline bool primaryButton(const char* label, ImVec2 size = {}) {
    ImGui::PushStyleColor(ImGuiCol_Button, skin4(0.122f, 0.431f, 0.416f, 1.0f));        // #1F6E6A
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, skin4(0.157f, 0.537f, 0.518f, 1.0f)); // #288984
    const bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleColor(2);
    return pressed;
}

/// What to do in a place that is still empty, in its middle. Lets clicks through.
inline void emptyState(ImVec2 from, ImVec2 to, const char* title, const char* text) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float wrap = std::min(ImGui::GetFontSize() * 26.0f, to.x - from.x - 20.0f);
    if (wrap < 60.0f) return;
    const ImVec2 a = ImGui::CalcTextSize(title), b = ImGui::CalcTextSize(text, nullptr, false, wrap);
    const float y = (from.y + to.y - a.y - b.y - 6.0f) * 0.5f, x = (from.x + to.x) * 0.5f;
    if (y < from.y) return;
    dl->AddText({x - a.x * 0.5f, y}, ImGui::GetColorU32(ImGuiCol_Text, 0.8f), title);
    dl->AddText(nullptr, 0.0f, {x - b.x * 0.5f, y + a.y + 6.0f}, ImGui::GetColorU32(ImGuiCol_TextDisabled), text, nullptr, wrap);
}

/// A button on the same line, or on the next one when there is no room for it.
inline void flow(const char* next_label, float spacing = -1.0f) {
    const float width = ImGui::CalcTextSize(next_label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f;
    const float right = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x;
    const float gap = spacing < 0.0f ? ImGui::GetStyle().ItemSpacing.x : spacing;
    if (ImGui::GetItemRectMax().x + gap + width < right) ImGui::SameLine(0.0f, gap);
}

namespace widget_detail {
inline int growString(ImGuiInputTextCallbackData* d) {
    if (d->EventFlag == ImGuiInputTextFlags_CallbackResize) {
        auto* s = static_cast<std::string*>(d->UserData);
        s->resize(static_cast<std::size_t>(d->BufTextLen));
        d->Buf = s->data();
    }
    return 0;
}
} // namespace widget_detail

inline bool inputText(const char* label, std::string& s, const char* empty = "", ImGuiInputTextFlags flags = 0) {
    return ImGui::InputTextWithHint(label, empty, s.data(), s.capacity() + 1u, flags | ImGuiInputTextFlags_CallbackResize, &widget_detail::growString, &s);
}
inline bool inputLines(const char* label, std::string& s, ImVec2 size, ImGuiInputTextFlags flags = 0) {
    return ImGui::InputTextMultiline(label, s.data(), s.capacity() + 1u, size, flags | ImGuiInputTextFlags_CallbackResize, &widget_detail::growString, &s);
}

template <std::size_t N>
bool combo(const char* label, int& index, const std::array<const char*, N>& names) {
    return ImGui::Combo(label, &index, names.data(), static_cast<int>(N));
}

inline bool containsNoCase(const std::string& text, const std::string& part) {
    const auto same = [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); };
    return std::search(text.begin(), text.end(), part.begin(), part.end(), same) != text.end();
}

/// Whether each word of `words` is somewhere in the text: "warm piano" finds "Piano ... soft, warm".
inline bool containsWords(const std::string& text, const std::string& words) {
    if (containsNoCase(text, words)) return true;
    for (std::size_t at = 0u; at < words.size();) {
        const std::size_t end = std::min(words.find_first_of(" ,", at), words.size());
        if (end > at && !containsNoCase(text, words.substr(at, end - at))) return false;
        at = end + 1u;
    }
    return true;
}

/// A menu with a search field. `names` may be long. `none` is an entry of its own for the empty name.
inline bool searchCombo(const char* label, std::string& value, const std::vector<std::string>& names, const char* none = nullptr) {
    bool changed = false;
    const char* shown = value.empty() ? (none ? none : "") : value.c_str();
    if (!ImGui::BeginCombo(label, shown, ImGuiComboFlags_HeightLarge)) return false;
    static std::string search;
    if (ImGui::IsWindowAppearing()) {
        search.clear();
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(-1.0f);
    inputText("##search", search, "Search");
    if (none && search.empty() && ImGui::Selectable(none, value.empty())) { value.clear(); changed = true; }
    int id = 0;
    for (const auto& n : names) {
        ImGui::PushID(id++);
        if (search.empty() || containsWords(n, search)) {
            if (ImGui::Selectable(n.c_str(), n == value)) { value = n; changed = true; }
            if (n == value && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY();
        }
        ImGui::PopID();
    }
    ImGui::EndCombo();
    return changed;
}

inline std::string fileName(const std::string& path) { return std::filesystem::path(path).filename().string(); }

} // namespace melovio::ui

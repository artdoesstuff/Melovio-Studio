#include "ShellWindows.hpp"

#include "Widgets.hpp"

#include "../app/Theme.hpp"
#include "../state/Fuzzy.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <utility>

namespace melovio::ui {

namespace {
bool beginCentered(const char* name, bool* open, ImVec2 size, ImGuiWindowFlags flags = 0) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    size.x = std::min(size.x, vp->WorkSize.x * 0.95f);
    size.y = std::min(size.y, vp->WorkSize.y * 0.92f);
    ImGui::SetNextWindowSize(size, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(vp->GetWorkCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    return ImGui::Begin(name, open, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | flags);
}

bool closedByEscape() {
    return ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Escape) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
}

/// A wide button with a name and a line on what it does.
bool card(const char* id, const std::string& name, const std::string& about, float width) {
    const auto& style = ImGui::GetStyle();
    const float line = ImGui::GetTextLineHeight();
    const ImVec2 size(width, line * 2.0f + style.FramePadding.y * 2.0f + 8.0f);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    const bool pressed = ImGui::Button(id, size);
    ImGui::PopStyleVar();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float x = at.x + style.FramePadding.x + 2.0f, right = at.x + size.x - style.FramePadding.x;
    const float y = at.y + style.FramePadding.y + 2.0f;
    ImGui::RenderTextEllipsis(dl, ImVec2(x, y), ImVec2(right, y + line), right, name.c_str(), nullptr, nullptr);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::RenderTextEllipsis(dl, ImVec2(x, y + line + 4.0f), ImVec2(right, y + line * 2.0f + 4.0f), right, about.c_str(), nullptr, nullptr);
    ImGui::PopStyleColor();
    return pressed;
}
} // namespace

void ShellWindows::openPalette() {
    palette_opening_ = true;
}

void ShellWindows::render() {
    renderWelcome();
    renderShortcuts();
    renderPreferences();
    renderPalette();
}

void ShellWindows::renderPalette() {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float em = ImGui::GetFontSize();
    if (palette_opening_) {
        palette_opening_ = false;
        palette_ = true;
        query_.clear();
        shown_query_ = "\n";
        offered_ = actions;
        if (more_actions) for (auto& a : more_actions()) offered_.push_back(std::move(a));
        std::erase_if(offered_, [](const Action& a) { return !a.run; });
        ImGui::OpenPopup("##Palette");
    }
    if (!palette_) return;
    ImGui::SetNextWindowPos(ImVec2(vp->GetCenter().x, vp->WorkPos.y + vp->WorkSize.y * 0.12f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(std::min(em * 40.0f, vp->WorkSize.x * 0.9f), 0.0f));
    if (!ImGui::BeginPopup("##Palette", ImGuiWindowFlags_NoMove)) { palette_ = false; return; }
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-1.0f);
    const bool enter = inputText("##query", query_, "What do you want to do?", ImGuiInputTextFlags_EnterReturnsTrue);
    if (query_ != shown_query_) {
        shown_query_ = query_;
        found_.clear();
        std::vector<std::pair<int, std::size_t>> ranked;
        for (std::size_t i = 0u; i < offered_.size(); ++i)
            if (const int s = melovio::state::fuzzyScore(query_, offered_[i].name + " " + offered_[i].group); s > 0) ranked.emplace_back(query_.empty() ? 0 : s, i);
        std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (const auto& r : ranked) found_.push_back(r.second);
        chosen_ = 0;
    }
    const int count = static_cast<int>(found_.size());
    bool moved = false;
    if (count > 0) {
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) { chosen_ = (chosen_ + 1) % count; moved = true; }
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) { chosen_ = (chosen_ + count - 1) % count; moved = true; }
    }
    int pressed = enter && count > 0 ? chosen_ : -1;
    const float row = ImGui::GetTextLineHeightWithSpacing() + 2.0f;
    if (ImGui::BeginChild("##found", ImVec2(0.0f, row * static_cast<float>(std::clamp(count, 1, 14)) + 4.0f), 0, ImGuiWindowFlags_NoNav)) {
        if (count == 0) ImGui::TextDisabled("Nothing found.");
        ImGuiListClipper clip;
        clip.Begin(count, row);
        if (moved) clip.IncludeItemByIndex(chosen_);
        while (clip.Step()) {
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                const Action& a = offered_[found_[static_cast<std::size_t>(i)]];
                ImGui::PushID(i);
                if (ImGui::Selectable("##row", i == chosen_, 0, ImVec2(0.0f, row - ImGui::GetStyle().ItemSpacing.y))) pressed = i;
                if (moved && i == chosen_) ImGui::SetScrollHereY();
                ImGui::SameLine(6.0f);
                ImGui::TextUnformatted(a.name.c_str());
                const std::string right = a.keys.empty() ? a.group : a.keys;
                const float width = ImGui::CalcTextSize(right.c_str()).x;
                ImGui::SameLine(ImGui::GetWindowWidth() - width - ImGui::GetStyle().ScrollbarSize - 8.0f);
                ImGui::TextDisabled("%s", right.c_str());
                ImGui::PopID();
            }
        }
    }
    ImGui::EndChild();
    std::function<void()> run;
    if (pressed >= 0) {
        run = offered_[found_[static_cast<std::size_t>(pressed)]].run;
        ImGui::CloseCurrentPopup();
    } else if (ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    if (run) run();
}

void ShellWindows::renderWelcome() {
    if (!welcome_) return;
    const float em = ImGui::GetFontSize();
    bool open = true;
    if (beginCentered("Welcome", &open, ImVec2(em * 52.0f, em * 33.0f))) {
        // Work that begins somewhere else needs no welcome any more.
        if (!ImGui::IsWindowAppearing() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) open = false;
        ImVec2 logo;
        if (const ImTextureID tex = melovio::app::themeLogo(logo); tex != ImTextureID{}) {
            const float k = std::min({em * 20.0f / logo.x, em * 5.0f / logo.y, 1.0f});
            ImGui::Image(tex, ImVec2(logo.x * k, logo.y * k));
        } else {
            ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.7f);
            ImGui::TextUnformatted("Melovio Studio");
            ImGui::PopFont();
        }
        ImGui::Spacing();
        const float height = ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing() - 10.0f;
        if (ImGui::BeginTable("##columns", 2, ImGuiTableFlags_SizingStretchSame, ImVec2(0.0f, height))) {
            ImGui::TableNextColumn();
            ImGui::BeginChild("##new", ImVec2(0.0f, height - 6.0f));
            ImGui::SeparatorText("Start");
            std::function<void()> go;
            for (std::size_t i = 0u; i < templates.size(); ++i)
                if (card(("##template" + std::to_string(i)).c_str(), templates[i].name, templates[i].about, ImGui::GetContentRegionAvail().x)) go = templates[i].run;
            ImGui::EndChild();
            ImGui::TableNextColumn();
            ImGui::BeginChild("##recent", ImVec2(0.0f, height - 6.0f));
            ImGui::SeparatorText("Recent projects");
            std::string forget;
            for (const auto& path : settings_.recent()) {
                ImGui::PushID(path.c_str());
                const auto folder = std::filesystem::path(path).parent_path().string();
                if (card("##project", fileName(path), folder, ImGui::GetContentRegionAvail().x)) go = [this, path] { open_recent(path); };
                hint(path.c_str());
                if (ImGui::BeginPopupContextItem("##menu")) {
                    if (ImGui::MenuItem("Take off this list")) forget = path;
                    ImGui::EndPopup();
                }
                ImGui::PopID();
            }
            if (!forget.empty()) settings_.forget(forget);
            if (settings_.recent().empty()) ImGui::TextWrapped("Projects that you save or open will be listed here.");
            ImGui::Spacing();
            if (ImGui::Button("Open a project...")) go = open_project;
            ImGui::EndChild();
            ImGui::EndTable();
            if (go) { open = false; go(); }
        }
        bool show = settings_.flag("welcome", true);
        if (ImGui::Checkbox("Show this when Studio starts", &show)) settings_.set("welcome", show);
        const char* tip = "Ctrl+K finds every command.  F1 lists the shortcuts.";
        const float width = ImGui::CalcTextSize(tip).x;
        if (ImGui::GetContentRegionAvail().x > 0.0f && ImGui::GetWindowWidth() > width + em * 20.0f) {
            ImGui::SameLine(ImGui::GetWindowWidth() - width - ImGui::GetStyle().WindowPadding.x);
            ImGui::TextDisabled("%s", tip);
        }
        if (closedByEscape()) open = false;
    }
    ImGui::End();
    if (!open) welcome_ = false;
}

void ShellWindows::renderShortcuts() {
    if (!shortcuts_) return;
    const float em = ImGui::GetFontSize();
    if (beginCentered("Shortcuts", &shortcuts_, ImVec2(em * 40.0f, em * 38.0f))) {
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(-1.0f);
        inputText("##find", shortcut_query_, "Find a shortcut");
        ImGui::BeginChild("##list");
        std::string group;
        bool table = false;
        for (const auto& a : actions) {
            if (a.keys.empty()) continue;
            if (!shortcut_query_.empty() && !containsNoCase(a.name, shortcut_query_) && !containsNoCase(a.keys, shortcut_query_)) continue;
            if (a.group != group) {
                if (table) ImGui::EndTable();
                group = a.group;
                ImGui::SeparatorText(group.c_str());
                table = ImGui::BeginTable(group.c_str(), 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp);
                if (table) { ImGui::TableSetupColumn("what", 0, 0.66f); ImGui::TableSetupColumn("keys", 0, 0.34f); }
            }
            if (!table) continue;
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(a.name.c_str());
            ImGui::TableNextColumn();
            ImGui::TextColored(melovio::app::palette::kAccentPrimary, "%s", a.keys.c_str());
        }
        if (table) ImGui::EndTable();
        ImGui::EndChild();
        if (closedByEscape()) shortcuts_ = false;
    }
    ImGui::End();
}

void ShellWindows::renderPreferences() {
    if (!preferences_) return;
    const float em = ImGui::GetFontSize();
    if (beginCentered("Preferences", &preferences_, ImVec2(em * 34.0f, em * 30.0f))) {
        const float field = em * 16.0f;
        ImGui::SeparatorText("Look");
        ImGui::SetNextItemWidth(field);
        themes_.renderPicker();
        if (scale_ <= 0.0f) scale_ = settings_.number("scale", 1.0f) * 100.0f;
        ImGui::SetNextItemWidth(field);
        sliderFloat("Size of the interface", &scale_, 70.0f, 200.0f, "%.0f %%", ImGuiSliderFlags_AlwaysClamp);
        // The slider would run away under the mouse if it grew while it is dragged.
        if (ImGui::IsItemDeactivatedAfterEdit()) { settings_.set("scale", scale_ / 100.0f); if (set_scale) set_scale(scale_ / 100.0f); }

        ImGui::SeparatorText("Start and saving");
        bool welcome = settings_.flag("welcome", true);
        if (ImGui::Checkbox("Show the welcome window when Studio starts", &welcome)) settings_.set("welcome", welcome);
        bool autosave = settings_.flag("autosave", true);
        if (ImGui::Checkbox("Save projects that have a file by themselves", &autosave)) settings_.set("autosave", autosave);
        hint("Every 30 seconds, if something has changed.");

        ImGui::SeparatorText("Discord");
        bool on = settings_.flag("discord", false);
        if (ImGui::Checkbox("Show in my Discord status that I use Melovio Studio", &on)) settings_.set("discord", on);
        hint("Needs the Discord app on this computer. Your friends see the tab you are working in and for how long.");
        ImGui::BeginDisabled(!on);
        bool name = settings_.flag("discord_project", false);
        if (ImGui::Checkbox("Also show the name of the project", &name)) settings_.set("discord_project", name);
        ImGui::EndDisabled();
        if (on) {
            using Status = melovio::app::DiscordPresence::Status;
            ImGui::TextDisabled("%s", discord_.status() == Status::Connected ? "Connected to Discord." : "Looking for the Discord app...");
        }
        if (closedByEscape()) preferences_ = false;
    }
    ImGui::End();
}

} // namespace melovio::ui

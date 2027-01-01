#include "Dockspace.hpp"
#include "Theme.hpp"

#include <imgui_internal.h>

namespace melovio::app {

namespace {
constexpr const char* kTabHints[kTabs] = {
    "Tracks and clips on the timeline",
    "Write a score, let the composer write one, or hum a tune",
    "The piano roll and the sound of a MIDI track",
    "Lyrics, melody and expression for Yune, and the voice creator",
    "Design sound effects and build scenes",
    "Levels, effects, ducking and the vocoder",
    "Edit audio, master the song, measure it, check for a watermark",
    "MASL animation, shaders, nodes & 3D SDFs in time with the music",
};
} // namespace

void Dockspace::setAnimateLayout(AnimateLayout layout) {
    animate_layout_ = layout;
    layouts_[static_cast<std::size_t>(Tab::Animate)].ini.clear();
    layouts_[static_cast<std::size_t>(Tab::Animate)].front.clear();
    if (tab_ == Tab::Animate) build_ = true;
}

void Dockspace::beginFrame() {
    if (next_ == tab_) return;
    if (!build_) {
        auto& left = layouts_[static_cast<std::size_t>(tab_)];
        std::size_t size = 0u;
        const char* ini = ImGui::SaveIniSettingsToMemory(&size);
        left.ini.assign(ini, size);
        left.front.clear();
        for (const ImGuiWindow* w : ImGui::GetCurrentContext()->Windows)
            if (w->DockIsActive && w->DockTabIsVisible && w->DockNode && w->DockNode->Windows.Size > 1) left.front.push_back(w->Name);
    }
    tab_ = next_;
    const auto& kept = layouts_[static_cast<std::size_t>(tab_)];
    build_ = kept.ini.empty();
    if (build_) return;
    ImGui::LoadIniSettingsFromMemory(kept.ini.data(), kept.ini.size());
    front_ = kept.front;
    raise_ = 2;
}

Command Dockspace::renderBars(const std::string& file, bool unsaved) {
    Command cmd = Command::None;
    const auto item = [&](const char* label, const char* key, Command c, bool enabled = true) {
        if (ImGui::MenuItem(label, key, false, enabled)) cmd = c;
    };
    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu("File")) {
            item("New project", "Ctrl+N", Command::New);
            item("Open project...", "Ctrl+O", Command::Open);
            item("Save", "Ctrl+S", Command::Save);
            item("Save as...", "Ctrl+Shift+S", Command::SaveAs);
            ImGui::Separator();
            item("Add audio...", "Ctrl+I", Command::ImportAudio);
            item("Add MIDI (.mid)...", "Ctrl+M", Command::ImportMidi);
            item("Open a score (.wscore)...", nullptr, Command::OpenScore);
            ImGui::Separator();
            item("Export audio...", "Ctrl+E", Command::ExportAudio);
            item("Export MIDI (.mid)...", nullptr, Command::ExportMidi);
            item("Export score (.wscore)...", nullptr, Command::ExportScore);
            item("Export for Wauvio (.mvp)...", nullptr, Command::ExportWauvio);
            ImGui::Separator();
            item("Quit", "Alt+F4", Command::Quit);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Edit")) {
            const auto& u = studio_.undo;
            item(("Undo " + u.undoLabel()).c_str(), "Ctrl+Z", Command::Undo, u.canUndo());
            item(("Redo " + u.redoLabel()).c_str(), "Ctrl+Y", Command::Redo, u.canRedo());
            ImGui::Separator();
            item("Write the tracks as a score", nullptr, Command::SongToScore);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("View")) {
            for (int i = 0; i < kTabs; ++i)
                if (ImGui::MenuItem(kTabNames[i], ("Ctrl+" + std::to_string(i + 1)).c_str(), static_cast<int>(tab_) == i)) go(static_cast<Tab>(i));
            ImGui::Separator();
            if (ImGui::BeginMenu("Theme")) {
                const StudioTheme cur = currentStudioTheme();
                if (ImGui::MenuItem("Obsidian Studio (1.3)", nullptr, cur == StudioTheme::Obsidian)) applyStudioTheme(StudioTheme::Obsidian);
                if (ImGui::MenuItem("Classic Navy (1.2)", nullptr, cur == StudioTheme::ClassicNavy)) applyStudioTheme(StudioTheme::ClassicNavy);
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Animate Layout")) {
                if (ImGui::MenuItem("Stage (Default)", nullptr, animate_layout_ == AnimateLayout::Stage)) setAnimateLayout(AnimateLayout::Stage);
                if (ImGui::MenuItem("Code + Preview", nullptr, animate_layout_ == AnimateLayout::Code)) setAnimateLayout(AnimateLayout::Code);
                if (ImGui::MenuItem("Shader & Nodes", nullptr, animate_layout_ == AnimateLayout::Nodes)) setAnimateLayout(AnimateLayout::Nodes);
                if (ImGui::MenuItem("3D Studio", nullptr, animate_layout_ == AnimateLayout::Scene3D)) setAnimateLayout(AnimateLayout::Scene3D);
                ImGui::EndMenu();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Reset the layout of this tab")) build_ = true;
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Audio")) {
            item("Audio devices...", nullptr, Command::AudioSettings);
            ImGui::EndMenu();
        }
        const std::string name = file + (unsaved ? " (unsaved)" : "");
        const float width = ImGui::CalcTextSize(name.c_str()).x + ImGui::GetStyle().ItemSpacing.x * 2.0f;
        if (ImGui::GetContentRegionAvail().x > width) {
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - width);
            ImGui::TextColored(unsaved ? palette::kAccentKeyframe : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled), "%s", name.c_str());
        }
        ImGui::EndMainMenuBar();
    }
    renderTabs();
    return cmd;
}

void Dockspace::renderTabs() {
    const auto& style = ImGui::GetStyle();
    const float height = ImGui::GetFrameHeight() + style.WindowPadding.y * 2.0f;
    constexpr auto kBar = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::BeginViewportSideBar("##Tabs", ImGui::GetMainViewport(), ImGuiDir_Up, height, kBar)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        for (int i = 0; i < kTabs; ++i) {
            if (i) ImGui::SameLine(0.0f, 4.0f);
            const bool active = static_cast<int>(tab_) == i;
            const bool is_animate = static_cast<Tab>(i) == Tab::Animate;
            const ImVec4 accent = is_animate ? palette::kAccentAnimate : palette::kAccentPrimary;
            ImGui::PushStyleColor(ImGuiCol_Button, active ? ImVec4(0.114f, 0.125f, 0.165f, 1.0f) : ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.16f, 0.175f, 0.225f, 0.85f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.19f, 0.21f, 0.27f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            ImGui::PushStyleColor(ImGuiCol_Text, active ? ImVec4(0.95f, 0.96f, 0.98f, 1.0f) : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            if (ImGui::Button(kTabNames[i])) go(static_cast<Tab>(i));
            const ImVec2 rmin = ImGui::GetItemRectMin();
            const ImVec2 rmax = ImGui::GetItemRectMax();
            ImGui::PopStyleColor(5);
            if (active) {
                const float inset = 4.0f;
                dl->AddRectFilled(ImVec2(rmin.x + inset, rmax.y - 2.5f), ImVec2(rmax.x - inset, rmax.y),
                                  ImGui::ColorConvertFloat4ToU32(accent), 1.5f);
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s (Ctrl+%d)", kTabHints[i], i + 1);
        }

        // To the right: what is running, or what was just said.
        const bool previewing = studio_.engine.telemetry().preview_playing.load(std::memory_order_relaxed);
        std::string text = studio_.message();
        ImVec4 color = studio_.messageIsError() ? ImVec4(0.96f, 0.42f, 0.40f, 1.0f) : ImVec4(0.42f, 0.86f, 0.68f, 1.0f);
        if (text.empty() && !studio_.jobs.idle()) {
            static constexpr const char* kDots[4] = {"", ".", "..", "..."};
            text = studio_.jobs.summary() + kDots[static_cast<int>(ImGui::GetTime() * 2.5) % 4];
            color = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
        }
        ImGui::SameLine(0.0f, 16.0f);
        const float stop = previewing ? ImGui::CalcTextSize("Stop listening").x + style.FramePadding.x * 2.0f + style.ItemSpacing.x : 0.0f;
        const float left = ImGui::GetCursorPosX();
        const float room = ImGui::GetContentRegionAvail().x - stop;
        if (!text.empty() && room > 40.0f) {
            const float width = std::min(ImGui::CalcTextSize(text.c_str()).x, room);
            ImGui::SetCursorPosX(left + room - width);
            ImGui::AlignTextToFramePadding();
            const ImVec2 at = ImGui::GetCursorScreenPos();
            ImGui::PushStyleColor(ImGuiCol_Text, color);
            const float y = at.y + style.FramePadding.y;
            ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), ImVec2(at.x, y), ImVec2(at.x + width + 1.0f, y + ImGui::GetFontSize()),
                                      at.x + width + 1.0f, text.c_str(), nullptr, nullptr);
            ImGui::PopStyleColor();
            ImGui::Dummy(ImVec2(width, ImGui::GetFrameHeight()));
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text.c_str());
        }
        if (previewing) {
            if (!text.empty() && room > 40.0f) ImGui::SameLine();
            else ImGui::SetCursorPosX(left + room);
            if (ImGui::Button("Stop listening")) studio_.engine.stopPreview();
            if (ImGui::IsItemHovered() && !studio_.previewing().empty()) ImGui::SetTooltip("%s", studio_.previewing().c_str());
        }
    }
    ImGui::End();
}

void Dockspace::renderSpace() {
    const ImGuiID space = ImGui::DockSpaceOverViewport(ImHashStr("Studio"), ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode);
    if (build_) buildLayout(space, tab_);
    build_ = false;
    // Screens come to the front as they appear, so the ones that belong there wait until all have appeared.
    if (raise_ > 0 && --raise_ == 0)
        for (const auto& w : front_) ImGui::SetWindowFocus(w.c_str());
}

void Dockspace::buildLayout(ImGuiID space, Tab tab) {
    using namespace ImGui;
    front_.clear();
    raise_ = 2;
    DockBuilderRemoveNode(space);
    DockBuilderAddNode(space, ImGuiDockNodeFlags_DockSpace);
    DockBuilderSetNodeSize(space, GetMainViewport()->WorkSize);

    ImGuiID main = space;
    const auto split = [&](ImGuiDir side, float share) { return DockBuilderSplitNode(main, side, share, nullptr, &main); };
    // Several screens in one place; the first is in front.
    const auto stack = [&](ImGuiID node, std::initializer_list<const char*> windows) {
        for (const char* w : windows) DockBuilderDockWindow(w, node);
        front_.emplace_back(*windows.begin());
    };
    switch (tab) {
        case Tab::Arrange:
            DockBuilderDockWindow("Browser", split(ImGuiDir_Left, 0.19f));
            DockBuilderDockWindow("Mixer", split(ImGuiDir_Down, 0.36f));
            DockBuilderDockWindow("Timeline / Arrangement", main);
            break;
        case Tab::Write:
            stack(main, {"Score", "Composer", "Hum"});
            break;
        case Tab::Notes:
            DockBuilderDockWindow("Browser", split(ImGuiDir_Left, 0.19f));
            DockBuilderDockWindow("Sound & Note", split(ImGuiDir_Right, 0.30f));
            DockBuilderDockWindow("MIDI Piano Roll", main);
            break;
        case Tab::Voice: {
            DockBuilderDockWindow("Voice Settings", split(ImGuiDir_Right, 0.27f));
            const ImGuiID lanes = split(ImGuiDir_Down, 0.27f);
            DockBuilderDockWindow("Vocal Expression Lanes", lanes);
            stack(main, {"Vocal Synth Editor (Yune)", "Melovio Voice Creator (.mvc)"});
            break;
        }
        case Tab::Sound:
            stack(main, {"Sound Designer", "Scenes"});
            break;
        case Tab::Mix: {
            const ImGuiID right = split(ImGuiDir_Right, 0.38f);
            stack(right, {"Effects", "Between Tracks"});
            DockBuilderDockWindow("Mixer", main);
            break;
        }
        case Tab::Master: {
            const ImGuiID right = split(ImGuiDir_Right, 0.30f);
            stack(right, {"Mastering", "Analysis", "Watermark"});
            DockBuilderDockWindow("Real-Time Analyzers", split(ImGuiDir_Down, 0.29f));
            DockBuilderDockWindow("Spectrogram & Waveform Editor", main);
            break;
        }
        case Tab::Animate:
            switch (animate_layout_) {
                case AnimateLayout::Stage: {
                    const ImGuiID left = split(ImGuiDir_Left, 0.18f);
                    const ImGuiID right = split(ImGuiDir_Right, 0.24f);
                    const ImGuiID bottom = split(ImGuiDir_Down, 0.27f);
                    DockBuilderDockWindow("MASL Presets & Assets", left);
                    stack(right, {"MASL Inspector", "MASL Reference Docs"});
                    DockBuilderDockWindow("MASL Timeline", bottom);
                    stack(main, {"MASL Live Viewport", "MASL Script Editor", "MASL 3D Viewport", "MASL Node Graph"});
                    break;
                }
                case AnimateLayout::Code: {
                    const ImGuiID bottom = split(ImGuiDir_Down, 0.25f);
                    const ImGuiID right = split(ImGuiDir_Right, 0.22f);
                    const ImGuiID left = split(ImGuiDir_Left, 0.48f);
                    DockBuilderDockWindow("MASL Timeline", bottom);
                    stack(right, {"MASL Reference Docs", "MASL Inspector", "MASL Presets & Assets"});
                    DockBuilderDockWindow("MASL Script Editor", left);
                    stack(main, {"MASL Live Viewport", "MASL 3D Viewport", "MASL Node Graph"});
                    break;
                }
                case AnimateLayout::Nodes: {
                    const ImGuiID left = split(ImGuiDir_Left, 0.18f);
                    const ImGuiID bottom = split(ImGuiDir_Down, 0.24f);
                    ImGuiID right = split(ImGuiDir_Right, 0.28f);
                    ImGuiID right_top = 0;
                    right_top = DockBuilderSplitNode(right, ImGuiDir_Up, 0.42f, nullptr, &right);
                    DockBuilderDockWindow("MASL Presets & Assets", left);
                    DockBuilderDockWindow("MASL Timeline", bottom);
                    DockBuilderDockWindow("MASL Live Viewport", right_top);
                    stack(right, {"MASL Inspector", "MASL Reference Docs"});
                    stack(main, {"MASL Node Graph", "MASL Script Editor", "MASL 3D Viewport"});
                    break;
                }
                case AnimateLayout::Scene3D: {
                    const ImGuiID left = split(ImGuiDir_Left, 0.18f);
                    const ImGuiID bottom = split(ImGuiDir_Down, 0.25f);
                    const ImGuiID right = split(ImGuiDir_Right, 0.26f);
                    DockBuilderDockWindow("MASL Presets & Assets", left);
                    DockBuilderDockWindow("MASL Timeline", bottom);
                    stack(right, {"MASL Inspector", "MASL Script Editor", "MASL Reference Docs"});
                    stack(main, {"MASL 3D Viewport", "MASL Live Viewport", "MASL Node Graph"});
                    break;
                }
            }
            break;
    }
    DockBuilderFinish(space);
}

} // namespace melovio::app

#include "Dockspace.hpp"

#include <imgui_internal.h>

#include <string>

namespace melovio::app {

const char* workspacePresetName(WorkspacePreset preset) noexcept {
    switch (preset) {
        case WorkspacePreset::Arrange:           return "Arrange";
        case WorkspacePreset::MidiPianoRoll:     return "MIDI / Piano Roll";
        case WorkspacePreset::Mix:               return "Mix";
        case WorkspacePreset::VocalSynth:        return "Vocal Synth";
        case WorkspacePreset::VoiceCreator:      return "Voice Creator (.mvc)";
        case WorkspacePreset::SpectralMastering: return "Spectral / Mastering";
        case WorkspacePreset::SoundDesign:       return "Sound Design";
        case WorkspacePreset::AnimationMasl:     return "Animation (MASL)";
    }
    return "Arrange";
}

void DockspaceManager::requestPreset(WorkspacePreset preset) noexcept {
    active_preset_ = preset;
    layout_dirty_ = true;
}

DockspaceActions DockspaceManager::render(const melovio::state::UndoStack& undo_stack,
                                          const std::string& save_status,
                                          bool has_unsaved_changes) {
    DockspaceActions actions{};

    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu("File")) {
            if (ImGui::MenuItem("New Project (.mvp)", "Ctrl+N")) actions.new_project = true;
            if (ImGui::MenuItem("Open Project (.mvp)...", "Ctrl+O")) actions.open_project = true;
            if (ImGui::MenuItem("Save Project (.mvp)", "Ctrl+S")) actions.save_project = true;
            if (ImGui::MenuItem("Save Project As (.mvp)...", "Ctrl+Shift+S")) actions.save_project_as = true;
            ImGui::Separator();
            if (ImGui::MenuItem("Import Audio...", "Ctrl+I")) actions.import_audio = true;
            if (ImGui::MenuItem("Import MIDI (.mid)...", "Ctrl+M")) actions.import_midi = true;
            if (ImGui::MenuItem("Export MIDI (.mid)...")) actions.export_midi = true;
            if (ImGui::MenuItem("Export Mixdown / Stems...", "Ctrl+E")) actions.export_audio = true;
            ImGui::Separator();
            if (ImGui::MenuItem("Quit", "Alt+F4")) actions.request_quit = true;
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("Edit")) {
            const std::string undo_txt = undo_stack.canUndo() ? ("Undo " + undo_stack.undoLabel()) : "Undo";
            if (ImGui::MenuItem(undo_txt.c_str(), "Ctrl+Z", false, undo_stack.canUndo())) actions.undo = true;
            const std::string redo_txt = undo_stack.canRedo() ? ("Redo " + undo_stack.redoLabel()) : "Redo";
            if (ImGui::MenuItem(redo_txt.c_str(), "Ctrl+Y", false, undo_stack.canRedo())) actions.redo = true;
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("Workspace")) {
            constexpr WorkspacePreset presets[] = {
                WorkspacePreset::Arrange,
                WorkspacePreset::MidiPianoRoll,
                WorkspacePreset::Mix,
                WorkspacePreset::VocalSynth,
                WorkspacePreset::VoiceCreator,
                WorkspacePreset::SpectralMastering,
                WorkspacePreset::SoundDesign,
                WorkspacePreset::AnimationMasl
            };
            for (WorkspacePreset p : presets) {
                if (ImGui::MenuItem(workspacePresetName(p), nullptr, active_preset_ == p)) requestPreset(p);
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Reset Current Layout")) layout_dirty_ = true;
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("Audio")) {
            if (ImGui::MenuItem("Audio Device Settings...")) actions.open_audio_settings = true;
            ImGui::EndMenu();
        }

        ImGui::Separator();
        constexpr WorkspacePreset quick_presets[] = {
            WorkspacePreset::Arrange,
            WorkspacePreset::MidiPianoRoll,
            WorkspacePreset::Mix,
            WorkspacePreset::VocalSynth,
            WorkspacePreset::VoiceCreator,
            WorkspacePreset::SpectralMastering,
            WorkspacePreset::SoundDesign,
            WorkspacePreset::AnimationMasl
        };
        for (WorkspacePreset p : quick_presets) {
            const bool active = (active_preset_ == p);
            if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.24f, 0.45f, 0.68f, 1.0f));
            if (ImGui::SmallButton(workspacePresetName(p))) requestPreset(p);
            if (active) ImGui::PopStyleColor();
        }

        if (!save_status.empty()) {
            const float txt_w = ImGui::CalcTextSize(save_status.c_str()).x;
            const float avail_x = ImGui::GetContentRegionAvail().x;
            if (avail_x > txt_w + 16.0f) {
                ImGui::SameLine(ImGui::GetCursorPosX() + avail_x - txt_w - 8.0f);
                if (has_unsaved_changes) {
                    ImGui::TextColored(ImVec4(0.95f, 0.76f, 0.32f, 1.0f), "%s", save_status.c_str());
                } else {
                    ImGui::TextColored(ImVec4(0.42f, 0.84f, 0.68f, 1.0f), "%s", save_status.c_str());
                }
            }
        }

        ImGui::EndMainMenuBar();
    }

    const ImGuiID dockspace_id = ImGui::DockSpaceOverViewport(
        0, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode);

    if (layout_dirty_) {
        buildLayout(dockspace_id, active_preset_);
        layout_dirty_ = false;
    }

    return actions;
}

void DockspaceManager::buildLayout(ImGuiID dockspace_id, WorkspacePreset preset) {
    ImGui::DockBuilderRemoveNode(dockspace_id);
    ImGui::DockBuilderAddNode(dockspace_id, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspace_id, ImGui::GetMainViewport()->WorkSize);

    ImGuiID dock_main = dockspace_id;
    ImGuiID dock_top = ImGui::DockBuilderSplitNode(dock_main, ImGuiDir_Up, 0.09f, nullptr, &dock_main);
    ImGui::DockBuilderDockWindow("Transport", dock_top);

    switch (preset) {
        case WorkspacePreset::Arrange: {
            ImGuiID dock_left = ImGui::DockBuilderSplitNode(dock_main, ImGuiDir_Left, 0.20f, nullptr, &dock_main);
            ImGuiID dock_bottom = ImGui::DockBuilderSplitNode(dock_main, ImGuiDir_Down, 0.25f, nullptr, &dock_main);
            ImGui::DockBuilderDockWindow("Browser (Instruments & SFX)", dock_left);
            ImGui::DockBuilderDockWindow("Timeline / Arrangement", dock_main);
            ImGui::DockBuilderDockWindow("Mixer", dock_bottom);
            break;
        }
        case WorkspacePreset::MidiPianoRoll: {
            ImGuiID dock_left = ImGui::DockBuilderSplitNode(dock_main, ImGuiDir_Left, 0.22f, nullptr, &dock_main);
            ImGui::DockBuilderDockWindow("Browser (Instruments & SFX)", dock_left);
            ImGui::DockBuilderDockWindow("MIDI Piano Roll", dock_main);
            break;
        }
        case WorkspacePreset::Mix: {
            ImGuiID dock_right = ImGui::DockBuilderSplitNode(dock_main, ImGuiDir_Right, 0.28f, nullptr, &dock_main);
            ImGui::DockBuilderDockWindow("Mixer", dock_main);
            ImGui::DockBuilderDockWindow("Insert FX Rack", dock_right);
            break;
        }
        case WorkspacePreset::VocalSynth: {
            ImGuiID dock_right = ImGui::DockBuilderSplitNode(dock_main, ImGuiDir_Right, 0.24f, nullptr, &dock_main);
            ImGuiID dock_bottom = ImGui::DockBuilderSplitNode(dock_main, ImGuiDir_Down, 0.28f, nullptr, &dock_main);
            ImGui::DockBuilderDockWindow("Vocal Synth Editor (Yune)", dock_main);
            ImGui::DockBuilderDockWindow("Vocal Expression Lanes", dock_bottom);
            ImGui::DockBuilderDockWindow("Voicebank & Persona Inspector", dock_right);
            break;
        }
        case WorkspacePreset::VoiceCreator: {
            ImGui::DockBuilderDockWindow("Melovio Voice Creator (.mvc)", dock_main);
            break;
        }
        case WorkspacePreset::SpectralMastering: {
            ImGuiID dock_bottom = ImGui::DockBuilderSplitNode(dock_main, ImGuiDir_Down, 0.34f, nullptr, &dock_main);
            ImGuiID dock_right = ImGui::DockBuilderSplitNode(dock_main, ImGuiDir_Right, 0.28f, nullptr, &dock_main);
            ImGui::DockBuilderDockWindow("Spectrogram & Waveform Editor", dock_main);
            ImGui::DockBuilderDockWindow("Real-Time Analyzers", dock_bottom);
            ImGui::DockBuilderDockWindow("Mastering Console", dock_right);
            break;
        }
        case WorkspacePreset::SoundDesign: {
            ImGuiID dock_right = ImGui::DockBuilderSplitNode(dock_main, ImGuiDir_Right, 0.45f, nullptr, &dock_main);
            ImGui::DockBuilderDockWindow("SFX Designer Studio", dock_main);
            ImGui::DockBuilderDockWindow("Procedural Composer & Genre Studio", dock_right);
            break;
        }
        case WorkspacePreset::AnimationMasl: {
            ImGuiID dock_left = ImGui::DockBuilderSplitNode(dock_main, ImGuiDir_Left, 0.42f, nullptr, &dock_main);
            ImGui::DockBuilderDockWindow("MASL Script Editor", dock_left);
            ImGui::DockBuilderDockWindow("MASL Live Viewport", dock_main);
            break;
        }
    }

    ImGui::DockBuilderFinish(dockspace_id);
}

} // namespace melovio::app

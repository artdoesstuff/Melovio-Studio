#pragma once

#include "../state/UndoStack.hpp"

#include <imgui.h>
#include <string>

namespace melovio::app {

enum class WorkspacePreset {
    Arrange = 0,
    MidiPianoRoll,
    Mix,
    VocalSynth,
    VoiceCreator,
    SpectralMastering,
    SoundDesign,
    AnimationMasl
};

const char* workspacePresetName(WorkspacePreset preset) noexcept;

struct DockspaceActions {
    bool new_project = false;
    bool open_project = false;
    bool save_project = false;
    bool save_project_as = false;
    bool import_audio = false;
    bool import_midi = false;
    bool export_midi = false;
    bool export_audio = false;
    bool open_audio_settings = false;
    bool undo = false;
    bool redo = false;
    bool request_quit = false;
};

class DockspaceManager {
public:
    WorkspacePreset activePreset() const noexcept { return active_preset_; }
    void requestPreset(WorkspacePreset preset) noexcept;

    DockspaceActions render(const melovio::state::UndoStack& undo_stack,
                            const std::string& save_status = "",
                            bool has_unsaved_changes = false);

private:
    void buildLayout(ImGuiID dockspace_id, WorkspacePreset preset);

    WorkspacePreset active_preset_ = WorkspacePreset::Arrange;
    bool layout_dirty_ = true;
};

} // namespace melovio::app

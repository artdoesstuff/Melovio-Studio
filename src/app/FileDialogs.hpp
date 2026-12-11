#pragma once

#include <SDL3/SDL.h>

#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace melovio::app {

enum class FileDialogKind {
    ImportAudio = 0,
    ImportMidi,
    ImportVocalMidi,
    ImportLyricsTxt,
    ExportMidi,
    OpenProject,
    SaveProject,
    OpenVoicebank,
    ImportWvcToMvc,
    SaveMvcVoice,
    ExportWvcVoice,
    OpenSoundFont,
    ExportAudio,
    OpenMaslScript,
    SaveMaslScript
};

struct FileDialogResult {
    FileDialogKind kind = FileDialogKind::ImportAudio;
    std::vector<std::string> paths;
    bool cancelled = false;
};

/// Thread-safe wrapper around SDL3 async native file open/save dialogs.
/// Uses a shared_ptr state block so late OS callbacks can never dereference a destroyed manager.
class FileDialogManager {
public:
    FileDialogManager();

    void showImportAudioDialog(SDL_Window* window);
    void showImportMidiDialog(SDL_Window* window);
    void showImportVocalMidiDialog(SDL_Window* window);
    void showImportLyricsDialog(SDL_Window* window);
    void showExportMidiDialog(SDL_Window* window);
    void showOpenProjectDialog(SDL_Window* window);
    void showSaveProjectDialog(SDL_Window* window);
    void showOpenVoicebankDialog(SDL_Window* window);
    void showImportWvcToMvcDialog(SDL_Window* window);
    void showSaveMvcVoiceDialog(SDL_Window* window);
    void showExportWvcVoiceDialog(SDL_Window* window);
    void showOpenSoundFontDialog(SDL_Window* window);
    void showExportAudioDialog(SDL_Window* window);
    void showOpenMaslDialog(SDL_Window* window);
    void showSaveMaslDialog(SDL_Window* window);

    std::vector<FileDialogResult> pollResults();

private:
    struct SharedState {
        std::mutex mtx;
        std::vector<FileDialogResult> results;
    };

    struct PendingRequest {
        std::shared_ptr<SharedState> state;
        FileDialogKind kind = FileDialogKind::ImportAudio;
    };

    static void SDLCALL onDialogComplete(void* userdata, const char* const* filelist, int filter);

    std::shared_ptr<SharedState> state_;
};

} // namespace melovio::app

#include "FileDialogs.hpp"

namespace melovio::app {

namespace {
static const SDL_DialogFileFilter kAudioFilters[] = {
    {"Audio Files", "wav;mp3;flac;ogg;m4a;aiff;opus"},
    {"WAV Audio", "wav"},
    {"All Files", "*"}
};
static const SDL_DialogFileFilter kMidiFilters[] = {
    {"Standard MIDI File (.mid)", "mid;midi"},
    {"All Files", "*"}
};
static const SDL_DialogFileFilter kLyricsFilters[] = {
    {"Lyric / Text Files (.txt; .lrc)", "txt;lrc"},
    {"All Files", "*"}
};
static const SDL_DialogFileFilter kProjectFilters[] = {
    {"Melovio Project (.mvp)", "mvp"},
    {"All Files", "*"}
};
static const SDL_DialogFileFilter kVoicebankFilters[] = {
    {"Voicebanks (.wvb; .mvc; .wvc)", "wvb;mvc;wvc"},
    {"Wauvio Yune V4 Bank (.wvb)", "wvb"},
    {"Melovio Voice (.mvc)", "mvc"},
    {"Wauvio Voice (.wvc)", "wvc"},
    {"All Files", "*"}
};
static const SDL_DialogFileFilter kMvcFilters[] = {
    {"Melovio Voice (.mvc)", "mvc"},
    {"All Files", "*"}
};
static const SDL_DialogFileFilter kWvcFilters[] = {
    {"Wauvio Voice (.wvc)", "wvc"},
    {"All Files", "*"}
};
static const SDL_DialogFileFilter kSf2Filters[] = {
    {"SoundFont 2 (.sf2)", "sf2"},
    {"All Files", "*"}
};
static const SDL_DialogFileFilter kExportFilters[] = {
    {"WAV Audio (.wav)", "wav"},
    {"FLAC Audio (.flac)", "flac"},
    {"MP3 Audio (.mp3)", "mp3"},
    {"OGG Vorbis (.ogg)", "ogg"},
    {"All Files", "*"}
};
static const SDL_DialogFileFilter kMaslFilters[] = {
    {"MASL Animation Script (.masl)", "masl"},
    {"All Files", "*"}
};
} // namespace

FileDialogManager::FileDialogManager()
    : state_(std::make_shared<SharedState>()) {}

void FileDialogManager::showImportAudioDialog(SDL_Window* window) {
    auto* req = new PendingRequest{state_, FileDialogKind::ImportAudio};
    SDL_ShowOpenFileDialog(&FileDialogManager::onDialogComplete, req, window, kAudioFilters, 3, nullptr, true);
}

void FileDialogManager::showImportMidiDialog(SDL_Window* window) {
    auto* req = new PendingRequest{state_, FileDialogKind::ImportMidi};
    SDL_ShowOpenFileDialog(&FileDialogManager::onDialogComplete, req, window, kMidiFilters, 2, nullptr, false);
}

void FileDialogManager::showImportVocalMidiDialog(SDL_Window* window) {
    auto* req = new PendingRequest{state_, FileDialogKind::ImportVocalMidi};
    SDL_ShowOpenFileDialog(&FileDialogManager::onDialogComplete, req, window, kMidiFilters, 2, nullptr, false);
}

void FileDialogManager::showImportLyricsDialog(SDL_Window* window) {
    auto* req = new PendingRequest{state_, FileDialogKind::ImportLyricsTxt};
    SDL_ShowOpenFileDialog(&FileDialogManager::onDialogComplete, req, window, kLyricsFilters, 2, nullptr, false);
}

void FileDialogManager::showExportMidiDialog(SDL_Window* window) {
    auto* req = new PendingRequest{state_, FileDialogKind::ExportMidi};
    SDL_ShowSaveFileDialog(&FileDialogManager::onDialogComplete, req, window, kMidiFilters, 2, nullptr);
}

void FileDialogManager::showOpenProjectDialog(SDL_Window* window) {
    auto* req = new PendingRequest{state_, FileDialogKind::OpenProject};
    SDL_ShowOpenFileDialog(&FileDialogManager::onDialogComplete, req, window, kProjectFilters, 2, nullptr, false);
}

void FileDialogManager::showSaveProjectDialog(SDL_Window* window) {
    auto* req = new PendingRequest{state_, FileDialogKind::SaveProject};
    SDL_ShowSaveFileDialog(&FileDialogManager::onDialogComplete, req, window, kProjectFilters, 2, nullptr);
}

void FileDialogManager::showOpenVoicebankDialog(SDL_Window* window) {
    auto* req = new PendingRequest{state_, FileDialogKind::OpenVoicebank};
    SDL_ShowOpenFileDialog(&FileDialogManager::onDialogComplete, req, window, kVoicebankFilters, 5, nullptr, false);
}

void FileDialogManager::showImportWvcToMvcDialog(SDL_Window* window) {
    auto* req = new PendingRequest{state_, FileDialogKind::ImportWvcToMvc};
    SDL_ShowOpenFileDialog(&FileDialogManager::onDialogComplete, req, window, kWvcFilters, 2, nullptr, false);
}

void FileDialogManager::showSaveMvcVoiceDialog(SDL_Window* window) {
    auto* req = new PendingRequest{state_, FileDialogKind::SaveMvcVoice};
    SDL_ShowSaveFileDialog(&FileDialogManager::onDialogComplete, req, window, kMvcFilters, 2, nullptr);
}

void FileDialogManager::showExportWvcVoiceDialog(SDL_Window* window) {
    auto* req = new PendingRequest{state_, FileDialogKind::ExportWvcVoice};
    SDL_ShowSaveFileDialog(&FileDialogManager::onDialogComplete, req, window, kWvcFilters, 2, nullptr);
}

void FileDialogManager::showOpenSoundFontDialog(SDL_Window* window) {
    auto* req = new PendingRequest{state_, FileDialogKind::OpenSoundFont};
    SDL_ShowOpenFileDialog(&FileDialogManager::onDialogComplete, req, window, kSf2Filters, 2, nullptr, false);
}

void FileDialogManager::showExportAudioDialog(SDL_Window* window) {
    auto* req = new PendingRequest{state_, FileDialogKind::ExportAudio};
    SDL_ShowSaveFileDialog(&FileDialogManager::onDialogComplete, req, window, kExportFilters, 5, nullptr);
}

void FileDialogManager::showOpenMaslDialog(SDL_Window* window) {
    auto* req = new PendingRequest{state_, FileDialogKind::OpenMaslScript};
    SDL_ShowOpenFileDialog(&FileDialogManager::onDialogComplete, req, window, kMaslFilters, 2, nullptr, false);
}

void FileDialogManager::showSaveMaslDialog(SDL_Window* window) {
    auto* req = new PendingRequest{state_, FileDialogKind::SaveMaslScript};
    SDL_ShowSaveFileDialog(&FileDialogManager::onDialogComplete, req, window, kMaslFilters, 2, nullptr);
}

std::vector<FileDialogResult> FileDialogManager::pollResults() {
    std::lock_guard<std::mutex> lk(state_->mtx);
    std::vector<FileDialogResult> out;
    out.swap(state_->results);
    return out;
}

void SDLCALL FileDialogManager::onDialogComplete(void* userdata,
                                                 const char* const* filelist,
                                                 int /*filter*/) {
    auto* req = static_cast<PendingRequest*>(userdata);
    if (!req) return;

    if (req->state) {
        FileDialogResult res;
        res.kind = req->kind;
        if (filelist && filelist[0]) {
            for (int i = 0; filelist[i] != nullptr; ++i) {
                res.paths.emplace_back(filelist[i]);
            }
            res.cancelled = false;
        } else {
            res.cancelled = true;
        }
        std::lock_guard<std::mutex> lk(req->state->mtx);
        req->state->results.push_back(std::move(res));
    }

    delete req;
}

} // namespace melovio::app

#include "app/Dockspace.hpp"
#include "app/FileDialogs.hpp"
#include "app/Theme.hpp"
#include "dsp/LiveAnalyzers.hpp"
#include "dsp/PeakCacheWorker.hpp"
#include "dsp/StftWorker.hpp"
#include "engine/AudioDeviceSDL3.hpp"
#include "engine/EngineBridge.hpp"
#include "engine/MidiFileIO.hpp"
#include "engine/MidiRenderWorker.hpp"
#include "engine/OfflineExporter.hpp"
#include "engine/VocalRenderWorker.hpp"
#include "state/ProjectCommands.hpp"
#include "state/ProjectSerializer.hpp"
#include "state/ProjectState.hpp"
#include "state/UndoStack.hpp"
#include "ui/AudioSettingsModal.hpp"
#include "ui/ExportModal.hpp"
#include "ui/MaslStudioView.hpp"
#include "ui/MidiEditorView.hpp"
#include "ui/MixerView.hpp"
#include "ui/SoundDesignViews.hpp"
#include "ui/SpectralEditorView.hpp"
#include "ui/TimelineView.hpp"
#include "ui/TransportBar.hpp"
#include "ui/VocalEditorView.hpp"
#include "ui/VoiceCreatorView.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>

#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl3.h>

#include <array>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <memory>
#include <string>

namespace {
std::string currentClockHHMMSS() {
    const std::time_t now = std::time(nullptr);
    std::tm lt{};
#if defined(_WIN32)
    localtime_s(&lt, &now);
#else
    localtime_r(&now, &lt);
#endif
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d", lt.tm_hour, lt.tm_min, lt.tm_sec);
    return std::string(buf);
}
} // namespace

int main(int argc, char* argv[]) {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

#if defined(__APPLE__)
    // OpenGL 4.1 Core on macOS provides #version 330 core required by MASL GPU renderer
    const char* glsl_version = "#version 330";
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
#else
    // OpenGL 3.3 Core required by MASL GPU renderer and ImGui OpenGL3 backend
    const char* glsl_version = "#version 330";
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
#endif
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);

    const SDL_WindowFlags win_flags =
        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    SDL_Window* window = SDL_CreateWindow("Melovio Studio", 1600, 960, win_flags);
    if (!window) {
        std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    SDL_GLContext gl_context = SDL_GL_CreateContext(window);
    if (!gl_context) {
        std::fprintf(stderr, "SDL_GL_CreateContext failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    SDL_GL_MakeCurrent(window, gl_context);
    SDL_GL_SetSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.IniFilename = "melovio_studio_imgui.ini";

    const float dpi_scale = SDL_GetWindowDisplayScale(window);
    melovio::app::loadStudioFonts(dpi_scale);
    melovio::app::applyDawDarkTheme(dpi_scale);

    ImGui_ImplSDL3_InitForOpenGL(window, gl_context);
    ImGui_ImplOpenGL3_Init(glsl_version);

    melovio::state::Project project;
    melovio::state::UndoStack undo_stack;

    std::string current_project_path;
    std::uint64_t last_saved_revision = 0u;
    std::string save_status_msg = "Unsaved Project";
    std::string last_window_title;
    auto last_autosave_tp = std::chrono::steady_clock::now();
    bool open_quit_confirm_popup = false;
    bool quit_after_save = false;

    auto initDefaultTracks = [&]() {
        project = melovio::state::Project{};
        undo_stack.clear();
        undo_stack.pushAndExecute(std::make_unique<melovio::state::AddTrackCommand>(
            project, melovio::state::TrackType::Audio, "Audio 1"));
        undo_stack.pushAndExecute(std::make_unique<melovio::state::AddTrackCommand>(
            project, melovio::state::TrackType::VocalSynth, "Vocal 1 (Yune)"));
        undo_stack.pushAndExecute(std::make_unique<melovio::state::AddTrackCommand>(
            project, melovio::state::TrackType::Midi, "AcousticGrandPiano"));
        undo_stack.clear();
        current_project_path.clear();
        last_saved_revision = project.revision();
        save_status_msg = "New Project";
        last_autosave_tp = std::chrono::steady_clock::now();
    };
    initDefaultTracks();

    melovio::dsp::PeakCacheWorker peak_worker;
    melovio::dsp::StftWorker stft_worker;
    melovio::dsp::LiveAnalyzers live_analyzers;
    melovio::engine::VocalRenderWorker vocal_worker;
    melovio::engine::MidiRenderWorker midi_worker;
    melovio::engine::OfflineExporter offline_exporter;
    melovio::app::FileDialogManager file_dialogs;

    melovio::engine::EngineBridge engine;
    melovio::engine::AudioDeviceSDL3 audio(engine);
    melovio::engine::AudioConfig default_cfg;
    default_cfg.sample_rate = 48000;
    default_cfg.buffer_frames = 512;
    audio.open(default_cfg);
    live_analyzers.prepare(static_cast<std::uint32_t>(audio.activeConfig().sample_rate));
    engine.syncArrangement(project);

    melovio::app::DockspaceManager dockspace;
    melovio::ui::TransportBar transport_bar(project, engine);
    melovio::ui::AudioSettingsModal audio_modal(audio);
    melovio::ui::ExportModal export_modal(project, offline_exporter);
    melovio::ui::TimelineView timeline_view(project, undo_stack, engine, peak_worker);
    melovio::ui::MidiEditorView midi_view(project, undo_stack, engine, midi_worker);
    melovio::ui::MixerView mixer_view(project, engine);
    melovio::ui::VocalEditorView vocal_view(project, undo_stack, engine, vocal_worker);
    melovio::ui::VoiceCreatorView voice_creator(engine, vocal_worker);
    melovio::ui::SpectralEditorView spectral_view(project, engine, peak_worker, stft_worker, live_analyzers);
    melovio::ui::SoundDesignViews sound_design(project, undo_stack, engine, peak_worker);
    melovio::ui::MaslStudioView masl_view(project, engine);

    auto openProjectFromPath = [&](const std::string& p0) -> bool {
        std::string err;
        const std::uint32_t sr = engine.telemetry().sample_rate.load(std::memory_order_relaxed);
        if (melovio::state::loadProjectMvp(project, p0, sr, &err)) {
            undo_stack.clear();
            for (const auto& kv : project.assets) peak_worker.requestPeaks(kv.second);
            engine.setBpm(project.bpm);
            engine.setTimeSignature(project.time_sig_num, project.time_sig_den);
            engine.setMasterGain(project.master_gain);
            masl_view.syncFromProject();
            project.markEngineDirty();
            current_project_path = p0;
            last_saved_revision = project.revision();
            last_autosave_tp = std::chrono::steady_clock::now();
            save_status_msg = "Loaded " + std::filesystem::path(p0).filename().string();
            return true;
        }
        save_status_msg = "Load failed: " + err;
        return false;
    };

    // Optional CLI argument: open .mvp project or .masl script directly on launch
    {
        std::error_code ec;
        if (argc > 1 && argv[1] && std::filesystem::exists(argv[1], ec) && !ec) {
            const std::string arg_path(argv[1]);
            const auto ext = std::filesystem::path(arg_path).extension().string();
            if (ext == ".mvp") openProjectFromPath(arg_path);
            else if (ext == ".masl") {
                masl_view.openScriptFromFile(arg_path);
                dockspace.requestPreset(melovio::app::WorkspacePreset::AnimationMasl);
            }
        }
    }

    auto saveProjectToPath = [&](const std::string& target_path, bool is_autosave) -> bool {
        // Also save linked .masl script if dirty and has a path
        if (masl_view.hasUnsavedScript() && !project.masl.script_path.empty()) {
            masl_view.saveCurrentScript();
        }
        std::string out_path = target_path;
        if (std::filesystem::path(out_path).extension() != ".mvp") out_path += ".mvp";
        project.bpm = engine.telemetry().bpm.load(std::memory_order_relaxed);
        project.time_sig_num = engine.telemetry().time_sig_num.load(std::memory_order_relaxed);
        project.time_sig_den = engine.telemetry().time_sig_den.load(std::memory_order_relaxed);
        if (melovio::state::saveProjectMvp(project, out_path)) {
            current_project_path = out_path;
            last_saved_revision = project.revision();
            last_autosave_tp = std::chrono::steady_clock::now();
            const std::string fname = std::filesystem::path(out_path).filename().string();
            save_status_msg = (is_autosave ? "Autosaved " : "Saved ") + fname + " (" + currentClockHHMMSS() + ")";
            return true;
        }
        return false;
    };

    auto triggerSaveOrSaveAs = [&](bool force_dialog) {
        if (!force_dialog && !current_project_path.empty()) {
            saveProjectToPath(current_project_path, false);
        } else {
            file_dialogs.showSaveProjectDialog(window);
        }
    };

    std::uint64_t last_synced_engine_rev = project.engineRevision();
    std::array<float, 4096> tap_buf{};
    bool voice_dialog_for_creator = false;

    bool running = true;
    auto requestQuit = [&]() {
        if (project.revision() != last_saved_revision || masl_view.hasUnsavedScript()) {
            open_quit_confirm_popup = true;
        } else {
            running = false;
        }
    };

    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT) {
                requestQuit();
            } else if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
                       event.window.windowID == SDL_GetWindowID(window)) {
                requestQuit();
            } else if (event.type == SDL_EVENT_DROP_FILE && event.drop.data) {
                const std::string dropped(event.drop.data);
                const auto ext = std::filesystem::path(dropped).extension().string();
                if (ext == ".mid" || ext == ".midi" || ext == ".MID" || ext == ".MIDI") {
                    if (dockspace.activePreset() == melovio::app::WorkspacePreset::VocalSynth) {
                        melovio::engine::importMidiFileToVocalTrack(
                            dropped, project, vocal_view.activeVocalTrackId(), undo_stack);
                        engine.setBpm(project.bpm);
                    } else {
                        melovio::engine::importMidiFileToProject(dropped, project, undo_stack);
                        engine.setBpm(project.bpm);
                    }
                } else if (ext == ".txt" || ext == ".lrc") {
                    vocal_view.loadLyricsFromFile(dropped);
                } else if (ext == ".wvb" || ext == ".mvc" || ext == ".wvc" ||
                           ext == ".WVB" || ext == ".MVC" || ext == ".WVC") {
                    if (dockspace.activePreset() == melovio::app::WorkspacePreset::VoiceCreator &&
                        (ext == ".mvc" || ext == ".wvc" || ext == ".MVC" || ext == ".WVC")) {
                        voice_creator.loadFromFile(dropped);
                    } else {
                        vocal_view.assignExternalVoicebank(dropped);
                        dockspace.requestPreset(melovio::app::WorkspacePreset::VocalSynth);
                    }
                } else if (ext == ".masl") {
                    masl_view.openScriptFromFile(dropped);
                    dockspace.requestPreset(melovio::app::WorkspacePreset::AnimationMasl);
                } else {
                    timeline_view.importAudioPath(dropped);
                }
            } else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && !io.WantTextInput) {
                const bool ctrl = (event.key.mod & SDL_KMOD_CTRL) != 0;
                const bool shift = (event.key.mod & SDL_KMOD_SHIFT) != 0;
                if (event.key.key == SDLK_SPACE) {
                    if (engine.telemetry().is_playing.load(std::memory_order_relaxed)) engine.pause();
                    else engine.play();
                } else if (ctrl && event.key.key == SDLK_Z && !shift) {
                    undo_stack.undo();
                } else if ((ctrl && event.key.key == SDLK_Y) || (ctrl && shift && event.key.key == SDLK_Z)) {
                    undo_stack.redo();
                } else if (ctrl && shift && event.key.key == SDLK_S) {
                    triggerSaveOrSaveAs(true);
                } else if (ctrl && event.key.key == SDLK_S) {
                    triggerSaveOrSaveAs(false);
                } else if (ctrl && event.key.key == SDLK_O) {
                    file_dialogs.showOpenProjectDialog(window);
                } else if (ctrl && event.key.key == SDLK_N) {
                    initDefaultTracks();
                    masl_view.syncFromProject();
                } else if (ctrl && event.key.key == SDLK_E) {
                    export_modal.open(spectral_view.masterSettings());
                } else if (ctrl && event.key.key == SDLK_I) {
                    file_dialogs.showImportAudioDialog(window);
                } else if (ctrl && event.key.key == SDLK_M) {
                    file_dialogs.showImportMidiDialog(window);
                } else if (ctrl && event.key.key == SDLK_D) {
                    timeline_view.duplicateSelectedClip();
                } else if (!ctrl && event.key.key == SDLK_S) {
                    timeline_view.splitSelectedClipAtPlayhead();
                } else if (event.key.key == SDLK_DELETE || event.key.key == SDLK_BACKSPACE) {
                    using P = melovio::app::WorkspacePreset;
                    if (dockspace.activePreset() == P::VocalSynth) vocal_view.deleteSelectedNote();
                    else if (dockspace.activePreset() == P::MidiPianoRoll) midi_view.deleteSelectedNote();
                    else timeline_view.deleteSelectedClip();
                }
            }
        }

        // 1. Drain async SDL3 file dialog results
        for (const auto& res : file_dialogs.pollResults()) {
            using K = melovio::app::FileDialogKind;
            if (res.cancelled || res.paths.empty()) {
                if (res.kind == K::SaveProject || res.kind == K::SaveMaslScript) {
                    quit_after_save = false;
                }
                continue;
            }
            const std::string& p0 = res.paths.front();
            switch (res.kind) {
                case K::ImportAudio:
                    for (const auto& p : res.paths) timeline_view.importAudioPath(p);
                    break;
                case K::ImportMidi: {
                    std::string err;
                    if (melovio::engine::importMidiFileToProject(p0, project, undo_stack, &err)) {
                        engine.setBpm(project.bpm);
                        for (auto it = project.tracks.rbegin(); it != project.tracks.rend(); ++it) {
                            if (it->type == melovio::state::TrackType::Midi) {
                                midi_view.setActiveTrack(it->id);
                                break;
                            }
                        }
                    }
                    break;
                }
                case K::ImportVocalMidi: {
                    std::string err;
                    if (melovio::engine::importMidiFileToVocalTrack(
                            p0, project, vocal_view.activeVocalTrackId(), undo_stack, &err)) {
                        engine.setBpm(project.bpm);
                    }
                    break;
                }
                case K::ImportLyricsTxt:
                    vocal_view.loadLyricsFromFile(p0);
                    break;
                case K::ExportMidi: {
                    std::string out_path = p0;
                    if (std::filesystem::path(out_path).extension() != ".mid") out_path += ".mid";
                    project.bpm = engine.telemetry().bpm.load(std::memory_order_relaxed);
                    project.time_sig_num = engine.telemetry().time_sig_num.load(std::memory_order_relaxed);
                    project.time_sig_den = engine.telemetry().time_sig_den.load(std::memory_order_relaxed);
                    melovio::engine::exportProjectToMidiFile(project, out_path);
                    break;
                }
                case K::OpenProject:
                    openProjectFromPath(p0);
                    break;
                case K::SaveProject: {
                    if (saveProjectToPath(p0, false) && quit_after_save) {
                        running = false;
                    }
                    quit_after_save = false;
                    break;
                }
                case K::OpenVoicebank:
                    if (voice_dialog_for_creator) voice_creator.loadFromFile(p0);
                    else vocal_view.assignExternalVoicebank(p0);
                    break;
                case K::ImportWvcToMvc:
                    if (voice_creator.convertWvcFromFile(p0)) {
                        file_dialogs.showSaveMvcVoiceDialog(window);
                    }
                    break;
                case K::SaveMvcVoice: {
                    std::string out_path = p0;
                    if (std::filesystem::path(out_path).extension() != ".mvc") out_path += ".mvc";
                    voice_creator.saveMvcToFile(out_path);
                    break;
                }
                case K::ExportWvcVoice: {
                    std::string out_path = p0;
                    if (std::filesystem::path(out_path).extension() != ".wvc") out_path += ".wvc";
                    voice_creator.exportWvcToFile(out_path);
                    break;
                }
                case K::OpenSoundFont:
                    sound_design.loadSoundFont(p0);
                    break;
                case K::ExportAudio:
                    export_modal.setOutputPath(p0);
                    break;
                case K::OpenMaslScript:
                    masl_view.openScriptFromFile(p0);
                    break;
                case K::SaveMaslScript: {
                    const bool ok = masl_view.saveScriptToFile(p0);
                    if (ok && quit_after_save) {
                        if (project.revision() != last_saved_revision) {
                            if (!current_project_path.empty()) {
                                if (saveProjectToPath(current_project_path, false)) running = false;
                                quit_after_save = false;
                            } else {
                                file_dialogs.showSaveProjectDialog(window);
                            }
                        } else {
                            running = false;
                            quit_after_save = false;
                        }
                    } else if (!ok) {
                        quit_after_save = false;
                    }
                    break;
                }
            }
        }

        // 2. Autosave every 30s if project or linked .masl has an existing save file and unsaved changes
        const bool has_unsaved = (project.revision() != last_saved_revision) || masl_view.hasUnsavedScript();
        if (has_unsaved && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            const auto now_tp = std::chrono::steady_clock::now();
            if (std::chrono::duration_cast<std::chrono::seconds>(now_tp - last_autosave_tp).count() >= 30) {
                if (!current_project_path.empty()) {
                    saveProjectToPath(current_project_path, true);
                } else if (masl_view.hasUnsavedScript() && !project.masl.script_path.empty()) {
                    masl_view.saveCurrentScript();
                    last_autosave_tp = now_tp;
                }
            }
        }

        // Update dynamic window title
        {
            const std::string display_name = current_project_path.empty()
                ? "Untitled"
                : std::filesystem::path(current_project_path).filename().string();
            const bool dirty_flag = (project.revision() != last_saved_revision) || masl_view.hasUnsavedScript();
            const std::string desired_title = "Melovio Studio — " + display_name + (dirty_flag ? "*" : "");
            if (desired_title != last_window_title) {
                SDL_SetWindowTitle(window, desired_title.c_str());
                last_window_title = desired_title;
            }
        }

        // 3. Trigger background synthesis for dirty VocalSynth & MIDI tracks
        const std::uint32_t sr = engine.telemetry().sample_rate.load(std::memory_order_relaxed);
        const double bpm = engine.telemetry().bpm.load(std::memory_order_relaxed);
        for (auto& tr : project.tracks) {
            if (tr.type == melovio::state::TrackType::VocalSynth &&
                tr.vocal.content_version != tr.vocal.rendered_version &&
                !vocal_worker.isTrackRendering(tr.id)) {
                if (tr.vocal.notes.empty()) {
                    if (tr.vocal.rendered_asset_id != 0u) {
                        peak_worker.invalidate(tr.vocal.rendered_asset_id);
                        project.releaseAsset(tr.vocal.rendered_asset_id);
                        tr.vocal.rendered_asset_id = 0u;
                    }
                    tr.clips.clear();
                    tr.vocal.rendered_version = tr.vocal.content_version;
                    project.markEngineDirty();
                } else {
                    vocal_worker.requestTrackRender(tr.id, tr.vocal, bpm, sr);
                }
            } else if (tr.type == melovio::state::TrackType::Midi &&
                       tr.midi.content_version != tr.midi.rendered_version &&
                       !midi_worker.isTrackRendering(tr.id)) {
                if (tr.midi.notes.empty()) {
                    if (tr.midi.rendered_asset_id != 0u) {
                        peak_worker.invalidate(tr.midi.rendered_asset_id);
                        project.releaseAsset(tr.midi.rendered_asset_id);
                        tr.midi.rendered_asset_id = 0u;
                    }
                    tr.clips.clear();
                    tr.midi.rendered_version = tr.midi.content_version;
                    project.markEngineDirty();
                } else {
                    midi_worker.requestTrackRender(tr.id, tr.midi, sr);
                }
            }
        }

        // 4. Poll completed background vocal & MIDI renders (release prior assets & preserve timeline clip positions)
        auto attachRenderedAsset = [&](melovio::state::Track& tr,
                                       std::uint64_t old_asset_id,
                                       const std::shared_ptr<melovio::state::AudioAsset>& asset) {
            const double new_dur = asset->durationSeconds();
            bool updated_any = false;
            for (auto& c : tr.clips) {
                if (c.asset_id == old_asset_id || c.asset_id == 0u) {
                    c.asset_id = asset->id;
                    if (c.name.empty() || c.name == asset->display_name || tr.clips.size() == 1u) {
                        c.name = asset->display_name;
                    }
                    if (tr.clips.size() == 1u && c.source_offset_sec <= 1e-6) {
                        c.duration_sec = new_dur;
                    } else {
                        c.source_offset_sec = std::clamp(c.source_offset_sec, 0.0, std::max(0.0, new_dur - 0.01));
                        c.duration_sec = std::clamp(c.duration_sec, 0.01, std::max(0.01, new_dur - c.source_offset_sec));
                    }
                    updated_any = true;
                }
            }
            if (!updated_any) {
                melovio::state::Clip nc;
                nc.id = project.allocateId();
                nc.name = asset->display_name;
                nc.asset_id = asset->id;
                nc.start_sec = 0.0;
                nc.duration_sec = new_dur;
                tr.clips.push_back(std::move(nc));
            }
        };

        for (auto& vres : vocal_worker.pollCompleted()) {
            if (vres.is_preview) {
                if (vres.asset) engine.playPreviewAsset(vres.asset);
            } else if (auto* tr = project.findTrack(vres.track_id)) {
                tr->vocal.rendered_version = vres.content_version;
                tr->vocal.last_diagnostics = std::move(vres.diagnostics);
                if (vres.asset && vres.asset->numFrames() > 1u) {
                    const std::uint64_t old_id = tr->vocal.rendered_asset_id;
                    if (old_id != 0u) {
                        peak_worker.invalidate(old_id);
                        project.releaseAsset(old_id);
                    }
                    project.registerAsset(vres.asset);
                    peak_worker.requestPeaks(vres.asset);
                    tr->vocal.rendered_asset_id = vres.asset->id;
                    attachRenderedAsset(*tr, old_id, vres.asset);
                    project.markEngineDirty();
                }
            }
        }
        for (auto& mres : midi_worker.pollCompleted()) {
            if (auto* tr = project.findTrack(mres.track_id)) {
                tr->midi.rendered_version = mres.content_version;
                if (mres.asset && mres.asset->numFrames() > 1u) {
                    const std::uint64_t old_id = tr->midi.rendered_asset_id;
                    if (old_id != 0u) {
                        peak_worker.invalidate(old_id);
                        project.releaseAsset(old_id);
                    }
                    project.registerAsset(mres.asset);
                    peak_worker.requestPeaks(mres.asset);
                    tr->midi.rendered_asset_id = mres.asset->id;
                    attachRenderedAsset(*tr, old_id, mres.asset);
                    project.markEngineDirty();
                }
            }
        }

        // 5. Feed lock-free audio analysis tap into LiveAnalyzers
        const std::size_t popped = engine.popAnalysisSamples(tap_buf.data(), tap_buf.size());
        if (popped >= 2u) {
            live_analyzers.pushInterleaved(tap_buf.data(), popped / 2u);
        }

        // 6. Reclaim retired audio snapshots & push updated arrangement if engine state changed
        engine.reclaimRetired();
        if (project.engineRevision() != last_synced_engine_rev) {
            engine.syncArrangement(project);
            last_synced_engine_rev = project.engineRevision();
        }

        // 7. Render ImGui frame
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();

        const bool dirty_now = (project.revision() != last_saved_revision) || masl_view.hasUnsavedScript();
        const std::string menu_status = dirty_now
            ? (current_project_path.empty()
                   ? "Unsaved*"
                   : (std::filesystem::path(current_project_path).filename().string() + "* (Autosave on)"))
            : save_status_msg;

        const auto dock_actions = dockspace.render(undo_stack, menu_status, dirty_now);
        if (dock_actions.request_quit) requestQuit();
        if (dock_actions.new_project) {
            initDefaultTracks();
            masl_view.syncFromProject();
        }
        if (dock_actions.open_project) file_dialogs.showOpenProjectDialog(window);
        if (dock_actions.save_project) triggerSaveOrSaveAs(false);
        if (dock_actions.save_project_as) triggerSaveOrSaveAs(true);
        if (dock_actions.import_audio) file_dialogs.showImportAudioDialog(window);
        if (dock_actions.import_midi) file_dialogs.showImportMidiDialog(window);
        if (dock_actions.export_midi) file_dialogs.showExportMidiDialog(window);
        if (dock_actions.export_audio) export_modal.open(spectral_view.masterSettings());
        if (dock_actions.undo) undo_stack.undo();
        if (dock_actions.redo) undo_stack.redo();

        bool open_audio_settings = dock_actions.open_audio_settings;
        transport_bar.render(open_audio_settings);
        if (open_audio_settings) audio_modal.open();
        audio_modal.render();

        const auto exp_actions = export_modal.render();
        if (exp_actions.request_browse_output) file_dialogs.showExportAudioDialog(window);

        using P = melovio::app::WorkspacePreset;
        switch (dockspace.activePreset()) {
            case P::Arrange: {
                const auto tl_a = timeline_view.render();
                if (tl_a.request_import_audio) file_dialogs.showImportAudioDialog(window);
                if (tl_a.request_import_midi) file_dialogs.showImportMidiDialog(window);
                if (!tl_a.dropped_sfx_id.empty()) {
                    sound_design.dropSfxToTimeline(tl_a.dropped_sfx_id, tl_a.dropped_sfx_sec);
                }
                if (tl_a.open_vocal_track_id != 0u) {
                    vocal_view.setActiveTrack(tl_a.open_vocal_track_id);
                    dockspace.requestPreset(P::VocalSynth);
                }
                if (tl_a.open_midi_track_id != 0u) {
                    midi_view.setActiveTrack(tl_a.open_midi_track_id);
                    dockspace.requestPreset(P::MidiPianoRoll);
                }
                const auto sd_a = sound_design.renderInstrumentBrowser();
                if (sd_a.request_load_sf2) file_dialogs.showOpenSoundFontDialog(window);
                if (sd_a.created_midi_track_id != 0u) {
                    midi_view.setActiveTrack(sd_a.created_midi_track_id);
                    dockspace.requestPreset(P::MidiPianoRoll);
                }
                mixer_view.renderMixer();
                break;
            }
            case P::MidiPianoRoll: {
                const auto sd_a = sound_design.renderInstrumentBrowser();
                if (sd_a.request_load_sf2) file_dialogs.showOpenSoundFontDialog(window);
                if (sd_a.created_midi_track_id != 0u) midi_view.setActiveTrack(sd_a.created_midi_track_id);
                const auto ma = midi_view.render();
                if (ma.request_import_midi) file_dialogs.showImportMidiDialog(window);
                if (ma.request_export_midi) file_dialogs.showExportMidiDialog(window);
                if (!ma.dropped_sfx_id.empty()) {
                    sound_design.dropSfxToTimeline(ma.dropped_sfx_id, ma.dropped_sfx_sec);
                }
                break;
            }
            case P::Mix:
                mixer_view.renderMixer();
                mixer_view.renderFxRack();
                break;
            case P::VocalSynth: {
                const auto va = vocal_view.render();
                if (va.request_load_voicebank) {
                    voice_dialog_for_creator = false;
                    file_dialogs.showOpenVoicebankDialog(window);
                }
                if (va.request_import_vocal_midi) file_dialogs.showImportVocalMidiDialog(window);
                if (va.request_import_lyrics_file) file_dialogs.showImportLyricsDialog(window);
                break;
            }
            case P::VoiceCreator: {
                const auto ca = voice_creator.render();
                if (ca.request_save_mvc) file_dialogs.showSaveMvcVoiceDialog(window);
                if (ca.request_load_mvc) {
                    voice_dialog_for_creator = true;
                    file_dialogs.showOpenVoicebankDialog(window);
                }
                if (ca.request_convert_wvc_to_mvc) file_dialogs.showImportWvcToMvcDialog(window);
                if (ca.request_export_wvc) file_dialogs.showExportWvcVoiceDialog(window);
                if (ca.apply_to_active_vocal_track) {
                    const auto tmp = std::filesystem::temp_directory_path() / "melovio_active_custom.mvc";
                    if (voice_creator.saveMvcToFile(tmp.string())) {
                        vocal_view.assignExternalVoicebank(tmp.string());
                    }
                }
                break;
            }
            case P::SpectralMastering:
                spectral_view.render();
                break;
            case P::SoundDesign:
                sound_design.renderSfxDesigner();
                sound_design.renderComposerStudio();
                break;
            case P::AnimationMasl: {
                const auto ma = masl_view.render();
                if (ma.request_open_masl) file_dialogs.showOpenMaslDialog(window);
                if (ma.request_save_masl_as) file_dialogs.showSaveMaslDialog(window);
                break;
            }
        }

        // Unsaved Changes Confirmation Modal on Quit
        if (open_quit_confirm_popup) {
            ImGui::OpenPopup("Unsaved Changes");
            open_quit_confirm_popup = false;
        }
        const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
        ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        if (ImGui::BeginPopupModal("Unsaved Changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted("You have unsaved changes in your Melovio project or MASL script.");
            ImGui::TextDisabled("Would you like to save before closing?");
            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.54f, 0.40f, 1.0f));
            if (ImGui::Button("Save & Quit", ImVec2(115.0f, 0.0f))) {
                if (masl_view.hasUnsavedScript() && project.masl.script_path.empty()) {
                    quit_after_save = true;
                    file_dialogs.showSaveMaslDialog(window);
                } else {
                    if (masl_view.hasUnsavedScript()) masl_view.saveCurrentScript();
                    if (project.revision() != last_saved_revision) {
                        if (!current_project_path.empty()) {
                            if (saveProjectToPath(current_project_path, false)) running = false;
                        } else {
                            quit_after_save = true;
                            file_dialogs.showSaveProjectDialog(window);
                        }
                    } else {
                        running = false;
                    }
                }
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopStyleColor();
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.68f, 0.24f, 0.24f, 1.0f));
            if (ImGui::Button("Discard & Quit", ImVec2(120.0f, 0.0f))) {
                running = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopStyleColor();
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(90.0f, 0.0f))) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        ImGui::Render();
        int fb_w = 0, fb_h = 0;
        SDL_GetWindowSizeInPixels(window, &fb_w, &fb_h);
        glViewport(0, 0, fb_w, fb_h);
        glClearColor(0.065f, 0.072f, 0.092f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        SDL_GL_SwapWindow(window);
    }

    audio.close();
    masl_view.shutdownGl();
    spectral_view.shutdownGl();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_GL_DestroyContext(gl_context);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}

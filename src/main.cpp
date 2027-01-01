#include "app/Dockspace.hpp"
#include "app/FileDialogs.hpp"
#include "app/Studio.hpp"
#include "app/Theme.hpp"
#include "app/TrackRenders.hpp"
#include "dsp/LiveAnalyzers.hpp"
#include "dsp/PeakCacheWorker.hpp"
#include "dsp/StftWorker.hpp"
#include "engine/AudioDeviceSDL3.hpp"
#include "engine/EngineBridge.hpp"
#include "engine/MidiFileIO.hpp"
#include "engine/MidiRenderWorker.hpp"
#include "engine/OfflineExporter.hpp"
#include "engine/ScoreBridge.hpp"
#include "engine/VocalRenderWorker.hpp"
#include "state/ProjectCommands.hpp"
#include "state/ProjectSerializer.hpp"
#include "state/ProjectState.hpp"
#include "state/UndoStack.hpp"
#include "ui/AudioSettingsModal.hpp"
#include "ui/ComposeViews.hpp"
#include "ui/ExportModal.hpp"
#include "ui/MaslStudioView.hpp"
#include "ui/MasterViews.hpp"
#include "ui/MidiEditorView.hpp"
#include "ui/MixerView.hpp"
#include "ui/ScoreView.hpp"
#include "ui/SoundViews.hpp"
#include "ui/SpectralEditorView.hpp"
#include "ui/TimelineView.hpp"
#include "ui/TransportBar.hpp"
#include "ui/VocalEditorView.hpp"
#include "ui/VoiceCreatorView.hpp"
#include "ui/Widgets.hpp"
#include "voice/VoicebankTools.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>

#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl3.h>

#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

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

std::string lowerExtension(const std::string& path) {
    std::string ext = std::filesystem::path(path).extension().string();
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext;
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

    if (const char* base = SDL_GetBasePath()) melovio::format::appBaseDir() = std::filesystem::path(reinterpret_cast<const char8_t*>(base));

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.ConfigDragClickToInputText = true;
    io.IniFilename = nullptr;   // the tabs lay themselves out
#ifdef NDEBUG
    io.ConfigDebugHighlightIdConflicts = false;     // a warning for programmers, not for people making music
#endif

    const float dpi_scale = SDL_GetWindowDisplayScale(window);
    melovio::app::loadStudioFonts(dpi_scale);
    melovio::app::applyDawDarkTheme(dpi_scale);

    ImGui_ImplSDL3_InitForOpenGL(window, gl_context);
    ImGui_ImplOpenGL3_Init(glsl_version);

    using melovio::app::Command;
    using melovio::app::Tab;
    using melovio::state::TrackType;
    using melovio::ui::fileName;
    namespace files = melovio::app::files;

    melovio::state::Project project;
    melovio::state::UndoStack undo_stack;
    melovio::dsp::PeakCacheWorker peak_worker;
    melovio::dsp::StftWorker stft_worker;
    melovio::dsp::LiveAnalyzers live_analyzers;
    melovio::engine::VocalRenderWorker vocal_worker;
    melovio::engine::MidiRenderWorker midi_worker;
    melovio::engine::OfflineExporter offline_exporter;
    melovio::app::FileDialogs dialogs(window);

    melovio::engine::EngineBridge engine;
    melovio::engine::AudioDeviceSDL3 audio(engine);
    melovio::engine::AudioConfig default_cfg;
    default_cfg.sample_rate = 48000;
    default_cfg.buffer_frames = 512;
    audio.open(default_cfg);
    live_analyzers.prepare(static_cast<std::uint32_t>(audio.activeConfig().sample_rate));

    melovio::app::Studio studio(project, undo_stack, engine, peak_worker, dialogs);
    melovio::app::Dockspace dockspace(studio);
    studio.go = [&](Tab tab) { dockspace.go(tab); };
    melovio::app::TrackRenders renders(studio, vocal_worker, midi_worker);

    melovio::ui::TransportBar transport_bar(studio);
    melovio::ui::AudioSettingsModal audio_modal(audio);
    melovio::ui::ExportModal export_modal(studio, offline_exporter);
    melovio::ui::TimelineView timeline_view(studio);
    melovio::ui::ScoreView score_view(studio);
    const auto toScore = [&](std::string text) {
        score_view.setText(std::move(text));
        ImGui::SetWindowFocus("Score");
    };
    melovio::ui::ComposerView composer_view(studio, toScore);
    melovio::ui::HumView hum_view(studio, toScore);
    melovio::ui::MidiEditorView midi_view(studio, midi_worker);
    melovio::ui::MixerView mixer_view(studio);
    melovio::ui::VocalEditorView vocal_view(studio, vocal_worker);
    melovio::ui::VoiceCreatorView voice_creator(studio, vocal_worker, [&](const std::string& mvc) { vocal_view.assignExternalVoicebank(mvc); });
    melovio::ui::SoundViews sound_views(studio);
    melovio::ui::SpectralEditorView spectral_view(studio, stft_worker, live_analyzers);
    melovio::ui::MasterViews master_views(studio);
    melovio::ui::MaslStudioView masl_view(project, engine);

    // ---- The project and its file ----
    std::string project_path;            // empty until it is saved in today's format
    std::uint64_t saved_revision = 0u;
    auto last_save = std::chrono::steady_clock::now();
    bool running = true;

    const auto unsaved = [&] { return project.revision() != saved_revision || masl_view.hasUnsavedScript(); };

    const auto newProject = [&] {
        project = melovio::state::Project{};
        project.tracks.push_back(project.makeTrack(TrackType::Audio, "Audio 1"));
        project.tracks.push_back(project.makeTrack(TrackType::VocalSynth, "Vocal 1 (Yune)"));
        project.tracks.push_back(project.makeTrack(TrackType::Midi, "AcousticGrandPiano"));
        undo_stack.clear();
        masl_view.syncFromProject();
        project.markEngineDirty();
        project_path.clear();
        saved_revision = project.revision();
    };

    const auto openProject = [&](const std::string& path) {
        std::string err;
        bool converted = false;
        if (!melovio::state::loadProjectMvp(project, path, static_cast<std::uint32_t>(studio.sampleRate()), &err, &converted)) {
            studio.complain("Could not open " + fileName(path) + ": " + err);
            return;
        }
        undo_stack.clear();
        for (const auto& [id, asset] : project.assets) peak_worker.requestPeaks(asset);
        masl_view.syncFromProject();
        project.markEngineDirty();
        saved_revision = project.revision();
        last_save = std::chrono::steady_clock::now();
        // A file of Wauvio or of an older Studio is left as it is: saving asks for a name.
        project_path = converted ? std::string() : path;
        studio.say("Opened " + fileName(path) + (converted ? ". Saving makes a new file, so the old one stays as it is." : ""));
    };

    const auto writeProject = [&](const std::string& path, bool autosave) {
        std::string err;
        if (!melovio::state::saveProjectMvp(project, path, &err)) {
            studio.complain("Could not save " + fileName(path) + ": " + err);
            last_save = std::chrono::steady_clock::now();
            return false;
        }
        project_path = path;
        saved_revision = project.revision();
        last_save = std::chrono::steady_clock::now();
        studio.say((autosave ? "Autosaved at " : "Saved at ") + currentClockHHMMSS());
        return true;
    };

    // Saves what is unsaved, asking for names where needed. `then` runs only once everything is saved.
    using Then = std::function<void()>;
    const auto saveProject = [&](bool ask, Then then) {
        const auto write = [&, then](const std::string& path) {
            if (writeProject(path, false) && then) then();
        };
        if (!ask && !project_path.empty()) write(project_path);
        else dialogs.save(files::project, write);
    };
    const auto saveAll = [&](Then then) {
        const auto rest = [&, then] {
            if (project.revision() != saved_revision) saveProject(false, then);
            else if (then) then();
        };
        if (masl_view.hasUnsavedScript() && !masl_view.saveAllScripts())
            dialogs.save(files::masl, [&, rest](const std::string& p) { if (masl_view.saveScriptToFile(p)) rest(); });
        else
            rest();
    };

    // Anything that would lose unsaved work asks first.
    Then after_question;
    const auto ifSaved = [&](Then then) {
        if (unsaved()) after_question = std::move(then);
        else then();
    };

    // What an export had to leave out is shown until it is read.
    std::vector<std::string> left_out;
    std::string left_out_title;
    const auto report = [&](const std::string& path, std::vector<std::string> notes) {
        studio.say("Wrote " + fileName(path));
        if (notes.empty()) return;
        left_out = std::move(notes);
        left_out_title = fileName(path) + " is written, but these have no place in it:";
    };

    const auto importMidi = [&](const std::string& path) {
        std::string err;
        if (!melovio::engine::importMidiFileToProject(path, project, undo_stack, &err)) {
            studio.complain("Could not read " + fileName(path) + ": " + err);
            return;
        }
        for (auto it = project.tracks.rbegin(); it != project.tracks.rend(); ++it)
            if (it->type == TrackType::Midi) { midi_view.setActiveTrack(it->id); break; }
        studio.say("Added " + fileName(path));
    };
    const auto importVocalMidi = [&](const std::string& path) {
        std::string err;
        if (!melovio::engine::importMidiFileToVocalTrack(path, project, vocal_view.activeVocalTrackId(), undo_stack, &err))
            studio.complain("Could not read " + fileName(path) + ": " + err);
    };
    const auto exportMidi = [&] {
        dialogs.save(files::midi, [&](const std::string& p) {
            if (melovio::engine::exportProjectToMidiFile(project, p)) studio.say("Wrote " + fileName(p));
            else studio.complain("Could not write " + fileName(p));
        });
    };
    const auto openScore = [&](const std::string& path) {
        score_view.openFile(path);
        dockspace.go(Tab::Write);
    };

    // A file dropped on the window, or given on the command line.
    const auto openAny = [&](const std::string& path) {
        const std::string ext = lowerExtension(path);
        const Tab tab = dockspace.tab();
        if (ext == ".mvp") {
            ifSaved([&, path] { openProject(path); });
        } else if (ext == ".mid" || ext == ".midi") {
            if (tab == Tab::Voice) importVocalMidi(path);
            else importMidi(path);
        } else if (ext == ".txt" || ext == ".lrc") {
            vocal_view.loadLyricsFromFile(path);
            dockspace.go(Tab::Voice);
        } else if (ext == ".wvb" || ext == ".mvc" || ext == ".wvc") {
            vocal_view.assignExternalVoicebank(path);
            dockspace.go(Tab::Voice);
        } else if (ext == ".masl") {
            masl_view.openScriptFromFile(path);
            dockspace.go(Tab::Animate);
        } else if (ext == ".wscore") {
            openScore(path);
        } else if (ext == ".wcp") {
            composer_view.openBank(path);
            dockspace.go(Tab::Write);
        } else if (ext == ".sf2") {
            sound_views.openSoundFont(path);
            if (tab != Tab::Arrange) dockspace.go(Tab::Notes);
        } else if (ext == ".winst") {
            sound_views.openInstrument(path);
        } else if (ext == ".wsfx") {
            sound_views.openSound(path);
            dockspace.go(Tab::Sound);
        } else if (tab == Tab::Write) {
            hum_view.openRecording(path);
        } else {
            timeline_view.importAudioPath(path);
            if (!timeline_view.statusMessage().empty()) studio.say(timeline_view.statusMessage());
        }
    };

    const auto run = [&](Command c) {
        switch (c) {
            case Command::None: break;
            case Command::New: ifSaved(newProject); break;
            case Command::Open: ifSaved([&] { dialogs.open(files::project, openProject); }); break;
            case Command::Save: saveAll({}); break;
            case Command::SaveAs: saveProject(true, {}); break;
            case Command::ImportAudio:
                dialogs.openMany(files::audio, [&](const std::vector<std::string>& paths) { for (const auto& p : paths) timeline_view.importAudioPath(p); });
                break;
            case Command::ImportMidi: dialogs.open(files::midi, importMidi); break;
            case Command::OpenScore: dialogs.open(files::score, openScore); break;
            case Command::SongToScore: {
                std::vector<std::string> notes;
                score_view.setText(melovio::engine::projectToScore(project, &notes));
                dockspace.go(Tab::Write);
                if (!notes.empty()) { left_out = std::move(notes); left_out_title = "The score is written, but these have no place in it:"; }
                break;
            }
            case Command::ExportAudio: export_modal.open(); break;
            case Command::ExportMidi: exportMidi(); break;
            case Command::ExportScore:
                dialogs.save(files::score, [&](const std::string& p) {
                    std::vector<std::string> notes;
                    const std::string text = melovio::engine::projectToScore(project, &notes);
                    std::ofstream out(p, std::ios::binary);
                    if (out << text && out.flush()) report(p, std::move(notes));
                    else studio.complain("Could not write " + fileName(p));
                });
                break;
            case Command::ExportWauvio:
                dialogs.save(files::project, [&](const std::string& p) {
                    if (p == project_path) { studio.complain("That is this project's own file. Choose another name."); return; }
                    studio.work("Exporting for Wauvio", [&, p, song = project]() -> melovio::app::Jobs::Then {
                        std::vector<std::string> notes;
                        std::string err;
                        if (!melovio::state::exportWauvioMvp(song, p, &notes, &err)) throw std::runtime_error(err);
                        return [&, p, notes] { report(p, notes); };
                    });
                });
                break;
            case Command::AudioSettings: audio_modal.open(); break;
            case Command::Undo: undo_stack.undo(); break;
            case Command::Redo: undo_stack.redo(); break;
            case Command::Quit: ifSaved([&] { running = false; }); break;
        }
    };

    const auto onKey = [&](const SDL_KeyboardEvent& e) {
        const bool ctrl = (e.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
        const bool shift = (e.mod & SDL_KMOD_SHIFT) != 0;
        if (ctrl) {
            if (e.key >= SDLK_1 && e.key < SDLK_1 + static_cast<SDL_Keycode>(melovio::app::kTabs)) dockspace.go(static_cast<Tab>(e.key - SDLK_1));
            switch (e.key) {
                case SDLK_Z: run(shift ? Command::Redo : Command::Undo); break;
                case SDLK_Y: run(Command::Redo); break;
                case SDLK_S: run(shift ? Command::SaveAs : Command::Save); break;
                case SDLK_O: run(Command::Open); break;
                case SDLK_N: run(Command::New); break;
                case SDLK_E: run(Command::ExportAudio); break;
                case SDLK_I: run(Command::ImportAudio); break;
                case SDLK_M: run(Command::ImportMidi); break;
                case SDLK_D: timeline_view.duplicateSelectedClip(); break;
                default: break;
            }
        } else if (e.key == SDLK_SPACE) {
            if (engine.telemetry().is_playing.load(std::memory_order_relaxed)) engine.pause();
            else engine.play();
        } else if (e.key == SDLK_S && dockspace.tab() == Tab::Arrange) {
            timeline_view.splitSelectedClipAtPlayhead();
        } else if (e.key == SDLK_DELETE || e.key == SDLK_BACKSPACE) {
            if (dockspace.tab() == Tab::Voice) vocal_view.deleteSelectedNote();
            else if (dockspace.tab() == Tab::Notes) midi_view.deleteSelectedNote();
            else if (dockspace.tab() == Tab::Arrange) timeline_view.deleteSelectedClip();
        }
    };

    newProject();
    if (melovio::format::availableV3VoiceIds() == std::vector<std::string>{"neutral"})
        studio.complain("Yune's voices are not installed, so a plain voice sings. The README says how to get them.");
    {
        std::error_code ec;
        for (int i = 1; i < argc; ++i)
            if (argv[i] && std::filesystem::exists(argv[i], ec)) openAny(argv[i]);
    }

    std::uint64_t synced_revision = ~std::uint64_t{0};
    auto last_sync = std::chrono::steady_clock::now();
    double sent_bpm = 0.0;
    int sent_num = 0, sent_den = 0;
    std::string window_title;
    std::array<float, 4096> tap_buf{};

    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT ||
                (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == SDL_GetWindowID(window))) {
                run(Command::Quit);
            } else if (event.type == SDL_EVENT_DROP_FILE && event.drop.data) {
                openAny(event.drop.data);
            } else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && !io.WantTextInput && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
                onKey(event.key);
            }
        }

        dialogs.poll();
        studio.jobs.poll();
        renders.update();
        hum_view.setMicrophone(audio.activeConfig().input_device_id);

        const auto now = std::chrono::steady_clock::now();
        const bool holding = ImGui::IsMouseDown(ImGuiMouseButton_Left);
        if (unsaved() && !holding && now - last_save >= std::chrono::seconds(30)) {
            if (masl_view.hasUnsavedScript()) masl_view.saveAllScripts();
            if (!project_path.empty() && project.revision() != saved_revision) writeProject(project_path, true);
            last_save = now;
        }

        const std::string shown_name = project_path.empty() ? "Untitled" : fileName(project_path);
        if (const std::string title = "Melovio Studio — " + shown_name + (unsaved() ? "*" : ""); title != window_title) {
            SDL_SetWindowTitle(window, title.c_str());
            window_title = title;
        }

        if (const std::size_t popped = engine.popAnalysisSamples(tap_buf.data(), tap_buf.size()); popped >= 2u)
            live_analyzers.pushInterleaved(tap_buf.data(), popped / 2u);

        // The engine follows the project. While a control is dragged it does so a dozen times a second, not at every frame.
        engine.reclaimRetired();
        if (project.bpm != sent_bpm) engine.setBpm(sent_bpm = project.bpm);
        if (project.time_sig_num != sent_num || project.time_sig_den != sent_den)
            engine.setTimeSignature(sent_num = project.time_sig_num, sent_den = project.time_sig_den);
        if (project.engineRevision() != synced_revision && (!holding || now - last_sync >= std::chrono::milliseconds(80))) {
            synced_revision = project.engineRevision();
            engine.syncArrangement(project);
            last_sync = now;
        }

        dockspace.beginFrame();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();

        run(dockspace.renderBars(shown_name, unsaved()));
        if (transport_bar.render()) audio_modal.open();
        dockspace.renderSpace();
        audio_modal.render();
        export_modal.render();

        switch (dockspace.tab()) {
            case Tab::Arrange: {
                const auto a = timeline_view.render();
                if (a.request_import_audio) run(Command::ImportAudio);
                if (a.request_import_midi) run(Command::ImportMidi);
                if (!a.dropped_sfx_id.empty()) sound_views.placeSound(a.dropped_sfx_id, a.dropped_sfx_sec);
                if (a.open_vocal_track_id != 0u) {
                    vocal_view.setActiveTrack(a.open_vocal_track_id);
                    dockspace.go(Tab::Voice);
                }
                if (a.open_midi_track_id != 0u) {
                    midi_view.setActiveTrack(a.open_midi_track_id);
                    dockspace.go(Tab::Notes);
                }
                sound_views.renderBrowser();
                mixer_view.renderMixer();
                break;
            }
            case Tab::Write:
                score_view.render();
                composer_view.render();
                hum_view.render();
                break;
            case Tab::Notes: {
                sound_views.renderBrowser();
                const auto a = midi_view.render();
                midi_view.renderInspector();
                if (a.request_import_midi) run(Command::ImportMidi);
                if (a.request_export_midi) run(Command::ExportMidi);
                if (!a.dropped_sfx_id.empty()) sound_views.placeSound(a.dropped_sfx_id, a.dropped_sfx_sec);
                break;
            }
            case Tab::Voice: {
                const auto a = vocal_view.render();
                if (a.request_load_voicebank) dialogs.open(files::voices, [&](const std::string& p) { vocal_view.assignExternalVoicebank(p); });
                if (a.request_import_vocal_midi) dialogs.open(files::midi, importVocalMidi);
                if (a.request_import_lyrics_file) dialogs.open(files::lyrics, [&](const std::string& p) { vocal_view.loadLyricsFromFile(p); });
                voice_creator.render();
                break;
            }
            case Tab::Sound:
                sound_views.renderDesigner();
                sound_views.renderScenes();
                break;
            case Tab::Mix:
                mixer_view.renderMixer();
                mixer_view.renderFxRack();
                mixer_view.renderRouting();
                break;
            case Tab::Master:
                spectral_view.render();
                master_views.render();
                break;
            case Tab::Animate: {
                const auto a = masl_view.render();
                if (a.request_animate_layout >= 0 && a.request_animate_layout <= 3) {
                    dockspace.setAnimateLayout(static_cast<melovio::app::AnimateLayout>(a.request_animate_layout));
                }
                if (a.request_open_masl) {
                    dialogs.openMany(files::masl_all, [&](const std::vector<std::string>& paths) {
                        for (std::size_t i = 0u; i < paths.size(); ++i) {
                            if (melovio::state::isMsvsmPath(paths[i])) {
                                masl_view.openVisualGraphFromFile(paths[i]);
                                continue;
                            }
                            const auto lang = melovio::ui::detectCodeLanguageFromPath(paths[i]);
                            masl_view.openScriptFromFile(paths[i], i == 0u && lang == melovio::ui::CodeLanguage::Masl);
                        }
                    });
                }
                if (a.request_save_masl_as) dialogs.save(files::masl_all, [&](const std::string& p) { masl_view.saveScriptToFile(p); });
                if (a.request_open_msvsm) dialogs.open(files::msvsm, [&](const std::string& p) { masl_view.openVisualGraphFromFile(p); });
                if (a.request_save_msvsm_as) dialogs.save(files::msvsm, [&](const std::string& p) { masl_view.saveVisualGraphToFile(p); });
                if (a.request_export_mp4) dialogs.save(files::mp4, [&](const std::string& p) { masl_view.startMp4Export(p); });
                break;
            }
        }

        const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
        if (after_question && !ImGui::IsPopupOpen("Unsaved changes")) ImGui::OpenPopup("Unsaved changes");
        ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        if (ImGui::BeginPopupModal("Unsaved changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted("The project has changes that are not saved yet.");
            ImGui::Spacing();
            Then then;
            if (melovio::ui::primaryButton("Save")) {
                then = [&, next = after_question] { saveAll(next); };
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Don't save")) {
                then = after_question;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            const bool cancel = ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape);
            if (cancel) ImGui::CloseCurrentPopup();
            if (then || cancel) after_question = {};
            ImGui::EndPopup();
            if (then) then();
        }

        if (!left_out.empty() && !ImGui::IsPopupOpen("Not everything fits")) ImGui::OpenPopup("Not everything fits");
        ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSizeConstraints(ImVec2(ImGui::GetFontSize() * 28.0f, 0.0f), ImVec2(ImGui::GetFontSize() * 28.0f, ImGui::GetFontSize() * 34.0f));
        if (ImGui::BeginPopupModal("Not everything fits", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextWrapped("%s", left_out_title.c_str());
            for (const auto& line : left_out) {
                ImGui::Bullet();
                ImGui::SameLine();
                ImGui::TextWrapped("%s", line.c_str());
            }
            ImGui::Spacing();
            if (ImGui::Button("OK")) {
                left_out.clear();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        ImGui::Render();
        int fb_w = 0, fb_h = 0;
        SDL_GetWindowSizeInPixels(window, &fb_w, &fb_h);
        glViewport(0, 0, fb_w, fb_h);
        const ImVec4 bg = melovio::app::themeClearColor(melovio::app::currentStudioTheme());
        glClearColor(bg.x, bg.y, bg.z, bg.w);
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

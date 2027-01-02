#include "app/DiscordPresence.hpp"
#include "app/Dockspace.hpp"
#include "app/FileDialogs.hpp"
#include "app/Recovery.hpp"
#include "app/Settings.hpp"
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
#include "state/ThemeSpec.hpp"
#include "state/UndoStack.hpp"
#include "ui/AudioSettingsModal.hpp"
#include "ui/ComposeViews.hpp"
#include "ui/ExportModal.hpp"
#include "ui/MaslStudioView.hpp"
#include "ui/MasterViews.hpp"
#include "ui/MidiEditorView.hpp"
#include "ui/MixerView.hpp"
#include "ui/ScoreView.hpp"
#include "ui/DslDocs.hpp"
#include "ui/ShellWindows.hpp"
#include "ui/SoundViews.hpp"
#include "ui/SpectralEditorView.hpp"
#include "ui/ThemePanel.hpp"
#include "ui/TimelineView.hpp"
#include "ui/TransportBar.hpp"
#include "ui/VocalEditorView.hpp"
#include "ui/VoiceCreatorView.hpp"
#include "ui/Widgets.hpp"
#include "voice/VoicebankTools.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>

#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl3.h>

#include <algorithm>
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
#include <string_view>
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
    // What needs no window.
    const std::string_view asked = argc > 1 && argv[1] ? argv[1] : "";
    if (asked == "--version") { std::puts("Melovio Studio " MELOVIO_STUDIO_VERSION); return 0; }
    if (asked == "--help") {
        std::puts("melovio_studio [files]                                opens projects, music, scripts and themes\n"
                  "melovio_studio --safe-theme [files]                   starts with Studio's own look\n"
                  "melovio_studio --check-theme NAME.mstyle              says what is wrong with a theme\n"
                  "melovio_studio --pack-theme NAME.mstyle NAME.mtheme   makes one file of a theme\n"
                  "melovio_studio --version");
        return 0;
    }
    if (asked == "--check-theme" || asked == "--pack-theme") {
        const bool pack = asked == "--pack-theme";
        if (argc != (pack ? 4 : 3)) { std::fputs(pack ? "Usage: --pack-theme NAME.mstyle NAME.mtheme\n" : "Usage: --check-theme NAME.mstyle\n", stderr); return 2; }
        const auto r = melovio::theme::load(argv[2]);
        for (const auto& w : r.theme.warnings) std::fprintf(stderr, "%s: %s\n", argv[2], w.c_str());
        std::string error = r.error;
        if (r.ok && pack) melovio::theme::pack(r.theme, argv[3], error);
        if (!error.empty()) { std::fprintf(stderr, "%s: %s\n", argv[2], error.c_str()); return 1; }
        std::printf("%s: %s\n", r.theme.name.c_str(), pack ? "packed" : "fine");
        return 0;
    }
    const bool safe_theme = asked == "--safe-theme";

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
    std::filesystem::path pref_dir;
    if (char* pref = SDL_GetPrefPath("Melovio", "Studio")) {
        pref_dir = std::filesystem::path(reinterpret_cast<const char8_t*>(pref));
        SDL_free(pref);
    }
    melovio::app::Settings settings(pref_dir.empty() ? std::filesystem::path{} : pref_dir / "settings.txt");
    const auto windowSide = [&](const char* name, float otherwise) { return static_cast<int>(std::clamp(settings.number(name, otherwise), 640.0f, 16000.0f)); };
    SDL_Window* window = SDL_CreateWindow("Melovio Studio", windowSide("window_width", 1600.0f), windowSide("window_height", 960.0f),
                                          win_flags | (settings.flag("window_maximized", false) ? SDL_WINDOW_MAXIMIZED : 0u));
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
    melovio::app::setThemeScale(dpi_scale, settings.number("scale", 1.0f));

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
    transport_bar.setMetronome(settings.flag("metronome", true), settings.number("metronome_gain", 0.7f));
    dialogs.setFolder(settings.text("folder"));
    melovio::ui::AudioSettingsModal audio_modal(audio, engine);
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
    melovio::ui::MaslStudioView masl_view(studio);

    // ---- The project and its file ----
    std::string project_path;            // empty until it is saved in today's format
    std::uint64_t saved_revision = 0u;
    auto last_save = std::chrono::steady_clock::now();
    bool running = true;

    melovio::app::Recovery recovery(pref_dir.empty() ? std::filesystem::path{} : pref_dir / "recovery");
    const auto unsaved = [&] { return project.revision() != saved_revision || masl_view.hasUnsavedWork() || sound_views.hasUnsavedPart(); };

    // Another song may have tracks with the same numbers, so the editors look at it anew.
    const auto lookAnew = [&] { midi_view.setActiveTrack(0u); vocal_view.setActiveTrack(0u); };
    const auto startProject = [&](const std::function<void()>& tracks) {
        engine.stop();
        project = melovio::state::Project{};
        tracks();
        undo_stack.clear();
        lookAnew();
        masl_view.syncFromProject();
        project.markEngineDirty();
        project_path.clear();
        saved_revision = project.revision();
    };
    const auto addInstrument = [&](const char* name, const char* instrument, int program, bool drums = false) {
        auto t = project.makeTrack(TrackType::Midi, name);
        t.midi.instrument_name = instrument;
        t.midi.gm_program = program;
        if (drums) {
            t.midi.source = melovio::state::MidiSource::GeneralMidi;
            t.midi.percussion = true;
        }
        project.tracks.push_back(std::move(t));
        return project.tracks.back().id;
    };
    const auto newProject = [&] {
        startProject([&] {
            project.tracks.push_back(project.makeTrack(TrackType::Audio, "Audio 1"));
            project.tracks.push_back(project.makeTrack(TrackType::VocalSynth, "Vocal 1 (Yune)"));
            project.tracks.push_back(project.makeTrack(TrackType::Midi, "AcousticGrandPiano"));
        });
    };

    const auto openProject = [&](const std::string& path, bool recovered = false) {
        std::string err;
        bool converted = false;
        if (!melovio::state::loadProjectMvp(project, path, static_cast<std::uint32_t>(studio.sampleRate()), &err, &converted)) {
            studio.complain("Could not open " + fileName(path) + ": " + err);
            return;
        }
        undo_stack.clear();
        lookAnew();
        for (const auto& [id, asset] : project.assets) peak_worker.requestPeaks(asset);
        masl_view.syncFromProject();
        project.markEngineDirty();
        saved_revision = project.revision();
        last_save = std::chrono::steady_clock::now();
        // A file of Wauvio or of an older Studio is left as it is: saving asks for a name.
        project_path = converted || recovered ? std::string() : path;
        if (recovered) {
            saved_revision = 0u;
            studio.say("Your song is back. Save it to give it a file.");
            return;
        }
        settings.opened(path);
        studio.say("Opened " + fileName(path) + (converted ? ". Saving makes a new file, so the old one stays as it is." : ""));
    };

    static constexpr const char* kNewSong = "My song";
    const auto writeProject = [&](const std::string& path, bool autosave) {
        std::string err;
        if (!melovio::state::saveProjectMvp(project, path, &err)) {
            studio.complain("Could not save " + fileName(path) + ": " + err);
            last_save = std::chrono::steady_clock::now();
            return false;
        }
        project_path = path;
        settings.opened(path);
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
        else dialogs.save(files::project, write, project_path.empty() ? std::string(kNewSong) : fileName(project_path));
    };
    const auto saveAll = [&](Then then) {
        const auto rest = [&, then] {
            if (project.revision() != saved_revision) saveProject(false, then);
            else if (then) then();
        };
        // A new song asks for one name, and its new scripts get files beside it.
        if (project_path.empty()) {
            dialogs.save(files::project, [&, then](const std::string& path) {
                if (!masl_view.saveNewBeside(path) || !writeProject(path, false)) return;
                sound_views.savePartThen(then);
            }, kNewSong);
            return;
        }
        // New scripts get a file beside it here too. Only where that fails, each asks for a place.
        (void)masl_view.saveNewBeside(project_path);
        masl_view.saveAllThen([&, rest] { sound_views.savePartThen(rest); });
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
        }, studio.song_name);
    };
    const auto openScore = [&](const std::string& path) {
        score_view.openFile(path);
        dockspace.go(Tab::Write);
    };

    melovio::app::DiscordPresence discord;
    melovio::ui::ThemePanel themes(studio, settings, pref_dir.empty() ? std::filesystem::path("themes") : pref_dir / "themes");
    melovio::ui::ShellWindows shell(settings, themes, discord);
    bool about = false;
    Tab seen_tab = dockspace.tab();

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
        } else if (ext == ".masl" || ext == ".mssl" || ext == ".msobj" || ext == ".msscene" || ext == ".msprt") {
            masl_view.openScriptFromFile(path, ext == ".masl");
            dockspace.go(Tab::Animate);
        } else if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".tga") {
            dockspace.go(Tab::Animate);
            masl_view.openPicture(path);
        } else if (ext == ".mtheme" || ext == ".mstyle") {
            themes.openFile(std::filesystem::path(std::u8string(path.begin(), path.end())));
        } else if (ext == ".msvsm") {
            masl_view.openVisualGraphFromFile(path);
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
        } else if (ext == ".wscene") {
            sound_views.openPart(path);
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
            case Command::Open: dialogs.open(files::anything, openAny); break;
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
                }, studio.song_name);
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
                }, studio.song_name + " for Wauvio");
                break;
            case Command::AudioSettings: audio_modal.open(); break;
            case Command::Undo:
            case Command::Redo: {
                const bool redo = c == Command::Redo;
                // On the Animate tab, the scripts and the graph come first.
                if (dockspace.tab() == Tab::Animate && (redo ? masl_view.canRedo() : masl_view.canUndo())) masl_view.undoRedo(redo);
                else if (redo) undo_stack.redo();
                else undo_stack.undo();
                break;
            }
            case Command::Quit: ifSaved([&] { running = false; }); break;
            case Command::Palette: shell.openPalette(); break;
            case Command::Welcome: shell.openWelcome(); break;
            case Command::Manual: melovio::ui::openManual(); break;
            case Command::Shortcuts: shell.openShortcuts(); break;
            case Command::Preferences: shell.openPreferences(); break;
            case Command::About: about = true; break;
        }
    };

    using melovio::ui::Act;
    const auto edit = [&](Act a) {
        if (dockspace.tab() == Tab::Arrange) timeline_view.act(a);
        else if (dockspace.tab() == Tab::Notes) midi_view.act(a);
        else if (dockspace.tab() == Tab::Voice) vocal_view.act(a);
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
                case SDLK_D: edit(Act::Duplicate); break;
                case SDLK_A: edit(Act::SelectAll); break;
                case SDLK_C: edit(Act::Copy); break;
                case SDLK_X: edit(Act::Cut); break;
                case SDLK_V: edit(Act::Paste); break;
                case SDLK_K: run(Command::Palette); break;
                case SDLK_P: if (shift) run(Command::Palette); break;
                case SDLK_COMMA: run(Command::Preferences); break;
                default: break;
            }
        } else if (e.key == SDLK_SPACE) {
            if (dockspace.tab() == Tab::Animate && masl_view.takesSpace()) return;      // the node graph opens its menu
            if (engine.telemetry().is_playing.load(std::memory_order_relaxed)) engine.pause();
            else engine.play();
        } else if (e.key == SDLK_F1) {
            run(shift ? Command::Manual : Command::Shortcuts);
        } else if (e.key == SDLK_HOME) {
            engine.returnToZero();
        } else if (e.key == SDLK_L && dockspace.tab() != Tab::Animate) {
            engine.setLoopEnabled(!engine.telemetry().loop_enabled.load(std::memory_order_relaxed));
        } else if (e.key == SDLK_F && dockspace.tab() != Tab::Animate) {
            project.follow_playhead = !project.follow_playhead;
        } else if (e.key == SDLK_C && dockspace.tab() != Tab::Animate) {
            transport_bar.toggleMetronome();
        } else if (e.key == SDLK_S && dockspace.tab() == Tab::Arrange) {
            timeline_view.splitAtPlayhead();
        } else if (e.key == SDLK_DELETE || e.key == SDLK_BACKSPACE) {
            edit(Act::Delete);
        } else if (e.key == SDLK_ESCAPE) {
            edit(Act::SelectNone);
        } else if (e.key == SDLK_UP) {
            edit(shift ? Act::OctaveUp : Act::Up);
        } else if (e.key == SDLK_DOWN) {
            edit(shift ? Act::OctaveDown : Act::Down);
        } else if (e.key == SDLK_LEFT) {
            edit(Act::Earlier);
        } else if (e.key == SDLK_RIGHT) {
            edit(Act::Later);
        }
    };

    // ---- Everything there is to do, for the palette and the list of shortcuts ----
    {
        const auto add = [&](const char* name, const char* keys, const char* group, std::function<void()> what) { shell.actions.push_back({name, keys, group, std::move(what)}); };
        const auto command = [&](const char* name, const char* keys, const char* group, Command c) { add(name, keys, group, [&run, c] { run(c); }); };
        command("New project", "Ctrl+N", "Project", Command::New);
        command("Open...", "Ctrl+O", "Project", Command::Open);
        command("Save", "Ctrl+S", "Project", Command::Save);
        command("Save as...", "Ctrl+Shift+S", "Project", Command::SaveAs);
        command("Add audio...", "Ctrl+I", "Project", Command::ImportAudio);
        command("Add MIDI...", "Ctrl+M", "Project", Command::ImportMidi);
        command("Open a score...", "", "Project", Command::OpenScore);
        command("Export audio...", "Ctrl+E", "Project", Command::ExportAudio);
        command("Export MIDI...", "", "Project", Command::ExportMidi);
        command("Export score...", "", "Project", Command::ExportScore);
        command("Export for Wauvio...", "", "Project", Command::ExportWauvio);
        add("Export video...", "", "Project", [&] { dockspace.go(Tab::Animate); masl_view.openVideoExport(); });
        command("Undo", "Ctrl+Z", "Edit", Command::Undo);
        command("Redo", "Ctrl+Y", "Edit", Command::Redo);
        command("Write the tracks as a score", "", "Edit", Command::SongToScore);
        command("Find a command", "Ctrl+K", "Edit", Command::Palette);
        command("Preferences", "Ctrl+,", "Edit", Command::Preferences);
        command("Shortcuts", "F1", "Edit", Command::Shortcuts);
        command("Documentation", "Shift+F1", "Edit", Command::Manual);
        command("Welcome window", "", "Edit", Command::Welcome);
        add("Play or pause", "Space", "Playing", [&] { if (engine.telemetry().is_playing.load(std::memory_order_relaxed)) engine.pause(); else engine.play(); });
        add("Stop", "", "Playing", [&] { engine.stop(); });
        add("Back to the start", "Home", "Playing", [&] { engine.returnToZero(); });
        add("Loop the song or the chosen part", "L", "Playing", [&] { engine.setLoopEnabled(!engine.telemetry().loop_enabled.load(std::memory_order_relaxed)); });
        add("Keep the playing position in view", "F", "Playing", [&] { project.follow_playhead = !project.follow_playhead; });
        add("Metronome", "C", "Playing", [&] { transport_bar.toggleMetronome(); });
        command("Audio devices...", "", "Playing", Command::AudioSettings);
        for (int i = 0; i < melovio::app::kTabs; ++i)
            shell.actions.push_back({std::string("Go to ") + melovio::app::kTabNames[i], "Ctrl+" + std::to_string(i + 1), "Tabs", [&, i] { dockspace.go(static_cast<Tab>(i)); }});
        add("Make a part for sound scenes (.wscene)", "", "Sound", [&] { sound_views.showPartMaker(); dockspace.go(Tab::Sound); });
        const auto editing = [&](const char* name, const char* keys, Act a) { add(name, keys, "Clips and notes", [&edit, a] { edit(a); }); };
        add("Split the clips at the playing position", "S", "Clips and notes", [&] { timeline_view.splitAtPlayhead(); });
        editing("Select everything", "Ctrl+A", Act::SelectAll);
        editing("Select nothing", "Escape", Act::SelectNone);
        editing("Cut", "Ctrl+X", Act::Cut);
        editing("Copy", "Ctrl+C", Act::Copy);
        editing("Paste at the playing position", "Ctrl+V", Act::Paste);
        editing("Duplicate", "Ctrl+D", Act::Duplicate);
        editing("Delete", "Delete", Act::Delete);
        editing("Move up a semitone or a track", "Up", Act::Up);
        editing("Move down a semitone or a track", "Down", Act::Down);
        editing("Move up an octave", "Shift+Up", Act::OctaveUp);
        editing("Move down an octave", "Shift+Down", Act::OctaveDown);
        editing("Move earlier", "Left", Act::Earlier);
        editing("Move later", "Right", Act::Later);
        for (const auto& [name, layout] : {std::pair{"Animate layout: stage", melovio::app::AnimateLayout::Stage}, std::pair{"Animate layout: code", melovio::app::AnimateLayout::Code},
                                           std::pair{"Animate layout: nodes", melovio::app::AnimateLayout::Nodes}, std::pair{"Animate layout: 3D", melovio::app::AnimateLayout::Scene3D}})
            add(name, "", "Animate", [&, layout] { dockspace.setAnimateLayout(layout); dockspace.go(Tab::Animate); });
        add("Undo in the script", "Ctrl+Z", "Animate", {});
        add("Select several elements", "Shift+click or drag", "Animate", {});
        add("Select everything on the stage", "Ctrl+A", "Animate", {});
        add("Group, or take a group apart", "Ctrl+G, Ctrl+Shift+G", "Animate", {});
        add("Change one element of a group", "Double-click", "Animate", {});
        add("Duplicate elements or 3D objects", "Ctrl+D", "Animate", {});
        add("3D view: move, turn, size, look at", "G, R, S, F", "Animate", {});
        add("Zoom the timeline", "Ctrl+wheel", "Animate", {});
        add("Select several keyframes", "Shift+click", "Animate", {});
        add("Theme editor", "", "Look", [&] { themes.openEditor(); });
        add("Studio's own look", "Ctrl+Shift+F12", "Look", [&] { themes.reset(); });

        shell.more_actions = [&] {
            std::vector<melovio::ui::Action> more;
            for (const auto& t : project.tracks)
                more.push_back({"Track: " + t.name, "", "Go to", [&, id = t.id, type = t.type] {
                    project.selected_track_id = id;
                    if (type == TrackType::VocalSynth) { vocal_view.setActiveTrack(id); dockspace.go(Tab::Voice); }
                    else if (type == TrackType::Midi) { midi_view.setActiveTrack(id); dockspace.go(Tab::Notes); }
                    else dockspace.go(Tab::Arrange);
                }});
            for (const auto& path : settings.recent()) more.push_back({"Open " + fileName(path), "", "Recent", [&, path] { ifSaved([&, path] { openProject(path); }); }});
            for (const auto& c : themes.choices()) more.push_back({"Theme: " + c.name, "", "Look", [&, c] { themes.choose(c); }});
            return more;
        };
        shell.open_project = [&] { run(Command::Open); };
        shell.open_recent = [&](const std::string& path) { ifSaved([&, path] { openProject(path); }); };
        shell.set_scale = [&](float scale) { melovio::app::setThemeScale(SDL_GetWindowDisplayScale(window), scale); };
        const auto start = [&](const char* name, const char* what, Tab tab, std::function<void()> tracks) {
            shell.templates.push_back({name, what, [&, tab, tracks] { ifSaved([&, tab, tracks] { if (tracks) startProject(tracks); dockspace.go(tab); }); }});
        };
        start("Empty song", "One track each for audio, voice and piano", Tab::Arrange, [&] {
            project.tracks.push_back(project.makeTrack(TrackType::Audio, "Audio 1"));
            project.tracks.push_back(project.makeTrack(TrackType::VocalSynth, "Vocal 1 (Yune)"));
            project.tracks.push_back(project.makeTrack(TrackType::Midi, "AcousticGrandPiano"));
        });
        start("A song for Yune to sing", "Write lyrics and a melody, with piano, bass and drums ready", Tab::Voice, [&] {
            project.tracks.push_back(project.makeTrack(TrackType::VocalSynth, "Vocal 1 (Yune)"));
            addInstrument("Piano", "AcousticGrandPiano", 0);
            addInstrument("Bass", "ElectricBassFinger", 33);
            addInstrument("Drums", "AcousticGrandPiano", 0, true);
        });
        start("Band", "Piano, guitar, bass, strings and drums for the piano roll", Tab::Notes, [&] {
            midi_view.setActiveTrack(addInstrument("Piano", "AcousticGrandPiano", 0));
            addInstrument("Guitar", "AcousticGuitarNylon", 24);
            addInstrument("Bass", "ElectricBassFinger", 33);
            addInstrument("Strings", "StringEnsemble1", 48);
            addInstrument("Drums", "AcousticGrandPiano", 0, true);
        });
        start("Write with the composer", "A score as text, chords and melodies that the composer suggests", Tab::Write, {});
        start("Animate", "Lyric videos, shaders and 3D in time with the music", Tab::Animate, {});

        dockspace.theme_menu = [&] { themes.renderMenu(); };
        dockspace.recent_menu = [&] {
            if (settings.recent().empty()) ImGui::TextDisabled("No projects yet");
            std::string chosen;
            for (const auto& path : settings.recent()) {
                ImGui::PushID(path.c_str());
                if (ImGui::MenuItem(fileName(path).c_str())) chosen = path;
                melovio::ui::hint(path.c_str());
                ImGui::PopID();
            }
            if (!chosen.empty()) ifSaved([&, chosen] { openProject(chosen); });
        };
    }

    themes.start(safe_theme);
    melovio::app::beginThemeFrame();
    if (settings.text("layouts_of") == MELOVIO_STUDIO_VERSION) dockspace.setLayouts(settings.text("layouts"));
    const auto started = static_cast<std::int64_t>(std::time(nullptr));

    newProject();
    if (melovio::format::availableV3VoiceIds() == std::vector<std::string>{"neutral"})
        studio.complain("Yune's voices are not installed, so a plain voice sings. The README says how to get them.");
    {
        std::error_code ec;
        bool opened = false;
        for (int i = 1; i < argc; ++i)
            if (argv[i] && std::filesystem::exists(argv[i], ec)) { openAny(argv[i]); opened = true; }
        if (!opened && !recovery.found() && settings.flag("welcome", true)) shell.openWelcome();
    }

    std::uint64_t synced_revision = ~std::uint64_t{0};
    auto last_sync = std::chrono::steady_clock::now();
    auto settings_saved = last_sync;
    std::uint64_t kept_revision = 0u;
    double sent_bpm = 0.0;
    int sent_num = 0, sent_den = 0;
    std::string window_title;
    std::array<float, 4096> tap_buf{};

    const auto isArrow = [](SDL_Keycode k) { return k == SDLK_LEFT || k == SDLK_RIGHT || k == SDLK_UP || k == SDLK_DOWN; };
    // Keys that no text needs keep working while one is being written: Ctrl+S saves a script, and F1 shows the shortcuts.
    // AltGr is Ctrl+Alt on Windows and writes letters. In a number, Space plays, too, and the number is taken as it is.
    const auto leavesText = [](const SDL_KeyboardEvent& e) {
        const ImGuiContext& g = *ImGui::GetCurrentContext();
        const bool number = g.ActiveId != 0 && g.TempInputId == g.ActiveId;
        const bool ctrl = (e.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0 && (e.mod & SDL_KMOD_ALT) == 0;
        const bool editing = e.key == SDLK_A || e.key == SDLK_C || e.key == SDLK_X || e.key == SDLK_V || e.key == SDLK_Z || e.key == SDLK_Y || e.key == SDLK_D;
        if (e.key != SDLK_F1 && !(number && e.key == SDLK_SPACE) && !(ctrl && e.key < SDLK_SCANCODE_MASK && e.key > SDLK_SPACE && !editing)) return false;
        if (number) ImGui::ClearActiveID();
        return true;
    };
    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT ||
                (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == SDL_GetWindowID(window))) {
                run(Command::Quit);
            } else if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_F12 && (event.key.mod & SDL_KMOD_CTRL) && (event.key.mod & SDL_KMOD_SHIFT)) {
                themes.reset();         // works whatever is open, for a theme that can't be read
            } else if (event.type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED) {
                melovio::app::setThemeScale(SDL_GetWindowDisplayScale(window), settings.number("scale", 1.0f));
            } else if (event.type == SDL_EVENT_DROP_FILE && event.drop.data) {
                openAny(event.drop.data);
            } else if (event.type == SDL_EVENT_KEY_DOWN && (!event.key.repeat || isArrow(event.key.key)) && (!io.WantTextInput || leavesText(event.key)) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
                onKey(event.key);
            }
        }

        dialogs.poll();
        studio.jobs.poll();
        renders.update();
        hum_view.setMicrophone(audio.activeConfig().input_device_id);

        const auto now = std::chrono::steady_clock::now();
        const bool holding = ImGui::IsMouseDown(ImGuiMouseButton_Left);
        if (settings.flag("autosave", true) && unsaved() && !holding && now - last_save >= std::chrono::seconds(30)) {
            if (masl_view.hasUnsavedWork()) masl_view.saveAllScripts();
            if (!project_path.empty() && project.revision() != saved_revision) writeProject(project_path, true);
            // What has no file yet is kept aside, in case Studio doesn't come to an orderly end.
            if (!recovery.found() && !recovery.song().empty()) {
                if (project_path.empty() && project.revision() != saved_revision) {
                    if (project.revision() != kept_revision && melovio::state::saveProjectMvp(project, recovery.song())) kept_revision = project.revision();
                }
                recovery.keep(masl_view.unsavedWithoutFile());
            }
            last_save = now;
        }
        if (!recovery.found() && !unsaved()) recovery.clear();
        if (now - settings_saved >= std::chrono::seconds(5)) { settings.save(); settings_saved = now; }

        studio.song_name = project_path.empty() ? std::string(kNewSong) : std::filesystem::path(std::u8string(project_path.begin(), project_path.end())).stem().string();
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

        if (settings.flag("discord", false)) {
            static constexpr const char* kDoing[melovio::app::kTabs] = {"Arranging a song", "Writing a score", "Playing with notes", "Teaching Yune to sing",
                                                                        "Designing sounds", "Mixing", "Mastering", "Animating"};
            discord.show({kDoing[static_cast<int>(dockspace.tab())], settings.flag("discord_project", false) && !project_path.empty() ? std::filesystem::path(project_path).stem().string() : std::string(), started});
        } else if (discord.status() != melovio::app::DiscordPresence::Status::Off) discord.stop();

        dockspace.beginFrame();
        themes.poll();
        melovio::app::beginThemeFrame();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        // Space plays and the arrows move clips and notes, so they don't also press the button that was clicked last or go to another one.
        if (!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
            const ImGuiID mine = ImHashStr("Studio's keys");
            ImGui::SetKeyOwner(ImGuiKey_Space, mine);
            if (const Tab t = dockspace.tab(); t == Tab::Arrange || t == Tab::Notes || t == Tab::Voice)
                for (const ImGuiKey k : {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow}) ImGui::SetKeyOwner(k, mine);
        }
        ImGui::NewFrame();
        melovio::app::drawThemeBackground(static_cast<float>(ImGui::GetTime()),
            std::max(engine.telemetry().master_peak_l.load(std::memory_order_relaxed), engine.telemetry().master_peak_r.load(std::memory_order_relaxed)));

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
                if (a.open_audio) dockspace.go(Tab::Master);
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
                const auto a = vocal_view.render(!voice_creator.inFront());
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
                if (a.request_save_masl_as) dialogs.save(masl_view.scriptFilters(), [&](const std::string& p) { masl_view.saveScriptToFile(p); }, masl_view.scriptName());
                if (a.request_open_msvsm) dialogs.open(files::msvsm, [&](const std::string& p) { masl_view.openVisualGraphFromFile(p); });
                if (a.request_save_msvsm_as) dialogs.save(files::msvsm, [&](const std::string& p) { masl_view.saveVisualGraphToFile(p); }, "nodes");
                if (a.request_export_mp4) masl_view.openVideoExport();
                break;
            }
        }

        themes.render();
        if (std::exchange(seen_tab, dockspace.tab()) != dockspace.tab()) shell.closeWelcome();
        shell.render();
        melovio::ui::renderManualWindow();

        const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
        if (about) { ImGui::OpenPopup("About Melovio Studio"); about = false; }
        ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        if (ImGui::BeginPopupModal("About Melovio Studio", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted("Melovio Studio " MELOVIO_STUDIO_VERSION);
            ImGui::TextDisabled("With Wauvio 2.24.0 and MASL 1.0");
            ImGui::Spacing();
            if (ImGui::Button("Close") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if (recovery.found() && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) ImGui::OpenPopup("Bring back your work?");
        ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        if (ImGui::BeginPopupModal("Bring back your work?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted("Studio stopped before this work was saved. It was kept for you.");
            ImGui::Spacing();
            const bool back = melovio::ui::primaryButton("Bring it back");
            ImGui::SameLine();
            const bool away = ImGui::Button("Delete it");
            if (back) {
                const auto work = recovery.work();
                std::error_code ec;
                if (const std::string song = recovery.song(); std::filesystem::exists(std::filesystem::path(std::u8string(song.begin(), song.end())), ec)) openProject(song, true);
                masl_view.restore(work);
                recovery.release();
            }
            if (away) recovery.clear();
            if (back || away) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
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

        // A double click on a number means all of it, and not only the part after the point.
        if (const auto& g = *ImGui::GetCurrentContext(); g.TempInputId != 0 && g.ActiveId == g.TempInputId && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            if (auto* text = ImGui::GetInputTextState(g.TempInputId)) {
                text->SelectAll();
                text->SelectedAllMouseLock = true;
            }
        ImGui::Render();
        int fb_w = 0, fb_h = 0;
        SDL_GetWindowSizeInPixels(window, &fb_w, &fb_h);
        glViewport(0, 0, fb_w, fb_h);
        const ImVec4 bg = melovio::app::themeColor(melovio::theme::Token::Background);
        glClearColor(bg.x, bg.y, bg.z, bg.w);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        SDL_GL_SwapWindow(window);
    }

    discord.stop();
    if (!recovery.found()) recovery.clear();
    {
        int w = 0, h = 0;
        const bool maximized = (SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED) != 0u;
        if (SDL_GetWindowSize(window, &w, &h) && !maximized) { settings.set("window_width", static_cast<float>(w)); settings.set("window_height", static_cast<float>(h)); }
        settings.set("window_maximized", maximized);
        settings.set("layouts_of", std::string(MELOVIO_STUDIO_VERSION));
        settings.set("layouts", dockspace.layouts());
        settings.set("metronome", transport_bar.metronome());
        settings.set("metronome_gain", transport_bar.metronomeGain());
        settings.set("folder", dialogs.folder());
        settings.save();
    }
    audio.close();
    melovio::app::shutdownTheme();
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

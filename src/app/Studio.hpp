#pragma once

#include "FileDialogs.hpp"
#include "Jobs.hpp"

#include "../dsp/PeakCacheWorker.hpp"
#include "../engine/EngineBridge.hpp"
#include "../state/ProjectCommands.hpp"
#include "../state/ProjectState.hpp"
#include "../state/UndoStack.hpp"

#include <algorithm>
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace melovio::app {

/// The eight tabs of the window, in the order of making a song.
enum class Tab { Arrange = 0, Write, Notes, Voice, Sound, Mix, Master, Animate };
inline constexpr int kTabs = 8;

inline constexpr const char* kTabNames[kTabs] = {"Arrange", "Write", "Notes", "Voice", "Sound", "Mix", "Master", "Animate"};

/// What the screens share: the project, the engine, and the few things that every one of them does.
struct Studio {
    Studio(melovio::state::Project& p, melovio::state::UndoStack& u, melovio::engine::EngineBridge& e, melovio::dsp::PeakCacheWorker& w, FileDialogs& d)
        : project(p), undo(u), engine(e), peaks(w), dialogs(d) {}

    melovio::state::Project& project;
    melovio::state::UndoStack& undo;
    melovio::engine::EngineBridge& engine;
    melovio::dsp::PeakCacheWorker& peaks;
    FileDialogs& dialogs;
    Jobs jobs{};

    /// Screens ask for another tab here; the window follows in the next frame.
    std::function<void(Tab)> go{};

    int sampleRate() const noexcept { return static_cast<int>(engine.telemetry().sample_rate.load(std::memory_order_relaxed)); }
    double playheadSec() const noexcept {
        return static_cast<double>(engine.telemetry().playhead_samples.load(std::memory_order_relaxed)) / std::max(1, sampleRate());
    }

    // ---- The line at the top right ----
    void say(std::string text) { message_ = std::move(text); failed_ = false; said_ = std::chrono::steady_clock::now(); }
    void complain(std::string text) { say(std::move(text)); failed_ = true; }
    /// Empty once the message has been there long enough to read.
    const std::string& message() const {
        static const std::string none;
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - said_).count();
        return seconds < (failed_ ? 20.0 : 8.0) ? message_ : none;
    }
    bool messageIsError() const noexcept { return failed_; }

    /// Starts work in the background; when it fails, the reason is shown.
    bool work(const std::string& what, std::function<Jobs::Then()> job) {
        return jobs.start(what, std::move(job), [this, what](const std::string& error) { complain(what + ": " + error); });
    }

    // ---- Audio ----
    static std::shared_ptr<melovio::state::AudioAsset> asset(wauvio::StereoBuffer&& audio, int sample_rate, std::string name) {
        auto a = std::make_shared<melovio::state::AudioAsset>();
        a->display_name = std::move(name);
        a->sample_rate = static_cast<std::uint32_t>(sample_rate);
        a->modified_in_memory = true;
        a->assign(std::move(audio));
        return a;
    }
    void listen(std::shared_ptr<melovio::state::AudioAsset> a) {
        if (!a || a->numFrames() == 0u) return;
        previewing_ = a->display_name;
        engine.playPreviewAsset(std::move(a));
    }
    /// Plays a note that is being edited, once `render` has made its sound. While one is being made, only the newest waits.
    void hear(std::function<std::shared_ptr<melovio::state::AudioAsset>()> render) {
        if (!hear_notes || engine.telemetry().is_playing.load(std::memory_order_relaxed)) return;
        if (jobs.busy(kHearing)) { next_note_ = std::move(render); return; }
        jobs.start(kHearing, [this, render = std::move(render)]() -> Jobs::Then {
            return [this, a = render()] {
                if (auto next = std::exchange(next_note_, {})) hear(std::move(next));
                else listen(a);
            };
        }, [](const std::string&) {});      // the track says what is wrong with its sound
    }
    bool hear_notes = true;
    std::string song_name = "My song";          ///< what a new file is called at first

    const std::string& previewing() const noexcept { return previewing_; }

    /// Puts audio on the timeline: on `track_id`, else on the selected audio track, else on a new one.
    void place(std::shared_ptr<melovio::state::AudioAsset> a, double start_sec = -1.0, std::uint64_t track_id = 0u) {
        using namespace melovio::state;
        if (!a || a->numFrames() == 0u) return;
        const Track* t = project.findTrack(track_id ? track_id : project.selected_track_id);
        if (!t || t->type != TrackType::Audio) {
            t = nullptr;
            for (const auto& other : project.tracks) if (!t && other.type == TrackType::Audio) t = &other;
        }
        std::uint64_t id = t ? t->id : 0u;
        project.registerAsset(a);
        peaks.requestPeaks(a);
        if (id == 0u) {
            auto add = std::make_unique<AddTrackCommand>(project, TrackType::Audio);
            id = add->createdTrackId();
            undo.pushAndExecute(std::move(add));
        }
        Clip c;
        c.name = a->display_name;
        c.asset_id = a->id;
        c.start_sec = start_sec >= 0.0 ? start_sec : playheadSec();
        c.duration_sec = std::max(0.01, a->durationSeconds());
        undo.pushAndExecute(std::make_unique<AddClipCommand>(project, id, std::move(c)));
    }

    /// Adds a MIDI track that plays with this sound, ready for notes.
    std::uint64_t addMidiTrack(melovio::state::MidiTrackData midi, std::string name) {
        auto t = project.makeTrack(melovio::state::TrackType::Midi, std::move(name));
        t.midi = std::move(midi);
        const auto id = t.id;
        undo.pushAndExecute(std::make_unique<melovio::state::AddTrackCommand>(project, std::move(t)));
        return id;
    }
    std::uint64_t addInstrumentTrack(const std::string& instrument) {
        melovio::state::MidiTrackData midi;
        midi.instrument_name = instrument;
        return addMidiTrack(std::move(midi), instrument);
    }

    // ---- Edits in one undo step ----
    template <typename Edit>
    void editVocal(melovio::state::Track& t, std::string what, Edit&& edit) {
        auto after = t.vocal;
        edit(after);
        undo.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(project, t.id, t.vocal, std::move(after), std::move(what)));
    }
    template <typename Edit>
    void editMidi(melovio::state::Track& t, std::string what, Edit&& edit) {
        auto after = t.midi;
        edit(after);
        undo.pushAndExecute(std::make_unique<melovio::state::ModifyMidiTrackCommand>(project, t.id, t.midi, std::move(after), std::move(what)));
    }

private:
    static constexpr const char* kHearing = "Playing the note";
    std::function<std::shared_ptr<melovio::state::AudioAsset>()> next_note_;
    std::string message_;
    std::string previewing_;
    bool failed_ = false;
    std::chrono::steady_clock::time_point said_{};
};

} // namespace melovio::app

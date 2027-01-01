#pragma once

#include "../state/ProjectState.hpp"
#include "../state/UndoStack.hpp"
#include "../voice/VoicebankTools.hpp"

#include <wauvio/analyze/humming.hpp>
#include <wauvio/compose.hpp>
#include <wauvio/compose/score.hpp>
#include <wauvio/score.hpp>

#include <memory>
#include <string>
#include <vector>

namespace melovio::engine {

/// A song on its way into the project. It is built on a background thread, so its ids are its own (1, 2, 3...) and addSong()
/// replaces them. Clips name their audio by position in `assets`, counted from 1.
struct SongImport {
    std::string title;
    double bpm = 120.0;
    int time_sig_num = 4;
    int time_sig_den = 4;
    std::vector<melovio::state::Track> tracks;
    std::vector<std::shared_ptr<melovio::state::AudioAsset>> assets;
    std::vector<melovio::state::FxSlotState> master_fx;
    melovio::state::MasterData mastering;
    float smart_duck = 0.0f;
    std::vector<std::string> notes;   ///< what the tracks can't hold, for the user to read
};

/// Every part of the score as an editable track: instruments and drums as MIDI, voices as Yune tracks, sounds as clips.
SongImport scoreToTracks(const wauvio::score::Score& score, int sample_rate);

/// Every part of the score as finished audio, exactly as Wauvio renders it.
SongImport scoreToStems(const wauvio::score::Score& score, int sample_rate);

/// Adds a song in one undo step. `replace` takes the present tracks away first; otherwise the song joins them, and the tempo and
/// master of a project that already has something in it stay as they are.
void addSong(melovio::state::Project& project, melovio::state::UndoStack& undo, SongImport song, bool replace);

/// The project as a .wscore page. `left_out` lists what a score can't hold.
std::string projectToScore(const melovio::state::Project& project, std::vector<std::string>* left_out = nullptr);

/// One effect of a score. False when the rack has nothing like it.
bool fxFromScore(const wauvio::score::FxSpec& spec, melovio::state::FxSlotState& out);

struct HumSongOptions {
    wauvio::compose::ComposeConfig config;     ///< mood, genre, seed, patterns; key, tempo and metre come from the tune
    wauvio::compose::TuneOptions tune;
    std::string chords;                        ///< "C | Am | F:2 G:2 | C"; empty = found for the tune
    std::string lyrics;                        ///< verses are separated by an empty line
    std::string voice = "yune";                ///< A built-in V3 voice, or a .wvc or .mvc file
    bool sing = false;
    wauvio::vocal::v3::HumOptions hum;         ///< How Yune follows the recording
};

struct HumSong {
    wauvio::compose::ComposedSong song;
    wauvio::compose::HumTune tune;
    std::string chords;
    std::vector<melovio::state::Track> voice;  ///< one Yune track when it sings, with the slides of the hum
    std::vector<std::string> warnings;
};

/// A song around a hummed tune. With `sing`, Yune sings it with the slides and dynamics of the recording.
HumSong songFromHum(const wauvio::analyze::HumTake& hum, const HumSongOptions& options);

/// A Yune track that sings the hum as it was hummed, in its own time.
melovio::state::Track voiceFromHum(const wauvio::analyze::HumTake& hum, const HumSongOptions& options, std::vector<std::string>* warnings);

/// The notes of a singer as a track's notes. The loudness curves of single notes go to the track's volume lane.
void notesFromSinger(const wauvio::vocal::v3::Singer& singer, const std::vector<std::string>& lyrics, double offset_sec,
                     melovio::state::VocalTrackData& out);

/// A composed song as tracks, with what the composer's score leaves out in `notes`.
SongImport composedToTracks(const wauvio::compose::ComposedSong& song, int sample_rate);

} // namespace melovio::engine

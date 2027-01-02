#pragma once

#include "ProjectState.hpp"
#include "UndoStack.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace melovio::state {

/// The clips of voice and MIDI tracks are windows onto the notes: what a clip shows starts at the same second of the
/// song as in the piano roll. Moving, copying or deleting such a clip does the same to its notes.
inline bool playsNotes(const Track& t) noexcept { return t.type != TrackType::Audio; }

/// The parts of a track that editing the arrangement changes.
struct TrackContent {
    std::uint64_t track_id = 0;
    std::vector<Clip> clips;
    std::vector<MidiNoteData> midi;
    std::vector<VocalNoteData> vocal;
    std::vector<std::pair<double, double>> pitch;
    std::array<std::vector<std::pair<double, double>>, VocalTrackData::kNumExprChannels> lanes;
};

struct SongContent {
    double bpm = 120.0;
    std::int32_t time_sig_num = 4, time_sig_den = 4;
    double loop_start_sec = 0.0, loop_end_sec = 0.0;
    std::vector<TrackContent> tracks;
};

/// One undo step for any change of clips, notes, tempo or loop: make it, change the project, then commit.
class SongEdit {
public:
    explicit SongEdit(Project& project);
    /// Puts everything back as it was, for a drag that is worked out anew.
    void revert();
    /// Adds the step; false (and no step) when nothing changed.
    bool commit(UndoStack& undo, std::string label);

private:
    Project& project_;
    SongContent before_;
};

// ---- Clips ----

/// Clips taken out of the arrangement or copied, with their notes. It can go into another project too.
struct ClipCargo {
    struct Piece {
        std::uint64_t track_id = 0;
        TrackType type = TrackType::Audio;
        std::size_t lane = 0;                   ///< Where the track was in the list
        std::shared_ptr<AudioAsset> audio;      ///< Of clips on audio tracks
        TrackContent content;                   ///< One clip and its notes
    };
    std::vector<Piece> pieces;
    double start_sec = 0.0;                     ///< Of the earliest clip
    bool empty() const noexcept { return pieces.empty(); }
};

std::vector<std::uint64_t> selectedClips(const Project& project);
void selectClips(Project& project, const std::vector<std::uint64_t>& ids);

ClipCargo copyClips(const Project& project, const std::vector<std::uint64_t>& ids);
ClipCargo cutClips(Project& project, const std::vector<std::uint64_t>& ids);
/// How much earlier the clips can go before one of their notes or recordings would start before the song (<= 0).
double earliestShift(const ClipCargo& cargo);
/// Whether each clip finds a track of its kind when everything goes `lanes` tracks down.
bool canPlace(const Project& project, const ClipCargo& cargo, int lanes);
/// Puts the clips into the song, `shift` seconds later than they were. Copies get new ids. Returns the clips' ids.
std::vector<std::uint64_t> placeClips(Project& project, const ClipCargo& cargo, double shift, int lanes, bool as_copy);

/// The distance at which a copy follows the clips: right after recordings, at the next whole bar after notes.
double repeatDistance(const Project& project, const ClipCargo& cargo);
/// Cuts the clips that play at `sec`; returns the right halves.
std::vector<std::uint64_t> splitClips(Project& project, const std::vector<std::uint64_t>& ids, double sec);

/// Sorts a note track's clips and cuts them where they overlap, as the notes there would be heard twice.
void tidyNoteClips(Track& track);
/// Gives a note track's clips its newly rendered audio, and makes a clip for a track that has none yet.
void fitClipsToAudio(Project& project, Track& track, const AudioAsset& audio);
/// Clips of older projects could stand elsewhere than their notes: moves the notes to where they are heard.
void alignNotesWithClips(Project& project, Track& track);
/// Makes room in the clips for notes that are new or went somewhere else.
template <typename Note>
void coverNewNotes(Track& track, const std::vector<Note>& before, const std::vector<Note>& after) {
    for (const auto& n : after) {
        bool same = false;
        for (const auto& b : before)
            if (b.id == n.id) { same = b.start_sec == n.start_sec && b.duration_sec == n.duration_sec; break; }
        if (same || track.clips.empty()) continue;
        Clip* left = nullptr;
        Clip* first = &track.clips.front();
        for (auto& c : track.clips) {
            if (c.start_sec < first->start_sec) first = &c;
            if (c.start_sec <= n.start_sec + 1e-4 && (!left || c.start_sec > left->start_sec)) left = &c;
        }
        if (!left) {
            const double by = first->start_sec - std::max(0.0, n.start_sec - 0.25);   // with room for a breath
            first->start_sec -= by;
            first->source_offset_sec = std::max(0.0, first->source_offset_sec - by);
            first->duration_sec += by;
        } else if (n.start_sec >= left->start_sec + left->duration_sec - 1e-4) {
            left->duration_sec = n.start_sec + n.duration_sec - left->start_sec;
        }
    }
    tidyNoteClips(track);
}

// ---- Tempo ----

/// Changes the tempo and keeps everything at its bar and beat: notes and the places of clips move along. Recordings keep their speed.
void setTempo(Project& project, double bpm);

// ---- Words ----

using SungLine = std::vector<std::string>;

/// Puts the words on the notes in the order of time, from the `first` one on. With `add`, words that have no note left get
/// one each, a beat long and at the pitch of the last note; each line then begins at a new bar.
void putLyrics(Project& project, std::vector<VocalNoteData>& notes, const std::vector<SungLine>& lines, std::size_t first, bool add);

} // namespace melovio::state

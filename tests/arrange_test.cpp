// Clips of note tracks and their notes go together: moving, copying, deleting, tempo, old projects.
#include "check.hpp"

#include "state/ProjectCommands.hpp"
#include "state/ProjectSerializer.hpp"
#include "state/SongEdit.hpp"

#include <cmath>
#include <filesystem>

using namespace melovio::state;

namespace {

bool near(double a, double b) { return std::fabs(a - b) < 1e-6; }

std::shared_ptr<AudioAsset> audio(Project& p, double seconds) {
    auto a = std::make_shared<AudioAsset>();
    a->display_name = "rendered";
    a->left.assign(static_cast<std::size_t>(seconds * 48000.0), 0.1f);
    a->right = a->left;
    p.registerAsset(a);
    return a;
}

/// What the background renderer does once it is done: a little longer than the last note.
void render(Project& p, Track& t) {
    if (t.midi.content_version == t.midi.rendered_version) return;
    double end = 0.0;
    for (const auto& n : t.midi.notes) end = std::max(end, n.start_sec + n.duration_sec);
    const auto a = audio(p, end + 0.5);
    t.midi.rendered_asset_id = a->id;
    t.midi.rendered_version = t.midi.content_version;
    fitClipsToAudio(p, t, *a);
}

Track midiTrack(Project& p, std::initializer_list<double> starts) {
    Track t = p.makeTrack(TrackType::Midi, "Keys");
    for (const double s : starts) {
        MidiNoteData n;
        n.id = p.allocateId();
        n.start_sec = s;
        t.midi.notes.push_back(n);
    }
    return t;
}

int clipsCarryNotes() {
    Project p;      // 120 BPM: a bar is 2 s
    UndoStack undo;
    p.tracks.push_back(midiTrack(p, {1.0, 3.0}));
    render(p, p.tracks[0]);
    Track& t = p.tracks[0];
    CHECK(t.clips.size() == 1u && near(t.clips[0].start_sec, 0.0) && near(t.clips[0].duration_sec, 4.0));

    const auto move = [&](double by, int lanes = 0) {
        SongEdit edit(p);
        const auto cargo = cutClips(p, selectedClips(p));
        placeClips(p, cargo, std::max(by, earliestShift(cargo)), lanes, false);
        return edit.commit(undo, "Move");
    };
    selectClips(p, {t.clips[0].id});
    CHECK(move(2.0));
    CHECK(near(t.midi.notes[0].start_sec, 3.0) && near(t.midi.notes[1].start_sec, 5.0));
    CHECK(near(t.clips[0].start_sec, 2.0) && near(t.clips[0].source_offset_sec, 0.0));     // the old audio goes on playing at the new place
    render(p, t);
    CHECK(near(t.clips[0].source_offset_sec, 2.0) && near(t.clips[0].duration_sec, 4.0));
    CHECK(undo.undo());
    render(p, t);
    CHECK(near(t.midi.notes[0].start_sec, 1.0) && near(t.clips[0].start_sec, 0.0) && near(t.clips[0].duration_sec, 4.0));

    // Earlier: what is empty at its start goes away, and the first note is the limit.
    selectClips(p, {t.clips[0].id});
    CHECK(move(-5.0));
    CHECK(near(t.midi.notes[0].start_sec, 0.0) && near(t.midi.notes[1].start_sec, 2.0) && near(t.clips[0].start_sec, 0.0));
    CHECK(undo.undo());
    render(p, t);

    // A copy starts at the next bar and has notes of its own.
    const auto count = t.midi.notes.size();
    {
        SongEdit edit(p);
        const auto cargo = copyClips(p, {t.clips[0].id});
        CHECK(near(repeatDistance(p, cargo), 4.0));
        placeClips(p, cargo, 4.0, 0, true);
        CHECK(edit.commit(undo, "Duplicate"));
    }
    render(p, t);
    CHECK(t.midi.notes.size() == 2u * count && t.clips.size() == 2u && near(t.clips[1].start_sec, 4.0));
    CHECK(near(t.clips[0].duration_sec, 4.0) && near(t.clips[1].duration_sec, 4.0));
    CHECK(t.midi.notes[2].id != t.midi.notes[0].id && near(t.midi.notes[2].start_sec, 5.0));

    // Deleted clips take their notes with them.
    {
        SongEdit edit(p);
        cutClips(p, {t.clips[0].id});
        CHECK(edit.commit(undo, "Delete"));
    }
    render(p, t);
    CHECK(t.clips.size() == 1u && near(t.clips[0].start_sec, 4.0) && t.midi.notes.size() == 2u);
    CHECK(undo.undo());
    render(p, t);
    CHECK(t.clips.size() == 2u && t.midi.notes.size() == 4u);

    // Nothing changed, nothing to undo.
    SongEdit nothing(p);
    selectClips(p, {});
    CHECK(!nothing.commit(undo, "Nothing"));

    // To another track of the same kind.
    p.tracks.push_back(midiTrack(p, {}));
    Track& from = p.tracks[0];
    selectClips(p, {from.clips[1].id});
    CHECK(!canPlace(p, copyClips(p, selectedClips(p)), 2) && canPlace(p, copyClips(p, selectedClips(p)), 1));
    CHECK(move(0.0, 1));
    CHECK(from.midi.notes.size() == 2u && p.tracks[1].midi.notes.size() == 2u && p.tracks[1].clips.size() == 1u);
    return 0;
}

int newNotesAreHeard() {
    Project p;
    UndoStack undo;
    p.tracks.push_back(midiTrack(p, {4.0}));
    Track& t = p.tracks[0];
    render(p, t);
    t.clips[0].start_sec = t.clips[0].source_offset_sec = 4.0;      // trimmed to its note
    t.clips[0].duration_sec = 0.5;
    const auto clips = t.clips;
    const auto add = [&](double at) {
        auto after = t.midi;
        MidiNoteData n;
        n.id = p.allocateId();
        n.start_sec = at;
        after.notes.push_back(n);
        undo.pushAndExecute(std::make_unique<ModifyMidiTrackCommand>(p, t.id, t.midi, after));
        render(p, t);
    };
    add(6.0);
    CHECK(t.clips.size() == 1u && near(t.clips[0].start_sec, 4.0) && near(t.clips[0].duration_sec, 3.0));
    add(1.0);
    CHECK(t.clips.size() == 1u && near(t.clips[0].start_sec, 0.75) && near(t.clips[0].start_sec + t.clips[0].duration_sec, 7.0));
    CHECK(undo.undo() && undo.undo());
    CHECK(near(t.clips[0].start_sec, clips[0].start_sec) && near(t.clips[0].duration_sec, clips[0].duration_sec));
    return 0;
}

int tempoKeepsTheBeat() {
    Project p;
    UndoStack undo;
    p.tracks.push_back(midiTrack(p, {1.0, 3.0}));
    render(p, p.tracks[0]);
    p.tracks.push_back(p.makeTrack(TrackType::Audio, "Recording"));
    Clip c;
    c.id = p.allocateId();
    c.start_sec = 2.0;
    c.duration_sec = 3.0;
    p.tracks[1].clips.push_back(c);
    p.tracks.push_back(p.makeTrack(TrackType::VocalSynth, "Voice"));
    VocalNoteData v;
    v.start_sec = 2.0;
    v.pitch_bend = {{0.0, 0.0}, {0.5, 1.0}};
    p.tracks[2].vocal.notes.push_back(v);
    p.tracks[2].vocal.expr_lanes[0] = {{2.0, 1.0}};
    SongEdit edit(p);
    setTempo(p, 60.0);
    CHECK(edit.commit(undo, "Tempo"));
    CHECK(near(p.tracks[0].midi.notes[1].start_sec, 6.0) && near(p.tracks[0].midi.notes[1].duration_sec, 1.0));
    CHECK(near(p.tracks[1].clips[0].start_sec, 4.0) && near(p.tracks[1].clips[0].duration_sec, 3.0));
    CHECK(near(p.tracks[2].vocal.notes[0].start_sec, 4.0) && near(p.tracks[2].vocal.notes[0].pitch_bend[1].first, 1.0));
    CHECK(near(p.tracks[2].vocal.expr_lanes[0][0].first, 4.0));
    CHECK(undo.undo());
    CHECK(near(p.bpm, 120.0) && near(p.tracks[0].midi.notes[1].start_sec, 3.0) && near(p.tracks[1].clips[0].start_sec, 2.0));
    CHECK(undo.redo() && near(p.bpm, 60.0));
    return 0;
}

int olderProjects() {
    // Until 1.4.1, a clip could be moved away from its notes, and a copied clip had none of its own.
    Project p;
    p.tracks.push_back(midiTrack(p, {1.0, 3.0}));
    Track& t = p.tracks[0];
    Clip a, b;
    a.start_sec = 2.0;
    a.duration_sec = 4.0;
    b.start_sec = 8.0;
    b.source_offset_sec = 2.0;
    b.duration_sec = 2.0;
    t.clips = {a, b};
    alignNotesWithClips(p, t);
    CHECK(t.midi.notes.size() == 3u);
    CHECK(near(t.midi.notes[0].start_sec, 3.0) && near(t.midi.notes[1].start_sec, 5.0) && near(t.midi.notes[2].start_sec, 9.0));

    // And what belongs to the whole project is saved.
    p.masl.node_graph_path = "/tmp/glow.msvsm";
    p.loop_start_sec = 2.0;
    p.loop_end_sec = 6.0;
    t.clips[0].source_offset_sec = 0.0;     // saved while the track is being rendered
    const auto path = (std::filesystem::temp_directory_path() / "melovio_arrange_test.mvp").string();
    std::string err;
    CHECK(saveProjectMvp(p, path, &err));
    Project q;
    CHECK(loadProjectMvp(q, path, 48000u, &err));
    std::filesystem::remove(path);
    CHECK(q.masl.node_graph_path == p.masl.node_graph_path && near(q.loop_start_sec, 2.0) && near(q.loop_end_sec, 6.0));
    CHECK(q.tracks[0].midi.notes.size() == 3u && near(q.tracks[0].midi.notes[0].start_sec, 3.0) && near(q.tracks[0].clips[0].source_offset_sec, 2.0));
    return 0;
}

/// Words go onto the notes that are there, and get notes of their own when there are none left.
int wordsBecomeNotes() {
    Project p;                                   // 4/4
    p.bpm = 120.0;
    std::vector<VocalNoteData> notes;
    putLyrics(p, notes, {{"la"}}, 0u, false);
    CHECK(notes.empty());

    putLyrics(p, notes, {{"hel", "lo", "world"}, {"good", "night"}}, 0u, true);
    CHECK(notes.size() == 5u);
    CHECK(near(notes[0].start_sec, 0.0) && near(notes[1].start_sec, 0.5) && near(notes[2].start_sec, 1.0));
    CHECK(near(notes[3].start_sec, 2.0) && near(notes[4].start_sec, 2.5));      // a line begins at a bar
    CHECK(notes[0].midi_note == 69 && notes[3].lyric == "good" && notes[0].id != notes[1].id);

    std::swap(notes[0], notes[4]);               // the order of time counts, not the one in the list
    notes[4].midi_note = 60;
    putLyrics(p, notes, {{"a", "b"}}, 3u, true);
    CHECK(notes.size() == 5u && notes[0].lyric == "hel" && notes[3].lyric == "a" && notes[4].lyric == "b");
    putLyrics(p, notes, {{"c", "d"}}, 4u, false);
    CHECK(notes.size() == 5u && notes[4].lyric == "c");
    putLyrics(p, notes, {{"e", "f"}}, 4u, true);
    CHECK(notes.size() == 6u && notes[5].lyric == "f" && notes[5].start_sec >= notes[4].start_sec + notes[4].duration_sec);
    return 0;
}

} // namespace

int main() {
    RUN(clipsCarryNotes);
    RUN(newNotesAreHeard);
    RUN(tempoKeepsTheBeat);
    RUN(olderProjects);
    RUN(wordsBecomeNotes);
    std::puts("arrange_test passed");
    return 0;
}

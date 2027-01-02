#include "SongEdit.hpp"

#include <algorithm>
#include <cmath>

namespace melovio::state {
namespace {

constexpr double kEps = 1e-4;

using Curve = std::vector<std::pair<double, double>>;

bool inside(double sec, double from, double to) { return sec >= from - kEps && sec < to - kEps; }
double endOf(const Clip& c) { return c.start_sec + c.duration_sec; }

TrackContent contentOf(const Track& t) {
    return {t.id, t.clips, t.midi.notes, t.vocal.notes, t.vocal.phrase_pitch_curve, t.vocal.expr_lanes};
}

SongContent contentOf(const Project& p) {
    SongContent s{p.bpm, p.time_sig_num, p.time_sig_den, p.loop_start_sec, p.loop_end_sec, {}};
    for (const auto& t : p.tracks) s.tracks.push_back(contentOf(t));
    return s;
}

bool sameNotes(const TrackContent& a, const TrackContent& b) {
    return a.midi == b.midi && a.vocal == b.vocal && a.pitch == b.pitch && a.lanes == b.lanes;
}

bool sameClips(std::vector<Clip> a, std::vector<Clip> b) {
    for (auto* v : {&a, &b}) for (auto& c : *v) c.selected = false;
    return a == b;
}

void apply(Project& p, const SongContent& s) {
    p.bpm = s.bpm;
    p.time_sig_num = s.time_sig_num;
    p.time_sig_den = s.time_sig_den;
    p.loop_start_sec = s.loop_start_sec;
    p.loop_end_sec = s.loop_end_sec;
    for (const auto& c : s.tracks) {
        Track* t = p.findTrack(c.track_id);
        if (!t) continue;
        const bool notes = !sameNotes(contentOf(*t), c);
        const bool midi = t->type == TrackType::Midi;
        auto& version = midi ? t->midi.content_version : t->vocal.content_version;
        const auto rendered = midi ? t->midi.rendered_version : t->vocal.rendered_version;
        t->clips = c.clips;
        if (playsNotes(*t))
            for (auto& clip : t->clips) {
                clip.asset_id = midi ? t->midi.rendered_asset_id : t->vocal.rendered_asset_id;
                if (!notes && version == rendered) clip.source_offset_sec = clip.start_sec;
            }
        if (!notes) continue;
        t->midi.notes = c.midi;
        t->vocal.notes = c.vocal;
        t->vocal.phrase_pitch_curve = c.pitch;
        t->vocal.expr_lanes = c.lanes;
        ++version;
    }
    p.selected_clip_id = 0u;
    for (const auto& t : p.tracks) for (const auto& c : t.clips) if (c.selected) p.selected_clip_id = c.id;
    p.markDirty();
}

class SongEditCommand final : public ICommand {
public:
    SongEditCommand(Project& p, SongContent before, SongContent after, std::string label)
        : project_(p), before_(std::move(before)), after_(std::move(after)), label_(std::move(label)) {}
    bool execute() override { apply(project_, after_); return true; }
    void undo() override { apply(project_, before_); }
    std::string label() const override { return label_; }

private:
    Project& project_;
    SongContent before_, after_;
    std::string label_;
};

/// Takes the elements of `from` whose time lies in the window.
template <typename T, typename Time>
std::vector<T> pick(std::vector<T>& from, double a, double b, bool remove, Time time) {
    std::vector<T> out;
    for (const auto& x : from) if (inside(time(x), a, b)) out.push_back(x);
    if (remove) std::erase_if(from, [&](const T& x) { return inside(time(x), a, b); });
    return out;
}

const auto noteStart = [](const auto& n) { return n.start_sec; };
const auto pointTime = [](const std::pair<double, double>& p) { return p.first; };

/// What the window [a, b) of a track holds, without its clip.
TrackContent pickNotes(Track& t, double a, double b, bool remove) {
    TrackContent c;
    c.track_id = t.id;
    c.midi = pick(t.midi.notes, a, b, remove, noteStart);
    c.vocal = pick(t.vocal.notes, a, b, remove, noteStart);
    c.pitch = pick(t.vocal.phrase_pitch_curve, a, b, remove, pointTime);
    for (std::size_t i = 0u; i < c.lanes.size(); ++i) c.lanes[i] = pick(t.vocal.expr_lanes[i], a, b, remove, pointTime);
    return c;
}

void addNotes(Project& p, Track& t, const TrackContent& c, double shift, bool new_ids) {
    const auto notes = [&](auto& to, const auto& from) {
        for (auto n : from) {
            n.start_sec = std::max(0.0, n.start_sec + shift);
            if (new_ids) n.id = p.allocateId();
            to.push_back(std::move(n));
        }
        std::stable_sort(to.begin(), to.end(), [](const auto& a, const auto& b) { return a.start_sec < b.start_sec; });
    };
    const auto points = [&](Curve& to, const Curve& from) {
        for (const auto& [sec, v] : from) if (sec + shift >= 0.0) to.emplace_back(sec + shift, v);
        std::stable_sort(to.begin(), to.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    };
    notes(t.midi.notes, c.midi);
    notes(t.vocal.notes, c.vocal);
    points(t.vocal.phrase_pitch_curve, c.pitch);
    for (std::size_t i = 0u; i < c.lanes.size(); ++i) points(t.vocal.expr_lanes[i], c.lanes[i]);
}

void touchNotes(Track& t) { ++(t.type == TrackType::Midi ? t.midi.content_version : t.vocal.content_version); }

double secondsPerBar(const Project& p) {
    return 60.0 / std::clamp(p.bpm, 20.0, 999.0) * 4.0 / std::max(1, p.time_sig_den) * std::max(1, p.time_sig_num);
}

bool has(const std::vector<std::uint64_t>& ids, std::uint64_t id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); }

ClipCargo takeClips(Project& p, const std::vector<std::uint64_t>& ids, bool remove) {
    ClipCargo cargo;
    for (std::size_t lane = 0u; lane < p.tracks.size(); ++lane) {
        Track& t = p.tracks[lane];
        const auto clips = t.clips;
        bool any = false;
        for (const auto& c : clips) {
            if (!has(ids, c.id)) continue;
            any = true;
            ClipCargo::Piece piece{t.id, t.type, lane, nullptr, {}};
            if (playsNotes(t)) piece.content = pickNotes(t, c.start_sec, endOf(c), remove);
            else piece.audio = p.findAsset(c.asset_id);
            piece.content.clips = {c};
            cargo.start_sec = cargo.empty() ? c.start_sec : std::min(cargo.start_sec, c.start_sec);
            cargo.pieces.push_back(std::move(piece));
        }
        if (!any || !remove) continue;
        std::erase_if(t.clips, [&](const Clip& c) { return has(ids, c.id); });
        if (!playsNotes(t)) continue;
        if (t.clips.empty()) {      // notes that no clip showed would come back as a new clip
            t.midi.notes.clear();
            t.vocal.notes.clear();
        }
        touchNotes(t);
    }
    return cargo;
}

} // namespace

SongEdit::SongEdit(Project& project) : project_(project), before_(contentOf(project)) {}

void SongEdit::revert() { apply(project_, before_); }

bool SongEdit::commit(UndoStack& undo, std::string label) {
    SongContent after = contentOf(project_);
    bool changed = before_.bpm != after.bpm || before_.time_sig_num != after.time_sig_num || before_.time_sig_den != after.time_sig_den ||
                   before_.loop_start_sec != after.loop_start_sec || before_.loop_end_sec != after.loop_end_sec;
    SongContent before = before_;
    // Only the tracks that changed are kept.
    for (std::size_t i = before.tracks.size(); i-- > 0u;) {
        const auto it = std::find_if(after.tracks.begin(), after.tracks.end(), [&](const auto& t) { return t.track_id == before.tracks[i].track_id; });
        if (it != after.tracks.end() && !(sameNotes(*it, before.tracks[i]) && sameClips(it->clips, before.tracks[i].clips))) { changed = true; continue; }
        if (it != after.tracks.end()) after.tracks.erase(it);
        before.tracks.erase(before.tracks.begin() + static_cast<std::ptrdiff_t>(i));
    }
    return changed && undo.pushAndExecute(std::make_unique<SongEditCommand>(project_, std::move(before), std::move(after), std::move(label)));
}

std::vector<std::uint64_t> selectedClips(const Project& p) {
    std::vector<std::uint64_t> ids;
    for (const auto& t : p.tracks) for (const auto& c : t.clips) if (c.selected || c.id == p.selected_clip_id) ids.push_back(c.id);
    return ids;
}

void selectClips(Project& p, const std::vector<std::uint64_t>& ids) {
    p.selected_clip_id = 0u;
    for (auto& t : p.tracks)
        for (auto& c : t.clips) {
            c.selected = has(ids, c.id);
            if (c.selected && p.selected_clip_id == 0u) { p.selected_clip_id = c.id; p.selected_track_id = t.id; }
        }
}

ClipCargo copyClips(const Project& p, const std::vector<std::uint64_t>& ids) {
    return takeClips(const_cast<Project&>(p), ids, false);      // changes nothing when it doesn't remove
}

ClipCargo cutClips(Project& p, const std::vector<std::uint64_t>& ids) {
    auto cargo = takeClips(p, ids, true);
    if (has(ids, p.selected_clip_id)) p.selected_clip_id = 0u;
    p.markDirty();
    return cargo;
}

double earliestShift(const ClipCargo& cargo) {
    double room = 1e9;
    for (const auto& piece : cargo.pieces) {
        const auto& c = piece.content;
        double first = 1e9;
        for (const auto& n : c.midi) first = std::min(first, n.start_sec);
        for (const auto& n : c.vocal) first = std::min(first, n.start_sec);
        room = std::min(room, first < 1e9 ? first : c.clips.front().start_sec);
    }
    return cargo.empty() ? 0.0 : -room;
}

bool canPlace(const Project& p, const ClipCargo& cargo, int lanes) {
    for (const auto& piece : cargo.pieces) {
        const auto to = static_cast<std::ptrdiff_t>(piece.lane) + lanes;
        if (to < 0 || to >= static_cast<std::ptrdiff_t>(p.tracks.size()) || p.tracks[static_cast<std::size_t>(to)].type != piece.type) return false;
    }
    return true;
}

std::vector<std::uint64_t> placeClips(Project& p, const ClipCargo& cargo, double shift, int lanes, bool as_copy) {
    std::vector<std::uint64_t> ids;
    for (const auto& piece : cargo.pieces) {
        Track* t = nullptr;
        if (const auto to = static_cast<std::ptrdiff_t>(piece.lane) + lanes; lanes != 0 && to >= 0 && to < static_cast<std::ptrdiff_t>(p.tracks.size()))
            t = &p.tracks[static_cast<std::size_t>(to)];
        else t = p.findTrack(piece.track_id);
        if (!t || t->type != piece.type) t = p.findTrack(p.selected_track_id);      // from another project, or its track is gone
        for (auto& other : p.tracks) if (!t || t->type != piece.type) t = &other;
        if (!t || t->type != piece.type) continue;

        Clip c = piece.content.clips.front();
        const bool stays = !as_copy && t->id == piece.track_id;
        if (as_copy) c.id = p.allocateId();
        c.start_sec += shift;
        if (c.start_sec < 0.0) {
            c.source_offset_sec -= c.start_sec;
            c.duration_sec = std::max(0.01, c.duration_sec + c.start_sec);
            c.start_sec = 0.0;
        }
        if (playsNotes(*t)) {
            addNotes(p, *t, piece.content, shift, as_copy);
            touchNotes(*t);
            if (!stays) c.asset_id = 0u;        // silent until the track is rendered
        } else if (piece.audio && p.findAsset(c.asset_id) != piece.audio) {
            auto copy = std::make_shared<AudioAsset>(*piece.audio);
            copy->id = 0u;
            p.registerAsset(copy);
            c.asset_id = copy->id;
        }
        ids.push_back(c.id);
        t->clips.push_back(std::move(c));
        if (playsNotes(*t)) tidyNoteClips(*t);
    }
    selectClips(p, ids);
    p.markDirty();
    return ids;
}

double repeatDistance(const Project& p, const ClipCargo& cargo) {
    double end = 0.0;
    bool notes = false;
    for (const auto& piece : cargo.pieces) {
        const auto& c = piece.content;
        double last = -1.0;
        for (const auto& n : c.midi) last = std::max(last, n.start_sec + n.duration_sec);
        for (const auto& n : c.vocal) last = std::max(last, n.start_sec + n.duration_sec);
        notes = notes || last >= 0.0;
        end = std::max(end, last >= 0.0 ? last : endOf(c.clips.front()));
    }
    const double length = end - cargo.start_sec;
    if (!notes) return length;
    const double bar = secondsPerBar(p);
    return std::max(1.0, std::ceil(length / bar - 1e-3)) * bar;
}

std::vector<std::uint64_t> splitClips(Project& p, const std::vector<std::uint64_t>& ids, double sec) {
    std::vector<std::uint64_t> right_ids;
    for (auto& t : p.tracks) {
        for (std::size_t i = 0u, n = t.clips.size(); i < n; ++i) {
            Clip& c = t.clips[i];
            if (!has(ids, c.id) || sec <= c.start_sec + 0.01 || sec >= endOf(c) - 0.01) continue;
            const double left = sec - c.start_sec;
            Clip right = c;
            right.id = p.allocateId();
            right.start_sec = sec;
            right.duration_sec = c.duration_sec - left;
            right.source_offset_sec += left;
            right.fade_in_sec = 0.0;
            right.fade_out_sec = std::min(c.fade_out_sec, right.duration_sec * 0.5);
            c.duration_sec = left;
            c.fade_in_sec = std::min(c.fade_in_sec, left * 0.5);
            c.fade_out_sec = 0.0;
            right_ids.push_back(right.id);
            t.clips.push_back(std::move(right));
        }
    }
    if (!right_ids.empty()) { selectClips(p, right_ids); p.markDirty(); }
    return right_ids;
}

void tidyNoteClips(Track& t) {
    auto& clips = t.clips;
    std::stable_sort(clips.begin(), clips.end(), [](const Clip& a, const Clip& b) { return a.start_sec < b.start_sec; });
    for (std::size_t i = 1u; i < clips.size();) {
        Clip& a = clips[i - 1u];
        Clip& b = clips[i];
        const double end = endOf(a);
        if (end <= b.start_sec + kEps) { ++i; continue; }
        b.duration_sec = std::max(endOf(b), end) - b.start_sec;
        a.duration_sec = b.start_sec - a.start_sec;
        if (a.duration_sec < 0.01) { b.selected = b.selected || a.selected; clips.erase(clips.begin() + static_cast<std::ptrdiff_t>(i) - 1); }
        else ++i;
    }
    for (auto& c : clips) {
        c.fade_in_sec = std::min(c.fade_in_sec, c.duration_sec);
        c.fade_out_sec = std::min(c.fade_out_sec, c.duration_sec - c.fade_in_sec);
    }
}

void fitClipsToAudio(Project& p, Track& t, const AudioAsset& audio) {
    const double length = audio.durationSeconds();
    if (t.clips.empty()) {
        Clip c;
        c.id = p.allocateId();
        c.duration_sec = length;
        t.clips.push_back(std::move(c));
    }
    double last_note = 0.0;
    for (const auto& n : t.midi.notes) last_note = std::max(last_note, n.start_sec + n.duration_sec);
    for (const auto& n : t.vocal.notes) last_note = std::max(last_note, n.start_sec + n.duration_sec);
    for (auto& c : t.clips) {
        c.asset_id = audio.id;
        if (c.name.empty() || t.clips.size() == 1u) c.name = audio.display_name;
        c.source_offset_sec = c.start_sec;
    }
    tidyNoteClips(t);
    // The last clip also holds what rings on after the notes.
    Clip& last = t.clips.back();
    if (endOf(last) >= last_note - 1e-3 || endOf(last) > length) last.duration_sec = std::max(0.01, length - last.start_sec);
}

void alignNotesWithClips(Project& p, Track& t) {
    const auto astray = [](const Clip& c) { return std::fabs(c.start_sec - c.source_offset_sec) > 1e-6; };
    if (!playsNotes(t) || std::none_of(t.clips.begin(), t.clips.end(), astray)) return;
    const auto clips = t.clips;
    std::vector<TrackContent> heard;
    for (const auto& c : clips) heard.push_back(pickNotes(t, c.source_offset_sec, c.source_offset_sec + c.duration_sec, false));
    for (const auto& c : clips) {
        (void)pickNotes(t, c.source_offset_sec, c.source_offset_sec + c.duration_sec, true);
        (void)pickNotes(t, c.start_sec, endOf(c), true);        // no clip played these, and now one would
    }
    for (std::size_t i = 0u; i < clips.size(); ++i) addNotes(p, t, heard[i], clips[i].start_sec - clips[i].source_offset_sec, true);
    for (auto& c : t.clips) c.source_offset_sec = c.start_sec;
    tidyNoteClips(t);
}

void setTempo(Project& p, double bpm) {
    bpm = std::clamp(bpm, 20.0, 360.0);
    const double f = p.bpm / bpm;
    if (f == 1.0) return;
    const auto points = [f](Curve& c) { for (auto& x : c) x.first *= f; };
    for (auto& t : p.tracks) {
        for (auto& c : t.clips) {
            c.start_sec *= f;
            if (!playsNotes(t)) continue;
            c.source_offset_sec *= f;
            c.duration_sec *= f;
            c.fade_in_sec *= f;
            c.fade_out_sec *= f;
        }
        if (!playsNotes(t)) continue;
        for (auto& n : t.midi.notes) {
            n.start_sec *= f;
            n.duration_sec *= f;
            points(n.bend_curve);
            points(n.level_curve);
        }
        for (auto& n : t.vocal.notes) {
            n.start_sec *= f;
            n.duration_sec *= f;
            points(n.pitch_bend);
        }
        points(t.vocal.phrase_pitch_curve);
        for (auto& lane : t.vocal.expr_lanes) points(lane);
        touchNotes(t);
    }
    p.loop_start_sec *= f;
    p.loop_end_sec *= f;
    p.bpm = bpm;
    p.markDirty();
}

void putLyrics(Project& project, std::vector<VocalNoteData>& notes, const std::vector<SungLine>& lines, std::size_t first, bool add) {
    std::stable_sort(notes.begin(), notes.end(), [](const auto& a, const auto& b) { return a.start_sec < b.start_sec; });
    const double beat = 60.0 / std::max(1.0, project.bpm) * 4.0 / std::max(1, project.time_sig_den), bar = beat * std::max(1, project.time_sig_num);
    const auto upTo = [](double sec, double step) { return std::ceil(sec / step - 1e-6) * step; };
    double at = 0.0;
    for (const auto& n : notes) at = std::max(at, n.start_sec + n.duration_sec);
    at = upTo(at, beat);
    const int pitch = notes.empty() ? 69 : notes.back().midi_note;
    std::size_t next = std::min(first, notes.size());
    const std::size_t had = notes.size();
    for (const auto& line : lines) {
        for (std::size_t w = 0u; w < line.size(); ++w) {
            if (next < had) { notes[next++].lyric = line[w]; continue; }
            if (!add) return;
            if (w == 0u) at = upTo(at, bar);
            VocalNoteData n;
            n.id = project.allocateId();
            n.start_sec = at;
            n.duration_sec = beat;
            n.midi_note = pitch;
            n.lyric = line[w];
            notes.push_back(std::move(n));
            at += beat;
        }
        if (next >= had) at += beat * 0.5;       // a breath
    }
}

} // namespace melovio::state

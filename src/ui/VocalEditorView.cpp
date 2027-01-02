#include "VocalEditorView.hpp"
#include "../app/Skin.hpp"
#include "VoicebankEulaModal.hpp"
#include "Widgets.hpp"

#include "../engine/LyricTokenizer.hpp"
#include "../state/ProjectCommands.hpp"
#include "../state/SongEdit.hpp"
#include "../voice/VoicebankTools.hpp"
#include <wauvio/vocal/v2.hpp>
#include <wauvio/vocal/v3.hpp>

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <sstream>

namespace melovio::ui {

namespace {
/// In the order of kExprLaneNames.
constexpr std::array<const char*, melovio::state::VocalTrackData::kNumExprChannels> kExprLabels = {
    "Volume", "Brightness", "Breath", "Tension", "Formants", "Mouth open", "Growl", "Tremor", "Vocal fry", "Air",
    "Register", "Automatic register", "Natural", "Vibrato depth", "Vibrato speed"};
constexpr const char* kOrnamentNames[9] = {
    "None", "fall", "doit", "shakuri", "scoop_in", "kobushi", "turn", "trill", "mordent"
};
constexpr const char* kVocalFxNames[5] = {"none", "natural", "pop", "intimate", "hall"};
constexpr const char* kSpeechKinds[5] = {"statement", "question", "flat", "trail", "emphatic"};
using Hand = NoteHand<melovio::state::VocalNoteData>;
constexpr double kMinZoom = 8.0, kMaxZoom = 1600.0;      // pixels per second
constexpr int kLowest = 36, kHighest = 96;               // what Yune can sing
constexpr const char* kGenNames[4] = {
    "Yune V1",
    "Yune V2",
    "Yune V3 (3.11, newest)",
    "Yune V4 (no longer updated)"
};
constexpr const char* kV4Voices[6] = {
    "yune", "akari", "itsuki", "koharu", "mio", "reiha"
};

bool isBlackKey(int midi) noexcept {
    const int n = midi % 12;
    return n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
}

std::string midiName(int midi) {
    static constexpr const char* kNotes[12] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };
    const int oct = (midi / 12) - 1;
    return std::string(kNotes[midi % 12]) + std::to_string(oct);
}

/// Strips optional LRC timestamps like [01:23.45] from loaded lyric files.
std::string stripLrcTimestamps(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    std::size_t i = 0u;
    while (i < raw.size()) {
        if (raw[i] == '[') {
            const std::size_t close = raw.find(']', i);
            if (close != std::string::npos && close - i <= 16u) {
                i = close + 1u;
                continue;
            }
        }
        out.push_back(raw[i++]);
    }
    return out;
}
} // namespace

VocalEditorView::VocalEditorView(melovio::app::Studio& studio, melovio::engine::VocalRenderWorker& vocal_worker)
    : studio_(studio)
    , project_(studio.project)
    , undo_stack_(studio.undo)
    , engine_(studio.engine)
    , vocal_worker_(vocal_worker) {}

melovio::state::Track* VocalEditorView::resolveActiveVocalTrack() {
    // The track that is chosen elsewhere is the one that is shown here.
    if (const auto id = project_.selected_track_id; id != seen_selected_) {
        seen_selected_ = id;
        if (const auto* t = project_.findTrack(id); t && t->type == melovio::state::TrackType::VocalSynth && id != active_track_id_) setActiveTrack(id);
    }
    if (auto* t = project_.findTrack(active_track_id_)) {
        if (t->type == melovio::state::TrackType::VocalSynth) return t;
    }
    if (auto* t = project_.findTrack(project_.selected_track_id)) {
        if (t->type == melovio::state::TrackType::VocalSynth) {
            setActiveTrack(t->id);
            return t;
        }
    }
    for (auto& t : project_.tracks) {
        if (t.type == melovio::state::TrackType::VocalSynth) {
            setActiveTrack(t.id);
            return &t;
        }
    }
    return nullptr;
}

void VocalEditorView::notesChanged(melovio::state::Track& t, std::vector<melovio::state::VocalNoteData> before, const char* what) {
    auto was = t.vocal;
    was.notes = std::move(before);
    undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(project_, t.id, std::move(was), t.vocal, what));
}

void VocalEditorView::act(Act a) {
    auto* t = resolveActiveVocalTrack();
    if (!t) return;
    auto before = t->vocal.notes;
    const char* what = hand_.act(a, t->vocal.notes, project_, Grid(project_.bpm, project_.time_sig_num, project_.time_sig_den, snap_), studio_.playheadSec(), kLowest, kHighest);
    if (!what) return;
    notesChanged(*t, std::move(before), what);
    if (a >= Act::Up && a <= Act::OctaveDown)
        for (const auto& n : t->vocal.notes) if (n.id == hand_.main()) hear(*t, n);
}

void VocalEditorView::hear(const melovio::state::Track& t, melovio::state::VocalNoteData n) {
    n.start_sec = 0.0;
    n.duration_sec = std::clamp(n.duration_sec, 0.2, 0.6);
    auto vocal = t.vocal;
    vocal.notes = {std::move(n)};
    vocal.phrase_pitch_curve.clear();
    for (auto& lane : vocal.expr_lanes) lane.clear();
    vocal.retune.enabled = false;
    studio_.hear([vocal = std::move(vocal), bpm = project_.bpm, sr = static_cast<std::uint32_t>(std::max(8000, studio_.sampleRate()))] {
        return melovio::engine::VocalRenderWorker::renderTrackSync(0u, vocal, bpm, sr).asset;
    });
}

void VocalEditorView::assignExternalVoicebank(const std::string& path) {
    auto* tr = resolveActiveVocalTrack();
    if (!tr) return;
    auto before = tr->vocal;
    auto after = tr->vocal;
    after.external_voicebank_path = path;
    if (melovio::format::isWvbPath(path)) {
        after.vocal_generation = 4;
    } else if (after.vocal_generation < 2) {
        after.vocal_generation = 3;
    }
    undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(
        project_, tr->id, std::move(before), std::move(after), "Load Voicebank"));
}

void VocalEditorView::loadLyricsFromFile(const std::string& path) {
    std::ifstream ifs(path);
    if (!ifs) return;
    std::ostringstream oss;
    oss << ifs.rdbuf();
    const std::string cleaned = stripLrcTimestamps(oss.str());
    std::strncpy(bulk_lyrics_buf_, cleaned.c_str(), sizeof(bulk_lyrics_buf_) - 1u);
    bulk_lyrics_buf_[sizeof(bulk_lyrics_buf_) - 1u] = '\0';
    bulk_lyric_source_label_ = std::filesystem::path(path).filename().string();
    open_bulk_lyric_modal_ = true;
}

VocalEditorActions VocalEditorView::render(bool settings) {
    VocalEditorActions actions{};
    auto* tr = resolveActiveVocalTrack();

    if (!tr) {
        if (ImGui::Begin("Lyrics & Melody###Vocal Synth Editor (Yune)")) {
            ImGui::TextDisabled("No Vocal Synth track in project.");
            if (ImGui::Button("+ Create Vocal Synth Track")) {
                auto cmd = std::make_unique<melovio::state::AddTrackCommand>(
                    project_, melovio::state::TrackType::VocalSynth, "Vocal 1");
                active_track_id_ = cmd->createdTrackId();
                undo_stack_.pushAndExecute(std::move(cmd));
            }
        }
        ImGui::End();
        return actions;
    }

    renderPianoRollPanel(*tr, actions);
    if (settings) {
        renderExpressionLanesPanel(*tr);
        renderInspectorPanel(*tr, actions);
    }
    return actions;
}

void VocalEditorView::renderBulkLyricModal(melovio::state::Track& track,
                                           VocalEditorActions& actions) {
    if (open_bulk_lyric_modal_) {
        ImGui::OpenPopup("Lyrics");
        open_bulk_lyric_modal_ = false;
    }

    const float em = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(em * 36.0f, 0.0f), ImGuiCond_Always);
    bool open = true;
    if (!ImGui::BeginPopupModal("Lyrics", &open, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings)) return;

    ImGui::TextDisabled("Write or paste the words. A new line makes a short rest.");
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    // ImGui takes back what was typed when Escape is pressed; here it only closes the window.
    const bool escape = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    const std::string typed = escape ? bulk_lyrics_buf_ : "";
    ImGui::InputTextMultiline("##BulkLyricsEdit", bulk_lyrics_buf_, sizeof(bulk_lyrics_buf_), ImVec2(-1.0f, em * 11.0f));
    if (escape) std::snprintf(bulk_lyrics_buf_, sizeof(bulk_lyrics_buf_), "%s", typed.c_str());

    if (ImGui::Button("Open a text file...")) actions.request_import_lyrics_file = true;
    hint("A .txt or .lrc file");
    if (!bulk_lyric_source_label_.empty()) {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", bulk_lyric_source_label_.c_str());
    }

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("One note for each");
    ImGui::SameLine();
    ImGui::RadioButton("syllable (さ・く・ら, sa ku ra)", &bulk_split_mode_, 0);
    ImGui::SameLine();
    ImGui::RadioButton("word", &bulk_split_mode_, 1);

    // ---- The words, line by line ----
    const auto mode = bulk_split_mode_ == 0 ? melovio::engine::LyricSplitMode::KanaMora : melovio::engine::LyricSplitMode::Words;
    std::vector<melovio::state::SungLine> lines;
    std::size_t count = 0u;
    std::string preview;
    std::istringstream in(bulk_lyrics_buf_);
    for (std::string line; std::getline(in, line);) {
        auto words = melovio::engine::tokenizeLyrics(line, mode);
        if (words.empty()) continue;
        for (const auto& w : words) if (count++ < 24u) preview += (preview.empty() ? "" : " \xC2\xB7 ") + w;
        lines.push_back(std::move(words));
    }

    std::vector<std::size_t> order(track.vocal.notes.size());
    std::iota(order.begin(), order.end(), 0u);
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return track.vocal.notes[a].start_sec < track.vocal.notes[b].start_sec; });
    std::size_t first = 0u;
    if (hand_.count() != 0u) {
        ImGui::Checkbox("Begin at the chosen note", &bulk_from_selected_);
        for (std::size_t k = 0u; bulk_from_selected_ && k < order.size(); ++k) if (track.vocal.notes[order[k]].id == hand_.main()) { first = k; break; }
    }
    const std::size_t room = order.size() - first;
    const std::size_t left = count > room ? count - room : 0u;
    if (left > 0u && room > 0u) ImGui::Checkbox("Add notes for the words that have none", &bulk_add_notes_);
    const bool add = left > 0u && (bulk_add_notes_ || room == 0u);

    ImGui::PushTextWrapPos(0.0f);
    if (count > 0u) {
        ImGui::TextDisabled("%s%s", preview.c_str(), count > 24u ? " ..." : "");
        const std::string n = std::to_string(count) + (mode == melovio::engine::LyricSplitMode::Words ? (count == 1u ? " word" : " words") : (count == 1u ? " syllable" : " syllables"));
        if (left == 0u) ImGui::TextColored(kGood, "%s for %zu notes%s", n.c_str(), room, room > count ? ". The notes behind them keep their words." : "");
        else if (add) ImGui::TextColored(kGood, "%s: %zu new notes, all on one pitch. Drag them up and down to make the melody.", n.c_str(), left);
        else ImGui::TextColored(kWarn, "%s, but only %zu notes. The last %zu are left out.", n.c_str(), room, left);
    }
    ImGui::PopTextWrapPos();
    ImGui::Spacing();

    ImGui::BeginDisabled(count == 0u);
    if (primaryButton("Sing these words")) {
        auto after = track.vocal;
        melovio::state::putLyrics(project_, after.notes, lines, first, add);
        undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(project_, track.id, track.vocal, std::move(after), "Write Lyrics"));
        lyric_edit_note_id_ = 0u;
        fit_ = fit_ || add;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || escape) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void VocalEditorView::renderPianoRollPanel(melovio::state::Track& track,
                                           VocalEditorActions& actions) {
    if (!ImGui::Begin("Lyrics & Melody###Vocal Synth Editor (Yune)")) {
        ImGui::End();
        return;
    }

    const auto& tel = engine_.telemetry();
    const std::uint32_t sr = std::max<std::uint32_t>(1u, tel.sample_rate.load(std::memory_order_relaxed));
    const double bpm = std::clamp(tel.bpm.load(std::memory_order_relaxed), 20.0, 999.0);
    const Grid grid(project_.bpm, project_.time_sig_num, project_.time_sig_den, snap_);
    const double beat_sec = grid.beat;
    const int sig_num = grid.beats;
    const double playhead_sec =
        static_cast<double>(tel.playhead_samples.load(std::memory_order_relaxed)) / static_cast<double>(sr);

    hand_.tidy(track.vocal.notes);

    // ---- Top Toolbar ----
    if (ImGui::BeginCombo("##VocalTrackSel", track.name.c_str(), ImGuiComboFlags_WidthFitPreview)) {
        for (const auto& t : project_.tracks) {
            if (t.type != melovio::state::TrackType::VocalSynth) continue;
            const bool sel = (t.id == track.id);
            if (ImGui::Selectable((t.name + "##" + std::to_string(t.id)).c_str(), sel)) project_.selected_track_id = t.id;   // two tracks can have the same name
        }
        ImGui::EndCombo();
    }

    ImGui::SameLine();
    if (ImGui::RadioButton("Notes", tool_ == Tool::SelectDraw)) tool_ = Tool::SelectDraw;
    ImGui::SameLine();
    if (ImGui::RadioButton("Pitch Pencil", tool_ == Tool::PitchPencil)) tool_ = Tool::PitchPencil;
    ImGui::SameLine();
    if (ImGui::RadioButton("Pitch Eraser", tool_ == Tool::PitchEraser)) tool_ = Tool::PitchEraser;

    ImGui::SameLine(0.0f, 10.0f);
    snapCombo(snap_);
    ImGui::SameLine();
    if (zoomButtons(pixels_per_sec_, scroll_sec_, std::max(100.0, static_cast<double>(ImGui::GetWindowWidth()) - 90.0), kMinZoom, kMaxZoom)) fit_ = true;
    flow("Hear notes    ");
    ImGui::Checkbox("Hear notes", &studio_.hear_notes);
    hint("Sings a note when you add it, click it or move it up or down");

    // Lyrics & MIDI Import Action Group
    flow("Lyrics...", 12.0f);
    ImGui::PushStyleColor(ImGuiCol_Button, skin4(0.46f, 0.22f, 0.40f, 1.0f));
    if (ImGui::Button("Lyrics...")) {
        open_bulk_lyric_modal_ = true;
    }
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Write or paste the words of the song. Words without a note get one.");

    flow("Import .mid...");
    if (ImGui::Button("Import .mid...")) {
        actions.request_import_vocal_midi = true;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Import a Standard MIDI File (.mid) melody directly into this Vocal Synth track");

    flow("From MIDI");
    if (ImGui::Button("From MIDI")) {
        ImGui::OpenPopup("##CopyFromMidiTrackPopup");
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Copy notes from an existing MIDI track in this project into Yune");
    if (ImGui::BeginPopup("##CopyFromMidiTrackPopup")) {
        bool any_midi = false;
        for (const auto& mt : project_.tracks) {
            if (mt.type != melovio::state::TrackType::Midi || mt.midi.notes.empty()) continue;
            any_midi = true;
            char mlabel[160];
            std::snprintf(mlabel, sizeof(mlabel), "%.100s (%zu notes)##%llu", mt.name.c_str(), mt.midi.notes.size(), static_cast<unsigned long long>(mt.id));
            if (ImGui::Selectable(mlabel)) {
                auto before = track.vocal;
                auto after = track.vocal;
                after.notes.clear();
                for (const auto& mn : mt.midi.notes) {
                    melovio::state::VocalNoteData vn;
                    vn.id = project_.allocateId();
                    vn.start_sec = mn.start_sec;
                    vn.duration_sec = std::max(0.03, mn.duration_sec);
                    vn.midi_note = std::clamp(mn.midi_note, 36, 96);
                    vn.velocity = std::clamp(mn.velocity, 0.2f, 1.0f);
                    vn.lyric = "ら";
                    after.notes.push_back(std::move(vn));
                }
                undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(
                    project_, track.id, std::move(before), std::move(after), "Copy MIDI Track to Vocal"));
            }
        }
        if (!any_midi) ImGui::TextDisabled("No MIDI tracks with notes in project.");
        ImGui::EndPopup();
    }

    flow("Demo");
    ImGui::BeginDisabled(!track.vocal.notes.empty());
    if (ImGui::Button("Demo")) {
        auto before = track.vocal;
        auto after = track.vocal;
        static constexpr const char* kLyrics[] = {"さ", "く", "ら", "さ", "く", "ら"};
        static constexpr int kPitches[] = {69, 69, 71, 69, 69, 71};
        double t = 0.0;
        for (int i = 0; i < 6; ++i) {
            melovio::state::VocalNoteData n;
            n.id = project_.allocateId();
            n.start_sec = t;
            n.duration_sec = (i == 2 || i == 5) ? beat_sec * 1.5 : beat_sec * 0.75;
            n.midi_note = kPitches[i];
            n.lyric = kLyrics[i];
            after.notes.push_back(std::move(n));
            t += (i == 2 || i == 5) ? beat_sec * 1.5 : beat_sec * 0.75;
        }
        undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(
            project_, track.id, std::move(before), std::move(after), "Add Vocal Demo Phrase"));
        fit_ = true;
    }
    ImGui::EndDisabled();
    hint("A short phrase to try things with, for a track that is still empty");

    flow("Sing again 1000 notes", 10.0f);
    const bool busy = vocal_worker_.isTrackRendering(track.id);
    if (busy) {
        ImGui::TextColored(skin4(0.95f, 0.76f, 0.28f, 1.0f), "Getting ready to sing...");
    } else {
        if (ImGui::Button("Sing again")) {
            vocal_worker_.requestTrackRender(track.id, track.vocal, bpm, sr);
        }
        hint("Makes the sound of the whole track again. After a change this happens by itself.");
        ImGui::SameLine();
        ImGui::TextColored(skin4(0.35f, 0.85f, 0.62f, 1.0f), track.vocal.notes.size() == 1u ? "%zu note" : "%zu notes", track.vocal.notes.size());
    }

    renderBulkLyricModal(track, actions);

    // ---- Selected Note Quick Editor Bar ----
    auto findSelNote = [&]() -> melovio::state::VocalNoteData* {
        for (auto& n : track.vocal.notes) {
            if (n.id == hand_.main()) return &n;
        }
        return nullptr;
    };
    if (auto* sel_note = findSelNote()) {
        const std::uint64_t sel_id = sel_note->id;
        if (lyric_edit_note_id_ != sel_id) {
            std::strncpy(lyric_buf_, sel_note->lyric.c_str(), sizeof(lyric_buf_) - 1u);
            lyric_buf_[sizeof(lyric_buf_) - 1u] = '\0';
            lyric_edit_note_id_ = sel_id;
        }
        ImGui::Separator();
        ImGui::SetNextItemWidth(130.0f);
        const bool enter_lyr = ImGui::InputText("Lyric", lyric_buf_, sizeof(lyric_buf_),
                                                ImGuiInputTextFlags_EnterReturnsTrue);
        const bool done_lyr = ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SameLine();
        const bool apply_lyr = ImGui::SmallButton("Set");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Accepts Romaji (sa, ku, ra, a), Hiragana/Katakana, Kanji, or <laugh>");
        if (enter_lyr || done_lyr || apply_lyr) {
            auto before = track.vocal;
            auto after = track.vocal;
            for (auto& n : after.notes) {
                if (n.id == sel_id) n.lyric = lyric_buf_;
            }
            undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(
                project_, track.id, std::move(before), std::move(after), "Edit Lyric"));
            sel_note = findSelNote();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Delete")) {
            act(Act::Delete);
            sel_note = nullptr;
        }

    }

    ImGui::Separator();

    // ---- Piano Roll Canvas ----
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("##VocalPianoRoll", avail, true,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 size(ImGui::GetContentRegionAvail().x, std::max(40.0f, ImGui::GetContentRegionAvail().y - kScrollBarH));
    constexpr float kKeyW = 58.0f;
    double song_end = 0.0;
    for (const auto& n : track.vocal.notes) song_end = std::max(song_end, n.start_sec + n.duration_sec);
    timeScrollBar("##scroll", pixels_per_sec_, scroll_sec_, song_end, origin.x + kKeyW, origin.x + size.x, origin.y + size.y);
    ImGui::InvisibleButton("##PRInteract", size,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                           ImGuiButtonFlags_MouseButtonMiddle);

    const bool hovered = ImGui::IsItemHovered();
    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 mouse = io.MousePos;
    constexpr float kRulerH = 26.0f;

    // Show all notes: the whole time, and their middle pitch in the middle.
    const int rows = std::max(1, static_cast<int>((size.y - kRulerH) / row_height_));
    // What shows everything still does when the window gets another size.
    const std::array<double, 3> view{pixels_per_sec_, scroll_sec_, static_cast<double>(top_midi_)};
    if (size.x != fitted_size_.x || size.y != fitted_size_.y) fit_ = fit_ || view == fitted_;
    if (fit_ && size.x > kKeyW) {
        fit_ = false;
        double end = 0.0;
        int lo = 127, hi = 0;
        for (const auto& n : track.vocal.notes) { end = std::max(end, n.start_sec + n.duration_sec); lo = std::min(lo, n.midi_note); hi = std::max(hi, n.midi_note); }
        if (hi >= lo) {
            showRange(pixels_per_sec_, scroll_sec_, static_cast<double>(size.x - kKeyW), 0.0, std::max(end, grid.beat * grid.beats * 2.0), kMinZoom, kMaxZoom);
            top_midi_ = std::clamp((lo + hi + rows) / 2, std::min(kHighest, kLowest + rows), kHighest);
        }
        fitted_ = {pixels_per_sec_, scroll_sec_, static_cast<double>(top_midi_)};
        fitted_size_ = size;
    }

    if (tel.is_playing.load(std::memory_order_relaxed) && project_.follow_playhead) {
        const double vis_dur = std::max(0.5, static_cast<double>(size.x - kKeyW) / pixels_per_sec_);
        if (playhead_sec > scroll_sec_ + vis_dur * 0.85 || playhead_sec < scroll_sec_) {
            scroll_sec_ = std::max(0.0, playhead_sec - vis_dur * 0.15);
        }
    }

    if (hovered && io.MouseWheel != 0.0f) {
        if (io.KeyCtrl) {
            const double f = (io.MouseWheel > 0.0f) ? 1.16 : (1.0 / 1.16);
            const double left = static_cast<double>(mouse.x - origin.x - kKeyW), at = scroll_sec_ + left / pixels_per_sec_;
            pixels_per_sec_ = std::clamp(pixels_per_sec_ * f, kMinZoom, kMaxZoom);
            scroll_sec_ = std::max(0.0, at - left / pixels_per_sec_);
        } else if (io.KeyShift) {
            scroll_sec_ = std::max(0.0, scroll_sec_ - static_cast<double>(io.MouseWheel * 50.0) / pixels_per_sec_);
        } else {
            const int step = (io.MouseWheel > 0.0f) ? 2 : -2;
            top_midi_ = std::clamp(top_midi_ + step, std::min(kHighest, kLowest + rows), kHighest);
        }
    }
    if (hovered && io.MouseWheelH != 0.0f) {
        scroll_sec_ = std::max(0.0, scroll_sec_ - static_cast<double>(io.MouseWheelH * 50.0) / pixels_per_sec_);
    }
    if (hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
        scroll_sec_ = std::max(0.0, scroll_sec_ - static_cast<double>(io.MouseDelta.x) / pixels_per_sec_);
    }

    bottom_midi_ = std::max(0, top_midi_ - rows - 1);

    auto secToX = [&](double s) -> float {
        return origin.x + kKeyW + static_cast<float>((s - scroll_sec_) * pixels_per_sec_);
    };
    auto xToSec = [&](float x) -> double {
        return std::max(0.0, scroll_sec_ + static_cast<double>(x - (origin.x + kKeyW)) / pixels_per_sec_);
    };
    auto midiToY = [&](double m) -> float {
        return origin.y + kRulerH + static_cast<float>(static_cast<double>(top_midi_) - m) * row_height_;
    };
    auto yToMidi = [&](float y) -> int {
        const int m = top_midi_ - static_cast<int>(std::floor((y - (origin.y + kRulerH)) / row_height_));
        return std::clamp(m, bottom_midi_, top_midi_);
    };

    const bool in_grid = hovered && mouse.x >= origin.x + kKeyW && mouse.y >= origin.y + kRulerH;
    const int hover_midi = (hovered && mouse.y >= origin.y + kRulerH) ? yToMidi(mouse.y) : -1;

    dl->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
    dl->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), skin32(18, 20, 26, 255));

    // Piano rows & keyboard strip
    for (int m = top_midi_; m >= bottom_midi_; --m) {
        const float y0 = midiToY(m);
        const float y1 = y0 + row_height_;
        if (y0 > origin.y + size.y) break;
        const bool bk = isBlackKey(m);
        const bool is_hov_row = (m == hover_midi);
        dl->AddRectFilled(ImVec2(origin.x + kKeyW, y0), ImVec2(origin.x + size.x, y1),
                          is_hov_row ? skin32(44, 46, 62, 255)
                                     : (bk ? skin32(20, 22, 29, 255) : skin32(28, 31, 40, 255)));
        dl->AddLine(ImVec2(origin.x + kKeyW, y1), ImVec2(origin.x + size.x, y1),
                    (m % 12 == 0) ? skin32(66, 74, 96, 255) : skin32(36, 40, 52, 255), 1.0f);

        const ImU32 key_col = is_hov_row
            ? (bk ? IM_COL32(84, 62, 92, 255) : IM_COL32(240, 190, 214, 255))
            : (bk ? IM_COL32(26, 28, 36, 255) : IM_COL32(222, 226, 236, 255));
        dl->AddRectFilled(ImVec2(origin.x, y0), ImVec2(origin.x + kKeyW - 1.0f, y1), key_col);
        dl->AddLine(ImVec2(origin.x, y1), ImVec2(origin.x + kKeyW, y1), skin32(70, 76, 90, 255), 1.0f);
        if (m % 12 == 0 || is_hov_row) {
            const std::string lbl = midiName(m);
            dl->AddText(ImVec2(origin.x + 6.0f, y0 + 2.0f),
                        (bk && !is_hov_row) ? IM_COL32(210, 218, 232, 255) : IM_COL32(25, 28, 36, 255),
                        lbl.c_str());
        }
    }

    // ---- 3-Tier Tempo & Subdivision Grid ----
    const double end_sec = xToSec(origin.x + size.x);
    const double bar_sec = beat_sec * static_cast<double>(sig_num);
    const auto bar0 = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::floor(scroll_sec_ / bar_sec)));
    const auto bar1 = static_cast<std::int64_t>(std::ceil(end_sec / bar_sec)) + 1;

    for (std::int64_t bar = bar0; bar <= bar1; ++bar) {
        if ((bar & 1) == 1) {
            const float bx0 = std::max(origin.x + kKeyW, secToX(static_cast<double>(bar) * bar_sec));
            const float bx1 = std::min(origin.x + size.x, secToX(static_cast<double>(bar + 1) * bar_sec));
            if (bx1 > bx0) {
                dl->AddRectFilled(ImVec2(bx0, origin.y + kRulerH), ImVec2(bx1, origin.y + size.y),
                                  skin32(255, 255, 255, 7));
            }
        }
    }

    dl->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + kRulerH), skin32(26, 30, 40, 255));
    if (hover_midi >= 0) {
        const std::string hl = midiName(hover_midi);
        dl->AddText(ImVec2(origin.x + 8.0f, origin.y + 5.0f), skin32(240, 148, 196, 240), hl.c_str());
    }

    const int subdivs = grid.parts();
    const float beat_px = static_cast<float>(beat_sec * pixels_per_sec_);
    const float subdiv_px = beat_px / static_cast<float>(subdivs);

    const auto b0 = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::floor(scroll_sec_ / beat_sec)));
    const auto b1 = static_cast<std::int64_t>(std::ceil(end_sec / beat_sec)) + 1;
    for (std::int64_t b = b0; b <= b1; ++b) {
        const double b_sec = static_cast<double>(b) * beat_sec;
        const float x = secToX(b_sec);
        const bool is_bar = (b % sig_num == 0);

        if (x >= origin.x + kKeyW - 1.0f) {
            if (is_bar) {
                dl->AddLine(ImVec2(x, origin.y), ImVec2(x, origin.y + size.y),
                            skin32(106, 120, 152, 255), 1.6f);
                char lbl[32];
                std::snprintf(lbl, sizeof(lbl), "%lld", static_cast<long long>(b / sig_num + 1));
                dl->AddText(ImVec2(x + 5.0f, origin.y + 4.0f), skin32(226, 234, 248, 255), lbl);
            } else {
                dl->AddLine(ImVec2(x, origin.y + kRulerH * 0.55f), ImVec2(x, origin.y + size.y),
                            skin32(60, 68, 86, 255), 1.0f);
                if (beat_px >= 38.0f) {
                    char blbl[32];
                    std::snprintf(blbl, sizeof(blbl), "%lld.%lld",
                                  static_cast<long long>(b / sig_num + 1),
                                  static_cast<long long>(b % sig_num + 1));
                    dl->AddText(ImVec2(x + 3.0f, origin.y + 6.0f), skin32(138, 148, 170, 210), blbl);
                }
            }
        }

        if (subdivs > 1 && subdiv_px >= 9.0f) {
            for (int s = 1; s < subdivs; ++s) {
                const float sx = secToX(b_sec + beat_sec * (static_cast<double>(s) / static_cast<double>(subdivs)));
                if (sx >= origin.x + kKeyW && sx <= origin.x + size.x) {
                    const bool is_half = (s * 2 == subdivs);
                    dl->AddLine(ImVec2(sx, origin.y + kRulerH), ImVec2(sx, origin.y + size.y),
                                is_half ? skin32(46, 52, 66, 255) : skin32(34, 38, 50, 255), 1.0f);
                }
            }
        }
    }
    dl->AddLine(ImVec2(origin.x, origin.y + kRulerH),
                ImVec2(origin.x + size.x, origin.y + kRulerH), skin32(84, 92, 114, 255), 1.0f);

    const bool on_loop = loop_.update(studio_, hovered, origin.x + kKeyW, origin.x + size.x, origin.y, kRulerH, grid, secToX, xToSec);

    // The keys at the left sing
    if (hovered && mouse.x < origin.x + kKeyW && hover_midi >= 0 && ImGui::IsMouseDown(ImGuiMouseButton_Left) && hover_midi != key_down_) {
        key_down_ = hover_midi;
        melovio::state::VocalNoteData n;
        n.midi_note = std::clamp(hover_midi, kLowest, kHighest);
        n.lyric = "ら";
        hear(track, n);
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) key_down_ = -1;

    // Ruler scrub
    if (hovered && !on_loop && hand_.drag() == Hand::Drag::None && mouse.x >= origin.x + kKeyW && mouse.y >= origin.y && mouse.y <= origin.y + kRulerH &&
        (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseDragging(ImGuiMouseButton_Left))) {
        const double t = grid.round(xToSec(mouse.x));
        engine_.seekSamples(static_cast<std::uint64_t>(std::llround(t * static_cast<double>(sr))));
    }

    // Draw Vocal Notes & Pitch Curve clipped strictly to the grid (never overlapping piano keys or ruler)
    dl->PushClipRect(ImVec2(origin.x + kKeyW, origin.y + kRulerH),
                     ImVec2(origin.x + size.x, origin.y + size.y), true);
    bool hit_note = false;
    bool hovered_resize_edge = false;
    bool hovered_note_body = false;
    std::uint64_t note_to_delete = 0u;

    for (auto& n : track.vocal.notes) {
        const float x0 = secToX(n.start_sec);
        const float x1 = secToX(n.start_sec + n.duration_sec);
        const float y0 = midiToY(n.midi_note) + 1.0f;
        const float y1 = y0 + row_height_ - 2.0f;
        if (x1 < origin.x + kKeyW || x0 > origin.x + size.x) continue;

        const float resize_x0 = std::max(x0 + 4.0f, x1 - 8.0f);
        const bool is_mouse_over = in_grid && tool_ == Tool::SelectDraw &&
            mouse.x >= x0 && mouse.x <= x1 && mouse.y >= y0 && mouse.y <= y1;
        const bool on_resize_edge = is_mouse_over && (mouse.x >= resize_x0);

        const bool sel = hand_.has(n.id);
        const ImU32 fill = sel ? skin32(228, 92, 150, 240)
                         : is_mouse_over ? skin32(204, 84, 138, 232)
                                         : skin32(178, 70, 122, 220);
        // Subtle drop shadow
        dl->AddRectFilled(ImVec2(x0 + 1.0f, y0 + 2.0f), ImVec2(x1 + 1.0f, y1 + 2.0f), skin32(6, 7, 10, 90), 4.0f);
        dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), fill, 4.0f);
        // Left accent stripe
        dl->AddRectFilled(ImVec2(x0, y0 + 1.0f), ImVec2(std::min(x1, x0 + 3.5f), y1 - 1.0f),
                          skin32(255, 198, 224, 220), 2.0f);
        // Top highlight bevel
        dl->AddLine(ImVec2(x0 + 3.0f, y0 + 1.0f), ImVec2(std::max(x0 + 3.0f, x1 - 3.0f), y0 + 1.0f),
                    skin32(255, 220, 238, 95), 1.0f);
        dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1),
                    sel ? skin32(255, 244, 250, 255) : skin32(235, 130, 178, 200), 4.0f, 0,
                    sel ? 1.8f : 1.0f);

        const bool show_handle = on_resize_edge || (hand_.drag() == Hand::Drag::Resize && sel);
        if (show_handle) {
            dl->AddRectFilled(ImVec2(std::max(x0, x1 - 4.0f), y0 + 1.0f),
                              ImVec2(x1, y1 - 1.0f), skin32(255, 244, 250, 245), 2.0f);
        }

        dl->AddText(ImVec2(x0 + 6.0f, y0 + 1.0f), skin32(255, 255, 255, 255), n.lyric.c_str());

        if (is_mouse_over) {
            if (on_resize_edge) hovered_resize_edge = true;
            else hovered_note_body = true;

            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                hit_note = true;
                hand_.only(n.id);
                std::strncpy(lyric_buf_, n.lyric.c_str(), sizeof(lyric_buf_) - 1u);
                lyric_buf_[sizeof(lyric_buf_) - 1u] = '\0';
                lyric_edit_note_id_ = n.id;
                open_inline_lyric_popup_ = true;
            } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                hit_note = true;
                if (!hand_.has(n.id)) hear(track, n);
                hand_.grab(track.vocal.notes, n, on_resize_edge, xToSec(mouse.x), yToMidi(mouse.y), io.KeyCtrl || io.KeyShift);
            } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                hit_note = true;
                note_to_delete = n.id;
            }
        }
    }

    if (hand_.drag() == Hand::Drag::Resize || (hand_.drag() == Hand::Drag::None && hovered_resize_edge)) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    } else if (hand_.drag() == Hand::Drag::Move || (hand_.drag() == Hand::Drag::None && hovered_note_body)) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    if (note_to_delete != 0u) {
        if (!hand_.has(note_to_delete)) hand_.only(note_to_delete);
        act(Act::Delete);
    }

    // Phrase pitch curve overlay
    if (track.vocal.phrase_pitch_curve.size() >= 2u) {
        const auto& pc = track.vocal.phrase_pitch_curve;
        const auto* cur_sel = findSelNote();
        const double base_midi = cur_sel ? static_cast<double>(cur_sel->midi_note) : 69.0;
        for (std::size_t i = 1u; i < pc.size(); ++i) {
            const ImVec2 p0(secToX(pc[i - 1u].first), midiToY(base_midi + pc[i - 1u].second) + row_height_ * 0.5f);
            const ImVec2 p1(secToX(pc[i].first), midiToY(base_midi + pc[i].second) + row_height_ * 0.5f);
            dl->AddLine(p0, p1, skin32(255, 214, 72, 235), 2.2f);
        }
    }

    if (track.vocal.notes.empty())
        emptyState(ImVec2(origin.x + kKeyW, origin.y + kRulerH), ImVec2(origin.x + size.x, origin.y + size.y), "Nothing to sing yet",
                   "Click to add notes, or begin with the words under \"Lyrics...\". \"Demo\" shows how a finished line looks.");

    dl->PopClipRect(); // end grid notes & pitch curve clip rect

    // An empty place: a click adds a note, and with Shift or Ctrl a box selects notes
    if (in_grid && tool_ == Tool::SelectDraw && !hit_note && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (io.KeyShift || io.KeyCtrl) {
            hand_.box(xToSec(mouse.x), yToMidi(mouse.y), true);
        } else {
            auto before = track.vocal.notes;
            melovio::state::VocalNoteData nn;
            nn.id = project_.allocateId();
            nn.start_sec = grid.floor(xToSec(mouse.x));
            nn.duration_sec = (grid.unit > 0.05) ? grid.unit : (beat_sec * 0.5);
            nn.midi_note = std::clamp(yToMidi(mouse.y), kLowest, kHighest);
            nn.lyric = "ら";
            hand_.grabNew(std::move(before), nn, xToSec(mouse.x), nn.midi_note);
            hear(track, nn);
            track.vocal.notes.push_back(std::move(nn));
        }
    }

    // Pitch Pencil / Eraser interaction
    if (in_grid && (tool_ == Tool::PitchPencil || tool_ == Tool::PitchEraser) &&
        ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        startDrawing(track);
        const double t = xToSec(mouse.x);
        const auto* cur_sel = findSelNote();
        const double base_midi = cur_sel ? static_cast<double>(cur_sel->midi_note) : 69.0;
        const double target_midi = static_cast<double>(top_midi_) -
                                   static_cast<double>(mouse.y - (origin.y + kRulerH)) / row_height_;
        auto& pc = track.vocal.phrase_pitch_curve;
        if (tool_ == Tool::PitchPencil) {
            const double bend_st = std::clamp(target_midi - base_midi, -12.0, 12.0);
            pc.erase(std::remove_if(pc.begin(), pc.end(),
                                    [&](const auto& pt) { return std::fabs(pt.first - t) < 0.02; }),
                     pc.end());
            pc.push_back({t, bend_st});
            std::sort(pc.begin(), pc.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        } else {
            pc.erase(std::remove_if(pc.begin(), pc.end(),
                                    [&](const auto& pt) { return std::fabs(pt.first - t) < 0.06; }),
                     pc.end());
        }
        ++track.vocal.content_version;
        project_.markDirty();
    }
    finishDrawing(track, "Draw Pitch");

    // Dragging
    if (hand_.drag() != Hand::Drag::None) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (hand_.follow(track.vocal.notes, xToSec(mouse.x), yToMidi(mouse.y), grid, kLowest, kHighest))
                for (const auto& n : track.vocal.notes) if (n.id == hand_.grabbed()) hear(track, n);
            if (hand_.drag() == Hand::Drag::Box) hand_.drawBox(secToX(hand_.boxSec()), mouse.x, midiToY(hand_.boxMidi()) + row_height_ * 0.5f, mouse.y);
        } else if (const char* what = hand_.letGo(track.vocal.notes)) {
            notesChanged(track, hand_.before(), what);
        }
    }

    // Playhead + ruler triangle cap
    const float ph_x = secToX(playhead_sec);
    if (ph_x >= origin.x + kKeyW && ph_x <= origin.x + size.x) {
        dl->AddLine(ImVec2(ph_x, origin.y), ImVec2(ph_x, origin.y + size.y),
                    skin32(72, 232, 210, 240), 2.0f);
        dl->AddTriangleFilled(ImVec2(ph_x - 5.5f, origin.y),
                              ImVec2(ph_x + 5.5f, origin.y),
                              ImVec2(ph_x, origin.y + 9.0f),
                              skin32(72, 232, 210, 255));
    }

    dl->PopClipRect();

    if (open_inline_lyric_popup_) {
        ImGui::OpenPopup("##InlineLyricPopup");
        open_inline_lyric_popup_ = false;
    }
    if (ImGui::BeginPopup("##InlineLyricPopup")) {
        ImGui::TextUnformatted("Edit Note Lyric / Phoneme:");
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        const bool commit = ImGui::InputText("##InlineLyrInput", lyric_buf_, sizeof(lyric_buf_),
                                             ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if (commit || ImGui::Button("OK")) {
            auto before = track.vocal;
            auto after = track.vocal;
            for (auto& n : after.notes) {
                if (n.id == hand_.main()) n.lyric = lyric_buf_;
            }
            undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(
                project_, track.id, std::move(before), std::move(after), "Edit Lyric"));
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    ImGui::EndChild();
    ImGui::End();
}

/// A curve is drawn over many frames and is one undo step.
void VocalEditorView::startDrawing(const melovio::state::Track& t) {
    if (!drawing_) held_ = t.vocal;
    drawing_ = true;
}

void VocalEditorView::finishDrawing(melovio::state::Track& t, const char* what) {
    if (!drawing_ || ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;
    drawing_ = false;
    undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(project_, t.id, held_, t.vocal, what));
}

void VocalEditorView::renderExpressionLanesPanel(melovio::state::Track& track) {
    if (!ImGui::Begin("Expression###Vocal Expression Lanes")) {
        ImGui::End();
        return;
    }

    ImGui::SetNextItemWidth(180.0f);
    combo("Channel", active_expr_channel_, kExprLabels);
    ImGui::SameLine();
    if (ImGui::Button("Clear Lane")) {
        auto before = track.vocal;
        auto after = track.vocal;
        after.expr_lanes[static_cast<std::size_t>(active_expr_channel_)].clear();
        undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(
            project_, track.id, std::move(before), std::move(after), "Clear Expression Lane"));
    }
    ImGui::SameLine();
    ImGui::TextDisabled("Draw the curve with the left mouse button");

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("##ExprCanvas", avail, true,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 size = ImGui::GetContentRegionAvail();
    ImGui::InvisibleButton("##ExprInteract", size, ImGuiButtonFlags_MouseButtonLeft);

    const bool hovered = ImGui::IsItemHovered();
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const float mid_y = origin.y + size.y * 0.5f;

    auto secToX = [&](double s) -> float {
        return origin.x + 54.0f + static_cast<float>((s - scroll_sec_) * pixels_per_sec_);
    };
    auto xToSec = [&](float x) -> double {
        return std::max(0.0, scroll_sec_ + static_cast<double>(x - (origin.x + 54.0f)) / pixels_per_sec_);
    };

    dl->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
    dl->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), skin32(16, 18, 24, 255));
    dl->AddLine(ImVec2(origin.x, mid_y), ImVec2(origin.x + size.x, mid_y), skin32(55, 62, 78, 255), 1.0f);

    auto& lane = track.vocal.expr_lanes[static_cast<std::size_t>(active_expr_channel_)];
    if (hovered && ImGui::IsMouseDown(ImGuiMouseButton_Left) && mouse.x >= origin.x + 54.0f) {
        startDrawing(track);
        const double t = xToSec(mouse.x);
        const double val = std::clamp(1.0 - 2.0 * static_cast<double>(mouse.y - origin.y) / std::max(1.0f, size.y),
                                      -1.0, 1.0);
        lane.erase(std::remove_if(lane.begin(), lane.end(),
                                  [&](const auto& pt) { return std::fabs(pt.first - t) < 0.025; }),
                   lane.end());
        lane.push_back({t, val});
        std::sort(lane.begin(), lane.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        ++track.vocal.content_version;
        project_.markDirty();
    }
    finishDrawing(track, "Draw Expression");

    for (std::size_t i = 1u; i < lane.size(); ++i) {
        const float x0 = secToX(lane[i - 1u].first);
        const float y0 = origin.y + static_cast<float>((1.0 - lane[i - 1u].second) * 0.5) * size.y;
        const float x1 = secToX(lane[i].first);
        const float y1 = origin.y + static_cast<float>((1.0 - lane[i].second) * 0.5) * size.y;
        dl->AddLine(ImVec2(x0, y0), ImVec2(x1, y1), skin32(78, 210, 232, 245), 2.0f);
    }

    dl->PopClipRect();
    ImGui::EndChild();
    ImGui::End();
}

// ---------------------------------------------------------------- The inspector

template <typename T, typename Draw, typename Also>
void VocalEditorView::knob(melovio::state::Track& t, const char* what, T& value, Draw&& draw, Also&& also) {
    T now = value;
    const bool changed = draw(now);
    if (ImGui::IsItemActivated()) held_ = t.vocal;
    if (changed) {
        value = now;
        also(now);
        ++t.vocal.content_version;
        project_.markDirty();
    }
    if (ImGui::IsItemDeactivatedAfterEdit())
        undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(project_, t.id, held_, t.vocal, what));
}

void VocalEditorView::slider(melovio::state::Track& t, const char* label, float& value, float lo, float hi, const char* format) {
    knob(t, label, value, [&](float& v) { return melovio::ui::sliderFloat(label, &v, lo, hi, format, ImGuiSliderFlags_AlwaysClamp); });
}

void VocalEditorView::check(melovio::state::Track& t, const char* label, bool VocalData::*field) {
    bool on = t.vocal.*field;
    if (ImGui::Checkbox(label, &on)) studio_.editVocal(t, label, [&](VocalData& v) { v.*field = on; });
}

std::vector<std::string> VocalEditorView::personas(const VocalData& v) const {
    static std::string known;
    static std::vector<std::string> names;
    const std::string key = std::to_string(v.vocal_generation) + "|" + v.voice_id + "|" + v.external_voicebank_path;
    if (key == known) return names;
    known = key;
    if (v.vocal_generation == 2) {
        names = melovio::format::v2VoiceOrYune(v.voice_id).personas.names();
    } else {
        wauvio::vocal::v3::VoiceProfile p;
        if (v.external_voicebank_path.empty() || !melovio::format::loadAnyVoicebank(v.external_voicebank_path, p)) p = melovio::format::voiceOrYune(v.voice_id);
        names = p.personas.names();
    }
    return names;
}

void VocalEditorView::renderInspectorPanel(melovio::state::Track& track, VocalEditorActions& actions) {
    if (ImGui::Begin("Voice Settings")) {
        ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.55f);
        // The sections get IDs of their own, because a setting inside can have the same name ("Voice").
        const auto open = [](const char* name, bool from_start = false) {
            return ImGui::CollapsingHeader((std::string(name) + "##section").c_str(), from_start ? ImGuiTreeNodeFlags_DefaultOpen : 0);
        };
        const bool newer = track.vocal.vocal_generation >= 2, v3 = track.vocal.vocal_generation == 3;
        if (open("Voice", true)) voiceChoice(track, actions);
        if (open("Note", true)) noteSettings(track);
        if (newer && open("Expression", true)) personaSettings(track);
        if (v3 && open("Retune", true)) retuneSettings(track);
        if (v3 && open("Fine controls")) voiceControls(track);
        if (newer && open("Microphone and effects")) soundSettings(track);
        if (track.vocal.vocal_generation >= 3 && open("Doubles and harmonies")) ensembleSettings(track);
        if (v3 && open("More style settings")) {
            ImGui::PushID("track");
            styleFields(track, track.vocal.style, "track");
            ImGui::PopID();
        }
        if (!track.vocal.last_diagnostics.empty() && open("Remarks", true))
            for (const auto& d : track.vocal.last_diagnostics) { ImGui::Bullet(); ImGui::TextWrapped("%s", d.c_str()); }
        ImGui::PopItemWidth();
        renderVoicebankEulaModal("Voicebank EULA (Vocal Editor)", open_eula_modal_, cached_eula_text_);
    }
    ImGui::End();
}

void VocalEditorView::voiceChoice(melovio::state::Track& t, VocalEditorActions& actions) {
    const auto& v = t.vocal;
    int gen_idx = std::clamp(v.vocal_generation, 1, 4) - 1;
    const auto voicesOf = [](int gen) {
        if (gen == 2) return melovio::format::availableV2VoiceIds();
        if (gen == 3) return melovio::format::availableV3VoiceIds();
        if (gen == 4) return std::vector<std::string>(std::begin(kV4Voices), std::end(kV4Voices));
        return std::vector<std::string>{"yune"};
    };
    if (ImGui::Combo("Engine", &gen_idx, kGenNames, 4)) {
        studio_.editVocal(t, "Switch Engine", [&](VocalData& d) {
            d.vocal_generation = gen_idx + 1;
            d.persona_name = "Normal";
            const auto ids = voicesOf(d.vocal_generation);
            if (std::find(ids.begin(), ids.end(), d.voice_id) == ids.end()) d.voice_id = ids.empty() || std::find(ids.begin(), ids.end(), "yune") != ids.end() ? "yune" : ids.front();
            if (d.vocal_generation == 1 || (d.vocal_generation != 4 && melovio::format::isWvbPath(d.external_voicebank_path))) d.external_voicebank_path.clear();
        });
    }
    const int gen = std::clamp(v.vocal_generation, 1, 4);
    if (gen == 1) return;
    static std::array<std::vector<std::string>, 5> ids;   // asking the folders in every frame would be slow
    auto& list = ids[static_cast<std::size_t>(gen)];
    if (list.empty()) list = voicesOf(gen);
    const std::string shown = v.external_voicebank_path.empty() ? v.voice_id : fileName(v.external_voicebank_path);
    if (ImGui::BeginCombo("Voice", shown.c_str())) {
        for (const auto& id : list) {
            if (ImGui::Selectable(id.c_str(), v.voice_id == id && v.external_voicebank_path.empty()))
                studio_.editVocal(t, "Switch Voice", [&](VocalData& d) { d.voice_id = id; d.external_voicebank_path.clear(); });
        }
        ImGui::EndCombo();
    }
    if (gen == 4) {
        const auto bank = melovio::format::resolveV4VoicebankPath(v.voice_id, v.external_voicebank_path);
        if (bank.empty()) ImGui::TextColored(kWarn, "%s.wvb is missing, so V3 sings instead.", v.voice_id.c_str());
        ImGui::TextDisabled("Kept for older projects. V3 sounds better.");
    }
    if (ImGui::Button("Open voice file...")) actions.request_load_voicebank = true;
    hint("A .wvc or .mvc voice, or a .wvb bank for V4");
    flow("License");
    if (ImGui::Button("License")) open_eula_modal_ = true;
    if (!v.external_voicebank_path.empty()) {
        flow("Close file");
        if (ImGui::Button("Close file")) studio_.editVocal(t, "Close Voice File", [](VocalData& d) { d.external_voicebank_path.clear(); });
    }
}

void VocalEditorView::personaSettings(melovio::state::Track& t) {
    auto& v = t.vocal;
    const auto names = personas(v);
    std::string persona = v.persona_name == "Normal" ? "" : v.persona_name;
    if (searchCombo("Persona", persona, names, "Normal")) studio_.editVocal(t, "Change Persona", [&](VocalData& d) { d.persona_name = persona.empty() ? "Normal" : persona; });
    if (!persona.empty()) {
        slider(t, "Persona amount", v.persona_amount);
        if (v.vocal_generation == 3) {
            std::string second = v.persona_b;
            if (searchCombo("Blend with", second, names, "Nothing")) studio_.editVocal(t, "Blend Personas", [&](VocalData& d) { d.persona_b = second; if (d.persona_blend <= 0.0f) d.persona_blend = 0.5f; });
            if (!second.empty()) slider(t, "Blend", v.persona_blend);
        }
    }
    slider(t, "Natural", v.natural_amount);
    hint("How much the voice moves by itself");
    check(t, "Automatic expression", &VocalData::auto_expression);
    check(t, "Humanize", &VocalData::humanize_on);
    if (v.vocal_generation != 3) return;
    knob(t, "Take", v.take, [](int& n) { return melovio::ui::sliderInt("Take", &n, 1, 20, "%d", ImGuiSliderFlags_AlwaysClamp); });
    hint("Another take of the small irregularities");
    static constexpr std::array<const char*, 8> kPhrasing = {"", "jpop", "ballad", "fast_rock", "intimate", "classic_v36", "classic_v37", "classic_v38"};
    static constexpr std::array<const char*, 8> kPhrasingNames = {"As the voice does", "J-pop", "Ballad", "Fast rock", "Intimate", "Yune 3.6", "Yune 3.7", "Yune 3.8"};
    int preset = 0;
    for (int i = 0; i < 8; ++i) if (v.phrasing_preset == kPhrasing[static_cast<std::size_t>(i)]) preset = i;
    if (combo("Phrasing", preset, kPhrasingNames)) studio_.editVocal(t, "Change Phrasing", [&](VocalData& d) { d.phrasing_preset = kPhrasing[static_cast<std::size_t>(preset)]; });
    if (preset > 0) slider(t, "Phrasing amount", v.phrasing_amount);
}

void VocalEditorView::voiceControls(melovio::state::Track& t) {
    using namespace melovio::state;
    auto& v = t.vocal;
    check(t, "Realism (Yune 3.11)", &VocalData::realism_on);
    hint("Breath, small irregularities and consonants closer to a recorded singer");
    if (v.realism_on && ImGui::TreeNode("Parts of realism")) {
        for (std::size_t i = 0u; i < kRealismParts; ++i) {
            slider(t, kRealismInfo[i].label, v.realism[i], 0.0f, 2.0f);
            hint(kRealismInfo[i].help);
        }
        if (ImGui::Button("Tuned values")) studio_.editVocal(t, "Reset Realism", [](VocalData& d) { d.realism = VocalData::tunedRealism(); });
        ImGui::TreePop();
    }
    slider(t, "Noise blend", v.noise_blend);
    hint("Yune 3.10: a smoother mix of voice and noise. 0 is off.");
    check(t, "Set the controls below myself", &VocalData::controls_custom);
    ImGui::BeginDisabled(!v.controls_custom);
    for (std::size_t i = 0u; i < kVoiceControls; ++i) {
        slider(t, kVoiceControlInfo[i].label, v.controls[i]);
        hint(kVoiceControlInfo[i].help);
    }
    if (ImGui::Button("Yune's values")) studio_.editVocal(t, "Reset Fine Controls", [](VocalData& d) { d.controls = VocalData::defaultControls(); });
    ImGui::EndDisabled();
}

void VocalEditorView::retuneSettings(melovio::state::Track& t) {
    ImGui::PushID("retune");
    bool on = t.vocal.retune.enabled;
    if (ImGui::Checkbox("Fit the singing to the melody", &on)) studio_.editVocal(t, on ? "Turn On Retune" : "Turn Off Retune", [&](VocalData& d) { d.retune.enabled = on; });
    hint("Wauvio Retune looks at the speed, range and phrases of the melody and sets the voice to suit them. Your notes stay as they are.");
    ImGui::BeginDisabled(!on);
    int style = t.vocal.retune.style;
    if (combo("Style", style, melovio::state::kRetuneStyles)) studio_.editVocal(t, "Change Retune Style", [&](VocalData& d) { d.retune.style = style; });
    slider(t, "Amount", t.vocal.retune.intensity);
    ImGui::BeginDisabled(t.vocal.realism_on);
    slider(t, "Breath and realism", t.vocal.retune.realism);
    ImGui::EndDisabled();
    hint(t.vocal.realism_on ? "The track's own realism, under Fine controls, is on and is used instead." : "0 leaves it out");
    bool lanes = t.vocal.retune.lanes;
    if (ImGui::Checkbox("Shape the phrases", &lanes)) studio_.editVocal(t, "Change Retune", [&](VocalData& d) { d.retune.lanes = lanes; });
    hint("Adds tension and vibrato to the peaks of phrases. Lanes that you drew yourself win.");
    bool fit = t.vocal.retune.fit_range;
    if (ImGui::Checkbox("Move the melody into the voice's range", &fit)) studio_.editVocal(t, "Change Retune", [&](VocalData& d) { d.retune.fit_range = fit; });
    hint("Sings in another octave when the melody is too high or too low. What it did is under Remarks.");
    ImGui::EndDisabled();
    ImGui::PopID();
}

void VocalEditorView::soundSettings(melovio::state::Track& t) {
    auto& v = t.vocal;
    int fx_idx = 1;
    for (int i = 0; i < 5; ++i) if (v.vocal_fx_preset == kVocalFxNames[i]) fx_idx = i;
    if (ImGui::Combo("Effects", &fx_idx, kVocalFxNames, 5)) studio_.editVocal(t, "Change Vocal Effects", [&](VocalData& d) { d.vocal_fx_preset = kVocalFxNames[fx_idx]; });
    slider(t, "Close to the mic", v.mic_proximity);
    slider(t, "Mic air", v.mic_air);
    slider(t, "De-esser", v.mic_de_ess);
    slider(t, "Mouth noise", v.mic_mouth_noise);
}

void VocalEditorView::ensembleSettings(melovio::state::Track& t) {
    auto& v = t.vocal;
    const auto semitones = [&](int& value) {
        knob(t, "Harmony", value, [](int& n) { return melovio::ui::sliderInt("Semitones", &n, -12, 12, n == 0 ? "Off" : "%+d", ImGuiSliderFlags_AlwaysClamp); });
    };
    knob(t, "Doubles", v.ensemble_doubles, [](int& n) { return melovio::ui::sliderInt("Doubles", &n, 0, 2, "%d", ImGuiSliderFlags_AlwaysClamp); });
    ImGui::TextDisabled("Harmony");
    semitones(v.ensemble_harmony_semitones);
    if (v.ensemble_harmony_semitones != 0) {
        slider(t, "Loudness", v.ensemble_harmony_gain, 0.0f, 1.0f);
        slider(t, "Pan", v.ensemble_harmony_pan, -1.0f, 1.0f);
    }
    if (v.vocal_generation != 3) return;
    int remove = -1;
    for (std::size_t i = 0u; i < v.more_harmonies.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        ImGui::TextDisabled("Harmony %zu", i + 2u);
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove")) remove = static_cast<int>(i);
        semitones(v.more_harmonies[i].semitones);
        slider(t, "Loudness", v.more_harmonies[i].gain, 0.0f, 1.0f);
        slider(t, "Pan", v.more_harmonies[i].pan, -1.0f, 1.0f);
        ImGui::PopID();
    }
    if (remove >= 0) studio_.editVocal(t, "Remove Harmony", [&](VocalData& d) { d.more_harmonies.erase(d.more_harmonies.begin() + remove); });
    if (ImGui::Button("Add harmony")) studio_.editVocal(t, "Add Harmony", [](VocalData& d) { d.more_harmonies.push_back({}); });
}

/// Settings of Wauvio's voice that have no control of their own, chosen by name.
void VocalEditorView::styleFields(melovio::state::Track& t, std::vector<std::pair<std::string, float>>& fields, const char* id) {
    static const std::vector<std::string> kNames = {
        "brightness", "breathiness", "tension", "softness", "power", "resonance", "femininity", "vibrato_depth", "vibrato_rate", "vibrato_delay",
        "vibrato_fade", "portamento", "pitch_response", "overshoot", "undershoot", "scoop", "exit_fall", "exit_fall_min", "drift", "micro",
        "consonant_strength", "consonant_duration", "vowel_clarity", "legato", "attack_sharpness", "release", "volume", "velocity_response",
        "compression", "dynamic_timbre", "formant_shift", "mouth_open", "growl", "tremor", "tremor_rate", "fry", "air", "register", "reg_auto",
        "glottal_onset", "glottal_final", "pitch_loud", "pitch_snap", "porta_interval", "bidakuon", "n_nasalize", "mumble", "transition_speed",
        "vv_glide", "devoice_max", "mora_weighting", "grit", "vib_am", "vib_shape", "vib_accel", "coarticulation", "prevoice_initial",
        "vc_transition", "medial_vot"};
    int remove = -1;
    for (std::size_t i = 0u; i < fields.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        const std::string label = fields[i].first;
        knob(t, "Style", fields[i].second, [&](float& v) { return ImGui::DragFloat(label.c_str(), &v, 0.01f, 0.0f, 0.0f, "%.3f"); });
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) remove = static_cast<int>(i);
        ImGui::PopID();
    }
    const bool of_note = std::string(id) == "note";
    const auto edit = [&](const char* what, auto&& change) {
        studio_.editVocal(t, what, [&](VocalData& d) {
            if (!of_note) { change(d.style); return; }
            for (auto& n : d.notes) if (hand_.has(n.id)) change(n.style);
        });
    };
    if (remove >= 0) { edit("Remove Style Setting", [&](auto& f) { f.erase(f.begin() + remove); }); return; }
    std::string add;
    if (searchCombo("Add a setting", add, kNames)) {
        const auto voice = wauvio::vocal::v3::Singer(melovio::format::voiceOrYune(t.vocal.voice_id)).style();
        const float now = voice.*wauvio::vocal::v3::style_field(add);
        edit("Add Style Setting", [&](auto& f) {
            if (std::none_of(f.begin(), f.end(), [&](const auto& x) { return x.first == add; })) f.push_back({add, now});
        });
    }
}

void VocalEditorView::noteSettings(melovio::state::Track& t) {
    const auto at = std::find_if(t.vocal.notes.begin(), t.vocal.notes.end(), [&](const auto& n) { return n.id == hand_.main(); });
    if (at == t.vocal.notes.end()) {
        ImGui::TextDisabled("Click a note to change how it is sung.");
        return;
    }
    ImGui::PushID("note");
    auto& n = *at;
    const bool v3 = t.vocal.vocal_generation == 3;
    const auto edit = [&](const char* what, auto&& change) {
        studio_.editVocal(t, what, [&](VocalData& d) { for (auto& x : d.notes) if (hand_.has(x.id)) change(x); });
    };
    using Note = melovio::state::VocalNoteData;
    if (hand_.count() > 1u) ImGui::TextDisabled("Changes go to all %zu selected notes.", hand_.count());
    const auto num = [&](const char* label, float Note::*field, float lo = 0.0f, float hi = 1.0f, const char* format = "%.2f") {
        knob(t, label, n.*field, [&](float& v) { return melovio::ui::sliderFloat(label, &v, lo, hi, format, ImGuiSliderFlags_AlwaysClamp); },
             [&](float v) { for (auto& x : t.vocal.notes) if (hand_.has(x.id)) x.*field = v; });
    };
    num("Velocity", &Note::velocity, 0.05f, 1.0f);

    /// For values where less than 0 means "as the voice does".
    const auto orVoice = [&](const char* label, float Note::*field, float usual, float lo, float hi, const char* format) {
        const float value = n.*field;
        ImGui::PushID(label);
        bool own = value >= 0.0f;
        if (ImGui::Checkbox("##own", &own)) edit(label, [&](Note& x) { x.*field = own ? usual : -1.0f; });
        ImGui::SameLine();
        ImGui::BeginDisabled(value < 0.0f);
        ImGui::SetNextItemWidth(ImGui::CalcItemWidth() - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.x);
        if (value < 0.0f) { float shown = 0.0f; melovio::ui::sliderFloat(label, &shown, 0.0f, 1.0f, "As the voice does"); }
        else num(label, field, lo, hi, format);
        ImGui::EndDisabled();
        ImGui::PopID();
    };
    orVoice("Glide", &Note::portamento, 0.06f, 0.0f, 0.5f, "%.3f s");
    orVoice("Vibrato", &Note::vibrato_depth, 0.32f, 0.0f, 2.0f, "%.2f semitones");
    if (n.vibrato_depth >= 0.0f) {
        orVoice("Vibrato speed", &Note::vibrato_rate, 5.7f, 0.5f, 12.0f, "%.1f Hz");
        orVoice("Vibrato starts", &Note::vibrato_delay, 0.25f, 0.0f, 2.0f, "%.2f s");
        orVoice("Vibrato fades in", &Note::vibrato_fade, 0.2f, 0.0f, 2.0f, "%.2f s");
    }

    int ornament = 0;
    for (int i = 1; i < 9; ++i) if (n.ornament == kOrnamentNames[i]) ornament = i;
    if (ImGui::Combo("Ornament", &ornament, kOrnamentNames, 9)) edit("Change Ornament", [&](auto& x) { x.ornament = ornament ? kOrnamentNames[ornament] : ""; });
    if (ornament) num("Ornament depth", &Note::ornament_depth, 0.0f, 2.0f);

    if (v3) {
        static constexpr std::array<const char*, 7> kPhrasing = {"", "shakuri", "breathy_onset", "glottal_catch", "fall_off", "emotional_peak", "whisper_tail"};
        static constexpr std::array<const char*, 7> kPhrasingNames = {"As the voice does", "Shakuri", "Breathy start", "Glottal catch", "Fall off", "Emotional peak", "Whispered end"};
        int phrasing = 0;
        for (int i = 0; i < 7; ++i) if (n.phrasing_preset == kPhrasing[static_cast<std::size_t>(i)]) phrasing = i;
        if (combo("Phrasing", phrasing, kPhrasingNames)) edit("Change Note Phrasing", [&](auto& x) { x.phrasing_preset = kPhrasing[static_cast<std::size_t>(phrasing)]; });
        if (phrasing) num("Phrasing amount", &Note::phrasing_amount);

        static constexpr std::array<const char*, 8> kPlayed = {"Sustain", "Legato", "Staccato", "Marcato", "Accent", "Soft", "Hard", "Whisper"};
        static constexpr std::array<int, 8> kPlayedValue = {0, 1, 2, 3, 4, 5, 6, 20};
        int played = 0;
        for (int i = 0; i < 8; ++i) if (n.articulation == kPlayedValue[static_cast<std::size_t>(i)]) played = i;
        if (combo("Sung", played, kPlayed)) edit("Change Articulation", [&](auto& x) { x.articulation = kPlayedValue[static_cast<std::size_t>(played)]; });

        std::string persona = n.persona;
        if (searchCombo("Persona", persona, personas(t.vocal), "The track's")) edit("Change Note Persona", [&](auto& x) { x.persona = persona; });
        if (!persona.empty()) num("Persona amount", &Note::persona_amount);
    }
    if (t.vocal.vocal_generation >= 2) {
        bool speech = n.speech_mode;
        if (ImGui::Checkbox("Speak instead of singing", &speech)) edit("Speech", [&](auto& x) { x.speech_mode = speech; });
        if (speech) {
            int kind = 0;
            for (int i = 0; i < 5; ++i) if (n.speech_kind == kSpeechKinds[i]) kind = i;
            if (ImGui::Combo("Melody of speech", &kind, kSpeechKinds, 5)) edit("Change Speech", [&](auto& x) { x.speech_kind = kSpeechKinds[kind]; });
            knob(t, "Accent", n.speech_accent, [](int& v) { return melovio::ui::sliderInt("Accent", &v, -1, 12, v < 0 ? "None" : "%d", ImGuiSliderFlags_AlwaysClamp); });
            hint("The mora after which the pitch falls");
        }
    }
    if (!n.pitch_bend.empty() && ImGui::Button("Remove pitch curve")) edit("Remove Pitch Curve", [](auto& x) { x.pitch_bend.clear(); });
    if (v3 && ImGui::TreeNode("More style settings for this note")) {
        styleFields(t, n.style, "note");
        ImGui::TreePop();
    }
    ImGui::PopID();
}

} // namespace melovio::ui

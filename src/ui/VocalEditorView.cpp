#include "VocalEditorView.hpp"
#include "VoicebankEulaModal.hpp"

#include "../engine/LyricTokenizer.hpp"
#include "../state/ProjectCommands.hpp"
#include <melovio/format/mvc_resolver.hpp>
#include <wauvio/vocal/v2.hpp>
#include <wauvio/vocal/v3.hpp>

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <sstream>

namespace melovio::ui {

namespace {
constexpr const char* kExprLabels[13] = {
    "Volume (Dynamics)", "Brightness", "Breathiness", "Tension",
    "Formant / Gender", "Mouth Open", "Growl", "Tremor",
    "Vocal Fry", "Air", "Register", "Auto-Register", "Natural"
};
constexpr const char* kOrnamentNames[9] = {
    "None", "fall", "doit", "shakuri", "scoop_in", "kobushi", "turn", "trill", "mordent"
};
constexpr const char* kVocalFxNames[5] = {"none", "natural", "pop", "intimate", "hall"};
constexpr const char* kSpeechKinds[5] = {"statement", "question", "flat", "trail", "emphatic"};
constexpr const char* kSnapNames[4] = {"1/4", "1/8", "1/16", "Off"};
constexpr const char* kGenNames[4] = {
    "Yune V1 (Classic)",
    "Yune V2 (5 Voices)",
    "Yune V3 (7 Voices + .mvc)",
    "Yune V4 (Spectral HNM .wvb)"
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

void ensureV2VoicebankDirUi() {
    namespace fs = std::filesystem;
    if (!wauvio::vocal::v2::voicebank_dir_override().empty()) return;
    const fs::path candidates[] = {
        fs::path("wauvio") / "vocal" / "yune-v2" / "voicebanks",
        fs::path("third_party") / "wauvio" / "wauvio" / "vocal" / "yune-v2" / "voicebanks",
        fs::path("voicebanks") / "yune-v2",
        fs::path("..") / "third_party" / "wauvio" / "wauvio" / "vocal" / "yune-v2" / "voicebanks"
    };
    for (const auto& d : candidates) {
        std::error_code ec;
        if (!fs::is_directory(d, ec)) continue;
        for (const auto& entry : fs::directory_iterator(d, ec)) {
            if (entry.is_regular_file(ec) && entry.path().extension() == ".wvc") {
                wauvio::vocal::v2::set_voicebank_dir(d.string());
                return;
            }
        }
    }
}

std::vector<std::string> availableV2VoiceIds() {
    ensureV2VoicebankDirUi();
    auto ids = wauvio::vocal::v2::voice_ids();
    if (ids.empty()) ids.push_back("neutral");
    return ids;
}

wauvio::vocal::v2::VoiceProfile findV2Builtin(const std::string& id) {
    ensureV2VoicebankDirUi();
    if (!id.empty() && id != "neutral") {
        wauvio::vocal::v2::VoiceProfile prof;
        if (wauvio::vocal::v2::make_voice(id, prof)) return prof;
    }
    wauvio::vocal::v2::VoiceProfile yune;
    if (id != "neutral" && wauvio::vocal::v2::make_voice("yune", yune)) return yune;
    return wauvio::vocal::v2::default_profile();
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

VocalEditorView::VocalEditorView(melovio::state::Project& project,
                                 melovio::state::UndoStack& undo_stack,
                                 melovio::engine::EngineBridge& engine,
                                 melovio::engine::VocalRenderWorker& vocal_worker)
    : project_(project)
    , undo_stack_(undo_stack)
    , engine_(engine)
    , vocal_worker_(vocal_worker) {}

melovio::state::Track* VocalEditorView::resolveActiveVocalTrack() {
    if (auto* t = project_.findTrack(active_track_id_)) {
        if (t->type == melovio::state::TrackType::VocalSynth) return t;
    }
    if (auto* t = project_.findTrack(project_.selected_track_id)) {
        if (t->type == melovio::state::TrackType::VocalSynth) {
            active_track_id_ = t->id;
            return t;
        }
    }
    for (auto& t : project_.tracks) {
        if (t.type == melovio::state::TrackType::VocalSynth) {
            active_track_id_ = t.id;
            return &t;
        }
    }
    return nullptr;
}

void VocalEditorView::deleteSelectedNote() {
    if (selected_note_id_ == 0u) return;
    auto* tr = resolveActiveVocalTrack();
    if (!tr) return;
    auto before = tr->vocal;
    auto after = tr->vocal;
    const auto old_n = after.notes.size();
    after.notes.erase(std::remove_if(after.notes.begin(), after.notes.end(),
                                     [&](const auto& x) { return x.id == selected_note_id_; }),
                      after.notes.end());
    if (after.notes.size() != old_n) {
        selected_note_id_ = 0u;
        undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(
            project_, tr->id, std::move(before), std::move(after), "Delete Vocal Note"));
    }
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

VocalEditorActions VocalEditorView::render() {
    VocalEditorActions actions{};
    auto* tr = resolveActiveVocalTrack();

    if (!tr) {
        if (ImGui::Begin("Vocal Synth Editor (Yune)")) {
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
    renderExpressionLanesPanel(*tr);
    renderInspectorPanel(*tr, actions);
    return actions;
}

void VocalEditorView::renderBulkLyricModal(melovio::state::Track& track,
                                           VocalEditorActions& actions) {
    if (open_bulk_lyric_modal_) {
        ImGui::OpenPopup("Assign Lyrics to Notes");
        open_bulk_lyric_modal_ = false;
    }

    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(540.0f, 410.0f), ImGuiCond_Appearing);

    if (ImGui::BeginPopupModal("Assign Lyrics to Notes", nullptr, ImGuiWindowFlags_NoResize)) {
        if (ImGui::Button("Load .txt / .lrc File...")) {
            actions.request_import_lyrics_file = true;
        }
        if (!bulk_lyric_source_label_.empty()) {
            ImGui::SameLine();
            ImGui::TextDisabled("Loaded: %s", bulk_lyric_source_label_.c_str());
        }

        ImGui::Spacing();
        ImGui::TextUnformatted("Split Mode:");
        ImGui::SameLine();
        ImGui::RadioButton("Kana / Mora (さくら / sakura)", &bulk_split_mode_, 0);
        ImGui::SameLine();
        ImGui::RadioButton("Words (Spaces)", &bulk_split_mode_, 1);

        ImGui::Checkbox("Start from selected note (otherwise from first note)", &bulk_from_selected_);

        ImGui::Spacing();
        ImGui::InputTextMultiline("##BulkLyricsEdit", bulk_lyrics_buf_, sizeof(bulk_lyrics_buf_),
                                  ImVec2(-1.0f, 165.0f));

        const auto mode = (bulk_split_mode_ == 0)
            ? melovio::engine::LyricSplitMode::KanaMora
            : melovio::engine::LyricSplitMode::Words;
        const auto tokens = melovio::engine::tokenizeLyrics(bulk_lyrics_buf_, mode);

        ImGui::Spacing();
        ImGui::TextColored(ImVec4(0.45f, 0.86f, 0.78f, 1.0f),
                           "Parsed %zu tokens  |  Track has %zu notes",
                           tokens.size(), track.vocal.notes.size());

        // Compact token preview bar
        std::string preview;
        const std::size_t show_n = std::min<std::size_t>(tokens.size(), 18u);
        for (std::size_t i = 0u; i < show_n; ++i) {
            if (i > 0u) preview += "  ";
            preview += "[" + tokens[i] + "]";
        }
        if (tokens.size() > show_n) preview += " ...";
        ImGui::TextWrapped("%s", preview.empty() ? "(Enter or load lyrics above)" : preview.c_str());

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        const bool can_apply = !tokens.empty() && !track.vocal.notes.empty();
        ImGui::BeginDisabled(!can_apply);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.56f, 0.44f, 1.0f));
        if (ImGui::Button("Apply Lyrics", ImVec2(128.0f, 0.0f))) {
            auto before = track.vocal;
            auto after = track.vocal;

            // Sort note indices chronologically so lyrics flow left-to-right
            std::vector<std::size_t> order(after.notes.size());
            std::iota(order.begin(), order.end(), 0u);
            std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
                return after.notes[a].start_sec < after.notes[b].start_sec;
            });

            std::size_t start_idx = 0u;
            if (bulk_from_selected_ && selected_note_id_ != 0u) {
                for (std::size_t k = 0u; k < order.size(); ++k) {
                    if (after.notes[order[k]].id == selected_note_id_) {
                        start_idx = k;
                        break;
                    }
                }
            }

            std::size_t tok_i = 0u;
            for (std::size_t k = start_idx; k < order.size() && tok_i < tokens.size(); ++k, ++tok_i) {
                after.notes[order[k]].lyric = tokens[tok_i];
            }

            undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(
                project_, track.id, std::move(before), std::move(after), "Assign Bulk Lyrics"));
            ImGui::CloseCurrentPopup();
        }
        ImGui::PopStyleColor();
        ImGui::EndDisabled();

        ImGui::SameLine();
        if (ImGui::Button("Close", ImVec2(90.0f, 0.0f))) {
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
    }
}

void VocalEditorView::renderPianoRollPanel(melovio::state::Track& track,
                                           VocalEditorActions& actions) {
    if (!ImGui::Begin("Vocal Synth Editor (Yune)")) {
        ImGui::End();
        return;
    }

    const auto& tel = engine_.telemetry();
    const std::uint32_t sr = std::max<std::uint32_t>(1u, tel.sample_rate.load(std::memory_order_relaxed));
    const double bpm = std::clamp(tel.bpm.load(std::memory_order_relaxed), 20.0, 999.0);
    const int sig_num = std::max(1, tel.time_sig_num.load(std::memory_order_relaxed));
    const int sig_den = std::max(1, tel.time_sig_den.load(std::memory_order_relaxed));
    const double beat_sec = (60.0 / bpm) * (4.0 / static_cast<double>(sig_den));
    const double playhead_sec =
        static_cast<double>(tel.playhead_samples.load(std::memory_order_relaxed)) / static_cast<double>(sr);

    auto gridUnit = [&]() -> double {
        if (snap_idx_ == 3) return 0.0;
        const double div = (snap_idx_ == 0) ? 1.0 : (snap_idx_ == 1) ? 0.5 : 0.25;
        return beat_sec * div;
    };
    auto snapFloor = [&](double s) -> double {
        if (s < 0.0) s = 0.0;
        const double g = gridUnit();
        return (g > 1e-6) ? (std::floor(s / g) * g) : s;
    };
    auto snapSec = [&](double s) -> double {
        if (s < 0.0) s = 0.0;
        const double g = gridUnit();
        return (g > 1e-6) ? std::max(0.0, std::round(s / g) * g) : s;
    };

    // ---- Top Toolbar ----
    if (ImGui::BeginCombo("##VocalTrackSel", track.name.c_str(), ImGuiComboFlags_WidthFitPreview)) {
        for (const auto& t : project_.tracks) {
            if (t.type != melovio::state::TrackType::VocalSynth) continue;
            const bool sel = (t.id == track.id);
            if (ImGui::Selectable(t.name.c_str(), sel)) active_track_id_ = t.id;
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
    ImGui::SetNextItemWidth(66.0f);
    ImGui::Combo("Snap", &snap_idx_, kSnapNames, 4);

    // Lyrics & MIDI Import Action Group
    ImGui::SameLine(0.0f, 12.0f);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.46f, 0.22f, 0.40f, 1.0f));
    if (ImGui::Button("Lyrics...")) {
        open_bulk_lyric_modal_ = true;
    }
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Assign an entire lyric file (.txt/.lrc) or pasted text across notes as Kana/Mora or Words");

    ImGui::SameLine();
    if (ImGui::Button("Import .mid...")) {
        actions.request_import_vocal_midi = true;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Import a Standard MIDI File (.mid) melody directly into this Vocal Synth track");

    ImGui::SameLine();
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
            std::snprintf(mlabel, sizeof(mlabel), "%s (%zu notes)", mt.name.c_str(), mt.midi.notes.size());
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

    ImGui::SameLine();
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
    }

    ImGui::SameLine(0.0f, 10.0f);
    const bool busy = vocal_worker_.isTrackRendering(track.id);
    if (busy) {
        ImGui::TextColored(ImVec4(0.95f, 0.76f, 0.28f, 1.0f), "Synthesizing...");
    } else {
        if (ImGui::Button("Re-Synth")) {
            vocal_worker_.requestTrackRender(track.id, track.vocal, bpm, sr);
        }
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.35f, 0.85f, 0.62f, 1.0f), "V%d | %zu notes",
                           std::clamp(track.vocal.vocal_generation, 1, 3), track.vocal.notes.size());
    }

    renderBulkLyricModal(track, actions);

    // ---- Selected Note Quick Editor Bar ----
    auto findSelNote = [&]() -> melovio::state::VocalNoteData* {
        for (auto& n : track.vocal.notes) {
            if (n.id == selected_note_id_) return &n;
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
        if (ImGui::SmallButton("Delete Note")) {
            deleteSelectedNote();
            sel_note = nullptr;
        }

        if (sel_note) {
            ImGui::SameLine();
            int orn_idx = 0;
            for (int i = 1; i < 9; ++i) {
                if (sel_note->ornament == kOrnamentNames[i]) orn_idx = i;
            }
            ImGui::SetNextItemWidth(92.0f);
            if (ImGui::Combo("Ornament", &orn_idx, kOrnamentNames, 9)) {
                auto before = track.vocal;
                auto after = track.vocal;
                for (auto& n : after.notes) {
                    if (n.id == sel_id) n.ornament = (orn_idx == 0) ? "" : kOrnamentNames[orn_idx];
                }
                undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(
                    project_, track.id, std::move(before), std::move(after), "Set Pitch Ornament"));
                sel_note = findSelNote();
            }
        }

        if (sel_note) {
            ImGui::SameLine();
            float vib_d = (sel_note->vibrato_depth < 0.f) ? 0.32f : sel_note->vibrato_depth;
            ImGui::SetNextItemWidth(68.0f);
            if (ImGui::DragFloat("Vib", &vib_d, 0.02f, 0.0f, 2.0f, "%.2f st")) {
                sel_note->vibrato_depth = vib_d;
                ++track.vocal.content_version;
                project_.markDirty();
            }

            ImGui::SameLine();
            bool sp = sel_note->speech_mode;
            if (ImGui::Checkbox("Speech", &sp)) {
                auto before = track.vocal;
                auto after = track.vocal;
                for (auto& n : after.notes) {
                    if (n.id == sel_id) n.speech_mode = sp;
                }
                undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(
                    project_, track.id, std::move(before), std::move(after), "Toggle Speech Mode"));
                sel_note = findSelNote();
            }
        }
        if (sel_note && sel_note->speech_mode) {
            ImGui::SameLine();
            int sk_idx = 0;
            for (int i = 0; i < 5; ++i) {
                if (sel_note->speech_kind == kSpeechKinds[i]) sk_idx = i;
            }
            ImGui::SetNextItemWidth(86.0f);
            if (ImGui::Combo("##SpKind", &sk_idx, kSpeechKinds, 5)) {
                sel_note->speech_kind = kSpeechKinds[sk_idx];
                ++track.vocal.content_version;
                project_.markDirty();
            }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(52.0f);
            if (ImGui::DragInt("Acc", &sel_note->speech_accent, 0.1f, -1, 12)) {
                ++track.vocal.content_version;
                project_.markDirty();
            }
        }
    }

    ImGui::Separator();

    // ---- Piano Roll Canvas ----
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("##VocalPianoRoll", avail, true,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 size = ImGui::GetContentRegionAvail();
    ImGui::InvisibleButton("##PRInteract", size,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                           ImGuiButtonFlags_MouseButtonMiddle);

    const bool hovered = ImGui::IsItemHovered();
    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 mouse = io.MousePos;
    constexpr float kKeyW = 58.0f;
    constexpr float kRulerH = 26.0f;

    if (tel.is_playing.load(std::memory_order_relaxed) && project_.follow_playhead) {
        const double vis_dur = std::max(0.5, static_cast<double>(size.x - kKeyW) / pixels_per_sec_);
        if (playhead_sec > scroll_sec_ + vis_dur * 0.85 || playhead_sec < scroll_sec_) {
            scroll_sec_ = std::max(0.0, playhead_sec - vis_dur * 0.15);
        }
    }

    if (hovered && io.MouseWheel != 0.0f) {
        if (io.KeyCtrl) {
            const double f = (io.MouseWheel > 0.0f) ? 1.16 : (1.0 / 1.16);
            pixels_per_sec_ = std::clamp(pixels_per_sec_ * f, 40.0, 1200.0);
        } else if (io.KeyShift) {
            scroll_sec_ = std::max(0.0, scroll_sec_ - static_cast<double>(io.MouseWheel * 50.0) / pixels_per_sec_);
        } else {
            const int step = (io.MouseWheel > 0.0f) ? 2 : -2;
            top_midi_ = std::clamp(top_midi_ + step, 60, 96);
            bottom_midi_ = top_midi_ - 36;
        }
    }
    if (hovered && io.MouseWheelH != 0.0f) {
        scroll_sec_ = std::max(0.0, scroll_sec_ - static_cast<double>(io.MouseWheelH * 50.0) / pixels_per_sec_);
    }
    if (hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
        scroll_sec_ = std::max(0.0, scroll_sec_ - static_cast<double>(io.MouseDelta.x) / pixels_per_sec_);
    }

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
    dl->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(18, 20, 26, 255));

    // Piano rows & keyboard strip
    for (int m = top_midi_; m >= bottom_midi_; --m) {
        const float y0 = midiToY(m);
        const float y1 = y0 + row_height_;
        if (y0 > origin.y + size.y) break;
        const bool bk = isBlackKey(m);
        const bool is_hov_row = (m == hover_midi);
        dl->AddRectFilled(ImVec2(origin.x + kKeyW, y0), ImVec2(origin.x + size.x, y1),
                          is_hov_row ? IM_COL32(44, 46, 62, 255)
                                     : (bk ? IM_COL32(20, 22, 29, 255) : IM_COL32(28, 31, 40, 255)));
        dl->AddLine(ImVec2(origin.x + kKeyW, y1), ImVec2(origin.x + size.x, y1),
                    (m % 12 == 0) ? IM_COL32(66, 74, 96, 255) : IM_COL32(36, 40, 52, 255), 1.0f);

        const ImU32 key_col = is_hov_row
            ? (bk ? IM_COL32(84, 62, 92, 255) : IM_COL32(240, 190, 214, 255))
            : (bk ? IM_COL32(26, 28, 36, 255) : IM_COL32(222, 226, 236, 255));
        dl->AddRectFilled(ImVec2(origin.x, y0), ImVec2(origin.x + kKeyW - 1.0f, y1), key_col);
        dl->AddLine(ImVec2(origin.x, y1), ImVec2(origin.x + kKeyW, y1), IM_COL32(70, 76, 90, 255), 1.0f);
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
                                  IM_COL32(255, 255, 255, 7));
            }
        }
    }

    dl->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + kRulerH), IM_COL32(26, 30, 40, 255));
    if (hover_midi >= 0) {
        const std::string hl = midiName(hover_midi);
        dl->AddText(ImVec2(origin.x + 8.0f, origin.y + 5.0f), IM_COL32(240, 148, 196, 240), hl.c_str());
    }

    const int subdivs = (snap_idx_ == 2) ? 4 : (snap_idx_ == 1 || snap_idx_ == 3) ? 2 : 1;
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
                            IM_COL32(106, 120, 152, 255), 1.6f);
                char lbl[32];
                std::snprintf(lbl, sizeof(lbl), "%lld", static_cast<long long>(b / sig_num + 1));
                dl->AddText(ImVec2(x + 5.0f, origin.y + 4.0f), IM_COL32(226, 234, 248, 255), lbl);
            } else {
                dl->AddLine(ImVec2(x, origin.y + kRulerH * 0.55f), ImVec2(x, origin.y + size.y),
                            IM_COL32(60, 68, 86, 255), 1.0f);
                if (beat_px >= 38.0f) {
                    char blbl[32];
                    std::snprintf(blbl, sizeof(blbl), "%lld.%lld",
                                  static_cast<long long>(b / sig_num + 1),
                                  static_cast<long long>(b % sig_num + 1));
                    dl->AddText(ImVec2(x + 3.0f, origin.y + 6.0f), IM_COL32(138, 148, 170, 210), blbl);
                }
            }
        }

        if (subdivs > 1 && subdiv_px >= 9.0f) {
            for (int s = 1; s < subdivs; ++s) {
                const float sx = secToX(b_sec + beat_sec * (static_cast<double>(s) / static_cast<double>(subdivs)));
                if (sx >= origin.x + kKeyW && sx <= origin.x + size.x) {
                    const bool is_half = (subdivs == 4 && s == 2);
                    dl->AddLine(ImVec2(sx, origin.y + kRulerH), ImVec2(sx, origin.y + size.y),
                                is_half ? IM_COL32(46, 52, 66, 255) : IM_COL32(34, 38, 50, 255), 1.0f);
                }
            }
        }
    }
    dl->AddLine(ImVec2(origin.x, origin.y + kRulerH),
                ImVec2(origin.x + size.x, origin.y + kRulerH), IM_COL32(84, 92, 114, 255), 1.0f);

    // Ruler scrub
    if (hovered && mouse.x >= origin.x + kKeyW && mouse.y >= origin.y && mouse.y <= origin.y + kRulerH &&
        (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseDragging(ImGuiMouseButton_Left))) {
        const double t = snapSec(xToSec(mouse.x));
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

        const bool sel = (n.id == selected_note_id_);
        const ImU32 fill = sel ? IM_COL32(228, 92, 150, 240)
                         : is_mouse_over ? IM_COL32(204, 84, 138, 232)
                                         : IM_COL32(178, 70, 122, 220);
        // Subtle drop shadow
        dl->AddRectFilled(ImVec2(x0 + 1.0f, y0 + 2.0f), ImVec2(x1 + 1.0f, y1 + 2.0f), IM_COL32(6, 7, 10, 90), 4.0f);
        dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), fill, 4.0f);
        // Left accent stripe
        dl->AddRectFilled(ImVec2(x0, y0 + 1.0f), ImVec2(std::min(x1, x0 + 3.5f), y1 - 1.0f),
                          IM_COL32(255, 198, 224, 220), 2.0f);
        // Top highlight bevel
        dl->AddLine(ImVec2(x0 + 3.0f, y0 + 1.0f), ImVec2(std::max(x0 + 3.0f, x1 - 3.0f), y0 + 1.0f),
                    IM_COL32(255, 220, 238, 95), 1.0f);
        dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1),
                    sel ? IM_COL32(255, 244, 250, 255) : IM_COL32(235, 130, 178, 200), 4.0f, 0,
                    sel ? 1.8f : 1.0f);

        const bool show_handle = on_resize_edge || (note_drag_ == NoteDrag::Resize && drag_note_id_ == n.id);
        if (show_handle) {
            dl->AddRectFilled(ImVec2(std::max(x0, x1 - 4.0f), y0 + 1.0f),
                              ImVec2(x1, y1 - 1.0f), IM_COL32(255, 244, 250, 245), 2.0f);
        }

        dl->AddText(ImVec2(x0 + 6.0f, y0 + 1.0f), IM_COL32(255, 255, 255, 255), n.lyric.c_str());

        if (is_mouse_over) {
            if (on_resize_edge) hovered_resize_edge = true;
            else hovered_note_body = true;

            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                hit_note = true;
                selected_note_id_ = n.id;
                std::strncpy(lyric_buf_, n.lyric.c_str(), sizeof(lyric_buf_) - 1u);
                lyric_buf_[sizeof(lyric_buf_) - 1u] = '\0';
                lyric_edit_note_id_ = n.id;
                open_inline_lyric_popup_ = true;
            } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                hit_note = true;
                selected_note_id_ = n.id;
                drag_before_ = track.vocal;
                drag_note_id_ = n.id;
                drag_start_sec_ = xToSec(mouse.x);
                drag_orig_note_start_ = n.start_sec;
                drag_orig_note_dur_ = n.duration_sec;
                drag_orig_midi_ = n.midi_note;
                drag_start_mouse_y_ = mouse.y;
                note_drag_ = on_resize_edge ? NoteDrag::Resize : NoteDrag::Move;
            } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                hit_note = true;
                note_to_delete = n.id;
            }
        }
    }

    if (note_drag_ == NoteDrag::Resize || (note_drag_ == NoteDrag::None && hovered_resize_edge)) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    } else if (note_drag_ == NoteDrag::Move || (note_drag_ == NoteDrag::None && hovered_note_body)) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    if (note_to_delete != 0u) {
        auto before = track.vocal;
        auto after = track.vocal;
        after.notes.erase(std::remove_if(after.notes.begin(), after.notes.end(),
                                         [&](const auto& x) { return x.id == note_to_delete; }),
                          after.notes.end());
        if (selected_note_id_ == note_to_delete) selected_note_id_ = 0u;
        undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(
            project_, track.id, std::move(before), std::move(after), "Delete Vocal Note"));
    }

    // Phrase pitch curve overlay
    if (track.vocal.phrase_pitch_curve.size() >= 2u) {
        const auto& pc = track.vocal.phrase_pitch_curve;
        const auto* cur_sel = findSelNote();
        const double base_midi = cur_sel ? static_cast<double>(cur_sel->midi_note) : 69.0;
        for (std::size_t i = 1u; i < pc.size(); ++i) {
            const ImVec2 p0(secToX(pc[i - 1u].first), midiToY(base_midi + pc[i - 1u].second) + row_height_ * 0.5f);
            const ImVec2 p1(secToX(pc[i].first), midiToY(base_midi + pc[i].second) + row_height_ * 0.5f);
            dl->AddLine(p0, p1, IM_COL32(255, 214, 72, 235), 2.2f);
        }
    }

    dl->PopClipRect(); // end grid notes & pitch curve clip rect

    // Click empty area to add a vocal note
    if (in_grid && tool_ == Tool::SelectDraw && !hit_note &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        auto before = track.vocal;
        auto after = track.vocal;
        melovio::state::VocalNoteData nn;
        nn.id = project_.allocateId();
        nn.start_sec = snapFloor(xToSec(mouse.x));
        const double g = gridUnit();
        nn.duration_sec = (g > 0.05) ? g : (beat_sec * 0.5);
        nn.midi_note = yToMidi(mouse.y);
        nn.lyric = "ら";
        selected_note_id_ = nn.id;
        after.notes.push_back(std::move(nn));
        undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(
            project_, track.id, std::move(before), std::move(after), "Draw Vocal Note"));
    }

    // Pitch Pencil / Eraser interaction
    if (in_grid && (tool_ == Tool::PitchPencil || tool_ == Tool::PitchEraser) &&
        ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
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
    }

    // Handle active note drag
    if (note_drag_ != NoteDrag::None) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            for (auto& n : track.vocal.notes) {
                if (n.id == drag_note_id_) {
                    const double dt = xToSec(mouse.x) - drag_start_sec_;
                    if (note_drag_ == NoteDrag::Move) {
                        n.start_sec = snapSec(drag_orig_note_start_ + dt);
                        const int dm = static_cast<int>(std::round((drag_start_mouse_y_ - mouse.y) / row_height_));
                        n.midi_note = std::clamp(drag_orig_midi_ + dm, 36, 96);
                    } else {
                        n.duration_sec = std::max(0.05, snapSec(drag_orig_note_start_ + drag_orig_note_dur_ + dt) - n.start_sec);
                    }
                    break;
                }
            }
        } else {
            bool changed = false;
            for (const auto& n : track.vocal.notes) {
                if (n.id == drag_note_id_) {
                    changed = (std::fabs(n.start_sec - drag_orig_note_start_) > 1e-6) ||
                              (std::fabs(n.duration_sec - drag_orig_note_dur_) > 1e-6) ||
                              (n.midi_note != drag_orig_midi_);
                    break;
                }
            }
            if (changed) {
                auto after = track.vocal;
                undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(
                    project_, track.id, drag_before_, std::move(after),
                    (note_drag_ == NoteDrag::Move) ? "Move Vocal Note" : "Resize Vocal Note"));
            }
            note_drag_ = NoteDrag::None;
        }
    }

    // Playhead + ruler triangle cap
    const float ph_x = secToX(playhead_sec);
    if (ph_x >= origin.x + kKeyW && ph_x <= origin.x + size.x) {
        dl->AddLine(ImVec2(ph_x, origin.y), ImVec2(ph_x, origin.y + size.y),
                    IM_COL32(72, 232, 210, 240), 2.0f);
        dl->AddTriangleFilled(ImVec2(ph_x - 5.5f, origin.y),
                              ImVec2(ph_x + 5.5f, origin.y),
                              ImVec2(ph_x, origin.y + 9.0f),
                              IM_COL32(72, 232, 210, 255));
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
                if (n.id == selected_note_id_) n.lyric = lyric_buf_;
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

void VocalEditorView::renderExpressionLanesPanel(melovio::state::Track& track) {
    if (!ImGui::Begin("Vocal Expression Lanes")) {
        ImGui::End();
        return;
    }

    ImGui::SetNextItemWidth(180.0f);
    ImGui::Combo("Channel", &active_expr_channel_, kExprLabels, 13);
    ImGui::SameLine();
    if (ImGui::Button("Clear Lane")) {
        auto before = track.vocal;
        auto after = track.vocal;
        after.expr_lanes[static_cast<std::size_t>(active_expr_channel_)].clear();
        undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(
            project_, track.id, std::move(before), std::move(after), "Clear Expression Lane"));
    }
    ImGui::SameLine();
    ImGui::TextDisabled("Left-drag to draw continuous curve (-1.0 .. +1.0)");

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
    dl->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(16, 18, 24, 255));
    dl->AddLine(ImVec2(origin.x, mid_y), ImVec2(origin.x + size.x, mid_y), IM_COL32(55, 62, 78, 255), 1.0f);

    auto& lane = track.vocal.expr_lanes[static_cast<std::size_t>(active_expr_channel_)];
    if (hovered && ImGui::IsMouseDown(ImGuiMouseButton_Left) && mouse.x >= origin.x + 54.0f) {
        const double t = xToSec(mouse.x);
        const double val = std::clamp(1.0 - 2.0 * static_cast<double>(mouse.y - origin.y) / std::max(1.0f, size.y),
                                      -1.0, 1.0);
        lane.erase(std::remove_if(lane.begin(), lane.end(),
                                  [&](const auto& pt) { return std::fabs(pt.first - t) < 0.025; }),
                   lane.end());
        lane.push_back({t, val});
        std::sort(lane.begin(), lane.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        ++track.vocal.content_version;
    }

    for (std::size_t i = 1u; i < lane.size(); ++i) {
        const float x0 = secToX(lane[i - 1u].first);
        const float y0 = origin.y + static_cast<float>((1.0 - lane[i - 1u].second) * 0.5) * size.y;
        const float x1 = secToX(lane[i].first);
        const float y1 = origin.y + static_cast<float>((1.0 - lane[i].second) * 0.5) * size.y;
        dl->AddLine(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(78, 210, 232, 245), 2.0f);
    }

    dl->PopClipRect();
    ImGui::EndChild();
    ImGui::End();
}

void VocalEditorView::renderInspectorPanel(melovio::state::Track& track,
                                           VocalEditorActions& actions) {
    if (!ImGui::Begin("Voicebank & Persona Inspector")) {
        ImGui::End();
        return;
    }

    int gen_idx = std::clamp(track.vocal.vocal_generation, 1, 4) - 1;
    if (ImGui::Combo("Generation", &gen_idx, kGenNames, 4)) {
        auto before = track.vocal;
        auto after = track.vocal;
        after.vocal_generation = gen_idx + 1;
        after.persona_name = "Normal";
        if (after.vocal_generation == 1) {
            after.voice_id = "yune";
            after.external_voicebank_path.clear();
        } else if (after.vocal_generation == 2) {
            const auto v2b = availableV2VoiceIds();
            const bool found = std::find(v2b.begin(), v2b.end(), after.voice_id) != v2b.end();
            if (!found) after.voice_id = v2b.empty() ? "yune" : v2b.front();
            if (melovio::format::isWvbPath(after.external_voicebank_path)) after.external_voicebank_path.clear();
        } else if (after.vocal_generation == 3) {
            const auto v3b = melovio::format::availableV3VoiceIds();
            const bool found = std::find(v3b.begin(), v3b.end(), after.voice_id) != v3b.end();
            if (!found) after.voice_id = v3b.empty() ? "yune" : v3b.front();
            if (melovio::format::isWvbPath(after.external_voicebank_path)) after.external_voicebank_path.clear();
        } else {
            bool found = false;
            for (const char* vid : kV4Voices) {
                if (after.voice_id == vid) { found = true; break; }
            }
            if (!found) after.voice_id = "yune";
        }
        undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(
            project_, track.id, std::move(before), std::move(after), "Switch Yune Generation"));
    }

    const int gen = std::clamp(track.vocal.vocal_generation, 1, 4);

    if (gen == 1) {
        ImGui::TextDisabled("Voice: Classic Yune V1 (Single Formant Voice)");
    } else if (gen == 2) {
        const auto v2_ids = availableV2VoiceIds();
        if (ImGui::BeginCombo("Voicebank (V2)", track.vocal.voice_id.c_str())) {
            for (const auto& vid : v2_ids) {
                const bool sel = (track.vocal.voice_id == vid && track.vocal.external_voicebank_path.empty());
                if (ImGui::Selectable(vid.c_str(), sel)) {
                    auto before = track.vocal;
                    auto after = track.vocal;
                    after.voice_id = vid;
                    after.external_voicebank_path.clear();
                    undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(
                        project_, track.id, std::move(before), std::move(after), "Switch V2 Voice"));
                }
            }
            ImGui::EndCombo();
        }
    } else if (gen == 3) {
        const auto v3_ids = melovio::format::availableV3VoiceIds();
        if (ImGui::BeginCombo("Voicebank (V3)", track.vocal.voice_id.c_str())) {
            for (const auto& vid : v3_ids) {
                const bool sel = (track.vocal.voice_id == vid && track.vocal.external_voicebank_path.empty());
                if (ImGui::Selectable(vid.c_str(), sel)) {
                    auto before = track.vocal;
                    auto after = track.vocal;
                    after.voice_id = vid;
                    after.external_voicebank_path.clear();
                    undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(
                        project_, track.id, std::move(before), std::move(after), "Switch V3 Voice"));
                }
            }
            ImGui::EndCombo();
        }
    } else {
        if (ImGui::BeginCombo("Yune V4 Voice (.wvb)", track.vocal.voice_id.c_str())) {
            for (const char* vid : kV4Voices) {
                const bool sel = (track.vocal.voice_id == vid && track.vocal.external_voicebank_path.empty());
                if (ImGui::Selectable(vid, sel)) {
                    auto before = track.vocal;
                    auto after = track.vocal;
                    after.voice_id = vid;
                    after.external_voicebank_path.clear();
                    undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyVocalTrackCommand>(
                        project_, track.id, std::move(before), std::move(after), "Switch V4 Voice"));
                }
            }
            ImGui::EndCombo();
        }
        const std::string resolved_wvb =
            melovio::format::resolveV4VoicebankPath(track.vocal.voice_id, track.vocal.external_voicebank_path);
        if (!resolved_wvb.empty()) {
            ImGui::TextColored(ImVec4(0.45f, 0.88f, 0.62f, 1.0f), "WVB2 Ready: %s",
                               std::filesystem::path(resolved_wvb).filename().string().c_str());
        } else {
            ImGui::TextColored(ImVec4(0.95f, 0.72f, 0.30f, 1.0f),
                               "Missing %s.wvb (place in voicebanks/ or Load .wvb)",
                               track.vocal.voice_id.c_str());
        }
    }

    if (gen >= 2) {
        if (ImGui::Button("Load .wvb / .mvc / .wvc...")) {
            actions.request_load_voicebank = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Voicebank EULA")) {
            open_eula_modal_ = true;
        }
        if (!track.vocal.external_voicebank_path.empty()) {
            ImGui::TextWrapped("Bank: %s", track.vocal.external_voicebank_path.c_str());
            if (ImGui::SmallButton("Clear External Bank")) {
                track.vocal.external_voicebank_path.clear();
                ++track.vocal.content_version;
            }
        }
    }

    if (gen >= 2) {
        ImGui::Separator();
        ImGui::TextUnformatted("Expression & Persona");
        if (ImGui::SliderFloat("Natural", &track.vocal.natural_amount, 0.0f, 1.0f)) {
            ++track.vocal.content_version;
        }
        if (ImGui::Checkbox("Auto-Expression", &track.vocal.auto_expression)) {
            ++track.vocal.content_version;
        }
        if (ImGui::Checkbox("Humanize", &track.vocal.humanize_on)) {
            ++track.vocal.content_version;
        }

        std::vector<std::string> pnames;
        if (gen == 2) {
            pnames = findV2Builtin(track.vocal.voice_id).personas.names();
        } else {
            pnames = melovio::format::findBuiltinVoiceProfile(track.vocal.voice_id).personas.names();
        }
        if (ImGui::BeginCombo("Persona", track.vocal.persona_name.c_str())) {
            if (ImGui::Selectable("Normal", track.vocal.persona_name == "Normal")) {
                track.vocal.persona_name = "Normal";
                ++track.vocal.content_version;
            }
            for (const auto& pn : pnames) {
                if (ImGui::Selectable(pn.c_str(), track.vocal.persona_name == pn)) {
                    track.vocal.persona_name = pn;
                    ++track.vocal.content_version;
                }
            }
            ImGui::EndCombo();
        }
        if (track.vocal.persona_name != "Normal") {
            if (ImGui::SliderFloat("Persona Mix", &track.vocal.persona_amount, 0.0f, 1.0f)) {
                ++track.vocal.content_version;
            }
        }

        ImGui::Separator();
        ImGui::TextUnformatted("Vocal FX & MicModel");
        int fx_idx = 1;
        for (int i = 0; i < 5; ++i) {
            if (track.vocal.vocal_fx_preset == kVocalFxNames[i]) fx_idx = i;
        }
        if (ImGui::Combo("Vocal FX", &fx_idx, kVocalFxNames, 5)) {
            track.vocal.vocal_fx_preset = kVocalFxNames[fx_idx];
            ++track.vocal.content_version;
        }
        if (ImGui::SliderFloat("Proximity", &track.vocal.mic_proximity, 0.0f, 1.0f)) ++track.vocal.content_version;
        if (ImGui::SliderFloat("Mic Air", &track.vocal.mic_air, 0.0f, 1.0f)) ++track.vocal.content_version;
        if (ImGui::SliderFloat("De-Esser", &track.vocal.mic_de_ess, 0.0f, 1.0f)) ++track.vocal.content_version;
        if (ImGui::SliderFloat("Mouth Noise", &track.vocal.mic_mouth_noise, 0.0f, 1.0f)) ++track.vocal.content_version;
    }

    if (gen >= 3) {
        ImGui::Separator();
        ImGui::TextUnformatted(gen == 4 ? "Ensemble (V4)" : "Ensemble (V3)");
        if (ImGui::SliderInt("Doubles", &track.vocal.ensemble_doubles, 0, 2)) ++track.vocal.content_version;
        if (ImGui::SliderInt("Harmony (st)", &track.vocal.ensemble_harmony_semitones, -12, 12)) ++track.vocal.content_version;
        if (track.vocal.ensemble_harmony_semitones != 0) {
            if (ImGui::SliderFloat("Harmony Gain", &track.vocal.ensemble_harmony_gain, 0.1f, 1.0f)) ++track.vocal.content_version;
        }
    }

    if (!track.vocal.last_diagnostics.empty()) {
        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.95f, 0.65f, 0.28f, 1.0f), "Diagnostics (%zu):",
                           track.vocal.last_diagnostics.size());
        for (const auto& d : track.vocal.last_diagnostics) {
            ImGui::BulletText("%s", d.c_str());
        }
    }

    renderVoicebankEulaModal("Voicebank EULA (Vocal Editor)", open_eula_modal_, cached_eula_text_);

    ImGui::End();
}

} // namespace melovio::ui

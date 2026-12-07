#include "MidiEditorView.hpp"

#include "../state/ProjectCommands.hpp"
#include <wauvio/ext/tools/instrument_catalog.hpp>

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace melovio::ui {

namespace {
constexpr const char* kSnapNames[4] = {"1/4", "1/8", "1/16", "Off"};

bool isBlackKey(int midi) noexcept {
    const int n = midi % 12;
    return n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
}

std::string midiNoteName(int midi) {
    static constexpr const char* kNotes[12] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    return std::string(kNotes[midi % 12]) + std::to_string((midi / 12) - 1);
}

const std::vector<std::string>& allInstrumentNames() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> v;
#define MELOVIO_NAME_ONLY(fam, cls, base) v.emplace_back(#cls);
        WAUVIO_CLASS_CATALOG(MELOVIO_NAME_ONLY)
#undef MELOVIO_NAME_ONLY
        return v;
    }();
    return names;
}
} // namespace

MidiEditorView::MidiEditorView(melovio::state::Project& project,
                               melovio::state::UndoStack& undo_stack,
                               melovio::engine::EngineBridge& engine,
                               melovio::engine::MidiRenderWorker& midi_worker)
    : project_(project)
    , undo_stack_(undo_stack)
    , engine_(engine)
    , midi_worker_(midi_worker) {}

melovio::state::Track* MidiEditorView::resolveActiveMidiTrack() {
    if (auto* t = project_.findTrack(active_track_id_)) {
        if (t->type == melovio::state::TrackType::Midi) return t;
    }
    if (auto* t = project_.findTrack(project_.selected_track_id)) {
        if (t->type == melovio::state::TrackType::Midi) {
            active_track_id_ = t->id;
            return t;
        }
    }
    for (auto& t : project_.tracks) {
        if (t.type == melovio::state::TrackType::Midi) {
            active_track_id_ = t.id;
            return &t;
        }
    }
    return nullptr;
}

void MidiEditorView::deleteSelectedNote() {
    if (selected_note_id_ == 0u) return;
    auto* tr = resolveActiveMidiTrack();
    if (!tr) return;
    auto before = tr->midi;
    auto after = tr->midi;
    const auto old_sz = after.notes.size();
    after.notes.erase(std::remove_if(after.notes.begin(), after.notes.end(),
                                     [&](const auto& n) { return n.id == selected_note_id_; }),
                      after.notes.end());
    if (after.notes.size() != old_sz) {
        selected_note_id_ = 0u;
        undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyMidiTrackCommand>(
            project_, tr->id, std::move(before), std::move(after), "Delete MIDI Note"));
    }
}

MidiEditorActions MidiEditorView::render() {
    MidiEditorActions actions{};
    if (!ImGui::Begin("MIDI Piano Roll")) {
        ImGui::End();
        return actions;
    }

    auto* tr = resolveActiveMidiTrack();
    if (!tr) {
        ImGui::TextDisabled("No MIDI track in project yet.");
        if (ImGui::Button("+ Create MIDI Instrument Track")) {
            auto cmd = std::make_unique<melovio::state::AddTrackCommand>(
                project_, melovio::state::TrackType::Midi, "AcousticGrandPiano");
            active_track_id_ = cmd->createdTrackId();
            undo_stack_.pushAndExecute(std::move(cmd));
        }
        ImGui::SameLine();
        if (ImGui::Button("Import .mid...")) actions.request_import_midi = true;
        ImGui::End();
        return actions;
    }

    const auto& tel = engine_.telemetry();
    const std::uint32_t sr = std::max<std::uint32_t>(1u, tel.sample_rate.load(std::memory_order_relaxed));
    const double bpm = std::clamp(tel.bpm.load(std::memory_order_relaxed), 20.0, 999.0);
    const int sig_num = std::max(1, tel.time_sig_num.load(std::memory_order_relaxed));
    const int sig_den = std::max(1, tel.time_sig_den.load(std::memory_order_relaxed));
    const bool playing = tel.is_playing.load(std::memory_order_relaxed);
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
    auto snapRound = [&](double s) -> double {
        if (s < 0.0) s = 0.0;
        const double g = gridUnit();
        return (g > 1e-6) ? std::max(0.0, std::round(s / g) * g) : s;
    };

    // ---- Top Toolbar ----
    ImGui::SetNextItemWidth(124.0f);
    if (ImGui::BeginCombo("##MidiTrackSel", tr->name.c_str())) {
        for (const auto& t : project_.tracks) {
            if (t.type != melovio::state::TrackType::Midi) continue;
            if (ImGui::Selectable(t.name.c_str(), t.id == tr->id)) active_track_id_ = t.id;
        }
        ImGui::EndCombo();
    }

    ImGui::SameLine();
    ImGui::SetNextItemWidth(150.0f);
    if (ImGui::BeginCombo("Instrument", tr->midi.instrument_name.c_str())) {
        for (const auto& nm : allInstrumentNames()) {
            if (ImGui::Selectable(nm.c_str(), tr->midi.instrument_name == nm)) {
                auto before = tr->midi;
                auto after = tr->midi;
                after.instrument_name = nm;
                after.sf2_path.clear();
                undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyMidiTrackCommand>(
                    project_, tr->id, std::move(before), std::move(after), "Change Instrument"));
            }
        }
        ImGui::EndCombo();
    }

    ImGui::SameLine();
    ImGui::SetNextItemWidth(64.0f);
    ImGui::Combo("Snap", &snap_idx_, kSnapNames, 4);

    ImGui::SameLine();
    if (ImGui::Button("Add Demo Chords")) {
        auto before = tr->midi;
        auto after = tr->midi;
        static constexpr int kChords[4][3] = {{60,64,67}, {65,69,72}, {67,71,74}, {60,64,67}};
        for (int b = 0; b < 4; ++b) {
            for (int k = 0; k < 3; ++k) {
                melovio::state::MidiNoteData n;
                n.id = project_.allocateId();
                n.start_sec = b * beat_sec * 2.0;
                n.duration_sec = beat_sec * 1.85;
                n.midi_note = kChords[b][k];
                n.velocity = 0.78f;
                after.notes.push_back(n);
            }
        }
        undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyMidiTrackCommand>(
            project_, tr->id, std::move(before), std::move(after), "Add Demo Chords"));
    }

    ImGui::SameLine();
    ImGui::BeginDisabled(selected_note_id_ == 0u);
    if (ImGui::Button("Delete Note")) deleteSelectedNote();
    ImGui::EndDisabled();

    ImGui::SameLine();
    if (ImGui::Button("Import .mid")) actions.request_import_midi = true;
    ImGui::SameLine();
    if (ImGui::Button("Export .mid")) actions.request_export_midi = true;

    ImGui::SameLine();
    if (midi_worker_.isTrackRendering(tr->id)) {
        ImGui::TextColored(ImVec4(0.95f, 0.78f, 0.28f, 1.0f), "Rendering...");
    } else {
        ImGui::TextColored(ImVec4(0.36f, 0.86f, 0.65f, 1.0f), "Ready | %zu notes", tr->midi.notes.size());
    }

    ImGui::Separator();

    // ---- Piano Roll Canvas ----
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("##MidiPR", avail, true,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 size = ImGui::GetContentRegionAvail();
    ImGui::InvisibleButton("##MidiPRInteract", size,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                           ImGuiButtonFlags_MouseButtonMiddle);

    const bool hovered = ImGui::IsItemHovered();
    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 mouse = io.MousePos;
    constexpr float kKeyW = 58.0f;
    constexpr float kRulerH = 26.0f;

    auto secToX = [&](double s) -> float {
        return origin.x + kKeyW + static_cast<float>((s - scroll_sec_) * pixels_per_sec_);
    };
    auto xToSec = [&](float x) -> double {
        return std::max(0.0, scroll_sec_ + static_cast<double>(x - (origin.x + kKeyW)) / pixels_per_sec_);
    };
    auto midiToY = [&](int m) -> float {
        return origin.y + kRulerH + static_cast<float>(top_midi_ - m) * row_height_;
    };
    auto yToMidi = [&](float y) -> int {
        return std::clamp(top_midi_ - static_cast<int>(std::floor((y - (origin.y + kRulerH)) / row_height_)),
                          bottom_midi_, top_midi_);
    };

    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("MELOVIO_SFX")) {
            actions.dropped_sfx_id = std::string(static_cast<const char*>(payload->Data));
            actions.dropped_sfx_sec = snapFloor(xToSec(mouse.x));
        }
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("MELOVIO_INST")) {
            const std::string inst_name(static_cast<const char*>(payload->Data));
            auto before = tr->midi;
            auto after = tr->midi;
            after.instrument_name = inst_name;
            after.sf2_path.clear();
            tr->name = inst_name;
            undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyMidiTrackCommand>(
                project_, tr->id, std::move(before), std::move(after), "Drop Instrument"));
        }
        ImGui::EndDragDropTarget();
    }

    if (playing && project_.follow_playhead) {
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
            scroll_sec_ = std::max(0.0, scroll_sec_ - static_cast<double>(io.MouseWheel * 55.0) / pixels_per_sec_);
        } else {
            top_midi_ = std::clamp(top_midi_ + (io.MouseWheel > 0.0f ? 2 : -2), 56, 108);
            bottom_midi_ = top_midi_ - 40;
        }
    }
    if (hovered && io.MouseWheelH != 0.0f) {
        scroll_sec_ = std::max(0.0, scroll_sec_ - static_cast<double>(io.MouseWheelH * 55.0) / pixels_per_sec_);
    }
    if (hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
        scroll_sec_ = std::max(0.0, scroll_sec_ - static_cast<double>(io.MouseDelta.x) / pixels_per_sec_);
    }

    const bool in_grid = hovered && mouse.x >= origin.x + kKeyW && mouse.y >= origin.y + kRulerH;
    const int hover_midi = (hovered && mouse.y >= origin.y + kRulerH) ? yToMidi(mouse.y) : -1;

    dl->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
    dl->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(17, 19, 25, 255));

    // Piano rows
    for (int m = top_midi_; m >= bottom_midi_; --m) {
        const float y0 = midiToY(m);
        const float y1 = y0 + row_height_;
        if (y0 > origin.y + size.y) break;
        const bool bk = isBlackKey(m);
        const bool is_hov_row = (m == hover_midi);
        dl->AddRectFilled(ImVec2(origin.x + kKeyW, y0), ImVec2(origin.x + size.x, y1),
                          is_hov_row ? IM_COL32(42, 48, 64, 255)
                                     : (bk ? IM_COL32(20, 22, 29, 255) : IM_COL32(28, 31, 40, 255)));
        dl->AddLine(ImVec2(origin.x + kKeyW, y1), ImVec2(origin.x + size.x, y1),
                    (m % 12 == 0) ? IM_COL32(66, 74, 96, 255) : IM_COL32(36, 40, 52, 255), 1.0f);

        const ImU32 key_col = is_hov_row
            ? (bk ? IM_COL32(68, 84, 114, 255) : IM_COL32(172, 222, 240, 255))
            : (bk ? IM_COL32(26, 28, 36, 255) : IM_COL32(222, 226, 236, 255));
        dl->AddRectFilled(ImVec2(origin.x, y0), ImVec2(origin.x + kKeyW - 1.0f, y1), key_col);
        dl->AddLine(ImVec2(origin.x, y1), ImVec2(origin.x + kKeyW, y1), IM_COL32(70, 76, 90, 255), 1.0f);
        if (m % 12 == 0 || is_hov_row) {
            const std::string lbl = midiNoteName(m);
            dl->AddText(ImVec2(origin.x + 6.0f, y0 + 1.0f),
                        (bk && !is_hov_row) ? IM_COL32(210, 218, 232, 255) : IM_COL32(22, 26, 34, 255),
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
        const std::string hl = midiNoteName(hover_midi);
        dl->AddText(ImVec2(origin.x + 8.0f, origin.y + 5.0f), IM_COL32(118, 224, 214, 240), hl.c_str());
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
        const double t = snapRound(xToSec(mouse.x));
        engine_.seekSamples(static_cast<std::uint64_t>(std::llround(t * static_cast<double>(sr))));
    }

    // Render MIDI notes clipped strictly to the grid (never overlapping the piano keyboard or ruler)
    dl->PushClipRect(ImVec2(origin.x + kKeyW, origin.y + kRulerH),
                     ImVec2(origin.x + size.x, origin.y + size.y), true);
    bool hit_note = false;
    bool hovered_resize_edge = false;
    bool hovered_note_body = false;
    std::uint64_t to_delete = 0u;

    for (const auto& n : tr->midi.notes) {
        const float x0 = secToX(n.start_sec);
        const float x1 = secToX(n.start_sec + n.duration_sec);
        const float y0 = midiToY(n.midi_note) + 1.0f;
        const float y1 = y0 + row_height_ - 2.0f;
        if (x1 < origin.x + kKeyW || x0 > origin.x + size.x) continue;

        const float resize_x0 = std::max(x0 + 4.0f, x1 - 8.0f);
        const bool is_mouse_over = in_grid && mouse.x >= x0 && mouse.x <= x1 && mouse.y >= y0 && mouse.y <= y1;
        const bool on_resize_edge = is_mouse_over && (mouse.x >= resize_x0);

        const bool sel = (n.id == selected_note_id_);
        const ImU32 fill = sel ? IM_COL32(246, 166, 56, 240)
                         : is_mouse_over ? IM_COL32(226, 152, 54, 230)
                                         : IM_COL32(204, 134, 44, 215);
        dl->AddRectFilled(ImVec2(x0 + 1.0f, y0 + 2.0f), ImVec2(x1 + 1.0f, y1 + 2.0f), IM_COL32(6, 7, 10, 90), 4.0f);
        dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), fill, 4.0f);
        dl->AddRectFilled(ImVec2(x0, y0 + 1.0f), ImVec2(std::min(x1, x0 + 3.5f), y1 - 1.0f),
                          IM_COL32(255, 236, 178, 220), 2.0f);
        dl->AddLine(ImVec2(x0 + 3.0f, y0 + 1.0f), ImVec2(std::max(x0 + 3.0f, x1 - 3.0f), y0 + 1.0f),
                    IM_COL32(255, 244, 210, 95), 1.0f);
        dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1),
                    sel ? IM_COL32(255, 250, 232, 255) : IM_COL32(245, 190, 96, 200), 4.0f, 0,
                    sel ? 1.8f : 1.0f);

        // Highlight right-edge extend handle when hovered or actively resizing this note
        const bool show_handle = on_resize_edge || (drag_ == Drag::Resize && drag_note_id_ == n.id);
        if (show_handle) {
            dl->AddRectFilled(ImVec2(std::max(x0, x1 - 4.0f), y0 + 1.0f),
                              ImVec2(x1, y1 - 1.0f), IM_COL32(255, 252, 235, 245), 2.0f);
        }

        const std::string nn = midiNoteName(n.midi_note);
        if (x1 - x0 > 26.0f) {
            dl->AddText(ImVec2(x0 + 5.0f, y0 + 1.0f), IM_COL32(24, 18, 10, 255), nn.c_str());
        }

        if (is_mouse_over) {
            if (on_resize_edge) hovered_resize_edge = true;
            else hovered_note_body = true;

            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                hit_note = true;
                selected_note_id_ = n.id;
                drag_before_ = tr->midi;
                drag_note_id_ = n.id;
                drag_start_sec_ = xToSec(mouse.x);
                drag_orig_start_ = n.start_sec;
                drag_orig_dur_ = n.duration_sec;
                drag_orig_midi_ = n.midi_note;
                drag_start_y_ = mouse.y;
                drag_ = on_resize_edge ? Drag::Resize : Drag::Move;
            } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                hit_note = true;
                to_delete = n.id;
            }
        }
    }

    dl->PopClipRect(); // end grid notes clip rect

    // Apply unmistakable mouse cursor for extend vs move
    if (drag_ == Drag::Resize || (drag_ == Drag::None && hovered_resize_edge)) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    } else if (drag_ == Drag::Move || (drag_ == Drag::None && hovered_note_body)) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    if (to_delete != 0u) {
        selected_note_id_ = to_delete;
        deleteSelectedNote();
    }

    // Draw new MIDI note on empty grid cell
    if (in_grid && !hit_note && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        auto before = tr->midi;
        auto after = tr->midi;
        melovio::state::MidiNoteData nn;
        nn.id = project_.allocateId();
        nn.start_sec = snapFloor(xToSec(mouse.x));
        const double g = gridUnit();
        nn.duration_sec = (g > 0.05) ? g : (beat_sec * 0.5);
        nn.midi_note = yToMidi(mouse.y);
        nn.velocity = 0.8f;
        selected_note_id_ = nn.id;
        after.notes.push_back(nn);
        undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyMidiTrackCommand>(
            project_, tr->id, std::move(before), std::move(after), "Draw MIDI Note"));
    }

    // Drag move/resize
    if (drag_ != Drag::None) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            for (auto& n : tr->midi.notes) {
                if (n.id == drag_note_id_) {
                    const double dt = xToSec(mouse.x) - drag_start_sec_;
                    if (drag_ == Drag::Move) {
                        n.start_sec = snapRound(drag_orig_start_ + dt);
                        const int dm = static_cast<int>(std::round((drag_start_y_ - mouse.y) / row_height_));
                        n.midi_note = std::clamp(drag_orig_midi_ + dm, 21, 108);
                    } else {
                        n.duration_sec = std::max(0.05, snapRound(drag_orig_start_ + drag_orig_dur_ + dt) - n.start_sec);
                    }
                    break;
                }
            }
        } else {
            bool changed = false;
            for (const auto& n : tr->midi.notes) {
                if (n.id == drag_note_id_) {
                    changed = (std::fabs(n.start_sec - drag_orig_start_) > 1e-6) ||
                              (std::fabs(n.duration_sec - drag_orig_dur_) > 1e-6) ||
                              (n.midi_note != drag_orig_midi_);
                    break;
                }
            }
            if (changed) {
                auto after = tr->midi;
                undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyMidiTrackCommand>(
                    project_, tr->id, drag_before_, std::move(after),
                    (drag_ == Drag::Move) ? "Move MIDI Note" : "Resize MIDI Note"));
            }
            drag_ = Drag::None;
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
    ImGui::EndChild();
    ImGui::End();
    return actions;
}

} // namespace melovio::ui

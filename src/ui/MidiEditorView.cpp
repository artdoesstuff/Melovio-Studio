#include "MidiEditorView.hpp"
#include "../app/Skin.hpp"

#include "Widgets.hpp"

#include <wauvio/ext.hpp>

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace melovio::ui {

namespace {
using Hand = NoteHand<melovio::state::MidiNoteData>;

constexpr double kMinZoom = 8.0, kMaxZoom = 1600.0;      // pixels per second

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
        for (const auto& e : melovio::engine::instrumentCatalog()) v.emplace_back(e.title);
        return v;
    }();
    return names;
}
} // namespace

MidiEditorView::MidiEditorView(melovio::app::Studio& studio, melovio::engine::MidiRenderWorker& midi_worker)
    : studio_(studio)
    , project_(studio.project)
    , undo_stack_(studio.undo)
    , engine_(studio.engine)
    , midi_worker_(midi_worker) {}

melovio::state::Track* MidiEditorView::resolveActiveMidiTrack() {
    // The track that is chosen elsewhere is the one that is shown here.
    if (const auto id = project_.selected_track_id; id != seen_selected_) {
        seen_selected_ = id;
        if (const auto* t = project_.findTrack(id); t && t->type == melovio::state::TrackType::Midi && id != active_track_id_) setActiveTrack(id);
    }
    if (auto* t = project_.findTrack(active_track_id_)) {
        if (t->type == melovio::state::TrackType::Midi) return t;
    }
    if (auto* t = project_.findTrack(project_.selected_track_id)) {
        if (t->type == melovio::state::TrackType::Midi) {
            setActiveTrack(t->id);
            return t;
        }
    }
    for (auto& t : project_.tracks) {
        if (t.type == melovio::state::TrackType::Midi) {
            setActiveTrack(t.id);
            return &t;
        }
    }
    return nullptr;
}

void MidiEditorView::notesChanged(melovio::state::Track& t, std::vector<melovio::state::MidiNoteData> before, const char* what) {
    auto was = t.midi;
    was.notes = std::move(before);
    undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyMidiTrackCommand>(project_, t.id, std::move(was), t.midi, what));
}

void MidiEditorView::act(Act a) {
    auto* t = resolveActiveMidiTrack();
    if (!t) return;
    auto before = t->midi.notes;
    const char* what = hand_.act(a, t->midi.notes, project_, Grid(project_.bpm, project_.time_sig_num, project_.time_sig_den, snap_), studio_.playheadSec(), 0, 127);
    if (!what) return;
    notesChanged(*t, std::move(before), what);
    if (a >= Act::Up && a <= Act::OctaveDown)
        for (const auto& n : t->midi.notes) if (n.id == hand_.main()) hear(*t, n);
}

void MidiEditorView::hear(const melovio::state::Track& t, melovio::state::MidiNoteData n) {
    n.start_sec = 0.0;
    n.duration_sec = std::clamp(n.duration_sec, 0.15, 0.6);
    auto midi = t.midi;
    midi.notes = {std::move(n)};
    studio_.hear([midi = std::move(midi), sr = static_cast<std::uint32_t>(std::max(8000, studio_.sampleRate()))] {
        return melovio::engine::MidiRenderWorker::renderTrackSync(0u, midi, sr).asset;
    });
}

MidiEditorActions MidiEditorView::render() {
    MidiEditorActions actions{};
    if (!ImGui::Begin("Piano Roll###MIDI Piano Roll")) {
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
    const Grid grid(project_.bpm, project_.time_sig_num, project_.time_sig_den, snap_);
    const double beat_sec = grid.beat;
    const int sig_num = grid.beats;
    const bool playing = tel.is_playing.load(std::memory_order_relaxed);
    const double playhead_sec =
        static_cast<double>(tel.playhead_samples.load(std::memory_order_relaxed)) / static_cast<double>(sr);

    hand_.tidy(tr->midi.notes);

    // ---- Top Toolbar ----
    ImGui::SetNextItemWidth(124.0f);
    if (ImGui::BeginCombo("##MidiTrackSel", tr->name.c_str())) {
        for (const auto& t : project_.tracks) {
            if (t.type != melovio::state::TrackType::Midi) continue;
            if (ImGui::Selectable((t.name + "##" + std::to_string(t.id)).c_str(), t.id == tr->id)) project_.selected_track_id = t.id;   // two tracks can have the same name
        }
        ImGui::EndCombo();
    }

    ImGui::SameLine();
    snapCombo(snap_);
    ImGui::SameLine();
    const double grid_w = std::max(100.0, static_cast<double>(ImGui::GetWindowWidth()) - 90.0);
    if (zoomButtons(pixels_per_sec_, scroll_sec_, grid_w, kMinZoom, kMaxZoom)) fit_ = true;
    ImGui::SameLine();
    ImGui::Checkbox("Hear notes", &studio_.hear_notes);
    hint("Plays a note when you add it, click it or move it up or down");

    ImGui::SameLine();
    ImGui::BeginDisabled(!tr->midi.notes.empty());
    if (ImGui::Button("Demo")) {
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
        fit_ = true;
    }
    ImGui::EndDisabled();
    hint("A few chords to try things with, for a track that is still empty");

    ImGui::SameLine();
    ImGui::BeginDisabled(hand_.count() == 0u);
    if (ImGui::Button("Delete")) act(Act::Delete);
    hint("Deletes the selected notes (Delete)");
    ImGui::EndDisabled();

    ImGui::SameLine();
    if (ImGui::Button("Import .mid")) actions.request_import_midi = true;
    ImGui::SameLine();
    if (ImGui::Button("Export .mid")) actions.request_export_midi = true;

    flow("1000 notes, 1000 selected");
    if (midi_worker_.isTrackRendering(tr->id)) {
        ImGui::TextColored(skin4(0.95f, 0.78f, 0.28f, 1.0f), "Rendering...");
    } else {
        ImGui::TextColored(skin4(0.36f, 0.86f, 0.65f, 1.0f), hand_.count() > 1u ? "%zu notes, %zu selected" : "%zu notes", tr->midi.notes.size(), hand_.count());
    }

    ImGui::Separator();

    // ---- Piano Roll Canvas ----
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("##MidiPR", avail, true,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 size(ImGui::GetContentRegionAvail().x, std::max(40.0f, ImGui::GetContentRegionAvail().y - kScrollBarH));
    constexpr float kKeyW = 58.0f;
    double song_end = 0.0;
    for (const auto& n : tr->midi.notes) song_end = std::max(song_end, n.start_sec + n.duration_sec);
    timeScrollBar("##scroll", pixels_per_sec_, scroll_sec_, song_end, origin.x + kKeyW, origin.x + size.x, origin.y + size.y);
    ImGui::InvisibleButton("##MidiPRInteract", size,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                           ImGuiButtonFlags_MouseButtonMiddle);

    const bool hovered = ImGui::IsItemHovered();
    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 mouse = io.MousePos;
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

    // Show all notes: the whole time, and their middle pitch in the middle.
    // What shows everything still does when the window gets another size.
    const std::array<double, 3> view{pixels_per_sec_, scroll_sec_, static_cast<double>(top_midi_)};
    if (size.x != fitted_size_.x || size.y != fitted_size_.y) fit_ = fit_ || view == fitted_;
    if (fit_ && size.x > kKeyW) {
        fit_ = false;
        double end = 0.0;
        int lo = 127, hi = 0;
        for (const auto& n : tr->midi.notes) { end = std::max(end, n.start_sec + n.duration_sec); lo = std::min(lo, n.midi_note); hi = std::max(hi, n.midi_note); }
        if (hi >= lo) {
            showRange(pixels_per_sec_, scroll_sec_, static_cast<double>(size.x - kKeyW), 0.0, std::max(end, grid.beat * grid.beats * 2.0), kMinZoom, kMaxZoom);
            const int rows = std::max(1, static_cast<int>((size.y - kRulerH) / row_height_));
            top_midi_ = std::clamp((lo + hi + rows) / 2, std::min(127, rows), 127);
        }
        fitted_ = {pixels_per_sec_, scroll_sec_, static_cast<double>(top_midi_)};
        fitted_size_ = size;
    }
    bottom_midi_ = std::max(0, top_midi_ - static_cast<int>((size.y - kRulerH) / row_height_) - 1);

    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("MELOVIO_SFX")) {
            actions.dropped_sfx_id = std::string(static_cast<const char*>(payload->Data));
            actions.dropped_sfx_sec = grid.floor(xToSec(mouse.x));
        }
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("MELOVIO_INST")) {
            const std::string inst_name(static_cast<const char*>(payload->Data));
            studio_.editMidi(*tr, "Change Instrument", [&](MidiData& m) {
                m.source = melovio::state::MidiSource::Named;
                m.instrument_name = inst_name;
            });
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
            const double at = xToSec(mouse.x);
            pixels_per_sec_ = std::clamp(pixels_per_sec_ * f, kMinZoom, kMaxZoom);
            scroll_sec_ = std::max(0.0, at - static_cast<double>(mouse.x - origin.x - kKeyW) / pixels_per_sec_);
        } else if (io.KeyShift) {
            scroll_sec_ = std::max(0.0, scroll_sec_ - static_cast<double>(io.MouseWheel * 55.0) / pixels_per_sec_);
        } else {
            top_midi_ = std::clamp(top_midi_ + (io.MouseWheel > 0.0f ? 2 : -2), std::min(127, static_cast<int>((size.y - kRulerH) / row_height_)), 127);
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
    dl->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), skin32(17, 19, 25, 255));

    // Piano rows
    for (int m = top_midi_; m >= bottom_midi_; --m) {
        const float y0 = midiToY(m);
        const float y1 = y0 + row_height_;
        if (y0 > origin.y + size.y) break;
        const bool bk = isBlackKey(m);
        const bool is_hov_row = (m == hover_midi);
        dl->AddRectFilled(ImVec2(origin.x + kKeyW, y0), ImVec2(origin.x + size.x, y1),
                          is_hov_row ? skin32(42, 48, 64, 255)
                                     : (bk ? skin32(20, 22, 29, 255) : skin32(28, 31, 40, 255)));
        dl->AddLine(ImVec2(origin.x + kKeyW, y1), ImVec2(origin.x + size.x, y1),
                    (m % 12 == 0) ? skin32(66, 74, 96, 255) : skin32(36, 40, 52, 255), 1.0f);

        const ImU32 key_col = is_hov_row
            ? (bk ? IM_COL32(68, 84, 114, 255) : IM_COL32(172, 222, 240, 255))
            : (bk ? IM_COL32(26, 28, 36, 255) : IM_COL32(222, 226, 236, 255));
        dl->AddRectFilled(ImVec2(origin.x, y0), ImVec2(origin.x + kKeyW - 1.0f, y1), key_col);
        dl->AddLine(ImVec2(origin.x, y1), ImVec2(origin.x + kKeyW, y1), skin32(70, 76, 90, 255), 1.0f);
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
                                  skin32(255, 255, 255, 7));
            }
        }
    }

    dl->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + kRulerH), skin32(26, 30, 40, 255));
    if (hover_midi >= 0) {
        const std::string hl = midiNoteName(hover_midi);
        dl->AddText(ImVec2(origin.x + 8.0f, origin.y + 5.0f), skin32(118, 224, 214, 240), hl.c_str());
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

    // The keys at the left play
    if (hovered && mouse.x < origin.x + kKeyW && hover_midi >= 0 && ImGui::IsMouseDown(ImGuiMouseButton_Left) && hover_midi != key_down_) {
        key_down_ = hover_midi;
        melovio::state::MidiNoteData n;
        n.midi_note = hover_midi;
        hear(*tr, n);
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) key_down_ = -1;

    // Ruler scrub
    if (hovered && !on_loop && hand_.drag() == Hand::Drag::None && mouse.x >= origin.x + kKeyW && mouse.y >= origin.y && mouse.y <= origin.y + kRulerH &&
        (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseDragging(ImGuiMouseButton_Left))) {
        const double t = grid.round(xToSec(mouse.x));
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

        const bool sel = hand_.has(n.id);
        const ImU32 fill = sel ? skin32(246, 166, 56, 240)
                         : is_mouse_over ? skin32(226, 152, 54, 230)
                                         : skin32(204, 134, 44, 215);
        dl->AddRectFilled(ImVec2(x0 + 1.0f, y0 + 2.0f), ImVec2(x1 + 1.0f, y1 + 2.0f), skin32(6, 7, 10, 90), 4.0f);
        dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), fill, 4.0f);
        dl->AddRectFilled(ImVec2(x0, y0 + 1.0f), ImVec2(std::min(x1, x0 + 3.5f), y1 - 1.0f),
                          skin32(255, 236, 178, 220), 2.0f);
        dl->AddLine(ImVec2(x0 + 3.0f, y0 + 1.0f), ImVec2(std::max(x0 + 3.0f, x1 - 3.0f), y0 + 1.0f),
                    skin32(255, 244, 210, 95), 1.0f);
        dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1),
                    sel ? skin32(255, 250, 232, 255) : skin32(245, 190, 96, 200), 4.0f, 0,
                    sel ? 1.8f : 1.0f);

        // Highlight right-edge extend handle when hovered or actively resizing this note
        const bool show_handle = on_resize_edge || (hand_.drag() == Hand::Drag::Resize && sel);
        if (show_handle) {
            dl->AddRectFilled(ImVec2(std::max(x0, x1 - 4.0f), y0 + 1.0f),
                              ImVec2(x1, y1 - 1.0f), skin32(255, 252, 235, 245), 2.0f);
        }

        const std::string nn = midiNoteName(n.midi_note);
        if (x1 - x0 > 26.0f) {
            dl->AddText(ImVec2(x0 + 5.0f, y0 + 1.0f), skin32(24, 18, 10, 255), nn.c_str());
        }

        if (is_mouse_over) {
            if (on_resize_edge) hovered_resize_edge = true;
            else hovered_note_body = true;

            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                hit_note = true;
                if (!hand_.has(n.id)) hear(*tr, n);
                hand_.grab(tr->midi.notes, n, on_resize_edge, xToSec(mouse.x), yToMidi(mouse.y), io.KeyCtrl || io.KeyShift);
            } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                hit_note = true;
                to_delete = n.id;
            }
        }
    }

    if (tr->midi.notes.empty())
        emptyState(ImVec2(origin.x + kKeyW, origin.y + kRulerH), ImVec2(origin.x + size.x, origin.y + size.y), "No notes yet",
                   "Click to add a note, and keep the button down to make it longer. Or drop a MIDI file here.");

    dl->PopClipRect(); // end grid notes clip rect

    // Apply unmistakable mouse cursor for extend vs move
    if (hand_.drag() == Hand::Drag::Resize || (hand_.drag() == Hand::Drag::None && hovered_resize_edge)) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    } else if (hand_.drag() == Hand::Drag::Move || (hand_.drag() == Hand::Drag::None && hovered_note_body)) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    if (to_delete != 0u) {
        if (!hand_.has(to_delete)) hand_.only(to_delete);
        act(Act::Delete);
    }

    // An empty place: a click adds a note, and with Shift or Ctrl a box selects notes
    if (in_grid && !hit_note && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (io.KeyShift || io.KeyCtrl) {
            hand_.box(xToSec(mouse.x), yToMidi(mouse.y), true);
        } else {
            auto before = tr->midi.notes;
            melovio::state::MidiNoteData nn;
            nn.id = project_.allocateId();
            nn.start_sec = grid.floor(xToSec(mouse.x));
            nn.duration_sec = (grid.unit > 0.05) ? grid.unit : (beat_sec * 0.5);
            nn.midi_note = yToMidi(mouse.y);
            hand_.grabNew(std::move(before), nn, xToSec(mouse.x), nn.midi_note);
            hear(*tr, nn);
            tr->midi.notes.push_back(std::move(nn));
        }
    }

    // Dragging
    if (hand_.drag() != Hand::Drag::None) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (hand_.follow(tr->midi.notes, xToSec(mouse.x), yToMidi(mouse.y), grid, 0, 127))
                for (const auto& n : tr->midi.notes) if (n.id == hand_.grabbed()) hear(*tr, n);
            if (hand_.drag() == Hand::Drag::Box) hand_.drawBox(secToX(hand_.boxSec()), mouse.x, midiToY(hand_.boxMidi()) + row_height_ * 0.5f, mouse.y);
        } else if (const char* what = hand_.letGo(tr->midi.notes)) {
            notesChanged(*tr, hand_.before(), what);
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
    ImGui::EndChild();
    ImGui::End();
    return actions;
}

// ---------------------------------------------------------------- The inspector

template <typename T, typename Draw, typename Also>
void MidiEditorView::knob(melovio::state::Track& t, const char* what, T& value, Draw&& draw, Also&& also) {
    T now = value;
    const bool changed = draw(now);
    if (ImGui::IsItemActivated()) held_ = t.midi;
    if (changed) {
        value = now;
        also(now);
        ++t.midi.content_version;
        project_.markDirty();
    }
    if (ImGui::IsItemDeactivatedAfterEdit())
        undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyMidiTrackCommand>(project_, t.id, held_, t.midi, what));
}

void MidiEditorView::renderInspector() {
    if (ImGui::Begin("Sound & Note")) {
        if (auto* t = resolveActiveMidiTrack()) {
            ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.58f);
            soundSettings(*t);
            noteSettings(*t);
            ImGui::PopItemWidth();
        } else {
            ImGui::TextDisabled("Add a MIDI track to choose its sound.");
        }
    }
    ImGui::End();
}

void MidiEditorView::soundSettings(melovio::state::Track& t) {
    using melovio::state::MidiSource;
    auto& m = t.midi;
    ImGui::SeparatorText("Sound");
    static constexpr std::array<const char*, 5> kSources = {"Wauvio instrument", "SoundFont (.sf2)", "Preset file (.winst)", "Sampler", "General MIDI"};
    int source = static_cast<int>(m.source);
    if (combo("Plays with", source, kSources)) studio_.editMidi(t, "Change Sound", [&](MidiData& d) { d.source = static_cast<MidiSource>(source); });

    const auto file = [&](const char* button, const std::string& path, const melovio::app::FileFilters& kind, std::function<void(MidiData&, const std::string&)> set) {
        if (ImGui::Button(button)) {
            studio_.dialogs.open(kind, [this, id = t.id, set](const std::string& f) {
                if (auto* tr = project_.findTrack(id)) studio_.editMidi(*tr, "Load " + fileName(f), [&](MidiData& d) { set(d, f); });
            });
        }
        if (!path.empty()) { flow(fileName(path).c_str()); ImGui::TextDisabled("%s", fileName(path).c_str()); }
    };
    switch (m.source) {
        case MidiSource::Named: {
            std::string name = m.instrument_name;
            if (searchCombo("Instrument", name, allInstrumentNames())) studio_.editMidi(t, "Change Instrument", [&](MidiData& d) { d.instrument_name = name; });
            break;
        }
        case MidiSource::SoundFont: {
            file("Open SoundFont...", m.sf2_path, melovio::app::files::soundfont, [](MidiData& d, const std::string& f) { d.sf2_path = f; });
            if (m.sf2_path != sf2_listed_) {
                sf2_listed_ = m.sf2_path;
                sf2_presets_.clear();
                try { if (!m.sf2_path.empty()) sf2_presets_ = melovio::engine::soundFontPresets(m.sf2_path); } catch (const std::exception& e) { studio_.complain(e.what()); }
            }
            const auto same = [&](const auto& p) { return p.bank == m.sf2_bank && p.program == m.sf2_program; };
            const auto now = std::find_if(sf2_presets_.begin(), sf2_presets_.end(), same);
            if (ImGui::BeginCombo("Preset", now != sf2_presets_.end() ? now->name.c_str() : "Choose a preset", ImGuiComboFlags_HeightLarge)) {
                int id = 0;
                for (const auto& p : sf2_presets_) {
                    ImGui::PushID(id++);
                    char row[160];
                    std::snprintf(row, sizeof(row), "%d:%d  %s", p.bank, p.program, p.name.c_str());
                    if (ImGui::Selectable(row, same(p))) studio_.editMidi(t, "Change Preset", [&](MidiData& d) { d.sf2_bank = p.bank; d.sf2_program = p.program; });
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            break;
        }
        case MidiSource::PresetFile:
            file("Open preset...", m.preset_path, melovio::app::files::preset, [](MidiData& d, const std::string& f) { d.preset_path = f; });
            break;
        case MidiSource::Sampler:
            file("Open recording...", m.sampler.path, melovio::app::files::audio, [](MidiData& d, const std::string& f) { d.sampler.path = f; });
            samplerSettings(t);
            break;
        case MidiSource::GeneralMidi: {
            bool drums = m.percussion;
            if (ImGui::Checkbox("Drums", &drums)) studio_.editMidi(t, "General MIDI Drums", [&](MidiData& d) { d.percussion = drums; });
            if (!drums) {
                const auto& names = melovio::engine::gmProgramNames();
                std::string name = names[static_cast<std::size_t>(std::clamp(m.gm_program, 0, 127))];
                if (searchCombo("Program", name, names))
                    studio_.editMidi(t, "Change Program", [&](MidiData& d) { d.gm_program = std::atoi(name.c_str()) - 1; });
            }
            break;
        }
    }
    bool levels = m.gm_levels;
    if (ImGui::Checkbox("General MIDI loudness", &levels)) studio_.editMidi(t, "General MIDI Loudness", [&](MidiData& d) { d.gm_levels = levels; });
    hint("Velocity and volume follow the curve that MIDI files are made for. Imported files switch it on.");
    if (!melovio::engine::playsDrums(m)) genreSettings(t);
}

void MidiEditorView::samplerSettings(melovio::state::Track& t) {
    auto& s = t.midi.sampler;
    static constexpr std::array<const char*, 3> kSlices = {"The whole recording", "Equal slices", "Slices at every hit"};
    int mode = s.slice_mode;
    if (combo("Keys play", mode, kSlices)) studio_.editMidi(t, "Slice Recording", [&](MidiData& d) { d.sampler.slice_mode = mode; if (mode == 2) d.sampler.slices = 128; else if (mode == 1) d.sampler.slices = 8; });
    const auto key = [&](const char* label, int& note) {
        knob(t, label, note, [&](int& v) { return melovio::ui::sliderInt(label, &v, 0, 127, midiNoteName(note).c_str(), ImGuiSliderFlags_AlwaysClamp); });
    };
    if (s.slice_mode == 0) {
        key("Recorded note", s.root_note);
        hint("The key that plays the recording as it is");
    } else {
        knob(t, "Slices", s.slices, [](int& v) { return melovio::ui::sliderInt("Slices", &v, 1, 128, "%d", ImGuiSliderFlags_AlwaysClamp); });
        key("First key", s.slice_base);
        bool lock = s.pitch_lock;
        if (ImGui::Checkbox("Slices keep their own pitch", &lock)) studio_.editMidi(t, "Slice Pitch", [&](MidiData& d) { d.sampler.pitch_lock = lock; });
    }
    bool reverse = s.reverse;
    if (ImGui::Checkbox("Backwards", &reverse)) studio_.editMidi(t, "Reverse Recording", [&](MidiData& d) { d.sampler.reverse = reverse; });
    ImGui::SameLine();
    bool loop = s.loop;
    if (ImGui::Checkbox("Loop", &loop)) studio_.editMidi(t, "Loop Recording", [&](MidiData& d) { d.sampler.loop = loop; });
    const auto num = [&](const char* label, float& value, float lo, float hi, const char* format, int flags = 0) {
        knob(t, label, value, [&](float& v) { return melovio::ui::sliderFloat(label, &v, lo, hi, format, flags | ImGuiSliderFlags_AlwaysClamp); });
    };
    if (loop) {
        num("Loop from", s.loop_start, 0.0f, 20.0f, "%.3f s", ImGuiSliderFlags_Logarithmic);
        num("Loop to", s.loop_end, 0.0f, 20.0f, s.loop_end > 0.0f ? "%.3f s" : "The end", ImGuiSliderFlags_Logarithmic);
        num("Loop fade", s.loop_fade, 0.0f, 0.5f, "%.3f s");
    }
    if (ImGui::TreeNode("Tuning, envelope and filter")) {
        num("Semitones", s.coarse, -24.0f, 24.0f, "%.0f");
        num("Cents", s.fine, -100.0f, 100.0f, "%.0f");
        num("Attack", s.attack, 0.0f, 4.0f, "%.3f s", ImGuiSliderFlags_Logarithmic);
        num("Decay", s.decay, 0.0f, 8.0f, "%.3f s", ImGuiSliderFlags_Logarithmic);
        num("Sustain", s.sustain, 0.0f, 1.0f, "%.2f");
        num("Release", s.release, 0.0f, 8.0f, "%.3f s", ImGuiSliderFlags_Logarithmic);
        num("Low pass", s.cutoff_hz, 60.0f, 20000.0f, s.cutoff_hz < 19500.0f ? "%.0f Hz" : "Off", ImGuiSliderFlags_Logarithmic);
        num("Resonance", s.resonance, 0.3f, 12.0f, "%.2f");
        ImGui::TreePop();
    }
}

void MidiEditorView::genreSettings(melovio::state::Track& t) {
    namespace genre = wauvio::music::genre;
    auto& m = t.midi;
    static const std::vector<std::string> kGenres = [] { auto v = genre::names(); std::sort(v.begin(), v.end()); return v; }();
    std::string name = m.genre;
    if (searchCombo("Genre", name, kGenres, "As it is")) studio_.editMidi(t, "Change Genre", [&](MidiData& d) { d.genre = name; });
    hint("Gives the instrument the sound of a genre");
    ImGui::SameLine();
    if (ImGui::SmallButton("...")) {
        studio_.dialogs.open(melovio::app::files::genre, [this, id = t.id](const std::string& f) {
            if (auto* tr = project_.findTrack(id)) studio_.editMidi(*tr, "Load Genre", [&](MidiData& d) { d.genre = f; });
        });
    }
    hint("Open a genre file (.wgp)");
    if (m.genre.empty()) return;
    knob(t, "Genre Strength", m.genre_strength, [](float& v) { return melovio::ui::sliderFloat("Strength", &v, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp); });
    bool bass = m.genre_bass;
    if (ImGui::Checkbox("This is the bass", &bass)) studio_.editMidi(t, "Genre Bass", [&](MidiData& d) { d.genre_bass = bass; });
}

void MidiEditorView::noteSettings(melovio::state::Track& t) {
    ImGui::Spacing();
    ImGui::SeparatorText("Note");
    const auto at = std::find_if(t.midi.notes.begin(), t.midi.notes.end(), [&](const auto& n) { return n.id == hand_.main(); });
    if (at == t.midi.notes.end()) {
        ImGui::TextDisabled("Click a note to change how it is played.");
        return;
    }
    auto& n = *at;
    ImGui::TextColored(kGood, "%s", midiNoteName(n.midi_note).c_str());
    ImGui::SameLine();
    ImGui::TextDisabled("%.2f s, %.2f s long", n.start_sec, n.duration_sec);
    if (hand_.count() > 1u) ImGui::TextDisabled("Changes go to all %zu selected notes.", hand_.count());
    using Note = melovio::state::MidiNoteData;
    const auto num = [&](const char* label, float Note::*field, float lo, float hi, const char* format) {
        knob(t, label, n.*field, [&](float& v) { return melovio::ui::sliderFloat(label, &v, lo, hi, format, ImGuiSliderFlags_AlwaysClamp); },
             [&](float v) { for (auto& x : t.midi.notes) if (hand_.has(x.id)) x.*field = v; });
    };
    const auto edit = [&](const char* what, auto&& change) {
        studio_.editMidi(t, what, [&](MidiData& d) { for (auto& x : d.notes) if (hand_.has(x.id)) change(x); });
    };
    static const std::vector<std::string> kArticulations = [] {
        std::vector<std::string> v;
        for (int i = 0; i <= static_cast<int>(wauvio::music::Articulation::Humming); ++i) v.emplace_back(wauvio::music::to_string(static_cast<wauvio::music::Articulation>(i)));
        return v;
    }();
    std::string played = kArticulations[static_cast<std::size_t>(std::clamp(n.articulation, 0, static_cast<int>(kArticulations.size()) - 1))];
    if (searchCombo("Played", played, kArticulations)) {
        const int a = static_cast<int>(std::find(kArticulations.begin(), kArticulations.end(), played) - kArticulations.begin());
        edit("Change Articulation", [&](auto& x) { x.articulation = a; });
        return;   // the notes are new ones now
    }
    num("Velocity", &Note::velocity, 0.01f, 1.0f, "%.2f");
    num("Expression", &Note::expression, 0.0f, 1.5f, "%.2f");
    hint("How hard the note is played, on top of its velocity");
    num("Volume", &Note::volume, 0.0f, 2.0f, "%.2f");
    hint("Turns the finished note up or down without changing how it is played");
    num("Pan", &Note::pan, -1.0f, 1.0f, "%.2f");
    num("Bend", &Note::bend, -12.0f, 12.0f, "%.2f semitones");
    bool glide = n.glide_from >= 0;
    if (ImGui::Checkbox("Slide in from", &glide)) {
        edit("Slide", [&](auto& x) { x.glide_from = glide ? std::max(0, x.midi_note - 2) : -1; });
        return;
    }
    if (glide) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1.0f);
        knob(t, "Slide", n.glide_from, [&](int& v) { return melovio::ui::sliderInt("##glide", &v, 0, 127, midiNoteName(n.glide_from).c_str(), ImGuiSliderFlags_AlwaysClamp); });
    }
    if (!n.bend_curve.empty() || !n.level_curve.empty()) {
        ImGui::TextDisabled("This note has%s%s%s.", n.bend_curve.empty() ? "" : " a pitch curve", !n.bend_curve.empty() && !n.level_curve.empty() ? " and" : "",
                            n.level_curve.empty() ? "" : " a loudness curve");
        if (ImGui::Button("Remove curves")) { edit("Remove Curves", [](auto& x) { x.bend_curve.clear(); x.level_curve.clear(); }); return; }
    }
    if (ImGui::Button("Use these for all notes")) {
        const auto like = n;
        studio_.editMidi(t, "Set All Notes", [&](MidiData& d) {
            for (auto& x : d.notes) {
                x.articulation = like.articulation;
                x.velocity = like.velocity;
                x.expression = like.expression;
                x.volume = like.volume;
                x.pan = like.pan;
            }
        });
    }
    hint("Articulation, velocity, expression, volume and pan");
}

} // namespace melovio::ui

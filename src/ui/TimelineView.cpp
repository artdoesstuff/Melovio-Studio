#include "TimelineView.hpp"
#include "../app/Skin.hpp"
#include "SliderWidgets.hpp"
#include "Widgets.hpp"

#include "../app/Theme.hpp"

#include "../engine/AudioImporter.hpp"
#include "../state/ProjectCommands.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace melovio::ui {

using melovio::state::playsNotes;

namespace {
constexpr double kMinZoom = 4.0, kMaxZoom = 2400.0;      // pixels per second
float headerWidth() { return 264.0f * melovio::app::themeScale(); }
float rulerHeight() { return 28.0f * melovio::app::themeScale(); }

ImU32 toImU32(const std::array<float, 4>& c, float alpha_override = -1.0f) {
    return ImGui::ColorConvertFloat4ToU32(
        ImVec4(c[0], c[1], c[2], (alpha_override >= 0.0f) ? alpha_override : c[3]));
}
} // namespace

TimelineView::TimelineView(melovio::app::Studio& studio)
    : studio_(studio)
    , project_(studio.project)
    , undo_stack_(studio.undo)
    , engine_(studio.engine)
    , peak_worker_(studio.peaks) {}

Grid TimelineView::grid(int step) const {
    return Grid(project_.bpm, project_.time_sig_num, project_.time_sig_den, step);
}

bool TimelineView::importAudioPath(const std::string& path) {
    const std::uint32_t sr = engine_.telemetry().sample_rate.load(std::memory_order_relaxed);
    auto res = melovio::engine::importAudioFile(path, sr);
    if (!res.ok()) {
        status_msg_ = res.error;
        return false;
    }

    studio_.place(res.asset);
    status_msg_ = "Imported " + res.asset->display_name;
    return true;
}

void TimelineView::splitAtPlayhead() {
    melovio::state::SongEdit edit(project_);
    const auto right = melovio::state::splitClips(project_, chosen(), studio_.playheadSec());
    if (edit.commit(undo_stack_, "Split")) status_msg_ = right.size() == 1u ? "Split the clip" : "Split the clips";
    else status_msg_ = "Put the playing position inside a selected clip to split it";
}

void TimelineView::act(Act a) {
    using namespace melovio::state;
    const auto ids = chosen();
    const auto move = [&](double shift, int lanes) {
        const auto cargo = copyClips(project_, ids);
        if (cargo.empty() || !canPlace(project_, cargo, lanes)) return;
        shift = std::max(shift, earliestShift(cargo));
        if (shift == 0.0 && lanes == 0) return;
        SongEdit edit(project_);
        placeClips(project_, cutClips(project_, ids), shift, lanes, false);
        edit.commit(undo_stack_, "Move Clips");
    };
    const auto g = grid(snap_);
    const double step = g.unit > 0.0 ? g.unit : 0.01;
    switch (a) {
        case Act::SelectAll: {
            std::vector<std::uint64_t> all;
            for (const auto& t : project_.tracks) for (const auto& c : t.clips) all.push_back(c.id);
            selectClips(project_, all);
            break;
        }
        case Act::SelectNone: selectClips(project_, {}); break;
        case Act::Copy:
        case Act::Cut: {
            if (ids.empty()) break;
            SongEdit edit(project_);
            copied_ = a == Act::Cut ? cutClips(project_, ids) : copyClips(project_, ids);
            edit.commit(undo_stack_, "Cut Clips");
            status_msg_ = a == Act::Cut ? "Cut. Ctrl+V puts it at the playing position" : "Copied. Ctrl+V puts it at the playing position";
            break;
        }
        case Act::Paste: paste(studio_.playheadSec()); break;
        case Act::Duplicate: {
            const auto cargo = copyClips(project_, ids);
            if (cargo.empty()) break;
            SongEdit edit(project_);
            placeClips(project_, cargo, repeatDistance(project_, cargo), 0, true);
            edit.commit(undo_stack_, "Duplicate Clips");
            break;
        }
        case Act::Delete: {
            if (ids.empty()) break;
            SongEdit edit(project_);
            cutClips(project_, ids);
            if (edit.commit(undo_stack_, "Delete Clips")) status_msg_ = ids.size() == 1u ? "Deleted the clip" : "Deleted " + std::to_string(ids.size()) + " clips";
            break;
        }
        case Act::Up: move(0.0, -1); break;
        case Act::Down: move(0.0, 1); break;
        case Act::Earlier: move(-step, 0); break;
        case Act::Later: move(step, 0); break;
        case Act::OctaveUp:
        case Act::OctaveDown: break;
    }
}

void TimelineView::paste(double at_sec, std::uint64_t track_id) {
    using namespace melovio::state;
    if (copied_.empty()) return;
    int lanes = 0;
    if (track_id != 0u && copied_.pieces.size() == 1u)
        for (std::size_t i = 0u; i < project_.tracks.size(); ++i)
            if (project_.tracks[i].id == track_id && project_.tracks[i].type == copied_.pieces.front().type) lanes = static_cast<int>(i) - static_cast<int>(copied_.pieces.front().lane);
    SongEdit edit(project_);
    const auto ids = placeClips(project_, copied_, grid(snap_).round(at_sec) - copied_.start_sec, lanes, true);
    if (ids.empty()) status_msg_ = "There is no track of the same kind to paste it on";
    for (const auto id : ids)
        if (const auto* c = project_.findClip(id))
            if (const auto asset = project_.findAsset(c->asset_id)) peak_worker_.requestPeaks(asset);
    edit.commit(undo_stack_, "Paste Clips");
}

void TimelineView::duplicateTrack(const melovio::state::Track& t) {
    auto copy = t;
    copy.id = project_.allocateId();
    copy.name += " copy";
    for (auto& c : copy.clips) { c.id = project_.allocateId(); c.selected = false; if (playsNotes(copy)) c.asset_id = 0u; }
    for (auto& n : copy.midi.notes) n.id = project_.allocateId();
    for (auto& n : copy.vocal.notes) n.id = project_.allocateId();
    for (auto& f : copy.fx_chain) f.id = project_.allocateId();
    copy.midi.rendered_asset_id = copy.vocal.rendered_asset_id = 0u;
    copy.midi.rendered_version = copy.midi.content_version - (copy.midi.notes.empty() ? 0u : 1u);
    copy.vocal.rendered_version = copy.vocal.content_version - (copy.vocal.notes.empty() ? 0u : 1u);
    auto add = std::make_unique<melovio::state::AddTrackCommand>(project_, std::move(copy));
    add->below(t.id);
    undo_stack_.pushAndExecute(std::move(add));
}

void TimelineView::showAll(double width_px) {
    double end = 0.0;
    for (const auto& t : project_.tracks) for (const auto& c : t.clips) end = std::max(end, c.start_sec + c.duration_sec);
    showRange(pixels_per_sec_, scroll_sec_, width_px, 0.0, end > 0.0 ? end : 16.0, kMinZoom, kMaxZoom);
}

/// What a right-click on a clip or an empty place offers.
void TimelineView::clipMenu(TimelineActions& actions, double sec) {
    if (!ImGui::BeginPopup("##ClipMenu")) return;
    const auto ids = chosen();
    const auto* t = project_.findTrack(menu_track_id_);
    const bool notes = t && playsNotes(*t);
    if (notes && ImGui::MenuItem("Open the notes", "double-click")) {
        (t->type == melovio::state::TrackType::Midi ? actions.open_midi_track_id : actions.open_vocal_track_id) = t->id;
    }
    if (!ids.empty()) {
        if (!notes && ImGui::MenuItem("Open in the audio editor", "double-click")) actions.open_audio = true;
        if (ImGui::MenuItem("Split here")) {
            melovio::state::SongEdit edit(project_);
            melovio::state::splitClips(project_, ids, grid(snap_).round(sec));
            edit.commit(undo_stack_, "Split");
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Cut", "Ctrl+X")) act(Act::Cut);
        if (ImGui::MenuItem("Copy", "Ctrl+C")) act(Act::Copy);
        if (ImGui::MenuItem("Duplicate", "Ctrl+D")) act(Act::Duplicate);
    }
    if (ImGui::MenuItem("Paste here", nullptr, false, !copied_.empty())) paste(sec, menu_track_id_);
    if (!ids.empty()) {
        if (ImGui::MenuItem("Delete", "Delete")) act(Act::Delete);
        ImGui::Separator();
        if (ImGui::MenuItem("Loop this")) {
            double a = 1e9, b = 0.0;
            for (const auto& piece : melovio::state::copyClips(project_, ids).pieces) {
                const auto& c = piece.content.clips.front();
                a = std::min(a, c.start_sec);
                b = std::max(b, c.start_sec + c.duration_sec);
            }
            LoopStrip::setLoop(studio_, a, b);
        }
    }
    if (project_.loop_end_sec > project_.loop_start_sec && ImGui::MenuItem("Loop the whole song again")) LoopStrip::setLoop(studio_, 0.0, 0.0);
    ImGui::EndPopup();
}

TimelineActions TimelineView::render() {
    TimelineActions actions{};
    if (!ImGui::Begin("Timeline###Timeline / Arrangement")) {
        ImGui::End();
        return actions;
    }

    const auto& tel = engine_.telemetry();
    const std::uint32_t sr = std::max<std::uint32_t>(1u, tel.sample_rate.load(std::memory_order_relaxed));
    const Grid snap = grid(snap_);
    const double playhead_sec =
        static_cast<double>(tel.playhead_samples.load(std::memory_order_relaxed)) /
        static_cast<double>(sr);

    // ---- Top Toolbar ----
    if (ImGui::Button("+ Audio")) {
        undo_stack_.pushAndExecute(std::make_unique<melovio::state::AddTrackCommand>(
            project_, melovio::state::TrackType::Audio));
    }
    ImGui::SameLine();
    if (ImGui::Button("+ Vocal")) {
        undo_stack_.pushAndExecute(std::make_unique<melovio::state::AddTrackCommand>(
            project_, melovio::state::TrackType::VocalSynth));
    }
    ImGui::SameLine();
    if (ImGui::Button("+ MIDI")) {
        undo_stack_.pushAndExecute(std::make_unique<melovio::state::AddTrackCommand>(
            project_, melovio::state::TrackType::Midi));
    }
    ImGui::SameLine(0.0f, 10.0f);
    if (ImGui::Button("Import Audio...")) {
        actions.request_import_audio = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Import MIDI...")) {
        actions.request_import_midi = true;
    }

    ImGui::SameLine(0.0f, 10.0f);
    snapCombo(snap_);

    ImGui::SameLine(0.0f, 10.0f);
    ImGui::BeginDisabled(chosen().empty());
    if (ImGui::Button("Split")) splitAtPlayhead();
    hint("Cuts the selected clips at the playing position (S)");
    ImGui::SameLine();
    if (ImGui::Button("Duplicate")) act(Act::Duplicate);
    hint("Ctrl+D");
    ImGui::SameLine();
    if (ImGui::Button("Delete")) act(Act::Delete);
    hint("Deletes the selected clips (Delete)");
    ImGui::EndDisabled();

    ImGui::SameLine(0.0f, 12.0f);
    const double lanes_w = std::max(120.0, static_cast<double>(ImGui::GetWindowWidth() - headerWidth()) - 40.0);
    if (zoomButtons(pixels_per_sec_, scroll_sec_, lanes_w, kMinZoom, kMaxZoom)) showAll(lanes_w);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(72.0f);
    melovio::ui::sliderFloat("##TrackHeight", &track_height_, 52.0f, 140.0f, "%.0f");
    hint("Height of the tracks");

    if (!status_msg_.empty()) {
        ImGui::SameLine(0.0f, 12.0f);
        ImGui::TextDisabled("%s", status_msg_.c_str());
    }

    ImGui::Separator();

    // ---- Main Split Region: Track Headers (left) + Arrangement Canvas (right) ----
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float canvas_w = std::max(120.0f, avail.x - headerWidth() - 6.0f);
    const float total_h = std::max(160.0f, avail.y);
    const float lanes_view_h = std::max(60.0f, total_h - rulerHeight() - 10.0f - kScrollBarH);
    const float total_tracks_h = static_cast<float>(project_.tracks.size()) * track_height_;
    const float max_scroll_y = std::max(0.0f, total_tracks_h - lanes_view_h);
    scroll_y_ = std::clamp(scroll_y_, 0.0f, max_scroll_y);
    // A track that was chosen or added elsewhere comes into view; several new ones begin at the top. What is clicked here is seen already.
    if (project_.selected_track_id != seen_selected_ || project_.tracks.size() > seen_tracks_) {
        for (std::size_t i = 0u; i < project_.tracks.size() && !ImGui::IsMouseDown(ImGuiMouseButton_Left); ++i) {
            if (project_.tracks[i].id != project_.selected_track_id) continue;
            const float top = static_cast<float>(i) * track_height_, low = top + track_height_ - lanes_view_h;
            const float to = std::clamp(project_.tracks.size() > seen_tracks_ + 1u && seen_tracks_ > 0u ? top : std::clamp(scroll_y_, std::min(low, top), top), 0.0f, max_scroll_y);
            sync_header_scroll_y_ = sync_header_scroll_y_ || to != scroll_y_;
            scroll_y_ = to;
        }
    }
    seen_selected_ = project_.selected_track_id;
    seen_tracks_ = project_.tracks.size();

    // Left Track Header Column (fixed ruler spacer + scrollable track list synchronized with canvas)
    ImGui::BeginChild("##TrackHeadersOuter", ImVec2(headerWidth(), total_h), true,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImGui::TextDisabled("%zu %s", project_.tracks.size(), project_.tracks.size() == 1u ? "track" : "tracks");
    ImGui::SetCursorPosY(rulerHeight());

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f, 0.0f));
    ImGui::BeginChild("##TrackHeadersList", ImVec2(0.0f, -kScrollBarH), false,
                      ImGuiWindowFlags_AlwaysVerticalScrollbar);
    if (sync_header_scroll_y_) {
        ImGui::SetScrollY(scroll_y_);
        sync_header_scroll_y_ = false;
    }

    std::uint64_t track_to_delete = 0u, track_to_copy = 0u;
    std::size_t move_from = 0u, move_to = 0u;
    const float mouse_y = ImGui::GetIO().MousePos.y;
    const float list_y = ImGui::GetCursorScreenPos().y;
    for (std::size_t ti = 0u; ti < project_.tracks.size(); ++ti) {
        auto& tr = project_.tracks[ti];
        ImGui::PushID(static_cast<int>(tr.id));

        const bool is_sel = (project_.selected_track_id == tr.id);
        ImGui::PushStyleColor(ImGuiCol_ChildBg,
                              is_sel ? skin4(0.17f, 0.21f, 0.28f, 1.0f)
                                     : skin4(0.12f, 0.13f, 0.17f, 1.0f));
        ImGui::BeginChild("##TrRow", ImVec2(-2.0f, track_height_ - 2.0f), true,
                          ImGuiWindowFlags_NoScrollbar);

        const bool is_audio = tr.type == melovio::state::TrackType::Audio;
        const auto openTrack = [&] {
            if (tr.type == melovio::state::TrackType::VocalSynth) actions.open_vocal_track_id = tr.id;
            else if (!is_audio) actions.open_midi_track_id = tr.id;
        };
        const bool row_hovered = ImGui::IsWindowHovered();
        if (row_hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) project_.selected_track_id = tr.id;
        if (row_hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) openTrack();

        // Dragging a row takes the track to another place in the list.
        if (row_hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsAnyItemHovered()) { row_drag_ = tr.id; row_drag_y_ = mouse_y; }
        if (row_drag_ == tr.id && std::fabs(mouse_y - row_drag_y_) > 6.0f) {
            const auto to = static_cast<std::size_t>(std::clamp((mouse_y - list_y) / track_height_, 0.0f, static_cast<float>(project_.tracks.size()) - 1.0f));
            const float line = list_y + static_cast<float>(to > ti ? to + 1u : to) * track_height_;
            ImGui::GetForegroundDrawList()->AddLine(ImVec2(ImGui::GetWindowPos().x, line), ImVec2(ImGui::GetWindowPos().x + ImGui::GetWindowWidth(), line), skin32(72, 232, 210, 255), 3.0f);
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) { move_from = ti; move_to = to; }
        }

        const ImVec2 row0 = ImGui::GetWindowPos();
        const float row_w = ImGui::GetWindowWidth();
        ImGui::GetWindowDrawList()->AddRectFilled(row0, ImVec2(row0.x + 4.0f, row0.y + ImGui::GetWindowHeight()), toImU32(tr.color, 1.0f), 2.0f);

        const char* kind = is_audio ? "Audio" : tr.type == melovio::state::TrackType::VocalSynth ? "Voice" : "MIDI";
        const float kind_w = ImGui::CalcTextSize(kind).x;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float name_end = row0.x + row_w - kind_w - 18.0f;
        ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), at, ImVec2(name_end, at.y + ImGui::GetFontSize()), name_end, tr.name.c_str(), nullptr, nullptr);
        ImGui::SetCursorPosX(row_w - kind_w - 10.0f);
        ImGui::TextDisabled("%s", kind);

        // Mute and solo as squares of one size.
        const auto toggle = [&](const char* letter, const char* help, bool& on, ImVec4 tint) {
            if (on) ImGui::PushStyleColor(ImGuiCol_Button, tint);
            const float side = ImGui::GetTextLineHeight() + 3.0f;
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
            const bool pressed = ImGui::Button(letter, ImVec2(side * 1.2f, side));
            ImGui::PopStyleVar();
            if (on) ImGui::PopStyleColor();
            hint(help);
            if (pressed) { on = !on; project_.markDirty(); }
            ImGui::SameLine();
        };
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 4.0f);
        toggle("M", "Mute", tr.mute, skin4(0.74f, 0.28f, 0.24f, 1.0f));
        toggle("S", "Solo: hear only this and other solo tracks", tr.solo, skin4(0.80f, 0.64f, 0.18f, 1.0f));
        if (!is_audio) {
            if (ImGui::SmallButton("Open")) openTrack();
            hint("Edit the notes. A double-click on the track does the same.");
            ImGui::SameLine();
        }
        const bool menu = ImGui::SmallButton("...") || (row_hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right));
        hint("Name, color and more");
        if (menu) {
            project_.selected_track_id = tr.id;
            editing_track_id_ = tr.id;
            std::snprintf(rename_buf_, sizeof(rename_buf_), "%s", tr.name.c_str());
            for (int k = 0; k < 4; ++k) color_buf_[k] = tr.color[static_cast<std::size_t>(k)];
            ImGui::OpenPopup("##EditTrackPopup");
        }
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f, 6.0f));
        if (ImGui::BeginPopup("##EditTrackPopup")) {
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
            const bool enter = ImGui::InputText("Name", rename_buf_, sizeof(rename_buf_), ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0f);
            ImGui::ColorEdit3("Color", color_buf_, ImGuiColorEditFlags_NoInputs);
            if (primaryButton("Apply") || enter) {
                std::array<float, 4> col = {color_buf_[0], color_buf_[1], color_buf_[2], 1.0f};
                undo_stack_.pushAndExecute(std::make_unique<melovio::state::RenameRecolorTrackCommand>(
                    project_, tr.id, std::string(rename_buf_), col));
                ImGui::CloseCurrentPopup();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Duplicate the track")) track_to_copy = tr.id;
            if (ImGui::MenuItem("Move up", nullptr, false, ti > 0u)) { move_from = ti; move_to = ti - 1u; }
            if (ImGui::MenuItem("Move down", nullptr, false, ti + 1u < project_.tracks.size())) { move_from = ti; move_to = ti + 1u; }
            ImGui::Separator();
            if (ImGui::MenuItem("Delete the track")) track_to_delete = tr.id;
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();

        ImGui::EndChild();
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        ImGui::PopStyleColor();
        ImGui::PopID();
    }

    // Read synchronized scroll_y from the Track Headers scrollbar
    scroll_y_ = ImGui::GetScrollY();

    ImGui::EndChild();
    ImGui::PopStyleVar();
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) row_drag_ = 0u;
    if (move_from != move_to) undo_stack_.pushAndExecute(std::make_unique<melovio::state::MoveTrackCommand>(project_, move_from, move_to));
    if (const auto* t = project_.findTrack(track_to_copy)) duplicateTrack(*t);
    if (track_to_delete != 0u) {
        undo_stack_.pushAndExecute(
            std::make_unique<melovio::state::DeleteTrackCommand>(project_, track_to_delete));
    }
    ImGui::EndChild();

    ImGui::SameLine();

    // Right Custom ImDrawList Timeline Canvas
    ImGui::BeginChild("##TimelineCanvas", ImVec2(canvas_w, total_h), true,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 size(ImGui::GetContentRegionAvail().x, std::max(40.0f, ImGui::GetContentRegionAvail().y - kScrollBarH));
    double song_end = 0.0;
    for (const auto& t : project_.tracks) for (const auto& c : t.clips) song_end = std::max(song_end, c.start_sec + c.duration_sec);
    timeScrollBar("##scroll", pixels_per_sec_, scroll_sec_, song_end, origin.x, origin.x + size.x, origin.y + size.y);
    ImGui::InvisibleButton("##TimelineInteract", size,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight);

    const bool hovered = ImGui::IsItemHovered();
    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 mouse = io.MousePos;

    auto secToX = [&](double sec) -> float {
        return origin.x + static_cast<float>((sec - scroll_sec_) * pixels_per_sec_);
    };
    auto xToSec = [&](float x) -> double {
        return std::max(0.0, scroll_sec_ + static_cast<double>(x - origin.x) / pixels_per_sec_);
    };

    // Accept ImGui drag-and-drop from Browser ("MELOVIO_INST" and "MELOVIO_SFX")
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("MELOVIO_INST")) {
            const std::string inst_name(static_cast<const char*>(payload->Data));
            const std::uint64_t new_id = studio_.addInstrumentTrack(inst_name);
            actions.open_midi_track_id = new_id;
            status_msg_ = "Added MIDI track: " + inst_name;
        }
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("MELOVIO_SFX")) {
            actions.dropped_sfx_id = std::string(static_cast<const char*>(payload->Data));
            actions.dropped_sfx_sec = snap.round(xToSec(mouse.x));
        }
        ImGui::EndDragDropTarget();
    }

    // Auto-follow playhead while playing
    if (tel.is_playing.load(std::memory_order_relaxed) && project_.follow_playhead) {
        const double vis_dur = std::max(0.5, static_cast<double>(size.x) / pixels_per_sec_);
        if (playhead_sec > scroll_sec_ + vis_dur * 0.85 || playhead_sec < scroll_sec_) {
            scroll_sec_ = std::max(0.0, playhead_sec - vis_dur * 0.15);
        }
    }

    // Scroll & Zoom matching the Piano Rolls:
    //   Wheel        -> Vertical scroll through tracks (synced with left track headers)
    //   Shift+Wheel  -> Horizontal time pan (also horizontal touchpad wheel)
    //   Ctrl+Wheel   -> Horizontal time zoom
    //   Middle-Drag  -> Pan both horizontally and vertically
    if (hovered && io.MouseWheel != 0.0f) {
        if (io.KeyCtrl) {
            const double mouse_sec =
                scroll_sec_ + static_cast<double>(mouse.x - origin.x) / pixels_per_sec_;
            const double factor = (io.MouseWheel > 0.0f) ? 1.18 : (1.0 / 1.18);
            pixels_per_sec_ = std::clamp(pixels_per_sec_ * factor, kMinZoom, kMaxZoom);
            scroll_sec_ = std::max(0.0, mouse_sec - static_cast<double>(mouse.x - origin.x) / pixels_per_sec_);
        } else if (io.KeyShift) {
            const double pan_delta = (-io.MouseWheel * 65.0) / pixels_per_sec_;
            scroll_sec_ = std::max(0.0, scroll_sec_ + pan_delta);
        } else {
            scroll_y_ = std::clamp(scroll_y_ - io.MouseWheel * 54.0f, 0.0f, max_scroll_y);
            sync_header_scroll_y_ = true;
        }
    }
    if (hovered && io.MouseWheelH != 0.0f) {
        scroll_sec_ = std::max(0.0, scroll_sec_ - static_cast<double>(io.MouseWheelH * 65.0) / pixels_per_sec_);
    }
    if (hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
        scroll_sec_ = std::max(0.0, scroll_sec_ - static_cast<double>(io.MouseDelta.x) / pixels_per_sec_);
        scroll_y_ = std::clamp(scroll_y_ - io.MouseDelta.y, 0.0f, max_scroll_y);
        sync_header_scroll_y_ = true;
    }

    dl->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);

    // Background & Ruler bar
    dl->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), skin32(20, 22, 27, 255));
    dl->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + rulerHeight()), skin32(28, 31, 39, 255));

    // Beat & Bar Grid Lines. Far out, only every 2nd, 4th... bar has a line.
    const double visible_end_sec = xToSec(origin.x + size.x);
    const double bar_px = snap.beat * snap.beats * pixels_per_sec_;
    std::int64_t every = bar_px >= 14.0 * snap.beats ? 1 : snap.beats;
    while (static_cast<double>(every) * snap.beat * pixels_per_sec_ < 26.0 && every >= snap.beats) every *= 2;
    for (auto b = static_cast<std::int64_t>(scroll_sec_ / snap.beat) / every * every; static_cast<double>(b) * snap.beat <= visible_end_sec; b += every) {
        const float x = secToX(static_cast<double>(b) * snap.beat);
        const bool is_bar = (b % snap.beats == 0);
        const ImU32 line_col = is_bar ? skin32(78, 86, 108, 255) : skin32(42, 46, 58, 255);
        dl->AddLine(ImVec2(x, origin.y + (is_bar ? 0.0f : rulerHeight() * 0.5f)),
                    ImVec2(x, origin.y + size.y), line_col, is_bar ? 1.3f : 1.0f);
        if (is_bar) {
            char bar_lbl[32];
            std::snprintf(bar_lbl, sizeof(bar_lbl), "%lld", static_cast<long long>(b / snap.beats + 1));
            dl->AddText(ImVec2(x + 4.0f, origin.y + rulerHeight() - ImGui::GetFontSize() - 2.0f), skin32(205, 214, 232, 255), bar_lbl);
        }
    }
    const bool on_loop = loop_.update(studio_, hovered, origin.x, origin.x + size.x, origin.y, rulerHeight(), snap, secToX, xToSec);
    dl->AddLine(ImVec2(origin.x, origin.y + rulerHeight()),
                ImVec2(origin.x + size.x, origin.y + rulerHeight()), skin32(78, 86, 106, 255), 1.0f);

    // Click / Drag Ruler to Scrub Playhead
    const bool in_ruler = hovered && (mouse.y >= origin.y && mouse.y <= origin.y + rulerHeight());
    if (in_ruler && !on_loop && drag_kind_ == DragKind::None && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) ||
                     ImGui::IsMouseDragging(ImGuiMouseButton_Left))) {
        const double target_sec = snap.round(xToSec(mouse.x));
        engine_.seekSamples(static_cast<std::uint64_t>(std::llround(target_sec * static_cast<double>(sr))));
    }

    // Track Lanes & Clips (clipped strictly below the top bar/beat ruler!)
    dl->PushClipRect(ImVec2(origin.x, origin.y + rulerHeight()),
                     ImVec2(origin.x + size.x, origin.y + size.y), true);

    if (std::all_of(project_.tracks.begin(), project_.tracks.end(), [](const auto& t) { return t.clips.empty(); }))
        emptyState(ImVec2(origin.x, origin.y + rulerHeight()), ImVec2(origin.x + size.x, origin.y + size.y), "Nothing here yet",
                   "Drop audio or MIDI files here, drag a sound from the browser, or double-click the lane of a voice or MIDI track to write notes.");

    // Keyboard shortcuts and menus work on what is selected; the lane under the mouse is where things are dropped.
    const auto laneAt = [&](float y) { return static_cast<int>(std::floor((y - origin.y - rulerHeight() + scroll_y_) / track_height_)); };
    const auto trackAt = [&](int lane) -> melovio::state::Track* {
        return lane >= 0 && lane < static_cast<int>(project_.tracks.size()) ? &project_.tracks[static_cast<std::size_t>(lane)] : nullptr;
    };
    if (drag_kind_ == DragKind::Move && drag_moved_ && drag_lanes_ != 0)
        for (const auto& piece : drag_cargo_.pieces) {
            const float y = origin.y + rulerHeight() + static_cast<float>(static_cast<int>(piece.lane) + drag_lanes_) * track_height_ - scroll_y_;
            dl->AddRectFilled(ImVec2(origin.x, y), ImVec2(origin.x + size.x, y + track_height_), skin32(72, 188, 245, 30));
        }

    bool clicked_any_clip = false;
    bool hovered_clip_resize = false;
    bool hovered_clip_body = false;
    for (std::size_t ti = 0u; ti < project_.tracks.size(); ++ti) {
        auto& tr = project_.tracks[ti];
        const float lane_y0 = origin.y + rulerHeight() + static_cast<float>(ti) * track_height_ - scroll_y_;
        const float lane_y1 = lane_y0 + track_height_;
        if (lane_y1 < origin.y + rulerHeight() || lane_y0 > origin.y + size.y) continue;

        if (ti % 2u == 1u) {
            dl->AddRectFilled(ImVec2(origin.x, lane_y0), ImVec2(origin.x + size.x, lane_y1),
                              skin32(25, 28, 35, 180));
        }
        dl->AddLine(ImVec2(origin.x, lane_y1), ImVec2(origin.x + size.x, lane_y1),
                    skin32(42, 46, 58, 255), 1.0f);

        for (auto& clip : tr.clips) {
            const float x0 = secToX(clip.start_sec);
            const float x1 = secToX(clip.start_sec + clip.duration_sec);
            const float carried = drag_kind_ == DragKind::Move && clip.selected ? static_cast<float>(drag_lanes_) * track_height_ : 0.0f;
            const float y0 = lane_y0 + 3.0f + carried;
            const float y1 = lane_y1 - 4.0f + carried;
            if (x1 < origin.x || x0 > origin.x + size.x) continue;

            const ImVec2 p0(std::max(x0, origin.x), y0);
            const ImVec2 p1(std::min(x1, origin.x + size.x), y1);

            dl->AddRectFilled(p0, p1, toImU32(tr.color, clip.selected ? 0.44f : 0.28f), 4.0f);
            dl->AddRectFilled(p0, ImVec2(p1.x, std::min(p1.y, y0 + 18.0f)),
                              toImU32(tr.color, clip.selected ? 0.78f : 0.55f), 4.0f);

            // Multi-LOD Waveform Peak Rendering
            if (clip.asset_id != 0u) {
                auto peaks = peak_worker_.getPeaks(clip.asset_id);
                if (peaks) {
                    const double samples_per_px = static_cast<double>(peaks->sample_rate) / pixels_per_sec_;
                    const auto& lvl = peaks->chooseLevel(samples_per_px);
                    const float wave_y0 = y0 + 20.0f;
                    const float wave_y1 = y1 - 3.0f;
                    const float mid_y = 0.5f * (wave_y0 + wave_y1);
                    const float half_h = std::max(2.0f, 0.5f * (wave_y1 - wave_y0));

                    const int px_start = static_cast<int>(std::floor(p0.x));
                    const int px_end = static_cast<int>(std::ceil(p1.x));
                    const ImU32 wave_col = skin32(226, 240, 252, 220);

                    for (int px = px_start; px < px_end; ++px) {
                        const double rel_sec = xToSec(static_cast<float>(px)) - clip.start_sec;
                        const double src_sec = clip.source_offset_sec + rel_sec;
                        if (src_sec < 0.0) continue;
                        const auto sample_idx = static_cast<std::size_t>(
                            src_sec * static_cast<double>(peaks->sample_rate));
                        const std::size_t bin_idx = sample_idx / lvl.samples_per_bin;
                        if (bin_idx >= lvl.bins.size()) break;

                        const auto& bin = lvl.bins[bin_idx];
                        const float top = mid_y - std::clamp(bin.max_val, -1.0f, 1.0f) * half_h;
                        const float bot = mid_y - std::clamp(bin.min_val, -1.0f, 1.0f) * half_h;
                        dl->AddLine(ImVec2(static_cast<float>(px), top),
                                    ImVec2(static_cast<float>(px), std::max(top + 1.0f, bot)),
                                    wave_col, 1.0f);
                    }
                } else {
                    dl->AddText(ImVec2(p0.x + 6.0f, y0 + 22.0f),
                                skin32(200, 210, 225, 180), "Analyzing waveform...");
                }
            }

            if (clip.fade_in_sec > 0.0) {
                const float fx = std::min(x1, secToX(clip.start_sec + clip.fade_in_sec));
                dl->AddTriangleFilled(ImVec2(x0, y0 + 18.0f), ImVec2(fx, y0 + 18.0f),
                                      ImVec2(x0, y1), skin32(10, 12, 16, 130));
                dl->AddLine(ImVec2(x0, y1), ImVec2(fx, y0 + 18.0f), skin32(255, 255, 255, 210), 1.5f);
            }
            if (clip.fade_out_sec > 0.0) {
                const float fx = std::max(x0, secToX(clip.start_sec + clip.duration_sec - clip.fade_out_sec));
                dl->AddTriangleFilled(ImVec2(fx, y0 + 18.0f), ImVec2(x1, y0 + 18.0f),
                                      ImVec2(x1, y1), skin32(10, 12, 16, 130));
                dl->AddLine(ImVec2(fx, y0 + 18.0f), ImVec2(x1, y1), skin32(255, 255, 255, 210), 1.5f);
            }

            const float fin_x = std::clamp(secToX(clip.start_sec + clip.fade_in_sec), x0, x1);
            const float fout_x = std::clamp(secToX(clip.start_sec + clip.duration_sec - clip.fade_out_sec), x0, x1);
            dl->AddCircleFilled(ImVec2(fin_x, y0 + 20.0f), 4.0f, skin32(250, 250, 255, 210));
            dl->AddCircleFilled(ImVec2(fout_x, y0 + 20.0f), 4.0f, skin32(250, 250, 255, 210));

            dl->AddRect(p0, p1,
                        clip.selected ? skin32(255, 255, 255, 235) : toImU32(tr.color, 0.9f),
                        4.0f, 0, clip.selected ? 2.0f : 1.0f);
            dl->AddText(ImVec2(p0.x + 6.0f, y0 + 2.0f), skin32(245, 248, 255, 255), (playsNotes(tr) ? tr.name : clip.name).c_str());

            if (hovered && !in_ruler && mouse.x >= x0 && mouse.x <= x1 && mouse.y >= y0 && mouse.y <= y1) {
                const bool near_edge = (mouse.x <= x0 + 8.0f) || (mouse.x >= x1 - 8.0f) ||
                                       (std::fabs(mouse.x - fin_x) <= 7.0f && mouse.y <= y0 + 28.0f) ||
                                       (std::fabs(mouse.x - fout_x) <= 7.0f && mouse.y <= y0 + 28.0f);
                if (near_edge) hovered_clip_resize = true;
                else hovered_clip_body = true;
            }
            if (hovered && !in_ruler && drag_kind_ == DragKind::None &&
                ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
                mouse.x >= x0 && mouse.x <= x1 && mouse.y >= y0 && mouse.y <= y1) {
                clicked_any_clip = true;
                auto ids = chosen();
                const auto at = std::find(ids.begin(), ids.end(), clip.id);
                if (io.KeyCtrl || io.KeyShift) {
                    if (at != ids.end()) ids.erase(at);
                    else ids.insert(ids.begin(), clip.id);
                    melovio::state::selectClips(project_, ids);
                } else if (at == ids.end()) {
                    ids = {clip.id};
                    project_.selectSingleClip(clip.id);
                }
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    project_.selectSingleClip(clip.id);
                    if (tr.type == melovio::state::TrackType::VocalSynth) actions.open_vocal_track_id = tr.id;
                    else if (tr.type == melovio::state::TrackType::Midi) actions.open_midi_track_id = tr.id;
                    else actions.open_audio = true;
                    continue;
                }
                if (!clip.selected) continue;       // it was taken out of the selection
                drag_edit_.emplace(project_);
                drag_cargo_ = melovio::state::copyClips(project_, ids);
                drag_clip_id_ = clip.id;
                drag_before_ = clip;
                drag_from_ = mouse;
                drag_from_lane_ = laneAt(mouse.y);
                drag_shift_ = 0.0;
                drag_lanes_ = 0;
                drag_moved_ = false;

                const bool near_fade_in = (std::fabs(mouse.x - fin_x) <= 7.0f && mouse.y <= y0 + 28.0f);
                const bool near_fade_out = (std::fabs(mouse.x - fout_x) <= 7.0f && mouse.y <= y0 + 28.0f);
                if (near_fade_in) {
                    drag_kind_ = DragKind::FadeIn;
                } else if (near_fade_out) {
                    drag_kind_ = DragKind::FadeOut;
                } else if (mouse.x <= x0 + 8.0f) {
                    drag_kind_ = DragKind::TrimLeft;
                } else if (mouse.x >= x1 - 8.0f) {
                    drag_kind_ = DragKind::TrimRight;
                } else {
                    drag_kind_ = DragKind::Move;
                }
            }
        }
    }
    dl->PopClipRect(); // end lanes clip rect

    if (drag_kind_ == DragKind::TrimLeft || drag_kind_ == DragKind::TrimRight ||
        drag_kind_ == DragKind::FadeIn || drag_kind_ == DragKind::FadeOut ||
        (drag_kind_ == DragKind::None && hovered_clip_resize)) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    } else if (drag_kind_ == DragKind::Move || (drag_kind_ == DragKind::None && hovered_clip_body)) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    // An empty place: a click goes there, a drag selects what is inside the box, a double-click opens the notes.
    if (hovered && !in_ruler && !clicked_any_clip && drag_kind_ == DragKind::None && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const auto* t = trackAt(laneAt(mouse.y));
        if (t) project_.selected_track_id = t->id;
        if (t && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            if (t->type == melovio::state::TrackType::VocalSynth) actions.open_vocal_track_id = t->id;
            else if (t->type == melovio::state::TrackType::Midi) actions.open_midi_track_id = t->id;
        } else {
            drag_kind_ = DragKind::Box;
            drag_from_ = mouse;
            drag_from_sec_ = xToSec(mouse.x);
            drag_moved_ = false;
            box_kept_ = io.KeyCtrl || io.KeyShift ? chosen() : std::vector<std::uint64_t>{};
            melovio::state::selectClips(project_, box_kept_);
        }
    }
    if (hovered && !in_ruler && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        menu_sec_ = xToSec(mouse.x);
        const auto* t = trackAt(laneAt(mouse.y));
        menu_track_id_ = t ? t->id : 0u;
        const melovio::state::Clip* under = nullptr;
        if (t) for (const auto& c : t->clips) if (menu_sec_ >= c.start_sec && menu_sec_ <= c.start_sec + c.duration_sec) under = &c;
        if (!under) project_.clearClipSelection();
        else if (!under->selected) project_.selectSingleClip(under->id);
        ImGui::OpenPopup("##ClipMenu");
    }

    // Active Drag Update & Undo Commit
    if (drag_kind_ != DragKind::None && !drag_moved_) drag_moved_ = std::fabs(mouse.x - drag_from_.x) > 3.0f || std::fabs(mouse.y - drag_from_.y) > 6.0f;
    if (drag_kind_ == DragKind::Box) {
        if (drag_moved_) {
            const float ax = secToX(drag_from_sec_);
            const ImVec2 a(std::min(ax, mouse.x), std::max(origin.y + rulerHeight(), std::min(drag_from_.y, mouse.y))), b(std::max(ax, mouse.x), std::max(drag_from_.y, mouse.y));
            dl->AddRectFilled(a, b, skin32(72, 188, 245, 36));
            dl->AddRect(a, b, skin32(72, 188, 245, 220));
            auto ids = box_kept_;
            for (int lane = std::max(0, laneAt(a.y)); lane <= laneAt(b.y); ++lane)
                if (const auto* t = trackAt(lane))
                    for (const auto& c : t->clips) if (secToX(c.start_sec) < b.x && secToX(c.start_sec + c.duration_sec) > a.x) ids.push_back(c.id);
            melovio::state::selectClips(project_, ids);
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (!drag_moved_) engine_.seekSamples(static_cast<std::uint64_t>(std::llround(snap.round(drag_from_sec_) * static_cast<double>(sr))));
            drag_kind_ = DragKind::None;
        }
    } else if (drag_kind_ != DragKind::None) {
        auto* clip = project_.findClip(drag_clip_id_);
        const double delta_sec = static_cast<double>(mouse.x - drag_from_.x) / pixels_per_sec_;
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (clip && drag_moved_) switch (drag_kind_) {
                case DragKind::Move: {
                    // Recordings snap with their start; clips with notes keep their notes on the beat.
                    const auto* t = project_.findTrack(project_.selected_track_id);
                    drag_shift_ = std::fabs(mouse.x - drag_from_.x) < 3.0f ? 0.0 : t && playsNotes(*t) ? snap.distance(delta_sec) : snap.round(drag_before_.start_sec + delta_sec) - drag_before_.start_sec;
                    drag_shift_ = std::max(drag_shift_, melovio::state::earliestShift(drag_cargo_));
                    const int lanes = laneAt(mouse.y) - drag_from_lane_;
                    if (melovio::state::canPlace(project_, drag_cargo_, lanes)) drag_lanes_ = lanes;
                    for (const auto& piece : drag_cargo_.pieces)
                        if (auto* c = project_.findClip(piece.content.clips.front().id)) {
                            const auto& was = piece.content.clips.front();
                            const double front = std::min(0.0, was.start_sec + drag_shift_);    // what would be before the song
                            c->start_sec = was.start_sec + drag_shift_ - front;
                            c->source_offset_sec = was.source_offset_sec - front;
                            c->duration_sec = std::max(0.01, was.duration_sec + front);
                        }
                    break;
                }
                case DragKind::TrimLeft: {
                    const double new_start = snap.round(drag_before_.start_sec + delta_sec);
                    const double shift = std::clamp(new_start, std::max(0.0, drag_before_.start_sec - drag_before_.source_offset_sec), drag_before_.start_sec + drag_before_.duration_sec - 0.05) - drag_before_.start_sec;
                    clip->start_sec = drag_before_.start_sec + shift;
                    clip->duration_sec = drag_before_.duration_sec - shift;
                    clip->source_offset_sec = drag_before_.source_offset_sec + shift;
                    clip->fade_in_sec = std::min(drag_before_.fade_in_sec, clip->duration_sec * 0.5);
                    break;
                }
                case DragKind::TrimRight: {
                    const double new_end = snap.round(drag_before_.start_sec + drag_before_.duration_sec + delta_sec);
                    double max_dur = 3600.0;
                    if (auto asset = project_.findAsset(clip->asset_id)) max_dur = std::max(0.05, asset->durationSeconds() - clip->source_offset_sec);
                    clip->duration_sec = std::clamp(new_end - clip->start_sec, 0.05, max_dur);
                    clip->fade_out_sec = std::min(drag_before_.fade_out_sec, clip->duration_sec * 0.5);
                    break;
                }
                case DragKind::FadeIn: clip->fade_in_sec = std::clamp(drag_before_.fade_in_sec + delta_sec, 0.0, clip->duration_sec - clip->fade_out_sec); break;
                case DragKind::FadeOut: clip->fade_out_sec = std::clamp(drag_before_.fade_out_sec - delta_sec, 0.0, clip->duration_sec - clip->fade_in_sec); break;
                case DragKind::Box:
                case DragKind::None: break;
            }
            if (drag_moved_) project_.markDirty();
        } else {
            if (!drag_moved_) {
                if (!io.KeyCtrl && !io.KeyShift) project_.selectSingleClip(drag_clip_id_);
            } else if (drag_edit_) {
                const bool moving = drag_kind_ == DragKind::Move;
                if (moving) {
                    std::vector<std::uint64_t> ids;
                    for (const auto& piece : drag_cargo_.pieces) ids.push_back(piece.content.clips.front().id);
                    drag_edit_->revert();
                    if (drag_shift_ != 0.0 || drag_lanes_ != 0) melovio::state::placeClips(project_, melovio::state::cutClips(project_, ids), drag_shift_, drag_lanes_, false);
                } else {
                    for (auto& t : project_.tracks) if (playsNotes(t)) melovio::state::tidyNoteClips(t);
                }
                drag_edit_->commit(undo_stack_, moving ? "Move Clips" : drag_kind_ == DragKind::TrimLeft || drag_kind_ == DragKind::TrimRight ? "Trim Clip" : "Fade Clip");
            }
            drag_edit_.reset();
            drag_cargo_ = {};
            drag_lanes_ = 0;
            drag_kind_ = DragKind::None;
        }
    }
    clipMenu(actions, menu_sec_);

    // Playhead vertical line
    const float ph_x = secToX(playhead_sec);
    if (ph_x >= origin.x && ph_x <= origin.x + size.x) {
        dl->AddLine(ImVec2(ph_x, origin.y), ImVec2(ph_x, origin.y + size.y),
                    skin32(72, 232, 210, 240), 2.0f);
        dl->AddTriangleFilled(ImVec2(ph_x - 6.0f, origin.y),
                              ImVec2(ph_x + 6.0f, origin.y),
                              ImVec2(ph_x, origin.y + 10.0f),
                              skin32(72, 232, 210, 255));
    }

    dl->PopClipRect();
    ImGui::EndChild();
    ImGui::End();
    return actions;
}

} // namespace melovio::ui

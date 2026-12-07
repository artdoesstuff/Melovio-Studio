#include "TimelineView.hpp"

#include "../engine/AudioImporter.hpp"
#include "../state/ProjectCommands.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace melovio::ui {

namespace {
constexpr const char* kSnapLabels[5] = {"1/1 (Bar)", "1/4 (Beat)", "1/8", "1/16", "Off"};
constexpr float kHeaderWidth = 240.0f;
constexpr float kRulerHeight = 28.0f;

ImU32 toImU32(const std::array<float, 4>& c, float alpha_override = -1.0f) {
    return ImGui::ColorConvertFloat4ToU32(
        ImVec4(c[0], c[1], c[2], (alpha_override >= 0.0f) ? alpha_override : c[3]));
}
} // namespace

TimelineView::TimelineView(melovio::state::Project& project,
                           melovio::state::UndoStack& undo_stack,
                           melovio::engine::EngineBridge& engine,
                           melovio::dsp::PeakCacheWorker& peak_worker)
    : project_(project)
    , undo_stack_(undo_stack)
    , engine_(engine)
    , peak_worker_(peak_worker) {}

double TimelineView::secondsPerBeat(double bpm, int sig_den) const noexcept {
    const double safe_bpm = std::clamp(bpm, 20.0, 999.0);
    const int safe_den = (sig_den > 0) ? sig_den : 4;
    return (60.0 / safe_bpm) * (4.0 / static_cast<double>(safe_den));
}

double TimelineView::snapTime(double sec, double bpm, int sig_num, int sig_den) const noexcept {
    if (sec < 0.0) sec = 0.0;
    if (snap_mode_ == SnapMode::Off) return sec;

    const double beat_sec = secondsPerBeat(bpm, sig_den);
    double grid_sec = beat_sec;
    switch (snap_mode_) {
        case SnapMode::Bar:       grid_sec = beat_sec * std::max(1, sig_num); break;
        case SnapMode::Quarter:   grid_sec = beat_sec; break;
        case SnapMode::Eighth:    grid_sec = beat_sec * 0.5; break;
        case SnapMode::Sixteenth: grid_sec = beat_sec * 0.25; break;
        case SnapMode::Off:       return sec;
    }
    if (grid_sec <= 1e-6) return sec;
    return std::max(0.0, std::round(sec / grid_sec) * grid_sec);
}

bool TimelineView::importAudioPath(const std::string& path) {
    const std::uint32_t sr = engine_.telemetry().sample_rate.load(std::memory_order_relaxed);
    auto res = melovio::engine::importAudioFile(path, sr);
    if (!res.ok()) {
        status_msg_ = res.error;
        return false;
    }

    project_.registerAsset(res.asset);
    peak_worker_.requestPeaks(res.asset);

    std::uint64_t target_track_id = 0;
    if (auto* sel = project_.findTrack(project_.selected_track_id)) {
        if (sel->type == melovio::state::TrackType::Audio) target_track_id = sel->id;
    }
    if (target_track_id == 0) {
        for (const auto& t : project_.tracks) {
            if (t.type == melovio::state::TrackType::Audio) {
                target_track_id = t.id;
                break;
            }
        }
    }
    if (target_track_id == 0) {
        auto add_cmd = std::make_unique<melovio::state::AddTrackCommand>(
            project_, melovio::state::TrackType::Audio);
        target_track_id = add_cmd->createdTrackId();
        undo_stack_.pushAndExecute(std::move(add_cmd));
    }

    const double playhead_sec =
        static_cast<double>(engine_.telemetry().playhead_samples.load(std::memory_order_relaxed)) /
        static_cast<double>(std::max<std::uint32_t>(1u, sr));

    melovio::state::Clip clip;
    clip.name = res.asset->display_name;
    clip.asset_id = res.asset->id;
    clip.start_sec = playhead_sec;
    clip.duration_sec = std::max(0.05, res.asset->durationSeconds());
    clip.source_offset_sec = 0.0;
    clip.fade_in_sec = 0.0;
    clip.fade_out_sec = 0.0;
    clip.gain = 1.0f;

    undo_stack_.pushAndExecute(
        std::make_unique<melovio::state::AddClipCommand>(project_, target_track_id, std::move(clip)));

    status_msg_ = "Imported " + res.asset->display_name;
    return true;
}

void TimelineView::splitSelectedClipAtPlayhead() {
    if (project_.selected_clip_id == 0u) return;
    std::uint64_t track_id = 0u;
    auto* clip = project_.findClip(project_.selected_clip_id, &track_id);
    if (!clip) return;

    const std::uint32_t sr = engine_.telemetry().sample_rate.load(std::memory_order_relaxed);
    const double playhead_sec =
        static_cast<double>(engine_.telemetry().playhead_samples.load(std::memory_order_relaxed)) /
        static_cast<double>(std::max<std::uint32_t>(1u, sr));

    if (playhead_sec > clip->start_sec + 0.01 &&
        playhead_sec < clip->start_sec + clip->duration_sec - 0.01) {
        undo_stack_.pushAndExecute(std::make_unique<melovio::state::SplitClipCommand>(
            project_, track_id, clip->id, playhead_sec));
        status_msg_ = "Split clip at playhead";
    }
}

void TimelineView::duplicateSelectedClip() {
    if (project_.selected_clip_id == 0u) return;
    std::uint64_t track_id = 0u;
    if (!project_.findClip(project_.selected_clip_id, &track_id)) return;
    undo_stack_.pushAndExecute(std::make_unique<melovio::state::DuplicateClipCommand>(
        project_, track_id, project_.selected_clip_id));
    status_msg_ = "Duplicated clip";
}

void TimelineView::deleteSelectedClip() {
    if (project_.selected_clip_id == 0u) return;
    std::uint64_t track_id = 0u;
    if (!project_.findClip(project_.selected_clip_id, &track_id)) return;
    undo_stack_.pushAndExecute(std::make_unique<melovio::state::DeleteClipCommand>(
        project_, track_id, project_.selected_clip_id));
    status_msg_ = "Deleted clip";
}

TimelineActions TimelineView::render() {
    TimelineActions actions{};
    if (!ImGui::Begin("Timeline / Arrangement")) {
        ImGui::End();
        return actions;
    }

    const auto& tel = engine_.telemetry();
    const std::uint32_t sr = std::max<std::uint32_t>(1u, tel.sample_rate.load(std::memory_order_relaxed));
    const double bpm = tel.bpm.load(std::memory_order_relaxed);
    const int sig_num = tel.time_sig_num.load(std::memory_order_relaxed);
    const int sig_den = tel.time_sig_den.load(std::memory_order_relaxed);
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
    ImGui::SetNextItemWidth(104.0f);
    int snap_idx = static_cast<int>(snap_mode_);
    if (ImGui::Combo("Snap", &snap_idx, kSnapLabels, 5)) {
        snap_mode_ = static_cast<SnapMode>(snap_idx);
    }

    ImGui::SameLine(0.0f, 10.0f);
    const bool has_clip = (project_.selected_clip_id != 0u);
    ImGui::BeginDisabled(!has_clip);
    if (ImGui::Button("Split (S)")) splitSelectedClipAtPlayhead();
    ImGui::SameLine();
    if (ImGui::Button("Dup (Ctrl+D)")) duplicateSelectedClip();
    ImGui::SameLine();
    if (ImGui::Button("Del")) deleteSelectedClip();
    ImGui::EndDisabled();

    ImGui::SameLine(0.0f, 12.0f);
    ImGui::SetNextItemWidth(72.0f);
    ImGui::SliderFloat("Track H", &track_height_, 48.0f, 140.0f, "%.0fpx");

    if (!status_msg_.empty()) {
        ImGui::SameLine(0.0f, 12.0f);
        ImGui::TextDisabled("%s", status_msg_.c_str());
    }

    ImGui::Separator();

    // ---- Main Split Region: Track Headers (left) + Arrangement Canvas (right) ----
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float canvas_w = std::max(120.0f, avail.x - kHeaderWidth - 6.0f);
    const float total_h = std::max(160.0f, avail.y);
    const float lanes_view_h = std::max(60.0f, total_h - kRulerHeight - 10.0f);
    const float total_tracks_h = static_cast<float>(project_.tracks.size()) * track_height_;
    const float max_scroll_y = std::max(0.0f, total_tracks_h - lanes_view_h);
    scroll_y_ = std::clamp(scroll_y_, 0.0f, max_scroll_y);

    // Left Track Header Column (fixed ruler spacer + scrollable track list synchronized with canvas)
    ImGui::BeginChild("##TrackHeadersOuter", ImVec2(kHeaderWidth, total_h), true,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImGui::TextDisabled("Tracks (%zu)  [Wheel: Scroll]", project_.tracks.size());
    ImGui::SetCursorPosY(kRulerHeight);

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f, 0.0f));
    ImGui::BeginChild("##TrackHeadersList", ImVec2(0.0f, 0.0f), false,
                      ImGuiWindowFlags_AlwaysVerticalScrollbar);
    if (sync_header_scroll_y_) {
        ImGui::SetScrollY(scroll_y_);
        sync_header_scroll_y_ = false;
    }

    std::uint64_t track_to_delete = 0u;
    for (std::size_t ti = 0u; ti < project_.tracks.size(); ++ti) {
        auto& tr = project_.tracks[ti];
        ImGui::PushID(static_cast<int>(tr.id));

        const bool is_sel = (project_.selected_track_id == tr.id);
        ImGui::PushStyleColor(ImGuiCol_ChildBg,
                              is_sel ? ImVec4(0.17f, 0.21f, 0.28f, 1.0f)
                                     : ImVec4(0.12f, 0.13f, 0.17f, 1.0f));
        ImGui::BeginChild("##TrRow", ImVec2(-2.0f, track_height_ - 2.0f), true,
                          ImGuiWindowFlags_NoScrollbar);

        if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            project_.selected_track_id = tr.id;
        }

        if (ImGui::ColorButton("##Color", ImVec4(tr.color[0], tr.color[1], tr.color[2], 1.0f),
                               ImGuiColorEditFlags_NoTooltip, ImVec2(14.0f, 14.0f))) {
            editing_track_id_ = tr.id;
            std::strncpy(rename_buf_, tr.name.c_str(), sizeof(rename_buf_) - 1u);
            rename_buf_[sizeof(rename_buf_) - 1u] = '\0';
            for (int k = 0; k < 4; ++k) color_buf_[k] = tr.color[static_cast<std::size_t>(k)];
            ImGui::OpenPopup("##EditTrackPopup");
        }
        ImGui::SameLine();
        const char* badge = (tr.type == melovio::state::TrackType::Audio) ? "AUD"
                          : (tr.type == melovio::state::TrackType::VocalSynth) ? "VOC" : "MID";
        ImGui::TextDisabled("[%s]", badge);
        ImGui::SameLine();
        ImGui::TextUnformatted(tr.name.c_str());

        if (ImGui::BeginPopup("##EditTrackPopup")) {
            ImGui::InputText("Name", rename_buf_, sizeof(rename_buf_));
            ImGui::ColorEdit3("Color", color_buf_);
            if (ImGui::Button("Apply")) {
                std::array<float, 4> col = {color_buf_[0], color_buf_[1], color_buf_[2], 1.0f};
                undo_stack_.pushAndExecute(std::make_unique<melovio::state::RenameRecolorTrackCommand>(
                    project_, tr.id, std::string(rename_buf_), col));
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        // M / S / R / Edit / Roll / Delete buttons
        {
            const bool pushed_m = tr.mute;
            if (pushed_m) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.74f, 0.28f, 0.24f, 1.0f));
            if (ImGui::SmallButton("M")) { tr.mute = !tr.mute; project_.markDirty(); }
            if (pushed_m) ImGui::PopStyleColor();
        }

        ImGui::SameLine();
        {
            const bool pushed_s = tr.solo;
            if (pushed_s) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.80f, 0.64f, 0.18f, 1.0f));
            if (ImGui::SmallButton("S")) { tr.solo = !tr.solo; project_.markDirty(); }
            if (pushed_s) ImGui::PopStyleColor();
        }

        ImGui::SameLine();
        {
            const bool pushed_r = tr.record_arm;
            if (pushed_r) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.82f, 0.18f, 0.22f, 1.0f));
            if (ImGui::SmallButton("R")) { tr.record_arm = !tr.record_arm; project_.markDirty(); }
            if (pushed_r) ImGui::PopStyleColor();
        }

        ImGui::SameLine();
        if (ImGui::SmallButton("Edit")) {
            editing_track_id_ = tr.id;
            std::strncpy(rename_buf_, tr.name.c_str(), sizeof(rename_buf_) - 1u);
            rename_buf_[sizeof(rename_buf_) - 1u] = '\0';
            for (int k = 0; k < 4; ++k) color_buf_[k] = tr.color[static_cast<std::size_t>(k)];
            ImGui::OpenPopup("##EditTrackPopup");
        }

        if (tr.type == melovio::state::TrackType::VocalSynth) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Roll")) actions.open_vocal_track_id = tr.id;
        } else if (tr.type == melovio::state::TrackType::Midi) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Roll")) actions.open_midi_track_id = tr.id;
        }

        ImGui::SameLine();
        if (ImGui::SmallButton("X")) {
            track_to_delete = tr.id;
        }

        ImGui::EndChild();
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        ImGui::PopStyleColor();
        ImGui::PopID();
    }

    // Read synchronized scroll_y from the Track Headers scrollbar
    scroll_y_ = ImGui::GetScrollY();

    ImGui::EndChild();
    ImGui::PopStyleVar();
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
    const ImVec2 size = ImGui::GetContentRegionAvail();
    ImGui::InvisibleButton("##TimelineInteract", size,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);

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
            auto cmd = std::make_unique<melovio::state::AddTrackCommand>(
                project_, melovio::state::TrackType::Midi, inst_name);
            const std::uint64_t new_id = cmd->createdTrackId();
            undo_stack_.pushAndExecute(std::move(cmd));
            if (auto* nt = project_.findTrack(new_id)) {
                nt->midi.instrument_name = inst_name;
                ++nt->midi.content_version;
                project_.markDirty();
            }
            actions.open_midi_track_id = new_id;
            status_msg_ = "Added MIDI track: " + inst_name;
        }
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("MELOVIO_SFX")) {
            actions.dropped_sfx_id = std::string(static_cast<const char*>(payload->Data));
            actions.dropped_sfx_sec = snapTime(xToSec(mouse.x), bpm, sig_num, sig_den);
            status_msg_ = "Dropped SFX: " + actions.dropped_sfx_id;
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
            pixels_per_sec_ = std::clamp(pixels_per_sec_ * factor, 15.0, 2400.0);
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
    dl->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(20, 22, 27, 255));
    dl->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + kRulerHeight), IM_COL32(28, 31, 39, 255));

    // Beat & Bar Grid Lines
    const double beat_sec = secondsPerBeat(bpm, sig_den);
    const double visible_end_sec = xToSec(origin.x + size.x);
    const auto first_beat = static_cast<std::int64_t>(std::floor(scroll_sec_ / beat_sec));
    const auto last_beat = static_cast<std::int64_t>(std::ceil(visible_end_sec / beat_sec)) + 1;

    for (std::int64_t b = std::max<std::int64_t>(0, first_beat); b <= last_beat; ++b) {
        const double sec = static_cast<double>(b) * beat_sec;
        const float x = secToX(sec);
        const bool is_bar = (b % std::max(1, sig_num) == 0);
        const ImU32 line_col = is_bar ? IM_COL32(78, 86, 108, 255) : IM_COL32(42, 46, 58, 255);
        dl->AddLine(ImVec2(x, origin.y + (is_bar ? 0.0f : kRulerHeight * 0.5f)),
                    ImVec2(x, origin.y + size.y), line_col, is_bar ? 1.3f : 1.0f);
        if (is_bar) {
            char bar_lbl[32];
            std::snprintf(bar_lbl, sizeof(bar_lbl), "%lld",
                          static_cast<long long>(b / std::max(1, sig_num) + 1));
            dl->AddText(ImVec2(x + 4.0f, origin.y + 6.0f), IM_COL32(205, 214, 232, 255), bar_lbl);
        }
    }
    // Loop region indicator bar on the top of the ruler when Loop is enabled
    if (tel.loop_enabled.load(std::memory_order_relaxed)) {
        const double l0_sec = static_cast<double>(tel.loop_start_samples.load(std::memory_order_relaxed)) / static_cast<double>(sr);
        const double l1_sec = static_cast<double>(tel.loop_end_samples.load(std::memory_order_relaxed)) / static_cast<double>(sr);
        const float lx0 = std::max(origin.x, secToX(l0_sec));
        const float lx1 = std::min(origin.x + size.x, secToX(l1_sec));
        if (lx1 > lx0) {
            dl->AddRectFilled(ImVec2(lx0, origin.y), ImVec2(lx1, origin.y + 4.0f), IM_COL32(72, 188, 245, 220));
            dl->AddRectFilled(ImVec2(lx0, origin.y + 4.0f), ImVec2(lx1, origin.y + kRulerHeight), IM_COL32(72, 188, 245, 28));
        }
    }
    dl->AddLine(ImVec2(origin.x, origin.y + kRulerHeight),
                ImVec2(origin.x + size.x, origin.y + kRulerHeight), IM_COL32(78, 86, 106, 255), 1.0f);

    // Click / Drag Ruler to Scrub Playhead
    const bool in_ruler = hovered && (mouse.y >= origin.y && mouse.y <= origin.y + kRulerHeight);
    if (in_ruler && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) ||
                     ImGui::IsMouseDragging(ImGuiMouseButton_Left))) {
        const double target_sec = snapTime(xToSec(mouse.x), bpm, sig_num, sig_den);
        engine_.seekSamples(static_cast<std::uint64_t>(std::llround(target_sec * static_cast<double>(sr))));
    }

    // Track Lanes & Clips (clipped strictly below the top bar/beat ruler!)
    dl->PushClipRect(ImVec2(origin.x, origin.y + kRulerHeight),
                     ImVec2(origin.x + size.x, origin.y + size.y), true);

    bool clicked_any_clip = false;
    bool hovered_clip_resize = false;
    bool hovered_clip_body = false;
    for (std::size_t ti = 0u; ti < project_.tracks.size(); ++ti) {
        auto& tr = project_.tracks[ti];
        const float lane_y0 = origin.y + kRulerHeight + static_cast<float>(ti) * track_height_ - scroll_y_;
        const float lane_y1 = lane_y0 + track_height_;
        if (lane_y1 < origin.y + kRulerHeight || lane_y0 > origin.y + size.y) continue;

        if (ti % 2u == 1u) {
            dl->AddRectFilled(ImVec2(origin.x, lane_y0), ImVec2(origin.x + size.x, lane_y1),
                              IM_COL32(25, 28, 35, 180));
        }
        dl->AddLine(ImVec2(origin.x, lane_y1), ImVec2(origin.x + size.x, lane_y1),
                    IM_COL32(42, 46, 58, 255), 1.0f);

        for (auto& clip : tr.clips) {
            const float x0 = secToX(clip.start_sec);
            const float x1 = secToX(clip.start_sec + clip.duration_sec);
            const float y0 = lane_y0 + 3.0f;
            const float y1 = lane_y1 - 4.0f;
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
                    const ImU32 wave_col = IM_COL32(226, 240, 252, 220);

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
                                IM_COL32(200, 210, 225, 180), "Analyzing waveform...");
                }
            }

            if (clip.fade_in_sec > 0.0) {
                const float fx = std::min(x1, secToX(clip.start_sec + clip.fade_in_sec));
                dl->AddTriangleFilled(ImVec2(x0, y0 + 18.0f), ImVec2(fx, y0 + 18.0f),
                                      ImVec2(x0, y1), IM_COL32(10, 12, 16, 130));
                dl->AddLine(ImVec2(x0, y1), ImVec2(fx, y0 + 18.0f), IM_COL32(255, 255, 255, 210), 1.5f);
            }
            if (clip.fade_out_sec > 0.0) {
                const float fx = std::max(x0, secToX(clip.start_sec + clip.duration_sec - clip.fade_out_sec));
                dl->AddTriangleFilled(ImVec2(fx, y0 + 18.0f), ImVec2(x1, y0 + 18.0f),
                                      ImVec2(x1, y1), IM_COL32(10, 12, 16, 130));
                dl->AddLine(ImVec2(fx, y0 + 18.0f), ImVec2(x1, y1), IM_COL32(255, 255, 255, 210), 1.5f);
            }

            const float fin_x = std::clamp(secToX(clip.start_sec + clip.fade_in_sec), x0, x1);
            const float fout_x = std::clamp(secToX(clip.start_sec + clip.duration_sec - clip.fade_out_sec), x0, x1);
            dl->AddCircleFilled(ImVec2(fin_x, y0 + 20.0f), 4.0f, IM_COL32(250, 250, 255, 210));
            dl->AddCircleFilled(ImVec2(fout_x, y0 + 20.0f), 4.0f, IM_COL32(250, 250, 255, 210));

            dl->AddRect(p0, p1,
                        clip.selected ? IM_COL32(255, 255, 255, 235) : toImU32(tr.color, 0.9f),
                        4.0f, 0, clip.selected ? 2.0f : 1.0f);
            dl->AddText(ImVec2(p0.x + 6.0f, y0 + 2.0f), IM_COL32(245, 248, 255, 255), clip.name.c_str());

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
                project_.selectSingleClip(clip.id);
                drag_orig_track_id_ = tr.id;
                drag_cur_track_id_ = tr.id;
                drag_clip_id_ = clip.id;
                drag_before_ = clip;
                drag_start_mouse_x_ = mouse.x;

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

    if (hovered && !in_ruler && !clicked_any_clip && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        project_.clearClipSelection();
        const double target_sec = snapTime(xToSec(mouse.x), bpm, sig_num, sig_den);
        engine_.seekSamples(static_cast<std::uint64_t>(std::llround(target_sec * static_cast<double>(sr))));
    }

    // Active Drag Update & Undo Commit
    if (drag_kind_ != DragKind::None) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (auto* clip = project_.findClip(drag_clip_id_)) {
                const double delta_sec =
                    static_cast<double>(mouse.x - drag_start_mouse_x_) / pixels_per_sec_;

                switch (drag_kind_) {
                    case DragKind::Move: {
                        clip->start_sec = snapTime(drag_before_.start_sec + delta_sec, bpm, sig_num, sig_den);
                        project_.markDirty();
                        break;
                    }
                    case DragKind::TrimLeft: {
                        const double new_start =
                            snapTime(drag_before_.start_sec + delta_sec, bpm, sig_num, sig_den);
                        const double max_start = drag_before_.start_sec + drag_before_.duration_sec - 0.05;
                        const double clamped_start = std::clamp(new_start, 0.0, max_start);
                        const double shift = clamped_start - drag_before_.start_sec;
                        if (drag_before_.source_offset_sec + shift >= 0.0) {
                            clip->start_sec = clamped_start;
                            clip->duration_sec = drag_before_.duration_sec - shift;
                            clip->source_offset_sec = drag_before_.source_offset_sec + shift;
                            clip->fade_in_sec = std::min(clip->fade_in_sec, clip->duration_sec * 0.5);
                            project_.markDirty();
                        }
                        break;
                    }
                    case DragKind::TrimRight: {
                        const double new_end =
                            snapTime(drag_before_.start_sec + drag_before_.duration_sec + delta_sec,
                                     bpm, sig_num, sig_den);
                        double max_dur = 3600.0;
                        if (auto asset = project_.findAsset(clip->asset_id)) {
                            max_dur = std::max(0.05, asset->durationSeconds() - clip->source_offset_sec);
                        }
                        clip->duration_sec = std::clamp(new_end - clip->start_sec, 0.05, max_dur);
                        clip->fade_out_sec = std::min(clip->fade_out_sec, clip->duration_sec * 0.5);
                        project_.markDirty();
                        break;
                    }
                    case DragKind::FadeIn: {
                        const double new_fin = drag_before_.fade_in_sec + delta_sec;
                        clip->fade_in_sec = std::clamp(new_fin, 0.0, clip->duration_sec - clip->fade_out_sec);
                        project_.markDirty();
                        break;
                    }
                    case DragKind::FadeOut: {
                        const double new_fout = drag_before_.fade_out_sec - delta_sec;
                        clip->fade_out_sec = std::clamp(new_fout, 0.0, clip->duration_sec - clip->fade_in_sec);
                        project_.markDirty();
                        break;
                    }
                    case DragKind::None:
                        break;
                }
            }
        } else {
            if (auto* clip = project_.findClip(drag_clip_id_)) {
                const melovio::state::Clip after = *clip;
                const bool changed =
                    std::fabs(after.start_sec - drag_before_.start_sec) > 1e-6 ||
                    std::fabs(after.duration_sec - drag_before_.duration_sec) > 1e-6 ||
                    std::fabs(after.source_offset_sec - drag_before_.source_offset_sec) > 1e-6 ||
                    std::fabs(after.fade_in_sec - drag_before_.fade_in_sec) > 1e-6 ||
                    std::fabs(after.fade_out_sec - drag_before_.fade_out_sec) > 1e-6;
                if (changed) {
                    const char* lbl = (drag_kind_ == DragKind::Move) ? "Move Clip"
                                    : (drag_kind_ == DragKind::TrimLeft || drag_kind_ == DragKind::TrimRight)
                                          ? "Trim Clip"
                                          : "Adjust Clip Fade";
                    undo_stack_.pushAndExecute(std::make_unique<melovio::state::ModifyClipCommand>(
                        project_, drag_orig_track_id_, drag_cur_track_id_, drag_before_, after, lbl));
                }
            }
            drag_kind_ = DragKind::None;
        }
    }

    // Playhead vertical line
    const float ph_x = secToX(playhead_sec);
    if (ph_x >= origin.x && ph_x <= origin.x + size.x) {
        dl->AddLine(ImVec2(ph_x, origin.y), ImVec2(ph_x, origin.y + size.y),
                    IM_COL32(72, 232, 210, 240), 2.0f);
        dl->AddTriangleFilled(ImVec2(ph_x - 6.0f, origin.y),
                              ImVec2(ph_x + 6.0f, origin.y),
                              ImVec2(ph_x, origin.y + 10.0f),
                              IM_COL32(72, 232, 210, 255));
    }

    dl->PopClipRect();
    ImGui::EndChild();
    ImGui::End();
    return actions;
}

} // namespace melovio::ui

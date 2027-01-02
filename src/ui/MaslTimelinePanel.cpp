#include "MaslStudioView.hpp"
#include "../app/Skin.hpp"

// The MASL Timeline: shots and keyframes over the song, and the curve editor.

#include "../app/Theme.hpp"
#include "../state/MaslTimelineModel.hpp"
#include "Widgets.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

namespace melovio::ui {

void MaslStudioView::renderMaslTimeline(float eval_t, float max_dur, std::uint32_t sr, MaslStudioActions& actions) {
    if (!ImGui::Begin("Timeline###MASL Timeline")) {
        ImGui::End();
        return;
    }

    if (tabs_.empty()) {
        ImGui::TextDisabled("No script open.");
        ImGui::End();
        return;
    }
    entry_tab_ = std::clamp(entry_tab_, 0, static_cast<int>(tabs_.size()) - 1);
    auto& entry = tabs_[static_cast<std::size_t>(entry_tab_)];

    auto seekTo = [&](float t_sec) {
        const float clamped = std::max(0.0f, t_sec);
        manual_time_sec_ = clamped;
        const double audio_t = std::max(0.0, static_cast<double>(clamped) - project_.masl.time_offset_sec);
        engine_.seekSamples(static_cast<std::uint64_t>(std::llround(audio_t * static_cast<double>(sr))));
    };

    const float bpm = static_cast<float>(std::max(20.0, project_.bpm));
    const float beat_sec = 60.0f / bpm;
    // Beats are the song's, and the song may begin later than the animation.
    const auto snapTime = [&](float t) {
        const float from = static_cast<float>(project_.masl.time_offset_sec);
        if (timeline_snap_beat_) t = std::round((t - from) / beat_sec) * beat_sec + from;
        return std::max(0.0f, t);
    };

    // ==================== TOOLBAR ====================
    auto modeBtn = [&](const char* lbl, int mode) {
        const bool active = (timeline_mode_ == mode);
        if (active) {
            ImGui::PushStyleColor(ImGuiCol_Button, skin4(0.38f, 0.30f, 0.68f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, skin4(0.46f, 0.37f, 0.78f, 1.0f));
        }
        if (ImGui::Button(lbl)) timeline_mode_ = mode;
        if (active) ImGui::PopStyleColor(2);
    };
    modeBtn("Shots and keys", 0);
    ImGui::SameLine(0.0f, 4.0f);
    modeBtn("Curves", 1);

    flow("+ Shot", 10.0f);
    if (ImGui::Button("+ Shot")) {
        const auto cur_shots = melovio::state::parseMaslShots(entry.text);
        const std::string sname = "shot_" + std::to_string(cur_shots.size() + 1u);
        if (melovio::state::appendMaslShot(entry.text, sname, 2.0f)) {
            entry.dirty = true;
            compileCurrentScript();
        }
    }
    flow("+ Keyframes", 4.0f);
    if (ImGui::Button("+ Keyframes")) ImGui::OpenPopup("##Keyframes");
    hint("Animates a value of what is chosen on the stage, from this moment on.");
    if (ImGui::BeginPopup("##Keyframes")) { renderKeyframeMenu(); ImGui::EndPopup(); }
    flow("Fit to song", 4.0f);
    if (ImGui::Button("Fit to song")) fitToSong();
    hint("The last shot lasts until the song ends.");

    flow("Snap to beats", 12.0f + ImGui::GetFrameHeight());
    ImGui::Checkbox("Snap to beats", &timeline_snap_beat_);
    ImGui::SameLine(0.0f, 6.0f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%.0f BPM", bpm);

    if (timeline_mode_ == 0) {
        flow("Follow", 12.0f + ImGui::GetFrameHeight());
        ImGui::Checkbox("Follow", &timeline_follow_);
        hint("Keep the playhead in view while the song plays.");
        flow("Show all", 8.0f);
        if (ImGui::Button("Show all")) { timeline_zoom_ = 1.0f; timeline_scroll_ = 0.0f; }
        hint("Show everything. Ctrl and the mouse wheel zoom, Shift and the wheel scroll.");
    }

    flow("Export video...", 14.0f);
    if (export_.busy()) {
        const std::string text = export_.progressText();
        ImGui::ProgressBar(export_.progress(), ImVec2(ImGui::GetFontSize() * 13.0f, 0.0f), text.c_str());
        ImGui::SameLine(0.0f, 4.0f);
        if (ImGui::Button("Cancel")) export_.cancel();
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, skin4(0.122f, 0.431f, 0.416f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, skin4(0.157f, 0.537f, 0.518f, 1.0f));
        if (ImGui::Button("Export video...")) actions.request_export_mp4 = true;
        ImGui::PopStyleColor(2);
    }
    ImGui::Separator();

    // Copies, because the script may change below.
    auto& index = index_.of(entry.text);
    const auto shots = index.shots();
    const auto kf_tracks = index.tracks();
    const auto bezier_calls = index.beziers();

    float total_t = std::max(1.0f, max_dur);
    if (!shots.empty()) {
        const auto& last = shots.back();
        total_t = std::max(total_t, last.start_sec + last.duration_sec);
    }
    const auto& ease_names = melovio::state::maslEaseNames();
    const auto trackStart = [&](const melovio::state::MaslKeyframeTrack& t) {
        return t.shot_index >= 0 && static_cast<std::size_t>(t.shot_index) < shots.size() ? shots[static_cast<std::size_t>(t.shot_index)].start_sec : 0.0f;
    };
    // The script may have changed since they were chosen.
    std::erase_if(selected_stops_, [&](const std::pair<int, int>& s) {
        return static_cast<std::size_t>(s.first) >= kf_tracks.size() || static_cast<std::size_t>(s.second) >= kf_tracks[static_cast<std::size_t>(s.first)].stops.size();
    });

    auto renderSelectedStopBar = [&](int t_idx, int s_idx) {
        if (t_idx < 0 || static_cast<std::size_t>(t_idx) >= kf_tracks.size()) return;
        const auto& tr = kf_tracks[static_cast<std::size_t>(t_idx)];
        if (s_idx < 0 || static_cast<std::size_t>(s_idx) >= tr.stops.size()) return;
        auto stops = tr.stops;
        auto& st = stops[static_cast<std::size_t>(s_idx)];
        ImGui::Separator();
        ImGui::TextColored(melovio::app::palette::kAccentKeyframe, "%s[%d]", tr.label.c_str(), s_idx);
        ImGui::SameLine(0.0f, 8.0f);
        ImGui::SetNextItemWidth(78.0f);
        bool mod = ImGui::DragFloat("Time (s)##kf_t", &st.time_sec, 0.02f, 0.0f, 3600.0f, "%.2fs");
        ImGui::SameLine(0.0f, 8.0f);
        ImGui::SetNextItemWidth(78.0f);
        mod |= ImGui::DragFloat("Value##kf_v", &st.value, 0.1f, -10000.0f, 10000.0f, "%.2f");
        if (s_idx > 0) {
            ImGui::SameLine(0.0f, 8.0f);
            float curve[4];
            const bool bezier = melovio::state::parseMaslEaseCurve(st.ease, curve);
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.0f);
            if (ImGui::BeginCombo("Ease##kf_e", bezier ? "bezier" : st.ease.c_str())) {
                if (ImGui::Selectable("bezier", bezier)) {
                    if (!bezier) st.ease = melovio::state::formatMaslEaseCurve(0.4f, 0.0f, 0.2f, 1.0f);
                    mod = true;
                }
                hint("A curve of your own. Drag its two handles in the Curves view.");
                for (const char* en : ease_names) {
                    const bool sel = (st.ease == en);
                    if (ImGui::Selectable(en, sel)) {
                        st.ease = en;
                        mod = true;
                    }
                    if (sel) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
            if (bezier && !mod) {
                ImGui::SameLine(0.0f, 6.0f);
                ImGui::SetNextItemWidth(ImGui::GetFontSize() * 13.0f);
                if (ImGui::DragFloat4("##kf_curve", curve, 0.005f, -3.0f, 4.0f, "%.2f")) {
                    st.ease = melovio::state::formatMaslEaseCurve(curve[0], curve[1], curve[2], curve[3]);
                    mod = true;
                }
            }
        }
        if (stops.size() > 1u) {
            ImGui::SameLine(0.0f, 8.0f);
            if (ImGui::SmallButton("Delete Stop")) {
                stops.erase(stops.begin() + s_idx);
                if (melovio::state::patchMaslKeyframeTrack(entry.text, tr, std::move(stops))) {
                    entry.dirty = true;
                    selected_kf_stop_ = std::max(0, s_idx - 1);
                    selected_stops_.clear();
                    compileCurrentScript();
                }
                return;
            }
        }
        if (mod && melovio::state::patchMaslKeyframeTrack(entry.text, tr, std::move(stops))) {
            entry.dirty = true;
            compileCurrentScript();
        }
    };

    if (timeline_mode_ == 0) {
        // ==================== DOPE SHEET ====================
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const float line = ImGui::GetFontSize();
        const float gutter_w = line * 9.0f;
        const float footer_h = selected_stops_.empty() ? 0.0f : ImGui::GetFrameHeightWithSpacing() + 4.0f;
        const float body_h = std::max(line * 6.0f, avail.y - footer_h - 2.0f);
        const float canvas_w = std::max(120.0f, avail.x - gutter_w - 4.0f);

        ImGui::BeginChild("##MaslDopeBody", ImVec2(avail.x, body_h), ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 tl_p0(origin.x + gutter_w + 4.0f, origin.y);
        const float bar_h = 8.0f;                               // the scroll bar at the bottom
        const ImVec2 tl_p1(tl_p0.x + canvas_w, origin.y + body_h - bar_h - 2.0f);
        const float ruler_h = line + 8.0f;
        const float shot_y0 = tl_p0.y + ruler_h + 4.0f;
        const float shot_y1 = shot_y0 + line * 2.2f;
        const float kf_row_h = line + 9.0f;
        const float rows_y0 = shot_y1 + 6.0f;

        // ---- What part of the time is seen ----
        const float seen = total_t / std::max(1.0f, timeline_zoom_);
        const float last_scroll = std::max(0.0f, total_t - seen);
        const bool playing = engine_.telemetry().is_playing.load(std::memory_order_relaxed);
        if (timeline_follow_ && playing && sync_to_audio_ && !ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
            (eval_t < timeline_scroll_ || eval_t > timeline_scroll_ + seen * 0.9f)) timeline_scroll_ = eval_t - seen * 0.1f;
        timeline_scroll_ = std::clamp(timeline_scroll_, 0.0f, last_scroll);
        const auto timeToX = [&](float t) { return tl_p0.x + (t - timeline_scroll_) / seen * canvas_w; };
        const auto xToTime = [&](float x) { return std::max(0.0f, timeline_scroll_ + (x - tl_p0.x) / canvas_w * seen); };
        const float rows_h = static_cast<float>(kf_tracks.size()) * kf_row_h;
        timeline_row_scroll_ = std::clamp(timeline_row_scroll_, 0.0f, std::max(0.0f, rows_h - (tl_p1.y - rows_y0)));

        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(origin, ImVec2(origin.x + gutter_w, tl_p1.y), skin32(19, 21, 27, 255), 4.0f);
        dl->AddRectFilled(tl_p0, tl_p1, skin32(15, 17, 22, 255), 4.0f);
        dl->AddRectFilled(tl_p0, ImVec2(tl_p1.x, tl_p0.y + ruler_h), skin32(22, 25, 33, 255), 4.0f);
        dl->AddText(ImVec2(origin.x + 8.0f, shot_y0 + line * 0.6f), skin32(210, 216, 230, 240), "Shots");

        // ---- The song behind everything: loudness of what plays at that time ----
        dl->PushClipRect(tl_p0, tl_p1, true);
        {
            struct Heard { const melovio::state::Clip* clip; std::shared_ptr<const melovio::dsp::WaveformPeaks> peaks; float gain; };
            std::vector<Heard> heard;
            bool solo = false;
            for (const auto& t : project_.tracks) solo = solo || t.solo;
            for (const auto& t : project_.tracks) {
                if (t.mute || (solo && !t.solo)) continue;
                for (const auto& c : t.clips)
                    if (auto p = studio_.peaks.getPeaks(c.asset_id)) heard.push_back({&c, std::move(p), c.gain});
            }
            const float mid = (shot_y1 + tl_p1.y) * 0.5f;
            const float half = std::max(4.0f, (tl_p1.y - shot_y1) * 0.5f - 3.0f);
            constexpr float kColumn = 2.0f;
            const double per_column = static_cast<double>(seen / canvas_w * kColumn);
            for (float x = tl_p0.x; !heard.empty() && x < tl_p1.x; x += kColumn) {
                const double s = static_cast<double>(xToTime(x)) - project_.masl.time_offset_sec;
                float peak = 0.0f;
                for (const auto& h : heard) {
                    const double in_clip = s - h.clip->start_sec;
                    if (in_clip < 0.0 || in_clip >= h.clip->duration_sec) continue;
                    const auto& level = h.peaks->chooseLevel(per_column * h.peaks->sample_rate);
                    const double per_bin = static_cast<double>(level.samples_per_bin) / h.peaks->sample_rate;
                    const auto from = static_cast<std::size_t>(std::max(0.0, (in_clip + h.clip->source_offset_sec) / per_bin));
                    const auto to = std::min(level.bins.size(), from + 1u + static_cast<std::size_t>(std::min(64.0, per_column / per_bin)));
                    for (std::size_t b = from; b < to; ++b)
                        peak = std::max(peak, std::max(level.bins[b].max_val, -level.bins[b].min_val) * h.gain);
                }
                if (peak > 0.002f) {
                    const float y = std::min(1.0f, peak) * half;
                    dl->AddRectFilled(ImVec2(x, mid - y), ImVec2(x + kColumn - 0.5f, mid + y), skin32(90, 168, 255, 46));
                }
            }
        }

        // ---- Beats, bars and the ruler ----
        const float offset = static_cast<float>(project_.masl.time_offset_sec);
        const float beat_px = beat_sec / seen * canvas_w;
        if (beat_px >= 5.0f || beat_px * static_cast<float>(project_.time_sig_num) >= 5.0f) {
            const int per_bar = std::max(1, project_.time_sig_num);
            const int first = static_cast<int>(std::ceil((timeline_scroll_ - offset) / beat_sec));
            for (int b = first;; ++b) {
                const float t = static_cast<float>(b) * beat_sec + offset;
                if (t > timeline_scroll_ + seen) break;
                const bool bar = ((b % per_bar) + per_bar) % per_bar == 0;
                if (!bar && beat_px < 5.0f) continue;
                const float x = timeToX(t);
                dl->AddLine(ImVec2(x, tl_p0.y + ruler_h), ImVec2(x, tl_p1.y), skin32(242, 184, 75, bar ? 52 : 20));
            }
        }
        float step_s = 0.1f;
        for (const float s : {0.1f, 0.25f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f, 30.0f, 60.0f, 120.0f, 300.0f}) {
            step_s = s;
            if (s / seen * canvas_w >= line * 4.0f) break;
        }
        for (float t = std::floor(timeline_scroll_ / step_s) * step_s; t <= timeline_scroll_ + seen; t += step_s) {
            const float x = timeToX(t);
            dl->AddLine(ImVec2(x, tl_p0.y + ruler_h - 6.0f), ImVec2(x, tl_p0.y + ruler_h), skin32(95, 104, 126, 200));
            char lbl[24];
            if (t >= 60.0f) std::snprintf(lbl, sizeof(lbl), "%d:%04.1f", static_cast<int>(t) / 60, std::fmod(t, 60.0f));
            else std::snprintf(lbl, sizeof(lbl), step_s < 1.0f ? "%.2f" : "%.0f s", t);
            dl->AddText(ImVec2(x + 3.0f, tl_p0.y + 3.0f), skin32(138, 146, 166, 220), lbl);
        }

        // ---- One control for the whole area: it finds out what is under the mouse ----
        ImGui::SetCursorScreenPos(tl_p0);
        ImGui::InvisibleButton("##MaslDopeInteract", ImVec2(canvas_w, tl_p1.y - tl_p0.y),
                               ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
        const ImGuiIO& io = ImGui::GetIO();
        const ImVec2 mouse = io.MousePos;
        const bool hovered = ImGui::IsItemHovered();
        const bool clicked = hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
        const bool held = ImGui::IsMouseDown(ImGuiMouseButton_Left);

        if (hovered && io.MouseWheel != 0.0f) {
            if (io.KeyCtrl) {
                const float at = xToTime(mouse.x);
                timeline_zoom_ = std::clamp(timeline_zoom_ * std::pow(1.25f, io.MouseWheel), 1.0f, std::max(1.0f, total_t * 4.0f));
                timeline_scroll_ = at - (mouse.x - tl_p0.x) / canvas_w * (total_t / timeline_zoom_);
            } else if (io.KeyShift || rows_h <= tl_p1.y - rows_y0) {
                timeline_scroll_ -= io.MouseWheel * seen * 0.12f;
            } else {
                timeline_row_scroll_ -= io.MouseWheel * kf_row_h;
            }
        }
        if (hovered && io.MouseWheelH != 0.0f) timeline_scroll_ += io.MouseWheelH * seen * 0.12f;

        const bool on_shots = hovered && mouse.y >= shot_y0 && mouse.y <= shot_y1;

        // ---- Shots ----
        int over_shot = -1;
        for (std::size_t i = 0u; i < shots.size(); ++i) {
            const auto& sh = shots[i];
            const float sx0 = timeToX(sh.start_sec) + 1.0f;
            const float sx1 = std::max(sx0 + 3.0f, timeToX(sh.start_sec + sh.duration_sec) - 1.0f);
            const bool inside = eval_t >= sh.start_sec && eval_t < sh.start_sec + sh.duration_sec;
            const bool moving = drag_shot_body_ == static_cast<int>(i) && drag_shot_moved_;
            dl->AddRectFilled(ImVec2(sx0, shot_y0), ImVec2(sx1, shot_y1),
                              inside ? skin32(150, 120, 255, moving ? 40 : 95) : skin32(56, 217, 200, moving ? 20 : 48), 4.0f);
            dl->AddRect(ImVec2(sx0, shot_y0), ImVec2(sx1, shot_y1),
                        inside ? skin32(150, 120, 255, 220) : skin32(56, 217, 200, 160), 4.0f);
            const bool on_edge = on_shots && std::fabs(mouse.x - sx1) <= 6.0f;
            if (on_edge) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            if (on_edge || drag_shot_trim_idx_ == static_cast<int>(i))
                dl->AddRectFilled(ImVec2(sx1 - 4.0f, shot_y0 + 1.0f), ImVec2(sx1, shot_y1 - 1.0f),
                                  ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentKeyframe), 2.0f);
            if (sx1 - sx0 > 24.0f) {
                char slbl[96];
                std::snprintf(slbl, sizeof(slbl), "%s  %.1f s", sh.name.c_str(), sh.duration_sec);
                const float seen_to = i + 1u < shots.size() && shots[i + 1u].start_sec > sh.start_sec ? std::min(sx1, timeToX(shots[i + 1u].start_sec)) : sx1;
                dl->PushClipRect(ImVec2(sx0, shot_y0), ImVec2(seen_to - 4.0f, shot_y1), true);
                // The change from the last shot is drawn over the beginning of this one.
                const float seen_from = i > 0u && shots[i - 1u].transition_sec > 0.0f ? timeToX(shots[i - 1u].start_sec + shots[i - 1u].duration_sec) : sx0;
                dl->AddText(ImVec2(std::max({sx0, seen_from, tl_p0.x}) + 6.0f, shot_y0 + line * 0.6f), skin32(236, 239, 245, 240), slbl);
                dl->PopClipRect();
            }
            if (on_shots && mouse.x >= sx0 && mouse.x <= sx1 + 1.0f) over_shot = static_cast<int>(i);
            if (clicked && on_edge && drag_shot_trim_idx_ < 0) {
                drag_shot_trim_idx_ = static_cast<int>(i);
                timeline_drag_start_source_ = entry.text;
            }
        }
        // Where one shot changes into the next, both are there.
        for (std::size_t i = 0u; i + 1u < shots.size(); ++i) {
            const auto& sh = shots[i];
            if (sh.transition_sec <= 0.0f) continue;
            const float end = sh.start_sec + sh.duration_sec;
            const ImVec2 a(timeToX(end - sh.transition_sec), shot_y0 + 2.0f), b(timeToX(end), shot_y1 - 2.0f);
            const ImU32 col = ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentKeyframe);
            dl->AddRectFilled(a, b, skin32(242, 184, 75, 56), 3.0f);
            dl->AddLine(a, b, col, 1.5f);
            dl->AddLine(ImVec2(a.x, b.y), ImVec2(b.x, a.y), col, 1.5f);
            if (on_shots && mouse.x >= a.x && mouse.x <= b.x && drag_shot_body_ < 0 && drag_shot_trim_idx_ < 0)
                ImGui::SetTooltip("%s into %s, %.2f s\nRight-click a shot to change it", sh.transition.c_str(), shots[i + 1u].name.c_str(), sh.transition_sec);
        }
        if (clicked && over_shot >= 0 && drag_shot_trim_idx_ < 0) {
            drag_shot_body_ = over_shot;
            drag_shot_moved_ = false;
            drag_start_mouse_x_ = mouse.x;
        }
        if (over_shot >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            context_shot_ = over_shot;
            ImGui::OpenPopup("##ShotContext");
        }

        // ---- Keyframes ----
        std::vector<std::pair<int, int>> in_marquee;
        const ImVec2 mq0(std::min(marquee_start_.x, mouse.x), std::min(marquee_start_.y, mouse.y));
        const ImVec2 mq1(std::max(marquee_start_.x, mouse.x), std::max(marquee_start_.y, mouse.y));
        bool on_stop = false;
        dl->PushClipRect(ImVec2(origin.x, rows_y0), tl_p1, false);
        for (std::size_t ti = 0u; ti < kf_tracks.size(); ++ti) {
            const auto& tr = kf_tracks[ti];
            const float ry0 = rows_y0 + static_cast<float>(ti) * kf_row_h - timeline_row_scroll_;
            if (ry0 + kf_row_h < rows_y0 || ry0 > tl_p1.y) continue;
            const float mid = ry0 + kf_row_h * 0.5f;
            const float sh_start = trackStart(tr);
            dl->AddLine(ImVec2(origin.x, ry0 + kf_row_h - 1.0f), ImVec2(tl_p1.x, ry0 + kf_row_h - 1.0f), skin32(36, 40, 50, 140));
            const bool chosen = static_cast<int>(ti) == selected_kf_track_;
            dl->PushClipRect(ImVec2(origin.x, ry0), ImVec2(origin.x + gutter_w - line * 2.2f, ry0 + kf_row_h), true);
            dl->AddText(ImVec2(origin.x + 8.0f, mid - line * 0.5f),
                        chosen ? ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentKeyframe) : skin32(180, 188, 206, 230), tr.label.c_str());
            dl->PopClipRect();

            if (mid > rows_y0 + 4.0f && mid < tl_p1.y - 4.0f) {
                ImGui::PushID(static_cast<int>(ti));
                ImGui::SetCursorScreenPos(ImVec2(origin.x + gutter_w - line * 2.0f, mid - line * 0.5f));
                if (ImGui::SmallButton("+")) {
                    const float local = std::max(0.0f, snapTime(eval_t) - sh_start);
                    auto stops = tr.stops;
                    stops.push_back({local, melovio::state::evalMaslKeyframeTrack(tr, local), "linear"});
                    if (melovio::state::patchMaslKeyframeTrack(entry.text, tr, std::move(stops))) {
                        entry.dirty = true;
                        selected_kf_track_ = static_cast<int>(ti);
                        selected_stops_.clear();
                        compileCurrentScript();
                    }
                }
                hint("Add a keyframe at the playhead");
                ImGui::PopID();
            }
            if (tr.stops.size() >= 2u)
                dl->AddLine(ImVec2(timeToX(sh_start + tr.stops.front().time_sec), mid), ImVec2(timeToX(sh_start + tr.stops.back().time_sec), mid),
                            skin32(242, 184, 75, 60), 2.0f);
            for (std::size_t si = 0u; si < tr.stops.size(); ++si) {
                const std::pair<int, int> id{static_cast<int>(ti), static_cast<int>(si)};
                const float x = timeToX(sh_start + tr.stops[si].time_sec);
                const bool sel = selected_stops_.count(id) > 0u;
                const float rad = sel ? 6.5f : 5.0f;
                dl->AddQuadFilled(ImVec2(x, mid - rad), ImVec2(x + rad, mid), ImVec2(x, mid + rad), ImVec2(x - rad, mid),
                                  ImGui::ColorConvertFloat4ToU32(sel ? melovio::app::palette::kAccentPrimary : melovio::app::palette::kAccentKeyframe));
                dl->AddQuad(ImVec2(x, mid - rad), ImVec2(x + rad, mid), ImVec2(x, mid + rad), ImVec2(x - rad, mid), skin32(15, 17, 22, 240), 1.5f);
                if (marquee_ && x >= mq0.x && x <= mq1.x && mid >= mq0.y && mid <= mq1.y) in_marquee.push_back(id);
                if (hovered && !on_stop && mouse.y >= rows_y0 && std::fabs(mouse.x - x) <= 8.0f && std::fabs(mouse.y - mid) <= 9.0f) {
                    on_stop = true;
                    if (clicked) {
                        if (io.KeyShift || io.KeyCtrl) {
                            if (sel) selected_stops_.erase(id);
                            else selected_stops_.insert(id);
                        } else if (!sel) {
                            selected_stops_ = {id};
                        }
                        selected_kf_track_ = id.first;
                        selected_kf_stop_ = id.second;
                        selected_bezier_idx_ = -1;
                        if (selected_stops_.count(id)) {
                            drag_stops_ = selected_stops_;
                            drag_start_mouse_x_ = mouse.x;
                            drag_anchor_time_ = sh_start + tr.stops[si].time_sec;
                            timeline_drag_start_source_ = entry.text;
                        }
                    }
                }
            }
        }
        dl->PopClipRect();
        if (clicked && !on_stop && mouse.y > rows_y0) {
            marquee_ = true;
            marquee_start_ = mouse;
            if (!io.KeyShift) selected_stops_.clear();
        }

        // ---- What goes on while the button is down ----
        const auto replace = [&](std::string patched) {
            if (patched == entry.text) return;
            entry.text = std::move(patched);
            entry.dirty = true;
            compileCurrentScript();
        };
        if (drag_shot_trim_idx_ >= 0) {
            if (held) {
                std::string patched = timeline_drag_start_source_;
                const auto before = melovio::state::parseMaslShots(patched);
                const auto i = static_cast<std::size_t>(drag_shot_trim_idx_);
                if (i < before.size()) {
                    const float length = std::max(0.25f, snapTime(xToTime(mouse.x)) - before[i].start_sec);
                    if (melovio::state::patchMaslShotDuration(patched, i, length)) replace(std::move(patched));
                    ImGui::SetTooltip("%s: %.2f s", before[i].name.c_str(), length);
                }
            } else {
                drag_shot_trim_idx_ = -1;
            }
        } else if (drag_shot_body_ >= 0) {
            drag_shot_moved_ = drag_shot_moved_ || std::fabs(mouse.x - drag_start_mouse_x_) > 6.0f;
            // The gap between shots that is nearest to the mouse.
            int gap = 0;
            for (std::size_t i = 0u; i < shots.size(); ++i)
                if (xToTime(mouse.x) > shots[i].start_sec + shots[i].duration_sec * 0.5f) gap = static_cast<int>(i) + 1;
            const int from = drag_shot_body_;
            const int to = gap > from ? gap - 1 : gap;
            if (held && drag_shot_moved_ && static_cast<std::size_t>(from) < shots.size()) {
                const float at = gap < static_cast<int>(shots.size()) ? shots[static_cast<std::size_t>(gap)].start_sec
                                                                      : shots.back().start_sec + shots.back().duration_sec;
                const float x = timeToX(at);
                if (to != from) dl->AddRectFilled(ImVec2(x - 1.5f, shot_y0 - 3.0f), ImVec2(x + 1.5f, shot_y1 + 3.0f),
                                                  ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentKeyframe));
                const float w = shots[static_cast<std::size_t>(from)].duration_sec / seen * canvas_w;
                dl->AddRectFilled(ImVec2(mouse.x - w * 0.5f, shot_y0 + 3.0f), ImVec2(mouse.x + w * 0.5f, shot_y1 + 3.0f), skin32(150, 120, 255, 80), 4.0f);
            } else if (!held) {
                if (!drag_shot_moved_ && static_cast<std::size_t>(from) < shots.size()) {
                    seekTo(shots[static_cast<std::size_t>(from)].start_sec);
                } else if (to != from) {
                    std::string patched = entry.text;
                    bool ok = true;
                    for (int i = from; ok && i != to; i += to > from ? 1 : -1)
                        ok = melovio::state::swapMaslShots(patched, static_cast<std::size_t>(i), static_cast<std::size_t>(i + (to > from ? 1 : -1)));
                    if (ok) replace(std::move(patched));
                    selected_stops_.clear();
                }
                drag_shot_body_ = -1;
            }
        } else if (!drag_stops_.empty()) {
            if (held && std::fabs(mouse.x - drag_start_mouse_x_) > 2.0f) {
                float by = (mouse.x - drag_start_mouse_x_) / canvas_w * seen;
                by = snapTime(drag_anchor_time_ + by) - drag_anchor_time_;
                std::string patched = timeline_drag_start_source_;
                const auto before = melovio::state::parseMaslKeyframeTracks(patched);
                // None of them may go before its shot's start.
                for (const auto& [ti, si] : drag_stops_)
                    if (static_cast<std::size_t>(ti) < before.size() && static_cast<std::size_t>(si) < before[static_cast<std::size_t>(ti)].stops.size())
                        by = std::max(by, -before[static_cast<std::size_t>(ti)].stops[static_cast<std::size_t>(si)].time_sec);
                std::set<std::pair<int, int>> now;
                bool ok = true;
                // From the last call to the first, so that the places of the others stay right.
                for (std::size_t ti = before.size(); ti-- > 0u;) {
                    auto stops = before[ti].stops;
                    std::vector<std::size_t> order(stops.size());
                    bool any = false;
                    for (std::size_t si = 0u; si < stops.size(); ++si) {
                        order[si] = si;
                        if (!drag_stops_.count({static_cast<int>(ti), static_cast<int>(si)})) continue;
                        stops[si].time_sec += by;
                        any = true;
                    }
                    if (!any) continue;
                    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return stops[a].time_sec < stops[b].time_sec; });
                    for (std::size_t k = 0u; k < order.size(); ++k)
                        if (drag_stops_.count({static_cast<int>(ti), static_cast<int>(order[k])})) now.insert({static_cast<int>(ti), static_cast<int>(k)});
                    ok = ok && melovio::state::patchMaslKeyframeTrack(patched, before[ti], std::move(stops));
                }
                if (ok) {
                    replace(std::move(patched));
                    selected_stops_ = std::move(now);
                    if (!selected_stops_.empty()) selected_kf_stop_ = selected_stops_.begin()->second;
                }
                ImGui::SetTooltip("%+.2f s", by);
            } else if (!held) {
                drag_stops_.clear();
            }
        } else if (marquee_) {
            if (held) {
                dl->AddRectFilled(mq0, mq1, skin32(56, 217, 200, 28));
                dl->AddRect(mq0, mq1, skin32(56, 217, 200, 180));
            } else {
                selected_stops_.insert(in_marquee.begin(), in_marquee.end());
                if (!in_marquee.empty()) { selected_kf_track_ = in_marquee.front().first; selected_kf_stop_ = in_marquee.front().second; }
                marquee_ = false;
            }
        }
        if (clicked && mouse.y <= tl_p0.y + ruler_h) timeline_scrub_ = true;
        if (timeline_scrub_) {
            if (held) seekTo(snapTime(xToTime(mouse.x)));
            else timeline_scrub_ = false;
        }

        if (hovered && !io.WantTextInput && !selected_stops_.empty() && (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace))) {
            std::string patched = entry.text;
            for (std::size_t ti = kf_tracks.size(); ti-- > 0u;) {
                std::vector<melovio::state::MaslKeyframeStop> kept;
                for (std::size_t si = 0u; si < kf_tracks[ti].stops.size(); ++si)
                    if (!selected_stops_.count({static_cast<int>(ti), static_cast<int>(si)})) kept.push_back(kf_tracks[ti].stops[si]);
                // keyframes() needs two.
                if (kept.size() != kf_tracks[ti].stops.size() && !kept.empty()) melovio::state::patchMaslKeyframeTrack(patched, kf_tracks[ti], std::move(kept));
            }
            replace(std::move(patched));
            selected_stops_.clear();
        }

        // ---- Playhead ----
        const ImU32 mint = ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentPrimary);
        const float px = timeToX(eval_t);
        dl->AddLine(ImVec2(px, tl_p0.y), ImVec2(px, tl_p1.y), mint, 2.0f);
        dl->AddTriangleFilled(ImVec2(px - 5.0f, tl_p0.y), ImVec2(px + 5.0f, tl_p0.y), ImVec2(px, tl_p0.y + 8.0f), mint);
        dl->PopClipRect();
        dl->AddRect(tl_p0, tl_p1, skin32(42, 46, 57, 220), 4.0f);

        // ---- Scroll bar ----
        ImGui::SetCursorScreenPos(ImVec2(tl_p0.x, tl_p1.y + 2.0f));
        ImGui::InvisibleButton("##MaslTimelineScroll", ImVec2(canvas_w, bar_h));
        if (ImGui::IsItemActive()) timeline_scroll_ += io.MouseDelta.x / canvas_w * total_t;
        const float bx0 = tl_p0.x + timeline_scroll_ / total_t * canvas_w;
        dl->AddRectFilled(ImVec2(tl_p0.x, tl_p1.y + 3.0f), ImVec2(tl_p1.x, tl_p1.y + bar_h), skin32(19, 21, 27, 255), 3.0f);
        dl->AddRectFilled(ImVec2(bx0, tl_p1.y + 3.0f), ImVec2(bx0 + std::max(12.0f, seen / total_t * canvas_w), tl_p1.y + bar_h),
                          ImGui::GetColorU32(ImGui::IsItemHovered() ? ImGuiCol_ScrollbarGrabHovered : ImGuiCol_ScrollbarGrab), 3.0f);

        if (ImGui::BeginPopup("##ShotContext")) {
            const auto i = static_cast<std::size_t>(std::max(0, context_shot_));
            const auto done = [&](bool ok) {
                if (!ok) return;
                entry.dirty = true;
                selected_stops_.clear();
                compileCurrentScript();
            };
            if (i < shots.size()) {
                ImGui::TextDisabled("%s", shots[i].name.c_str());
                if (ImGui::MenuItem("Move left", nullptr, false, i > 0u)) done(melovio::state::swapMaslShots(entry.text, i, i - 1u));
                if (ImGui::MenuItem("Move right", nullptr, false, i + 1u < shots.size())) done(melovio::state::swapMaslShots(entry.text, i, i + 1u));
                if (ImGui::BeginMenu("Change into the next shot", i + 1u < shots.size())) {
                    static constexpr std::pair<const char*, const char*> kKinds[] = {{"Cut", ""}, {"Crossfade", "crossfade"}, {"Through a color", "dip"}, {"Wipe", "wipe"}, {"Slide", "slide"}};
                    for (const auto& [label, kind] : kKinds) {
                        const bool now = shots[i].transition == kind || (std::string_view(kind) == "dip" && shots[i].transition == "dip_to_black");
                        if (ImGui::MenuItem(label, nullptr, now) && !now) done(melovio::state::setMaslShotTransition(entry.text, i, kind, std::min(0.5f, shots[i].duration_sec * 0.5f)));
                    }
                    ImGui::EndMenu();
                }
                if (ImGui::MenuItem("Duplicate")) done(melovio::state::duplicateMaslShot(entry.text, i));
                if (ImGui::MenuItem("Delete", nullptr, false, shots.size() > 1u)) done(melovio::state::deleteMaslShot(entry.text, i));
                if (ImGui::MenuItem("Export this shot...")) actions.request_export_mp4 = true;
            }
            ImGui::EndPopup();
        }
        ImGui::EndChild();

        if (selected_stops_.size() == 1u) {
            renderSelectedStopBar(selected_stops_.begin()->first, selected_stops_.begin()->second);
        } else if (selected_stops_.size() > 1u) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%zu keyframes selected. Drag one to move all, Delete removes them.", selected_stops_.size());
        }
    } else {
        // ==================== CURVES MODE ====================
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const float side_w = 172.0f;
        const float footer_h = 34.0f;
        const float body_h = std::max(100.0f, avail.y - footer_h - 4.0f);

        ImGui::BeginChild("##MaslCurveList", ImVec2(side_w, body_h), ImGuiChildFlags_Borders);
        ImGui::TextColored(melovio::app::palette::kAccentKeyframe, "Keyframe Tracks");
        for (std::size_t i = 0u; i < kf_tracks.size(); ++i) {
            const bool sel = (selected_bezier_idx_ < 0 && selected_kf_track_ == static_cast<int>(i));
            if (ImGui::Selectable((kf_tracks[i].label + "##ct_" + std::to_string(i)).c_str(), sel)) {
                selected_kf_track_ = static_cast<int>(i);
                selected_bezier_idx_ = -1;
            }
        }
        ImGui::Spacing();
        ImGui::TextColored(melovio::app::palette::kAccentAnimate, "Cubic Beziers");
        for (std::size_t i = 0u; i < bezier_calls.size(); ++i) {
            const bool sel = (selected_bezier_idx_ == static_cast<int>(i));
            if (ImGui::Selectable((bezier_calls[i].label + "##cb_" + std::to_string(i)).c_str(), sel)) {
                selected_bezier_idx_ = static_cast<int>(i);
            }
        }
        if (kf_tracks.empty() && bezier_calls.empty()) {
            ImGui::TextDisabled("Click + Keyframes or + Bezier above to add a curve.");
        }
        ImGui::EndChild();

        ImGui::SameLine();
        ImGui::BeginChild("##MaslCurveCanvas", ImVec2(std::max(140.0f, avail.x - side_w - 8.0f), body_h),
                          ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar);
        const ImVec2 cp = ImGui::GetCursorScreenPos();
        const ImVec2 csz = ImGui::GetContentRegionAvail();
        const float cw = std::max(100.0f, csz.x - 4.0f);
        const float ch = std::max(80.0f, csz.y - 4.0f);
        ImGui::InvisibleButton("##CurvePlot", ImVec2(cw, ch));
        const ImGuiIO& io = ImGui::GetIO();
        const bool chov = ImGui::IsItemHovered();
        const bool cclk = ImGui::IsItemClicked(ImGuiMouseButton_Left);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float pad = 18.0f;
        const ImVec2 p0(cp.x + pad, cp.y + pad);
        const ImVec2 p1(cp.x + cw - pad, cp.y + ch - pad);
        dl->AddRectFilled(cp, ImVec2(cp.x + cw, cp.y + ch), skin32(13, 15, 20, 255), 4.0f);
        dl->AddRect(p0, p1, skin32(48, 54, 68, 200));

        if (selected_bezier_idx_ >= 0 && static_cast<std::size_t>(selected_bezier_idx_) < bezier_calls.size()) {
            const auto& bz = bezier_calls[static_cast<std::size_t>(selected_bezier_idx_)];
            const float y_min = -0.35f, y_max = 1.35f;
            auto toScr = [&](float u, float v) -> ImVec2 {
                return ImVec2(p0.x + u * (p1.x - p0.x), p1.y - ((v - y_min) / (y_max - y_min)) * (p1.y - p0.y));
            };
            auto fromScr = [&](ImVec2 s, float& u, float& v) {
                u = std::clamp((s.x - p0.x) / std::max(1.0f, p1.x - p0.x), 0.0f, 1.0f);
                v = std::clamp(y_min + ((p1.y - s.y) / std::max(1.0f, p1.y - p0.y)) * (y_max - y_min), -0.5f, 1.5f);
            };
            // Reference 0/1 box & diagonal
            const ImVec2 b0 = toScr(0.0f, 1.0f), b1 = toScr(1.0f, 0.0f);
            dl->AddRect(b0, b1, skin32(60, 68, 86, 150));
            dl->AddLine(toScr(0.0f, 0.0f), toScr(1.0f, 1.0f), skin32(90, 98, 120, 110), 1.0f);

            const ImVec2 sP0 = toScr(0.0f, 0.0f);
            const ImVec2 sP1 = toScr(bz.x1, bz.y1);
            const ImVec2 sP2 = toScr(bz.x2, bz.y2);
            const ImVec2 sP3 = toScr(1.0f, 1.0f);
            dl->AddLine(sP0, sP1, ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentAnimate), 1.5f);
            dl->AddLine(sP3, sP2, ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentKeyframe), 1.5f);

            const ImU32 mint = ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentPrimary);
            ImVec2 prev = sP0;
            for (int k = 1; k <= 48; ++k) {
                const float u = static_cast<float>(k) / 48.0f;
                const ImVec2 cur = toScr(u, melovio::state::evalCubicBezierCurve(u, bz.x1, bz.y1, bz.x2, bz.y2));
                dl->AddLine(prev, cur, mint, 2.5f);
                prev = cur;
            }
            dl->AddCircleFilled(sP1, 7.0f, ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentAnimate));
            dl->AddCircleFilled(sP2, 7.0f, ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentKeyframe));
            dl->AddText(ImVec2(sP1.x + 9.0f, sP1.y - 8.0f), skin32(220, 210, 255, 240), "P1");
            dl->AddText(ImVec2(sP2.x + 9.0f, sP2.y - 8.0f), skin32(255, 224, 150, 240), "P2");

            if (cclk && chov) {
                if (std::hypot(io.MousePos.x - sP1.x, io.MousePos.y - sP1.y) <= 12.0f) {
                    drag_bezier_handle_ = 1;
                    timeline_drag_start_source_ = entry.text;
                } else if (std::hypot(io.MousePos.x - sP2.x, io.MousePos.y - sP2.y) <= 12.0f) {
                    drag_bezier_handle_ = 2;
                    timeline_drag_start_source_ = entry.text;
                }
            }
            if (drag_bezier_handle_ != 0) {
                if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    float nu = 0.0f, nv = 0.0f;
                    fromScr(io.MousePos, nu, nv);
                    std::string patched = timeline_drag_start_source_;
                    const auto pbz = melovio::state::parseMaslBezierCalls(patched);
                    if (static_cast<std::size_t>(selected_bezier_idx_) < pbz.size()) {
                        const auto& b = pbz[static_cast<std::size_t>(selected_bezier_idx_)];
                        const float x1 = (drag_bezier_handle_ == 1) ? nu : b.x1;
                        const float y1 = (drag_bezier_handle_ == 1) ? nv : b.y1;
                        const float x2 = (drag_bezier_handle_ == 2) ? nu : b.x2;
                        const float y2 = (drag_bezier_handle_ == 2) ? nv : b.y2;
                        if (melovio::state::patchMaslBezierCall(patched, b, x1, y1, x2, y2)) {
                            entry.text = std::move(patched);
                            entry.dirty = true;
                            compileCurrentScript();
                        }
                    }
                } else {
                    drag_bezier_handle_ = 0;
                }
            }
            ImGui::EndChild();

            // Bezier preset pills & numeric bar
            ImGui::Separator();
            struct BzPreset { const char* name; float x1, y1, x2, y2; };
            static constexpr BzPreset kPresets[] = {
                {"Ease Out",   0.22f, 1.00f, 0.36f, 1.00f},
                {"Ease InOut", 0.45f, 0.00f, 0.55f, 1.00f},
                {"Snap",       0.12f, 0.90f, 0.16f, 1.00f},
                {"Overshoot",  0.34f, 1.40f, 0.64f, 1.00f},
                {"Linear",     0.00f, 0.00f, 1.00f, 1.00f},
            };
            for (const auto& bp : kPresets) {
                if (ImGui::SmallButton(bp.name)) {
                    if (melovio::state::patchMaslBezierCall(entry.text, bz, bp.x1, bp.y1, bp.x2, bp.y2)) {
                        entry.dirty = true;
                        compileCurrentScript();
                    }
                }
                ImGui::SameLine(0.0f, 4.0f);
            }
            ImGui::TextDisabled("P1(%.2f, %.2f) P2(%.2f, %.2f)", bz.x1, bz.y1, bz.x2, bz.y2);
        } else if (selected_kf_track_ >= 0 && static_cast<std::size_t>(selected_kf_track_) < kf_tracks.size()) {
            const auto& tr = kf_tracks[static_cast<std::size_t>(selected_kf_track_)];
            const float sh_start = trackStart(tr);
            float max_t = 1.0f;
            float min_v = tr.stops.front().value, max_v = tr.stops.front().value;
            for (const auto& st : tr.stops) {
                max_t = std::max(max_t, st.time_sec);
                min_v = std::min(min_v, st.value);
                max_v = std::max(max_v, st.value);
            }
            if (selected_kf_stop_ > 0 && static_cast<std::size_t>(selected_kf_stop_) < tr.stops.size()) {
                const auto& a = tr.stops[static_cast<std::size_t>(selected_kf_stop_) - 1u];
                const auto& b = tr.stops[static_cast<std::size_t>(selected_kf_stop_)];
                if (float c[4]; melovio::state::parseMaslEaseCurve(b.ease, c))
                    for (const float y : {c[1], c[3]}) {
                        min_v = std::min(min_v, a.value + y * (b.value - a.value));
                        max_v = std::max(max_v, a.value + y * (b.value - a.value));
                    }
            }
            if (max_v - min_v < 0.1f) { min_v -= 0.5f; max_v += 0.5f; }
            const float pad_v = (max_v - min_v) * 0.15f;
            min_v -= pad_v; max_v += pad_v;
            // The scale stays as it is while something is dragged.
            if (drag_bezier_handle_ != 0 || (drag_kf_track_ >= 0 && drag_kf_stop_ >= 0)) {
                min_v = curve_range_[0]; max_v = curve_range_[1]; max_t = curve_range_[2];
            }
            curve_range_ = {min_v, max_v, max_t};

            auto toScr = [&](float lt, float v) -> ImVec2 {
                return ImVec2(p0.x + (lt / max_t) * (p1.x - p0.x),
                              p1.y - ((v - min_v) / (max_v - min_v)) * (p1.y - p0.y));
            };
            auto fromScr = [&](ImVec2 s, float& lt, float& v) {
                lt = std::clamp((s.x - p0.x) / std::max(1.0f, p1.x - p0.x), 0.0f, 1.0f) * max_t;
                v = min_v + ((p1.y - s.y) / std::max(1.0f, p1.y - p0.y)) * (max_v - min_v);
            };

            const ImU32 mint = ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentPrimary);
            ImVec2 prev = toScr(0.0f, melovio::state::evalMaslKeyframeTrack(tr, 0.0f));
            for (int k = 1; k <= 80; ++k) {
                const float lt = (static_cast<float>(k) / 80.0f) * max_t;
                const ImVec2 cur = toScr(lt, melovio::state::evalMaslKeyframeTrack(tr, lt));
                dl->AddLine(prev, cur, mint, 2.2f);
                prev = cur;
            }
            const float local_play = eval_t - sh_start;
            if (local_play >= 0.0f && local_play <= max_t) {
                const float phx = toScr(local_play, min_v).x;
                dl->AddLine(ImVec2(phx, p0.y), ImVec2(phx, p1.y), skin32(56, 217, 200, 120), 1.5f);
            }
            // Handles of the curve that leads to the chosen keyframe
            bool on_handle = false;
            if (selected_kf_stop_ > 0 && static_cast<std::size_t>(selected_kf_stop_) < tr.stops.size()) {
                const auto& a = tr.stops[static_cast<std::size_t>(selected_kf_stop_) - 1u];
                const auto& b = tr.stops[static_cast<std::size_t>(selected_kf_stop_)];
                float c[4];
                const float span = b.time_sec - a.time_sec, rise = b.value - a.value;
                if (span > 1e-4f && std::fabs(rise) > 1e-6f && melovio::state::parseMaslEaseCurve(b.ease, c)) {
                    const ImVec2 ends[2] = {toScr(a.time_sec, a.value), toScr(b.time_sec, b.value)};
                    for (int h = 0; h < 2; ++h) {
                        const ImVec2 at = toScr(a.time_sec + c[h * 2] * span, a.value + c[h * 2 + 1] * rise);
                        const ImU32 col = ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentAnimate);
                        dl->AddLine(ends[h], at, col, 1.5f);
                        const bool over = std::hypot(io.MousePos.x - at.x, io.MousePos.y - at.y) <= 9.0f;
                        dl->AddCircleFilled(at, over || drag_bezier_handle_ == h + 1 ? 7.0f : 5.5f, col);
                        if (cclk && chov && over && !on_handle) { drag_bezier_handle_ = h + 1; on_handle = true; }
                    }
                    if (drag_bezier_handle_ != 0 && !on_handle) {
                        float lt = 0.0f, v = 0.0f;
                        fromScr(io.MousePos, lt, v);
                        const int h = (drag_bezier_handle_ - 1) * 2;
                        c[h] = std::clamp((lt - a.time_sec) / span, 0.0f, 1.0f);
                        c[h + 1] = std::clamp((v - a.value) / rise, -3.0f, 4.0f);
                        auto stops = tr.stops;
                        stops[static_cast<std::size_t>(selected_kf_stop_)].ease = melovio::state::formatMaslEaseCurve(c[0], c[1], c[2], c[3]);
                        if ((io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f) && ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
                            melovio::state::patchMaslKeyframeTrack(entry.text, tr, std::move(stops))) {
                            entry.dirty = true;
                            compileCurrentScript();
                        }
                    }
                }
            }
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) drag_bezier_handle_ = 0;
            for (std::size_t si = 0u; si < tr.stops.size(); ++si) {
                const ImVec2 sp = toScr(tr.stops[si].time_sec, tr.stops[si].value);
                const bool sel = (selected_kf_stop_ == static_cast<int>(si));
                const float r = sel ? 7.0f : 5.5f;
                const ImU32 col = sel ? mint : ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentKeyframe);
                dl->AddQuadFilled(ImVec2(sp.x, sp.y - r), ImVec2(sp.x + r, sp.y),
                                  ImVec2(sp.x, sp.y + r), ImVec2(sp.x - r, sp.y), col);
                if (cclk && chov && !on_handle && std::hypot(io.MousePos.x - sp.x, io.MousePos.y - sp.y) <= 10.0f) {
                    selected_kf_stop_ = static_cast<int>(si);
                    drag_kf_track_ = selected_kf_track_;
                    drag_kf_stop_ = static_cast<int>(si);
                    timeline_drag_start_source_ = entry.text;
                }
            }
            if (drag_kf_track_ >= 0 && drag_kf_stop_ >= 0) {
                if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f)) {
                    // only chosen so far
                } else if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    float nlt = 0.0f, nv = 0.0f;
                    fromScr(io.MousePos, nlt, nv);
                    std::string patched = timeline_drag_start_source_;
                    const auto pkfs = melovio::state::parseMaslKeyframeTracks(patched);
                    if (static_cast<std::size_t>(drag_kf_track_) < pkfs.size()) {
                        const auto& ptr = pkfs[static_cast<std::size_t>(drag_kf_track_)];
                        if (static_cast<std::size_t>(drag_kf_stop_) < ptr.stops.size()) {
                            auto stops = ptr.stops;
                            stops[static_cast<std::size_t>(drag_kf_stop_)].time_sec = std::max(0.0f, snapTime(nlt + sh_start) - sh_start);
                            stops[static_cast<std::size_t>(drag_kf_stop_)].value = std::round(nv * 100.0f) * 0.01f;
                            if (melovio::state::patchMaslKeyframeTrack(patched, ptr, std::move(stops))) {
                                entry.text = std::move(patched);
                                entry.dirty = true;
                                compileCurrentScript();
                            }
                        }
                    }
                } else {
                    drag_kf_track_ = -1;
                    drag_kf_stop_ = -1;
                }
            }
            ImGui::EndChild();
            renderSelectedStopBar(selected_kf_track_, selected_kf_stop_);
        } else {
            dl->AddText(ImVec2(p0.x + 12.0f, p0.y + 12.0f), skin32(138, 146, 166, 220),
                        "Select a keyframes() track or cubic_bezier() curve from the left list.");
            ImGui::EndChild();
        }
    }

    ImGui::End();
}

} // namespace melovio::ui

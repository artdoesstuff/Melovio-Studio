#include "TransportBar.hpp"
#include "../app/Skin.hpp"
#include "SliderWidgets.hpp"
#include "Widgets.hpp"

#include "../app/Theme.hpp"

#include "../engine/Transport.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace melovio::ui {

namespace {
constexpr int kDenValues[4] = {2, 4, 8, 16};
constexpr const char* kDenLabels[4] = {"2", "4", "8", "16"};

float linearToMeterNorm(float lin) noexcept {
    if (lin <= 1e-5f) return 0.0f;
    const float db = 20.0f * std::log10(lin);
    return std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f);
}

void drawStereoBarMeter(float norm_l, float norm_r, bool clip, float width, float height) {
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + width, p0.y + height);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, p1, skin32(14, 16, 22, 255), 3.0f);
    dl->AddRect(p0, p1, skin32(54, 60, 76, 255), 3.0f);

    const float pad = 2.0f;
    const float bar_h = (height - pad * 3.0f) * 0.5f;
    const float usable_w = width - pad * 2.0f - 8.0f;

    auto drawBar = [&](float y, float norm) {
        const float fill_w = usable_w * std::clamp(norm, 0.0f, 1.0f);
        if (fill_w <= 0.5f) return;
        const ImU32 col = (norm > 0.90f) ? skin32(238, 72, 72, 255)
                        : (norm > 0.72f) ? skin32(238, 192, 58, 255)
                                         : skin32(58, 214, 164, 255);
        dl->AddRectFilled(ImVec2(p0.x + pad, y), ImVec2(p0.x + pad + fill_w, y + bar_h), col, 1.5f);
    };
    drawBar(p0.y + pad, norm_l);
    drawBar(p0.y + pad * 2.0f + bar_h, norm_r);

    // Clip LED on right
    dl->AddRectFilled(ImVec2(p1.x - 6.0f, p0.y + pad), ImVec2(p1.x - pad, p1.y - pad),
                      clip ? skin32(255, 56, 56, 255) : skin32(36, 40, 50, 255), 1.5f);

    ImGui::InvisibleButton("##StereoMeterBtn", ImVec2(width, height));
}
enum class Icon { ToStart, Play, Pause, Stop, Loop, Follow, Metronome };

/// Drawn with lines, so that it is sharp at every size and needs no font.
bool iconButton(const char* id, Icon icon, const char* help, bool on = false, ImVec4 tint = melovio::app::palette::kAccentPrimary, float wide = 1.15f) {
    const float h = ImGui::GetFrameHeight();
    const ImVec2 size(h * wide, h), at = ImGui::GetCursorScreenPos();
    if (on) {
        ImVec4 back = tint;
        back.w = 0.24f;
        ImGui::PushStyleColor(ImGuiCol_Button, back);
    }
    const bool pressed = ImGui::Button(id, size);
    if (on) ImGui::PopStyleColor();
    hint(help);
    const ImU32 col = on ? ImGui::ColorConvertFloat4ToU32(tint) : ImGui::GetColorU32(ImGuiCol_Text, 0.86f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 c(std::floor(at.x + size.x * 0.5f) + 0.5f, std::floor(at.y + size.y * 0.5f) + 0.5f);
    const float r = h * 0.24f, line = std::max(1.0f, h * 0.065f);
    const auto triangle = [&](float x, float dir, float s) { dl->AddTriangleFilled({x - s * dir, c.y - s * 1.1f}, {x - s * dir, c.y + s * 1.1f}, {x + s * dir, c.y}, col); };
    switch (icon) {
        case Icon::Play: triangle(c.x + r * 0.12f, 1.0f, r); break;
        case Icon::Pause:
            dl->AddRectFilled({c.x - r * 0.9f, c.y - r}, {c.x - r * 0.25f, c.y + r}, col, 1.0f);
            dl->AddRectFilled({c.x + r * 0.25f, c.y - r}, {c.x + r * 0.9f, c.y + r}, col, 1.0f);
            break;
        case Icon::Stop: dl->AddRectFilled({c.x - r * 0.9f, c.y - r * 0.9f}, {c.x + r * 0.9f, c.y + r * 0.9f}, col, 1.5f); break;
        case Icon::ToStart:
            dl->AddRectFilled({c.x - r, c.y - r}, {c.x - r * 0.55f, c.y + r}, col, 1.0f);
            triangle(c.x + r * 0.3f, -1.0f, r * 0.8f);
            break;
        case Icon::Loop: {
            dl->PathArcTo(c, r, 0.25f * IM_PI, 1.78f * IM_PI, 20);
            dl->PathStroke(col, line);
            const ImVec2 tip(c.x + r * std::cos(1.78f * IM_PI), c.y + r * std::sin(1.78f * IM_PI));
            dl->AddTriangleFilled({tip.x - r * 0.55f, tip.y + r * 0.18f}, {tip.x + r * 0.36f, tip.y + r * 0.34f}, {tip.x + r * 0.22f, tip.y - r * 0.62f}, col);
            break;
        }
        case Icon::Follow:
            dl->AddLine({c.x, c.y - r * 1.1f}, {c.x, c.y + r * 1.1f}, col, line);
            dl->AddTriangleFilled({c.x + r * 0.45f, c.y - r * 0.5f}, {c.x + r * 0.45f, c.y + r * 0.5f}, {c.x + r * 1.15f, c.y}, col);
            dl->AddTriangleFilled({c.x - r * 0.45f, c.y - r * 0.5f}, {c.x - r * 0.45f, c.y + r * 0.5f}, {c.x - r * 1.15f, c.y}, col);
            break;
        case Icon::Metronome: {
            const ImVec2 body[4] = {{c.x - r * 0.4f, c.y - r * 1.1f}, {c.x + r * 0.4f, c.y - r * 1.1f}, {c.x + r * 0.9f, c.y + r}, {c.x - r * 0.9f, c.y + r}};
            dl->AddPolyline(body, 4, col, ImDrawFlags_Closed, line);
            dl->AddLine({c.x, c.y + r * 0.45f}, {c.x + r * 0.95f, c.y - r * 0.85f}, col, line);
            break;
        }
    }
    return pressed;
}
} // namespace

TransportBar::TransportBar(melovio::app::Studio& studio)
    : studio_(studio), project_(studio.project), engine_(studio.engine) {
    engine_.setMetronomeEnabled(metronome_enabled_);
    engine_.setMetronomeGain(metronome_gain_);
}

void TransportBar::toggleMetronome() {
    metronome_enabled_ = !metronome_enabled_;
    engine_.setMetronomeEnabled(metronome_enabled_);
}

void TransportBar::setMetronome(bool on, float gain) {
    engine_.setMetronomeEnabled(metronome_enabled_ = on);
    engine_.setMetronomeGain(metronome_gain_ = std::clamp(gain, 0.0f, 1.2f));
}

bool TransportBar::render() {
    bool open_audio_settings = false;
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings;
    const float height = ImGui::GetFrameHeight() + ImGui::GetStyle().WindowPadding.y * 2.0f;
    if (!ImGui::BeginViewportSideBar("##Transport", ImGui::GetMainViewport(), ImGuiDir_Up, height, flags)) {
        ImGui::End();
        return false;
    }

    const auto& tel = engine_.telemetry();
    const bool playing = tel.is_playing.load(std::memory_order_relaxed);
    const std::uint64_t playhead = tel.playhead_samples.load(std::memory_order_relaxed);
    const std::uint32_t sr = tel.sample_rate.load(std::memory_order_relaxed);
    const double cur_bpm = tel.bpm.load(std::memory_order_relaxed);
    const std::int32_t sig_num = tel.time_sig_num.load(std::memory_order_relaxed);
    const std::int32_t sig_den = tel.time_sig_den.load(std::memory_order_relaxed);
    const std::uint64_t loop_end = tel.loop_end_samples.load(std::memory_order_relaxed);
    loop_enabled_ = tel.loop_enabled.load(std::memory_order_relaxed);

    const auto& style = ImGui::GetStyle();
    const float em = ImGui::GetFontSize();
    if (iconButton("##zero", Icon::ToStart, "Back to the start (Home)")) engine_.returnToZero();
    ImGui::SameLine(0.0f, 4.0f);
    if (iconButton("##play", playing ? Icon::Pause : Icon::Play, playing ? "Pause (Space)" : "Play (Space)", playing, kGood, 1.6f)) {
        if (playing) engine_.pause();
        else engine_.play();
    }
    ImGui::SameLine(0.0f, 4.0f);
    if (iconButton("##stop", Icon::Stop, "Stop and go back")) engine_.stop();

    ImGui::SameLine(0.0f, 12.0f);
    const auto lend_pos = melovio::engine::Transport::computePosition(loop_end, sr, cur_bpm, sig_num, sig_den);
    const std::string loop_help = project_.loop_end_sec > project_.loop_start_sec ? "Play the chosen part again and again (L)\nDouble-click the top of the ruler to loop the whole song"
        : "Play the whole song again and again, " + std::to_string(std::max(1, lend_pos.bar - 1)) + " bars (L)\nDrag along the top of the ruler to choose a part";
    if (iconButton("##loop", Icon::Loop, loop_help.c_str(), loop_enabled_, melovio::app::palette::kAccentBlue)) engine_.setLoopEnabled(loop_enabled_ = !loop_enabled_);
    ImGui::SameLine(0.0f, 4.0f);
    if (iconButton("##follow", Icon::Follow, "Keep the playing position in view (F)", project_.follow_playhead)) project_.follow_playhead = !project_.follow_playhead;
    ImGui::SameLine(0.0f, 4.0f);
    if (iconButton("##click", Icon::Metronome, "Metronome (C)\nRight-click for its loudness", metronome_enabled_, melovio::app::palette::kAccentKeyframe)) toggleMetronome();
    if (ImGui::BeginPopupContextItem("##ClickMenu")) {
        ImGui::SetNextItemWidth(em * 10.0f);
        if (sliderFloat("Metronome", &metronome_gain_, 0.0f, 1.2f, "%.2f")) engine_.setMetronomeGain(metronome_gain_);
        ImGui::EndPopup();
    }

    // ---- Recessed Studio LCD Timecode Readout ----
    const auto pos = melovio::engine::Transport::computePosition(playhead, sr, cur_bpm, sig_num, sig_den);
    const std::string bbt = melovio::engine::Transport::formatBarsBeatsTicks(pos);
    const std::string tc = melovio::engine::Transport::formatTimecode(pos.seconds);

    ImGui::SameLine(0.0f, 14.0f);
    {
        // The readout: as wide as its longest text, so that nothing moves while it counts.
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::PushFont(melovio::app::codeFont(), style.FontSizeBase * 1.08f);
        const float line = ImGui::GetFontSize();
        const float w1 = ImGui::CalcTextSize("000.0.000").x, w2 = ImGui::CalcTextSize("00:00.000").x;
        const ImVec2 size(w1 + w2 + em * 2.2f, ImGui::GetFrameHeight());
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(at, ImVec2(at.x + size.x, at.y + size.y), skin32(11, 13, 17, 255), style.FrameRounding);
        const float y = at.y + (size.y - line) * 0.5f;
        dl->AddText(ImVec2(at.x + em * 0.7f, y), ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentPrimary), bbt.c_str());
        dl->AddText(ImVec2(at.x + em * 1.5f + w1, y), ImGui::GetColorU32(ImGuiCol_Text), tc.c_str());
        ImGui::PopFont();
        ImGui::Dummy(size);
        hint("Bar, beat and ticks; then minutes and seconds");
    }

    // ---- BPM & Time Signature ----
    ImGui::SameLine(0.0f, 14.0f);
    ImGui::SetNextItemWidth(74.0f);
    // The song follows once the new tempo is chosen, in one step to undo.
    if (!bpm_held_) bpm_ = static_cast<float>(project_.bpm);
    ImGui::DragFloat("BPM", &bpm_, 0.25f, 20.0f, 360.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
    bpm_held_ = ImGui::IsItemActive();
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        melovio::state::SongEdit edit(project_);
        melovio::state::setTempo(project_, static_cast<double>(bpm_));
        edit.commit(studio_.undo, "Change Tempo");
    }
    hint("Tempo. Notes and clips stay at their bar and beat; recordings keep their speed.");

    const auto signature = [&](int num, int den) {
        melovio::state::SongEdit edit(project_);
        project_.time_sig_num = num;
        project_.time_sig_den = den;
        edit.commit(studio_.undo, "Change Time Signature");
    };
    ImGui::SameLine(0.0f, 10.0f);
    ImGui::SetNextItemWidth(40.0f);
    if (!beats_held_) beats_ = project_.time_sig_num;
    ImGui::DragInt("##SigNum", &beats_, 0.1f, 1, 16, "%d", ImGuiSliderFlags_AlwaysClamp);
    beats_held_ = ImGui::IsItemActive();
    if (ImGui::IsItemDeactivatedAfterEdit()) signature(beats_, project_.time_sig_den);
    hint("Time signature");
    ImGui::SameLine(0.0f, 2.0f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("/");
    ImGui::SameLine(0.0f, 2.0f);
    ImGui::SetNextItemWidth(48.0f);
    int den = 1;
    for (int i = 0; i < 4; ++i) if (kDenValues[i] == project_.time_sig_den) den = i;
    if (ImGui::Combo("##SigDen", &den, kDenLabels, 4)) signature(project_.time_sig_num, kDenValues[den]);

    // ---- At the right edge: the device and the loudness ----
    const float pk_l = linearToMeterNorm(tel.master_peak_l.load(std::memory_order_relaxed));
    const float pk_r = linearToMeterNorm(tel.master_peak_r.load(std::memory_order_relaxed));
    const bool clip = tel.master_clip_l.load(std::memory_order_relaxed) ||
                      tel.master_clip_r.load(std::memory_order_relaxed);
    char device[48];
    std::snprintf(device, sizeof(device), "%.1f kHz   %.0f%%", static_cast<double>(sr) / 1000.0, static_cast<double>(tel.cpu_load_pct.load(std::memory_order_relaxed)));
    const float meter = em * 9.0f, device_w = ImGui::CalcTextSize("192.0 kHz   100%").x + style.FramePadding.x * 2.0f;
    ImGui::SameLine(0.0f, 14.0f);
    const float room = ImGui::GetContentRegionAvail().x;
    const bool both = room >= meter + device_w + 10.0f;
    if (const float used = both ? meter + device_w + 10.0f : meter; room > used) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + room - used);
    if (both) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        if (ImGui::Button((std::string(device) + "###device").c_str(), ImVec2(device_w, 0.0f))) open_audio_settings = true;
        ImGui::PopStyleColor(2);
        hint("Audio devices. The percentage is how busy the sound engine is.");
        ImGui::SameLine(0.0f, 10.0f);
    }
    drawStereoBarMeter(pk_l, pk_r, clip, meter, ImGui::GetFrameHeight());
    if (clip && ImGui::IsItemClicked()) engine_.resetClipFlags();
    hint(clip ? "Too loud: it was clipped. Click to clear the mark." : "Loudness of the song, left above right");

    ImGui::End();
    return open_audio_settings;
}

} // namespace melovio::ui

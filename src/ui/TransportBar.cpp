#include "TransportBar.hpp"
#include "SliderWidgets.hpp"

#include "../engine/Transport.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>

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
    dl->AddRectFilled(p0, p1, IM_COL32(14, 16, 22, 255), 3.0f);
    dl->AddRect(p0, p1, IM_COL32(54, 60, 76, 255), 3.0f);

    const float pad = 2.0f;
    const float bar_h = (height - pad * 3.0f) * 0.5f;
    const float usable_w = width - pad * 2.0f - 8.0f;

    auto drawBar = [&](float y, float norm) {
        const float fill_w = usable_w * std::clamp(norm, 0.0f, 1.0f);
        if (fill_w <= 0.5f) return;
        const ImU32 col = (norm > 0.90f) ? IM_COL32(238, 72, 72, 255)
                        : (norm > 0.72f) ? IM_COL32(238, 192, 58, 255)
                                         : IM_COL32(58, 214, 164, 255);
        dl->AddRectFilled(ImVec2(p0.x + pad, y), ImVec2(p0.x + pad + fill_w, y + bar_h), col, 1.5f);
    };
    drawBar(p0.y + pad, norm_l);
    drawBar(p0.y + pad * 2.0f + bar_h, norm_r);

    // Clip LED on right
    dl->AddRectFilled(ImVec2(p1.x - 6.0f, p0.y + pad), ImVec2(p1.x - pad, p1.y - pad),
                      clip ? IM_COL32(255, 56, 56, 255) : IM_COL32(36, 40, 50, 255), 1.5f);

    ImGui::InvisibleButton("##StereoMeterBtn", ImVec2(width, height));
}
} // namespace

TransportBar::TransportBar(melovio::app::Studio& studio)
    : studio_(studio), project_(studio.project), engine_(studio.engine) {
    engine_.setMetronomeEnabled(metronome_enabled_);
    engine_.setMetronomeGain(metronome_gain_);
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

    // ---- Transport Pill Buttons ----
    if (ImGui::Button("|<")) engine_.returnToZero();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Return to Zero");

    ImGui::SameLine();
    if (playing) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.62f, 0.40f, 1.0f));
    else         ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.34f, 0.28f, 1.0f));
    if (ImGui::Button(playing ? "Pause" : " Play ")) {
        if (playing) engine_.pause();
        else engine_.play();
    }
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Play / Pause (Space)");

    ImGui::SameLine();
    if (ImGui::Button("Stop")) engine_.stop();

    ImGui::SameLine();
    {
        const bool pushed_loop = loop_enabled_;
        if (pushed_loop) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.24f, 0.50f, 0.78f, 1.0f));
        if (ImGui::Button("Loop")) {
            loop_enabled_ = !loop_enabled_;
            engine_.setLoopEnabled(loop_enabled_);
        }
        if (pushed_loop) ImGui::PopStyleColor();
    }
    if (ImGui::IsItemHovered()) {
        const auto lend_pos = melovio::engine::Transport::computePosition(loop_end, sr, cur_bpm, sig_num, sig_den);
        const std::string ltc = melovio::engine::Transport::formatTimecode(lend_pos.seconds);
        ImGui::SetTooltip("Loop full arrangement (0:00.000 -> %s, %d bars)", ltc.c_str(), std::max(1, lend_pos.bar - 1));
    }

    ImGui::SameLine();
    {
        const bool pushed_follow = project_.follow_playhead;
        if (pushed_follow) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.54f, 0.58f, 1.0f));
        if (ImGui::Button("Follow")) {
            project_.follow_playhead = !project_.follow_playhead;
        }
        if (pushed_follow) ImGui::PopStyleColor();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Auto-scroll timeline & piano rolls to follow playhead");

    // ---- Recessed Studio LCD Timecode Readout ----
    const auto pos = melovio::engine::Transport::computePosition(playhead, sr, cur_bpm, sig_num, sig_den);
    const std::string bbt = melovio::engine::Transport::formatBarsBeatsTicks(pos);
    const std::string tc = melovio::engine::Transport::formatTimecode(pos.seconds);

    ImGui::SameLine(0.0f, 14.0f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.045f, 0.052f, 0.068f, 1.0f));
    ImGui::BeginChild("##LCD", ImVec2(195.0f, 26.0f), true, ImGuiWindowFlags_NoScrollbar);
    ImGui::SetCursorPosY((ImGui::GetWindowHeight() - ImGui::GetFontSize()) * 0.5f);
    ImGui::TextColored(ImVec4(0.36f, 0.92f, 0.84f, 1.0f), " %s", bbt.c_str());
    ImGui::SameLine(0.0f, 10.0f);
    ImGui::TextColored(ImVec4(0.76f, 0.82f, 0.92f, 1.0f), "%s", tc.c_str());
    ImGui::EndChild();
    ImGui::PopStyleColor();

    // ---- BPM & Time Signature ----
    ImGui::SameLine(0.0f, 14.0f);
    ImGui::SetNextItemWidth(74.0f);
    float shown_bpm = static_cast<float>(project_.bpm);
    if (ImGui::DragFloat("BPM", &shown_bpm, 0.25f, 20.0f, 360.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp)) {
        project_.bpm = static_cast<double>(shown_bpm);
        project_.markDirty();
    }

    ImGui::SameLine(0.0f, 10.0f);
    ImGui::SetNextItemWidth(40.0f);
    if (ImGui::DragInt("##SigNum", &project_.time_sig_num, 0.1f, 1, 16, "%d", ImGuiSliderFlags_AlwaysClamp)) project_.markDirty();
    ImGui::SameLine(0.0f, 2.0f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("/");
    ImGui::SameLine(0.0f, 2.0f);
    ImGui::SetNextItemWidth(48.0f);
    int den = 1;
    for (int i = 0; i < 4; ++i) if (kDenValues[i] == project_.time_sig_den) den = i;
    if (ImGui::Combo("##SigDen", &den, kDenLabels, 4)) {
        project_.time_sig_den = kDenValues[den];
        project_.markDirty();
    }

    // ---- Metronome & Test Sine ----
    ImGui::SameLine(0.0f, 14.0f);
    if (ImGui::Checkbox("Click", &metronome_enabled_)) engine_.setMetronomeEnabled(metronome_enabled_);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(58.0f);
    if (melovio::ui::sliderFloat("##ClickVol", &metronome_gain_, 0.0f, 1.2f, "%.2f")) engine_.setMetronomeGain(metronome_gain_);

    ImGui::SameLine(0.0f, 10.0f);
    if (ImGui::Checkbox("Test tone", &test_tone_enabled_)) engine_.setTestToneEnabled(test_tone_enabled_);

    // ---- Stereo dB Meter + CPU + Audio Settings ----
    ImGui::SameLine(0.0f, 14.0f);
    const float pk_l = linearToMeterNorm(tel.master_peak_l.load(std::memory_order_relaxed));
    const float pk_r = linearToMeterNorm(tel.master_peak_r.load(std::memory_order_relaxed));
    const bool clip = tel.master_clip_l.load(std::memory_order_relaxed) ||
                      tel.master_clip_r.load(std::memory_order_relaxed);
    drawStereoBarMeter(pk_l, pk_r, clip, 96.0f, 22.0f);
    if (clip && ImGui::IsItemClicked()) engine_.resetClipFlags();

    ImGui::SameLine(0.0f, 10.0f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%.1f%% | %u Hz", tel.cpu_load_pct.load(std::memory_order_relaxed), sr);

    ImGui::SameLine(0.0f, 10.0f);
    if (ImGui::Button("Audio...")) open_audio_settings = true;

    ImGui::End();
    return open_audio_settings;
}

} // namespace melovio::ui

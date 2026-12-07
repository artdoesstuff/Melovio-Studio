#include "MixerView.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace melovio::ui {

namespace {
float linToMeter(float x) noexcept {
    if (x <= 1e-5f) return 0.0f;
    return std::clamp((20.0f * std::log10(x) + 60.0f) / 60.0f, 0.0f, 1.0f);
}
} // namespace

MixerView::MixerView(melovio::state::Project& project,
                     melovio::engine::EngineBridge& engine)
    : project_(project), engine_(engine) {}

bool MixerView::drawPanKnob(const char* id, float* pan_val) {
    constexpr float radius = 15.0f;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 center(pos.x + radius, pos.y + radius);
    ImGui::InvisibleButton(id, ImVec2(radius * 2.0f, radius * 2.0f));

    bool changed = false;
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        *pan_val = std::clamp(*pan_val + ImGui::GetIO().MouseDelta.x * 0.01f, -1.0f, 1.0f);
        changed = true;
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        *pan_val = 0.0f;
        changed = true;
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddCircleFilled(center, radius, IM_COL32(36, 40, 52, 255));
    dl->AddCircle(center, radius, IM_COL32(90, 102, 128, 255), 0, 1.5f);
    const float angle = (*pan_val) * 2.2f - 1.5707963f;
    dl->AddLine(center,
                ImVec2(center.x + std::cos(angle) * (radius - 3.0f),
                       center.y + std::sin(angle) * (radius - 3.0f)),
                IM_COL32(72, 224, 210, 255), 2.2f);
    return changed;
}

void MixerView::renderMixer() {
    if (!ImGui::Begin("Mixer", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        return;
    }

    const auto& tel = engine_.telemetry();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    constexpr float strip_w = 104.0f;
    constexpr float master_w = 116.0f;
    const float total_h = std::max(140.0f, avail.y - 2.0f);
    const float tracks_region_w = std::max(120.0f, avail.x - master_w - 8.0f);

    // ---- Horizontally Scrollable Track Strips Area ----
    ImGui::BeginChild("##MixerStripsScroll", ImVec2(tracks_region_w, total_h), false,
                      ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    // Mouse wheel (vertical or horizontal) and middle-drag scroll horizontally across channel strips
    const ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) {
        const float wheel = io.MouseWheel + io.MouseWheelH;
        if (wheel != 0.0f) {
            const float next_x = std::clamp(ImGui::GetScrollX() - wheel * 72.0f, 0.0f, ImGui::GetScrollMaxX());
            ImGui::SetScrollX(next_x);
        }
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
            const float next_x = std::clamp(ImGui::GetScrollX() - io.MouseDelta.x, 0.0f, ImGui::GetScrollMaxX());
            ImGui::SetScrollX(next_x);
        }
    }

    const float strip_h = std::max(120.0f, ImGui::GetContentRegionAvail().y - 2.0f);

    for (std::size_t ti = 0u; ti < project_.tracks.size(); ++ti) {
        auto& tr = project_.tracks[ti];
        ImGui::PushID(static_cast<int>(tr.id));

        const bool selected = (!inspecting_master_ && project_.selected_track_id == tr.id);
        ImGui::PushStyleColor(ImGuiCol_ChildBg,
                              selected ? ImVec4(0.16f, 0.20f, 0.27f, 1.0f)
                                       : ImVec4(0.11f, 0.12f, 0.16f, 1.0f));
        ImGui::BeginChild("##Strip", ImVec2(strip_w, strip_h), true, ImGuiWindowFlags_NoScrollbar);

        if (ImGui::Selectable(tr.name.c_str(), selected, 0, ImVec2(strip_w - 16.0f, 18.0f))) {
            inspecting_master_ = false;
            project_.selected_track_id = tr.id;
        }

        // Aux Sends
        ImGui::SetNextItemWidth(strip_w - 18.0f);
        if (ImGui::SliderFloat("##Rv", &tr.send_reverb, 0.0f, 1.0f, "Rev %.2f")) project_.markDirty();
        ImGui::SetNextItemWidth(strip_w - 18.0f);
        if (ImGui::SliderFloat("##Dl", &tr.send_delay, 0.0f, 1.0f, "Dly %.2f")) project_.markDirty();

        // Pan knob + M/S buttons
        if (drawPanKnob("##Pan", &tr.pan)) project_.markDirty();
        ImGui::SameLine();
        ImGui::BeginGroup();
        {
            const bool pushed_m = tr.mute;
            if (pushed_m) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.25f, 0.22f, 1.0f));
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
        ImGui::TextDisabled("FX:%zu", tr.fx_chain.size());
        ImGui::EndGroup();

        // Vertical Fader + Peak Meter
        const float fader_h = std::max(44.0f, strip_h - 142.0f);
        if (ImGui::VSliderFloat("##Fader", ImVec2(28.0f, fader_h), &tr.gain, 0.0f, 1.5f, "")) {
            project_.markDirty();
        }
        ImGui::SameLine();
        const float pk = (ti < melovio::engine::EngineTelemetry::kMaxMeterTracks)
            ? linToMeter(tel.track_peak[ti].load(std::memory_order_relaxed))
            : 0.0f;
        const ImVec2 mp0 = ImGui::GetCursorScreenPos();
        const ImVec2 mp1(mp0.x + 14.0f, mp0.y + fader_h);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(mp0, mp1, IM_COL32(22, 24, 30, 255));
        dl->AddRectFilled(ImVec2(mp0.x, mp1.y - pk * fader_h), mp1,
                          pk > 0.9f ? IM_COL32(235, 72, 72, 255) : IM_COL32(58, 205, 165, 255));
        ImGui::Dummy(ImVec2(14.0f, fader_h));

        const float db = (tr.gain > 1e-4f) ? (20.0f * std::log10(tr.gain)) : -96.0f;
        ImGui::Text("%+.1f dB", db);

        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopID();
        if (ti + 1u < project_.tracks.size()) ImGui::SameLine();
    }

    ImGui::EndChild();
    ImGui::SameLine();

    // ---- Pinned Master Bus Strip (always visible on the right) ----
    ImGui::PushStyleColor(ImGuiCol_ChildBg,
                          inspecting_master_ ? ImVec4(0.20f, 0.24f, 0.34f, 1.0f)
                                             : ImVec4(0.14f, 0.16f, 0.22f, 1.0f));
    ImGui::BeginChild("##MasterStrip", ImVec2(master_w, total_h), true, ImGuiWindowFlags_NoScrollbar);
    if (ImGui::Selectable("MASTER", inspecting_master_, 0, ImVec2(master_w - 16.0f, 18.0f))) {
        inspecting_master_ = true;
    }
    ImGui::TextDisabled("FX: %zu", project_.master_fx_chain.size());
    const float fader_h = std::max(54.0f, total_h - 92.0f);
    if (ImGui::VSliderFloat("##MasterFader", ImVec2(32.0f, fader_h), &project_.master_gain, 0.0f, 1.5f, "")) {
        engine_.setMasterGain(project_.master_gain);
        project_.markDirty();
    }
    ImGui::SameLine();
    const float ml = linToMeter(tel.master_peak_l.load(std::memory_order_relaxed));
    const float mr = linToMeter(tel.master_peak_r.load(std::memory_order_relaxed));
    const ImVec2 mp0 = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(mp0, ImVec2(mp0.x + 12.0f, mp0.y + fader_h), IM_COL32(22, 24, 30, 255));
    dl->AddRectFilled(ImVec2(mp0.x, mp0.y + fader_h * (1.0f - ml)),
                      ImVec2(mp0.x + 12.0f, mp0.y + fader_h), IM_COL32(72, 224, 180, 255));
    dl->AddRectFilled(ImVec2(mp0.x + 16.0f, mp0.y), ImVec2(mp0.x + 28.0f, mp0.y + fader_h), IM_COL32(22, 24, 30, 255));
    dl->AddRectFilled(ImVec2(mp0.x + 16.0f, mp0.y + fader_h * (1.0f - mr)),
                      ImVec2(mp0.x + 28.0f, mp0.y + fader_h), IM_COL32(72, 224, 180, 255));
    ImGui::Dummy(ImVec2(28.0f, fader_h));

    const float mdb = (project_.master_gain > 1e-4f) ? (20.0f * std::log10(project_.master_gain)) : -96.0f;
    ImGui::Text("%+.1f dB", mdb);
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::End();
}

void MixerView::renderFxRack() {
    if (!ImGui::Begin("Insert FX Rack")) {
        ImGui::End();
        return;
    }

    std::vector<melovio::state::FxSlotState>* chain = nullptr;
    std::string target_name = "Master Bus";
    if (inspecting_master_) {
        chain = &project_.master_fx_chain;
    } else if (auto* tr = project_.findTrack(project_.selected_track_id)) {
        chain = &tr->fx_chain;
        target_name = tr->name;
    } else {
        chain = &project_.master_fx_chain;
        inspecting_master_ = true;
    }

    ImGui::Text("Target: %s", target_name.c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton(inspecting_master_ ? "Switch to Track" : "Switch to Master")) {
        inspecting_master_ = !inspecting_master_;
    }

    ImGui::SetNextItemWidth(160.0f);
    if (ImGui::BeginCombo("##AddFxCombo", melovio::state::fxTypeName(static_cast<melovio::state::FxType>(add_fx_idx_)))) {
        for (int i = 0; i < static_cast<int>(melovio::state::FxType::Count); ++i) {
            if (ImGui::Selectable(melovio::state::fxTypeName(static_cast<melovio::state::FxType>(i)),
                                  i == add_fx_idx_)) {
                add_fx_idx_ = i;
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("+ Add FX") && chain) {
        chain->push_back(melovio::state::makeDefaultFxSlot(
            static_cast<melovio::state::FxType>(add_fx_idx_), project_.allocateId()));
        project_.markDirty();
    }

    ImGui::Separator();

    if (chain) {
        int remove_idx = -1;
        int swap_a = -1, swap_b = -1;

        for (std::size_t i = 0u; i < chain->size(); ++i) {
            auto& slot = (*chain)[i];
            ImGui::PushID(static_cast<int>(slot.id));

            bool open = ImGui::CollapsingHeader(melovio::state::fxTypeName(slot.type),
                                                ImGuiTreeNodeFlags_DefaultOpen);
            if (ImGui::Checkbox("Bypass", &slot.bypass)) project_.markDirty();
            ImGui::SameLine();
            if (i > 0u && ImGui::SmallButton("Up")) { swap_a = static_cast<int>(i); swap_b = static_cast<int>(i - 1u); }
            ImGui::SameLine();
            if (i + 1u < chain->size() && ImGui::SmallButton("Dn")) { swap_a = static_cast<int>(i); swap_b = static_cast<int>(i + 1u); }
            ImGui::SameLine();
            if (ImGui::SmallButton("Remove")) remove_idx = static_cast<int>(i);

            if (open) {
                auto& p = slot.params;
                bool ch = false;
                using T = melovio::state::FxType;
                switch (slot.type) {
                    case T::Utility:
                        ch |= ImGui::SliderFloat("Gain dB", &p[0], -24.f, 24.f);
                        ch |= ImGui::SliderFloat("Pan", &p[1], -1.f, 1.f);
                        break;
                    case T::EQ:
                        ch |= ImGui::SliderFloat("HPF Hz", &p[0], 0.f, 400.f);
                        ch |= ImGui::SliderFloat("Low dB", &p[1], -12.f, 12.f);
                        ch |= ImGui::SliderFloat("Mid Hz", &p[2], 120.f, 8000.f);
                        ch |= ImGui::SliderFloat("Mid dB", &p[3], -12.f, 12.f);
                        ch |= ImGui::SliderFloat("Mid Q", &p[4], 0.3f, 8.f);
                        ch |= ImGui::SliderFloat("High dB", &p[5], -12.f, 12.f);
                        break;
                    case T::Compressor:
                        ch |= ImGui::SliderFloat("Thresh dB", &p[0], -48.f, 0.f);
                        ch |= ImGui::SliderFloat("Ratio", &p[1], 1.f, 20.f);
                        ch |= ImGui::SliderFloat("Attack ms", &p[2], 1.f, 100.f);
                        ch |= ImGui::SliderFloat("Release ms", &p[3], 20.f, 800.f);
                        ch |= ImGui::SliderFloat("Makeup dB", &p[4], -6.f, 24.f);
                        ch |= ImGui::SliderFloat("Mix", &p[5], 0.f, 1.f);
                        break;
                    case T::Limiter:
                        ch |= ImGui::SliderFloat("Ceiling dB", &p[0], -12.f, 0.f);
                        ch |= ImGui::SliderFloat("Drive dB", &p[1], 0.f, 18.f);
                        ch |= ImGui::SliderFloat("Release ms", &p[2], 10.f, 400.f);
                        break;
                    case T::Gate:
                        ch |= ImGui::SliderFloat("Thresh dB", &p[0], -70.f, -10.f);
                        ch |= ImGui::SliderFloat("Range dB", &p[1], -80.f, 0.f);
                        break;
                    case T::Pump:
                        ch |= ImGui::SliderFloat("BPM", &p[0], 60.f, 220.f);
                        ch |= ImGui::SliderFloat("Depth", &p[1], 0.f, 1.f);
                        ch |= ImGui::SliderFloat("Release ms", &p[2], 40.f, 600.f);
                        break;
                    case T::MultibandCompressor:
                        ch |= ImGui::SliderFloat("Low Thresh", &p[2], -40.f, 0.f);
                        ch |= ImGui::SliderFloat("Mid Thresh", &p[3], -40.f, 0.f);
                        ch |= ImGui::SliderFloat("High Thresh", &p[4], -40.f, 0.f);
                        ch |= ImGui::SliderFloat("Mix", &p[5], 0.f, 1.f);
                        break;
                    case T::Saturator: {
                        int m = std::clamp(static_cast<int>(p[0]), 0, 5);
                        static constexpr const char* kModes[6] = {"Soft", "Tube", "Tape", "Hard", "Fold", "Asym"};
                        if (ImGui::Combo("Mode", &m, kModes, 6)) { p[0] = static_cast<float>(m); ch = true; }
                        ch |= ImGui::SliderFloat("Drive dB", &p[1], 0.f, 30.f);
                        ch |= ImGui::SliderFloat("Mix", &p[3], 0.f, 1.f);
                        break;
                    }
                    case T::Bitcrusher:
                        ch |= ImGui::SliderFloat("Bits", &p[0], 2.f, 16.f);
                        ch |= ImGui::SliderFloat("Downsample", &p[1], 1.f, 16.f);
                        ch |= ImGui::SliderFloat("Mix", &p[2], 0.f, 1.f);
                        break;
                    case T::Tremolo:
                        ch |= ImGui::SliderFloat("Rate Hz", &p[0], 0.2f, 15.f);
                        ch |= ImGui::SliderFloat("Depth", &p[1], 0.f, 1.f);
                        break;
                    case T::AutoPan:
                        ch |= ImGui::SliderFloat("Rate Hz", &p[0], 0.1f, 8.f);
                        ch |= ImGui::SliderFloat("Depth", &p[1], 0.f, 1.f);
                        break;
                    case T::StereoChorus:
                        ch |= ImGui::SliderFloat("Rate Hz", &p[0], 0.1f, 5.f);
                        ch |= ImGui::SliderFloat("Depth ms", &p[1], 0.2f, 8.f);
                        ch |= ImGui::SliderFloat("Mix", &p[4], 0.f, 1.f);
                        break;
                    case T::StereoDelay:
                        ch |= ImGui::SliderFloat("Time ms", &p[0], 20.f, 1500.f);
                        ch |= ImGui::SliderFloat("Feedback", &p[1], 0.f, 0.9f);
                        ch |= ImGui::SliderFloat("Highcut Hz", &p[3], 800.f, 16000.f);
                        ch |= ImGui::SliderFloat("Mix", &p[4], 0.f, 1.f);
                        break;
                    case T::StereoImager:
                        ch |= ImGui::SliderFloat("Width", &p[0], 0.f, 2.f);
                        ch |= ImGui::SliderFloat("Mono Below Hz", &p[3], 0.f, 300.f);
                        break;
                    case T::FdnReverb:
                        ch |= ImGui::SliderFloat("Decay s", &p[0], 0.2f, 12.f);
                        ch |= ImGui::SliderFloat("Size", &p[2], 0.4f, 2.2f);
                        ch |= ImGui::SliderFloat("Damping Hz", &p[3], 1000.f, 16000.f);
                        ch |= ImGui::SliderFloat("Mix", &p[5], 0.f, 1.f);
                        break;
                    case T::ConvolutionReverb: {
                        int ir_i = std::clamp(static_cast<int>(p[0]), 0, 4);
                        static constexpr const char* kIrs[5] = {"Room", "Chamber", "Hall", "Cathedral", "Plate"};
                        if (ImGui::Combo("IR Space", &ir_i, kIrs, 5)) { p[0] = static_cast<float>(ir_i); ch = true; }
                        ch |= ImGui::SliderFloat("Mix", &p[2], 0.f, 1.f);
                        break;
                    }
                    case T::Count:
                        break;
                }
                if (ch) project_.markDirty();
            }
            ImGui::PopID();
        }

        if (swap_a >= 0 && swap_b >= 0) {
            std::swap((*chain)[static_cast<std::size_t>(swap_a)],
                      (*chain)[static_cast<std::size_t>(swap_b)]);
            project_.markDirty();
        }
        if (remove_idx >= 0) {
            chain->erase(chain->begin() + remove_idx);
            project_.markDirty();
        }
    }

    ImGui::End();
}

} // namespace melovio::ui

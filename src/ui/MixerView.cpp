#include "MixerView.hpp"
#include "../app/Skin.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include "Widgets.hpp"
#include "../app/Theme.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace melovio::ui {

namespace {
float linToMeter(float x) noexcept {
    if (x <= 1e-5f) return 0.0f;
    return std::clamp((20.0f * std::log10(x) + 60.0f) / 60.0f, 0.0f, 1.0f);
}
} // namespace

void MixerView::change(std::uint64_t track_id, const char* what, const std::function<void(MixState&)>& edit) {
    auto before = MixState::of(project_, track_id);
    auto after = before;
    edit(after);
    studio_.undo.pushAndExecute(std::make_unique<melovio::state::ModifyMixCommand>(project_, track_id, std::move(before), std::move(after), what));
}

/// Call after a control that has just set `value` in the mix of a track.
template <typename T>
void MixerView::live(std::uint64_t track_id, const char* what, bool changed, T& value, T now) {
    if (ImGui::IsItemActivated()) held_ = MixState::of(project_, track_id);
    if (changed) {
        value = now;
        project_.markDirty();
    }
    if (ImGui::IsItemDeactivatedAfterEdit())
        studio_.undo.pushAndExecute(std::make_unique<melovio::state::ModifyMixCommand>(project_, track_id, held_, MixState::of(project_, track_id), what));
}

template <typename T, typename Draw>
void MixerView::knob(std::uint64_t track_id, const char* what, T& value, Draw&& draw) {
    T now = value;
    const bool changed = draw(now);
    live(track_id, what, changed, value, now);
}

bool MixerView::drawPanKnob(const char* id, float* pan_val) {
    constexpr float radius = 15.0f;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 center(pos.x + radius, pos.y + radius);
    ImGui::InvisibleButton(id, ImVec2(radius * 2.0f, radius * 2.0f));
    const ImGuiID item = ImGui::GetItemID();

    bool changed = false;
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        *pan_val = std::clamp(*pan_val + ImGui::GetIO().MouseDelta.x * 0.01f, -1.0f, 1.0f);
        changed = true;
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        *pan_val = 0.0f;
        changed = true;
    }
    if (changed) ImGui::MarkItemEdited(item);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddCircleFilled(center, radius, skin32(36, 40, 52, 255));
    dl->AddCircle(center, radius, skin32(90, 102, 128, 255), 0, 1.5f);
    const float angle = (*pan_val) * 2.2f - 1.5707963f;
    dl->AddLine(center,
                ImVec2(center.x + std::cos(angle) * (radius - 3.0f),
                       center.y + std::sin(angle) * (radius - 3.0f)),
                skin32(72, 224, 210, 255), 2.2f);
    return changed;
}

void MixerView::renderMixer() {
    if (!ImGui::Begin("Mixer", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        return;
    }

    const auto& tel = engine_.telemetry();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float strip_w = 122.0f * melovio::app::themeScale();
    const float master_w = 116.0f * melovio::app::themeScale();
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
                              selected ? skin4(0.16f, 0.20f, 0.27f, 1.0f)
                                       : skin4(0.11f, 0.12f, 0.16f, 1.0f));
        ImGui::BeginChild("##Strip", ImVec2(strip_w, strip_h), true, ImGuiWindowFlags_NoScrollbar);

        {
            const ImVec2 corner = ImGui::GetWindowPos();
            ImGui::GetWindowDrawList()->AddRectFilled(corner, ImVec2(corner.x + strip_w, corner.y + 3.0f), ImGui::ColorConvertFloat4ToU32({tr.color[0], tr.color[1], tr.color[2], 1.0f}));
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float line = ImGui::GetTextLineHeight(), right = corner.x + strip_w - 6.0f;
            if (ImGui::Selectable("##name", selected, 0, ImVec2(0.0f, line + 2.0f))) {
                inspecting_master_ = false;
                project_.selected_track_id = tr.id;
            }
            hint(tr.name.c_str());
            ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), at, ImVec2(right, at.y + line), right, tr.name.c_str(), nullptr, nullptr);
        }

        // Aux Sends
        ImGui::SetNextItemWidth(strip_w - 18.0f);
        knob(tr.id, "Reverb Send", tr.send_reverb, [](float& v) { return melovio::ui::sliderFloat("##Rv", &v, 0.0f, 1.0f, "Reverb %.2f"); });
        ImGui::SetNextItemWidth(strip_w - 18.0f);
        knob(tr.id, "Delay Send", tr.send_delay, [](float& v) { return melovio::ui::sliderFloat("##Dl", &v, 0.0f, 1.0f, "Delay %.2f"); });

        // Pan knob + M/S buttons
        knob(tr.id, "Pan", tr.pan, [this](float& v) { return drawPanKnob("##Pan", &v); });
        ImGui::SameLine();
        ImGui::BeginGroup();
        {
            const bool pushed_m = tr.mute;
            if (pushed_m) ImGui::PushStyleColor(ImGuiCol_Button, skin4(0.75f, 0.25f, 0.22f, 1.0f));
            if (ImGui::SmallButton("M")) change(tr.id, "Mute", [](MixState& m) { m.mute = !m.mute; });
            if (pushed_m) ImGui::PopStyleColor();
        }
        ImGui::SameLine();
        {
            const bool pushed_s = tr.solo;
            if (pushed_s) ImGui::PushStyleColor(ImGuiCol_Button, skin4(0.80f, 0.64f, 0.18f, 1.0f));
            if (ImGui::SmallButton("S")) change(tr.id, "Solo", [](MixState& m) { m.solo = !m.solo; });
            if (pushed_s) ImGui::PopStyleColor();
        }
        ImGui::TextDisabled("%zu FX%s%s%s", tr.fx_chain.size(), tr.vocoder.enabled ? " V" : "", tr.sidechain.enabled ? " S" : "", tr.in_front ? " F" : "");
        hint("Effects, then V = vocoder, S = sidechain, F = in front");
        ImGui::EndGroup();

        // Vertical Fader + Peak Meter
        const float fader_h = std::max(44.0f, ImGui::GetContentRegionAvail().y - ImGui::GetTextLineHeightWithSpacing());
        knob(tr.id, "Volume", tr.gain, [&](float& v) { return melovio::ui::vSliderFloat("##Fader", ImVec2(28.0f, fader_h), &v, 0.0f, 1.5f, ""); });
        ImGui::SameLine();
        const float pk = (ti < melovio::engine::EngineTelemetry::kMaxMeterTracks)
            ? linToMeter(tel.track_peak[ti].load(std::memory_order_relaxed))
            : 0.0f;
        const ImVec2 mp0 = ImGui::GetCursorScreenPos();
        const ImVec2 mp1(mp0.x + 14.0f, mp0.y + fader_h);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(mp0, mp1, skin32(22, 24, 30, 255));
        dl->AddRectFilled(ImVec2(mp0.x, mp1.y - pk * fader_h), mp1,
                          pk > 0.9f ? skin32(235, 72, 72, 255) : skin32(58, 205, 165, 255));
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
                          inspecting_master_ ? skin4(0.20f, 0.24f, 0.34f, 1.0f)
                                             : skin4(0.14f, 0.16f, 0.22f, 1.0f));
    ImGui::BeginChild("##MasterStrip", ImVec2(master_w, total_h), true, ImGuiWindowFlags_NoScrollbar);
    if (ImGui::Selectable("Master", inspecting_master_, 0, ImVec2(0.0f, ImGui::GetTextLineHeight() + 2.0f))) {
        inspecting_master_ = true;
    }
    ImGui::TextDisabled("%zu FX", project_.master_fx_chain.size());
    const float fader_h = std::max(54.0f, ImGui::GetContentRegionAvail().y - ImGui::GetTextLineHeightWithSpacing());
    knob(0u, "Master Volume", project_.master_gain, [&](float& v) { return melovio::ui::vSliderFloat("##MasterFader", ImVec2(32.0f, fader_h), &v, 0.0f, 1.5f, ""); });
    ImGui::SameLine();
    const float ml = linToMeter(tel.master_peak_l.load(std::memory_order_relaxed));
    const float mr = linToMeter(tel.master_peak_r.load(std::memory_order_relaxed));
    const ImVec2 mp0 = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(mp0, ImVec2(mp0.x + 12.0f, mp0.y + fader_h), skin32(22, 24, 30, 255));
    dl->AddRectFilled(ImVec2(mp0.x, mp0.y + fader_h * (1.0f - ml)),
                      ImVec2(mp0.x + 12.0f, mp0.y + fader_h), skin32(72, 224, 180, 255));
    dl->AddRectFilled(ImVec2(mp0.x + 16.0f, mp0.y), ImVec2(mp0.x + 28.0f, mp0.y + fader_h), skin32(22, 24, 30, 255));
    dl->AddRectFilled(ImVec2(mp0.x + 16.0f, mp0.y + fader_h * (1.0f - mr)),
                      ImVec2(mp0.x + 28.0f, mp0.y + fader_h), skin32(72, 224, 180, 255));
    ImGui::Dummy(ImVec2(28.0f, fader_h));

    const float mdb = (project_.master_gain > 1e-4f) ? (20.0f * std::log10(project_.master_gain)) : -96.0f;
    ImGui::Text("%+.1f dB", mdb);
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::End();
}

void MixerView::renderFxRack() {
    using namespace melovio::state;
    if (!ImGui::Begin("Effects")) { ImGui::End(); return; }
    Track* track = inspecting_master_ ? nullptr : project_.findTrack(project_.selected_track_id);
    const std::uint64_t id = track ? track->id : 0u;
    auto& chain = track ? track->fx_chain : project_.master_fx_chain;

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(track ? track->name.c_str() : "Master");
    ImGui::SameLine();
    if (primaryButton("Add effect")) ImGui::OpenPopup("##AddFx");
    if (ImGui::BeginPopup("##AddFx")) {
        for (const char* group : {"Tone", "Level", "Space", "Movement", "Tempo", "Character"}) {
            if (!ImGui::BeginMenu(group)) continue;
            for (int i = 0; i < static_cast<int>(FxType::Count); ++i) {
                const auto& info = fxInfo(static_cast<FxType>(i));
                if (std::strcmp(info.group, group) == 0 && ImGui::MenuItem(info.name)) {
                    const auto slot = makeDefaultFxSlot(static_cast<FxType>(i), project_.allocateId());
                    change(id, "Add Effect", [&](MixState& m) { m.fx.push_back(slot); });
                }
            }
            ImGui::EndMenu();
        }
        ImGui::EndPopup();
    }
    ImGui::Separator();
    if (chain.empty()) emptyState(ImGui::GetCursorScreenPos(), ImVec2(ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x, ImGui::GetCursorScreenPos().y + ImGui::GetContentRegionAvail().y), "No effects yet",
                                  "Add one with the button above. Click a channel in the mixer to choose what the effects belong to.");

    int remove = -1, down = -1;
    ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.52f);
    for (std::size_t i = 0u; i < chain.size(); ++i) {
        auto& slot = chain[i];
        const auto& info = fxInfo(slot.type);
        ImGui::PushID(static_cast<int>(slot.id));
        if (slot.bypass) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        const bool open = ImGui::CollapsingHeader(info.name, ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_AllowOverlap);
        if (slot.bypass) ImGui::PopStyleColor();
        bool on = !slot.bypass;
        if (ImGui::Checkbox("On", &on)) change(id, "Bypass Effect", [&](MixState& m) { m.fx[i].bypass = !on; });
        ImGui::SameLine();
        ImGui::BeginDisabled(i == 0u);
        if (ImGui::ArrowButton("##up", ImGuiDir_Up)) down = static_cast<int>(i) - 1;
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(i + 1u >= chain.size());
        if (ImGui::ArrowButton("##down", ImGuiDir_Down)) down = static_cast<int>(i);
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Defaults")) change(id, "Reset Effect", [&](MixState& m) { m.fx[i].params = makeDefaultFxSlot(slot.type, slot.id).params; });
        ImGui::SameLine();
        if (ImGui::Button("Remove")) remove = static_cast<int>(i);
        if (open) {
            for (std::size_t k = 0u; k < kFxParams && info.params[k].label; ++k) {
                const auto& p = info.params[k];
                knob(id, info.name, slot.params[k], [&](float& v) {
                    if (p.toggle) {
                        bool b = v >= 0.5f;
                        const bool changed = ImGui::Checkbox(p.label, &b);
                        v = b ? 1.0f : 0.0f;
                        return changed;
                    }
                    if (p.choices) {
                        // A menu lets go of its button before the choice is made, so it is a step of its own.
                        int c = std::clamp(static_cast<int>(v), 0, p.choice_count - 1);
                        if (ImGui::Combo(p.label, &c, p.choices, p.choice_count))
                            change(id, info.name, [&](MixState& m) { m.fx[i].params[k] = static_cast<float>(c); });
                        v = slot.params[k];
                        return false;
                    }
                    const char* format = p.max - p.min > 200.0f ? "%.0f" : "%.2f";
                    return melovio::ui::sliderFloat(p.label, &v, p.min, p.max, format, (p.logarithmic ? ImGuiSliderFlags_Logarithmic : 0) | ImGuiSliderFlags_AlwaysClamp);
                });
            }
            if (slot.type == FxType::ConvolutionReverb) {
                if (ImGui::Button("Own room (WAV)...")) {
                    studio_.dialogs.open(melovio::app::files::wav, [this, id, slot_id = slot.id](const std::string& f) {
                        change(id, "Load Room", [&](MixState& m) { for (auto& s : m.fx) if (s.id == slot_id) s.extra_path = f; });
                    });
                }
                hint("An impulse response: the recorded echo of a real room");
                if (!slot.extra_path.empty()) {
                    ImGui::SameLine();
                    if (ImGui::Button("Built-in room")) change(id, "Built-in Room", [&](MixState& m) { m.fx[i].extra_path.clear(); });
                    ImGui::TextDisabled("%s", fileName(slot.extra_path).c_str());
                }
            }
        }
        ImGui::PopID();
    }
    ImGui::PopItemWidth();
    if (down >= 0) change(id, "Move Effect", [&](MixState& m) { std::swap(m.fx[static_cast<std::size_t>(down)], m.fx[static_cast<std::size_t>(down) + 1u]); });
    if (remove >= 0) change(id, "Remove Effect", [&](MixState& m) { m.fx.erase(m.fx.begin() + remove); });
    ImGui::End();
}

void MixerView::trackMenu(const char* label, std::uint64_t self, std::uint64_t value, const std::function<void(std::uint64_t)>& pick) {
    const auto* now = project_.findTrack(value);
    if (!ImGui::BeginCombo(label, now ? now->name.c_str() : "Choose a track")) return;
    for (const auto& t : project_.tracks) {
        if (t.id == self) continue;
        ImGui::PushID(static_cast<int>(t.id));
        if (ImGui::Selectable((t.name + "##name").c_str(), t.id == value)) pick(t.id);
        ImGui::PopID();
    }
    ImGui::EndCombo();
}

void MixerView::renderRouting() {
    using namespace melovio::state;
    if (!ImGui::Begin("Between Tracks")) { ImGui::End(); return; }
    const auto slider = [&](std::uint64_t id, const char* label, float& value, float lo, float hi, const char* format, int flags = 0) {
        knob(id, label, value, [&](float& v) { return melovio::ui::sliderFloat(label, &v, lo, hi, format, flags | ImGuiSliderFlags_AlwaysClamp); });
    };
    ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.52f);

    ImGui::SeparatorText("Whole song: make room for the voice");
    slider(0u, "Smart ducking", project_.smart_duck, 0.0f, 1.0f, project_.smart_duck > 0.0f ? "%.2f" : "Off");
    hint("The band dips where it covers the tracks in front, only in the pitches that clash and only while they sound. 0.5 dips by up to 6 dB, 1 by up to 12 dB.");
    ImGui::TextDisabled("Tracks that stay in front:");
    int front = 0;
    for (auto& t : project_.tracks) {
        ImGui::PushID(static_cast<int>(t.id));
        bool on = t.in_front;
        if (ImGui::Checkbox((t.name + "##front").c_str(), &on)) change(t.id, "In Front", [&](MixState& m) { m.in_front = on; });
        ImGui::PopID();
        front += t.in_front ? 1 : 0;
    }
    if (project_.smart_duck > 0.0f && front == 0) ImGui::TextDisabled("No track is ticked, so the voice tracks are in front.");

    Track* t = project_.findTrack(project_.selected_track_id);
    if (!t) {
        ImGui::PopItemWidth();
        ImGui::End();
        return;
    }
    ImGui::Spacing();
    ImGui::SeparatorText((t->name + ": sidechain").c_str());
    ImGui::PushID("side");
    bool side = t->sidechain.enabled;
    if (ImGui::Checkbox("Turn down while another track plays", &side)) change(t->id, "Sidechain", [&](MixState& m) { m.sidechain.enabled = side; });
    if (side) {
        auto& s = t->sidechain;
        trackMenu("Listens to", t->id, s.key_track, [&](std::uint64_t key) { change(t->id, "Sidechain", [&](MixState& m) { m.sidechain.key_track = key; }); });
        slider(t->id, "Threshold", s.threshold_db, -60.0f, 0.0f, "%.1f dB");
        slider(t->id, "Ratio", s.ratio, 1.0f, 20.0f, "%.1f");
        slider(t->id, "Attack", s.attack_ms, 0.1f, 100.0f, "%.1f ms", ImGuiSliderFlags_Logarithmic);
        slider(t->id, "Release", s.release_ms, 5.0f, 1000.0f, "%.0f ms", ImGuiSliderFlags_Logarithmic);
        slider(t->id, "Knee", s.knee_db, 0.0f, 24.0f, "%.1f dB");
        slider(t->id, "Makeup", s.makeup_db, 0.0f, 18.0f, "%.1f dB");
    }
    ImGui::PopID();

    ImGui::Spacing();
    ImGui::SeparatorText((t->name + ": vocoder").c_str());
    ImGui::PushID("voco");
    bool voco = t->vocoder.enabled;
    if (ImGui::Checkbox("Speak with the words of another track", &voco)) change(t->id, "Vocoder", [&](MixState& m) { m.vocoder.enabled = voco; });
    if (voco) {
        auto& v = t->vocoder;
        trackMenu("Words from", t->id, v.voice_track, [&](std::uint64_t key) { change(t->id, "Vocoder", [&](MixState& m) { m.vocoder.voice_track = key; }); });
        hint("Mute that track if you only want to hear the vocoder.");
        knob(t->id, "Vocoder", v.bands, [](int& n) { return melovio::ui::sliderInt("Bands", &n, 8, 64, "%d", ImGuiSliderFlags_AlwaysClamp); });
        hint("Few bands sound like an old robot, many are easier to understand.");
        slider(t->id, "Lowest", v.low_hz, 40.0f, 1000.0f, "%.0f Hz", ImGuiSliderFlags_Logarithmic);
        slider(t->id, "Highest", v.high_hz, 2000.0f, 16000.0f, "%.0f Hz", ImGuiSliderFlags_Logarithmic);
        slider(t->id, "Follow", v.follow_hz, 5.0f, 200.0f, "%.0f Hz", ImGuiSliderFlags_Logarithmic);
        hint("How fast the bands follow the words");
        slider(t->id, "Even", v.even, 0.0f, 1.0f, "%.2f");
        hint("Evens out the sound of the instrument, so that every vowel comes through");
        slider(t->id, "Breath", v.breath, 0.0f, 2.0f, "%.2f");
        hint("Noise for s, t, k and other sounds without a pitch");
        slider(t->id, "Gain", v.gain_db, -24.0f, 24.0f, "%.1f dB");
        slider(t->id, "Mix", v.mix, 0.0f, 1.0f, "%.2f");
    }
    ImGui::PopID();
    ImGui::PopItemWidth();
    ImGui::End();
}

} // namespace melovio::ui

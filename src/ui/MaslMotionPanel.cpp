// Animating without writing code: a keyframe button beside every number, pictures, effects, and the words of the song.
#include "MaslStudioView.hpp"

#include "Widgets.hpp"

#include "../app/Skin.hpp"
#include "../app/Theme.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace melovio::ui {

namespace state = melovio::state;

namespace {

/// A diamond: empty for a value that stands still, an outline with a dot for one that is animated, full on a keyframe.
bool keyButton(bool animated, bool on_key, bool possible) {
    const float side = ImGui::GetFrameHeight();
    ImGui::BeginDisabled(!possible);
    const bool pressed = ImGui::InvisibleButton("##key", ImVec2(side * 0.8f, side));
    ImGui::EndDisabled();
    const ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax(), c((lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f);
    const float r = side * 0.24f;
    const bool hot = possible && ImGui::IsItemHovered();
    ImVec4 color = animated || hot ? melovio::app::palette::kAccentKeyframe : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
    if (!possible) color.w *= 0.35f;
    const ImU32 col = ImGui::ColorConvertFloat4ToU32(color);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p[4] = {{c.x, c.y - r}, {c.x + r, c.y}, {c.x, c.y + r}, {c.x - r, c.y}};
    if (on_key) dl->AddQuadFilled(p[0], p[1], p[2], p[3], col);
    else {
        dl->AddQuad(p[0], p[1], p[2], p[3], col, 1.5f);
        if (animated) dl->AddCircleFilled(c, r * 0.35f, col);
    }
    hint(!possible ? "This follows a formula. Press Bake to make it a number, which can have keyframes."
         : on_key  ? "Take this keyframe away"
         : animated ? "Keep the value of this moment as a keyframe"
                    : "Animate this: a keyframe here. Then go to another moment and change the value.");
    return pressed;
}

} // namespace

float MaslStudioView::shotTime() const {
    if (!masl_engine_ || !compiled_ok_) return shot_time_;
    const std::uint32_t shots = masl_get_shot_count(masl_engine_);
    for (std::uint32_t i = 0u; i < shots; ++i) {
        const float from = masl_get_shot_start_sec(masl_engine_, i);
        if (last_eval_t_ >= from && last_eval_t_ < from + masl_get_shot_duration_sec(masl_engine_, i)) return last_eval_t_ - from;
    }
    return std::max(0.0f, last_eval_t_);
}

void MaslStudioView::scriptChanged() {
    auto& entry = entryTab();
    entry.dirty = true;
    entry.editor.reload();
    compileCurrentScript();
}

void MaslStudioView::seekStage(float time_sec) {
    manual_time_sec_ = std::max(0.0f, time_sec);
    const double song = std::max(0.0, static_cast<double>(manual_time_sec_) - project_.masl.time_offset_sec);
    engine_.seekSamples(static_cast<std::uint64_t>(std::llround(song * static_cast<double>(studio_.sampleRate()))));
}

float MaslStudioView::formulaNow(const state::ParsedMaslCall& call, const state::MaslParsedArg& arg, float otherwise) {
    // The script itself knows: for a moment it draws a rectangle that is this far to the right, where the call stands.
    auto& entry = entryTab();
    const std::string text = entry.text;
    std::size_t at = call.call_start;
    const bool effect = !state::parseMaslCallAtLine(text, call.start_line).valid;
    if (effect) at = text.rfind("post", at);
    if (at == std::string::npos) return otherwise;
    entry.text.insert(at, "rect(" + arg.raw_value + ", 0, 1, 1, fill: #FFFFFF) ");
    const int line = 1 + static_cast<int>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(at), '\n'));
    compileCurrentScript();
    float out = otherwise;
    if (compiled_ok_ && masl_eval_frame(masl_engine_, last_eval_t_)) {
        for (std::uint32_t i = 0u; i < masl_get_draw_cmd_count(masl_engine_); ++i) {
            float box[4], geom[4];
            std::uint32_t from = 0u;
            if (!masl_get_draw_cmd_bounds(masl_engine_, i, box, &from, nullptr) || static_cast<int>(from) != line || !masl_get_draw_cmd_geometry(masl_engine_, i, geom)) continue;
            out = geom[0];
            break;
        }
    }
    entry.text = text;
    compileCurrentScript();
    return out;
}

bool MaslStudioView::putValue(const state::ParsedMaslCall& call, const state::MotionValue& value, float v, bool as_key) {
    std::string& text = entryTab().text;
    const auto* arg = state::find(call, value);
    bool done = false;
    if (arg) {
        const bool key = as_key || state::keyframesOf(text, *arg);
        const float w = static_cast<float>(std::max(1u, gl_w_)), h = static_cast<float>(std::max(1u, gl_h_));
        done = state::applyMaslPatches(text, {key ? state::withKey(text, *arg, v, shot_time_)
                                                  : state::MaslArgPatch{arg->value_start, arg->value_end, state::formatMaslCoordForArg(*arg, v, w, h)}});
    } else if (!value.key.empty()) {
        done = state::upsertMaslNamedArg(text, call, value.key, as_key ? state::formatMaslKeyframesCall({{shot_time_, v, "linear"}}) : state::formatMaslNumber(v));
    }
    if (done) scriptChanged();
    return done;
}

bool MaslStudioView::valueField(const state::ParsedMaslCall& call, const state::MotionValue& value, const ValueRange& range) {
    std::string& text = entryTab().text;
    const auto* arg = state::find(call, value);
    if (!arg && value.key.empty()) return false;
    const auto track = arg ? state::keyframesOf(text, *arg) : std::nullopt;
    const bool plain = !arg || arg->is_numeric || arg->is_dim_ratio;
    float now = !arg ? value.otherwise : track ? state::evalMaslKeyframeTrack(*track, shot_time_) : arg->is_numeric ? arg->numeric_val : arg->is_dim_ratio ? arg->dim_ratio * range.side : range.now;
    const bool on_key = track && state::keyAt(*track, shot_time_) >= 0;
    bool changed = false;

    ImGui::PushID(value.label.c_str());
    const float whole = ImGui::CalcItemWidth();
    if (keyButton(track.has_value(), on_key, plain || track)) {
        if (on_key) {
            if (const auto without = state::withoutKey(text, *arg, shot_time_); without && state::applyMaslPatches(text, {*without})) { scriptChanged(); changed = true; }
        } else changed = putValue(call, value, now, true);
    }
    ImGui::SameLine(0.0f, 2.0f);
    const float rest = std::max(60.0f, whole - ImGui::GetFrameHeight() * 0.8f - 2.0f);
    if (changed) {
        ImGui::NewLine();
    } else if (plain || track) {
        ImGui::SetNextItemWidth(rest);
        if (track) ImGui::PushStyleColor(ImGuiCol_Text, melovio::app::palette::kAccentKeyframe);
        float shown = now * range.shown;
        const bool dragged = ImGui::DragFloat("##value", &shown, range.speed, range.low * range.shown, range.high * range.shown, range.format);
        if (track) ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
        ImGui::TextUnformatted(value.label.c_str());
        if (dragged) changed = putValue(call, value, shown / range.shown, false);
    } else {
        char buf[256]{};
        std::snprintf(buf, sizeof(buf), "%s", arg->raw_value.c_str());
        const float bake = ImGui::CalcTextSize("Bake").x + ImGui::GetStyle().FramePadding.x * 2.0f + 4.0f;
        ImGui::SetNextItemWidth(std::max(40.0f, rest - bake));
        const bool enter = ImGui::InputText("##formula", buf, sizeof(buf), ImGuiInputTextFlags_EnterReturnsTrue);
        if ((enter || ImGui::IsItemDeactivatedAfterEdit()) && arg->raw_value != buf) changed = state::applyMaslPatches(text, {{arg->value_start, arg->value_end, buf}});
        ImGui::SameLine(0.0f, 4.0f);
        if (!changed && ImGui::Button("Bake")) {
            const std::string number = state::formatMaslNumber(formulaNow(call, *arg, range.now));
            changed = state::applyMaslPatches(text, {{arg->value_start, arg->value_end, number}});
        }
        hint("Makes this a plain number, as it is at this moment.");
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
        ImGui::TextUnformatted(value.label.c_str());
        if (changed) scriptChanged();
    }
    ImGui::PopID();
    return changed;
}

bool MaslStudioView::renderElementValues(const state::ParsedMaslCall& call, const ViewportPickItem* item, float canvas_w, float canvas_h) {
    // What formulas give at this moment, from what is seen.
    float x = canvas_w * 0.5f, y = canvas_h * 0.5f, w = 100.0f, h = 100.0f;
    if (item) { x = item->bbox[0]; y = item->bbox[1]; w = std::max(1.0f, item->bbox[2] - x); h = std::max(1.0f, item->bbox[3] - y); }
    const bool middle = !call.hasSize() && call.fn_name != "line";
    for (const auto& v : state::motionValues(call)) {
        ValueRange r{canvas_h, 1.0f, -4000.0f, 8000.0f, 0.0f, 1.0f, "%.0f"};
        const std::string& l = v.label;
        if (l == "X" || l == "X1") { r.side = canvas_w; r.now = middle ? x + w * 0.5f : x; }
        else if (l == "Y" || l == "Y1") r.now = middle ? y + h * 0.5f : y;
        else if (l == "X2") { r.side = canvas_w; r.now = x + w; }
        else if (l == "Y2") r.now = y + h;
        else if (l == "W") { r.side = canvas_w; r.low = 1.0f; r.now = w; }
        else if (l == "H") { r.low = 1.0f; r.now = h; }
        else if (l == "Radius" || l == "Inner radius") { r.speed = 0.5f; r.low = 1.0f; r.now = w * 0.5f; }
        else if (l == "Letter size") { r.speed = 0.5f; r.low = 4.0f; r.high = 1000.0f; r.now = h; }
        else if (l == "Outline" || l == "Thickness") { r.speed = 0.2f; r.low = 0.0f; r.high = 200.0f; r.now = 2.0f; r.format = "%.1f"; }
        else if (l == "From" || l == "To") { r.low = -3600.0f; r.high = 3600.0f; r.format = "%.0f°"; }
        else if (l == "Rotation") { r.speed = 0.5f; r.low = -3600.0f; r.high = 3600.0f; r.format = "%.1f°"; ImGui::Spacing(); }
        else if (l == "Scale") { r.speed = 0.5f; r.low = 0.0f; r.high = 50.0f; r.now = 1.0f; r.shown = 100.0f; r.format = "%.0f %%"; }
        else if (l == "Opacity") { r.speed = 0.5f; r.low = 0.0f; r.high = 1.0f; r.now = 1.0f; r.shown = 100.0f; r.format = "%.0f %%"; }
        if (valueField(call, v, r)) return true;
    }
    if (call.fn_name == "rounded_rect") {
        const auto* corner = call.namedOrPositional("r", 4);
        if (corner && valueField(call, {"Corners", call.named("r") ? "r" : "", 4u, 0.0f}, {canvas_h, 0.5f, 0.0f, 1000.0f, 16.0f, 1.0f, "%.0f"})) return true;
    }
    return false;
}

void MaslStudioView::renderEffectMenu() {
    for (const auto& kind : state::maslEffectKinds()) {
        if (ImGui::MenuItem(kind.label)) {
            auto& entry = entryTab();
            if (state::addEffect(entry.text, activeShotNameAt(last_eval_t_), kind.code)) scriptChanged();
            else studio_.complain("There is no shot { } in " + entry.title + " to put it in.");
        }
        hint(kind.about);
    }
}

void MaslStudioView::renderEffects() {
    if (tabs_.empty() || tabLanguage(entryTab()) != CodeLanguage::Masl) return;
    if (!ImGui::CollapsingHeader("Effects on the picture", ImGuiTreeNodeFlags_DefaultOpen)) return;
    const std::string shot = activeShotNameAt(last_eval_t_);
    const auto effects = state::shotEffects(entryTab().text, shot);
    for (std::size_t i = 0u; i < effects.size(); ++i) {
        const auto& call = effects[i];
        const auto& kinds = state::maslEffectKinds();
        const auto kind = std::find_if(kinds.begin(), kinds.end(), [&](const state::MaslEffectKind& k) { return call.fn_name == k.name; });
        ImGui::PushID(static_cast<int>(i));
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(melovio::app::palette::kAccentAnimate, "%s", kind == kinds.end() ? call.fn_name.c_str() : kind->label);
        ImGui::SameLine();
        bool changed = false;
        if (ImGui::SmallButton("Remove") && state::removeCall(entryTab().text, call)) { scriptChanged(); changed = true; }
        if (!changed && kind != kinds.end()) {
            for (const auto& s : kind->settings) {
                const float span = s.high - s.low;
                const ValueRange range{1.0f, span / 300.0f, s.low, s.high, s.otherwise, 1.0f, span > 20.0f ? "%.0f" : "%.2f"};
                if (valueField(call, {s.label, s.key, 0u, s.otherwise}, range)) { changed = true; break; }
            }
        }
        ImGui::PopID();
        if (changed) return;
    }
    if (ImGui::Button("Add an effect")) ImGui::OpenPopup("##Effects");
    if (ImGui::BeginPopup("##Effects")) { renderEffectMenu(); ImGui::EndPopup(); }
}

void MaslStudioView::renderStageAddMenu(float canvas_w, float canvas_h) {
    const auto& catalog = state::maslPresetCatalog();
    for (std::size_t i = 0u; i < catalog.size(); ++i) {
        const char* category = catalog[i].category;
        if (std::any_of(catalog.begin(), catalog.begin() + static_cast<std::ptrdiff_t>(i), [&](const state::MaslPreset& p) { return std::strcmp(p.category, category) == 0; })) continue;
        if (!ImGui::BeginMenu(category)) continue;
        for (std::size_t j = i; j < catalog.size(); ++j) {
            if (std::strcmp(catalog[j].category, category) != 0) continue;
            if (ImGui::MenuItem(catalog[j].name)) insertPresetIntoEntry(presetCode(j, canvas_w * 0.5f, canvas_h * 0.5f, canvas_w, canvas_h));
            hint(catalog[j].description);
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Effects")) { renderEffectMenu(); ImGui::EndMenu(); }
    ImGui::Separator();
    if (ImGui::MenuItem("Picture...")) studio_.dialogs.open(melovio::app::files::pictures, [this](const std::string& p) { addPicture(p); });
    if (ImGui::BeginMenu("Words of the song")) {
        bool any = false;
        for (const auto& t : project_.tracks) {
            if (t.type != state::TrackType::VocalSynth || t.vocal.notes.empty()) continue;
            any = true;
            if (ImGui::MenuItem((t.name + "##" + std::to_string(t.id)).c_str())) addLyrics(t);
        }
        if (!any) ImGui::TextDisabled("No voice track has notes yet. They are written in the Voice tab.");
        ImGui::EndMenu();
    } else hint("Shows what a voice sings, line by line, when it is sung. Do it again after changing the words.");
}

void MaslStudioView::renderKeyframeMenu() {
    const auto call = selected_source_line_ > 0 && !tabs_.empty() ? state::parseMaslCallAtLine(entryTab().text, selected_source_line_) : state::ParsedMaslCall{};
    const auto values = state::motionValues(call);
    if (values.empty()) { ImGui::TextDisabled("First choose one element on the stage."); return; }
    ImGui::TextDisabled("Animate from this moment on:");
    const ViewportPickItem* item = nullptr;
    for (const auto& i : frame_pick_items_) if (i.source_line == selected_source_line_) { item = &i; break; }
    for (const auto& v : values) {
        const auto* arg = state::find(call, v);
        const auto track = arg ? state::keyframesOf(entryTab().text, *arg) : std::nullopt;
        const bool formula = arg && !track && !arg->is_numeric && !arg->is_dim_ratio;
        if (!ImGui::MenuItem(v.label.c_str(), formula ? "formula" : nullptr, track.has_value(), !formula)) continue;
        float now = v.otherwise;
        if (track) now = state::evalMaslKeyframeTrack(*track, shot_time_);
        else if (arg) {
            const bool across = arg->dim_axis == 'w';
            now = arg->is_numeric ? arg->numeric_val : arg->dim_ratio * static_cast<float>(across ? gl_w_ : gl_h_);
        }
        (void)item;
        if (!putValue(call, v, now, true)) return;
        // It is chosen in the timeline right away.
        const auto fresh = state::parseMaslCallAtLine(entryTab().text, selected_source_line_);
        const auto tracks = state::parseMaslKeyframeTracks(entryTab().text);
        if (const auto* a = state::find(fresh, v))
            for (std::size_t i = 0u; i < tracks.size(); ++i) if (tracks[i].call_start == a->value_start) { selected_kf_track_ = static_cast<int>(i); selected_kf_stop_ = std::max(0, state::keyAt(tracks[i], shot_time_)); }
        selected_bezier_idx_ = -1;
        timeline_mode_ = 0;
        studio_.say("Now go to another moment and change the value, or drag the element");
        return;
    }
}

void MaslStudioView::addPicture(const std::string& path) {
    if (tabs_.empty()) loadStarterTemplate();
    if (tabLanguage(entryTab()) != CodeLanguage::Masl) { studio_.complain("Open a .masl script first. Things on the stage are written there."); return; }
    auto& entry = entryTab();
    const std::string before = entry.text;
    const std::string name = state::nameAsset(entry.text, scriptReference(path, entry.path));
    if (name.empty()) { studio_.complain("There is no shot { } in " + entry.title + " to put it in."); return; }
    compileCurrentScript();
    std::uint32_t w = 0u, h = 0u;
    bool found = false;
    for (std::uint32_t i = 0u; compiled_ok_ && i < masl_get_asset_count(masl_engine_); ++i) {
        const char* file = masl_get_asset_path(masl_engine_, i);
        std::error_code ec;
        if (file && std::filesystem::equivalent(std::filesystem::path(file), std::filesystem::path(std::u8string(path.begin(), path.end())), ec)) { found = masl_get_asset_size(masl_engine_, i, &w, &h); break; }
    }
    if (!found) {
        const std::string why = compiled_ok_ ? "This picture can't be read: " + path : "The script has a mistake, so nothing can be added: " + compile_error_;
        entry.text = before;
        compileCurrentScript();
        studio_.complain(why);
        return;
    }
    // As large as it is, but not more than most of the canvas.
    const float cw = static_cast<float>(gl_w_), ch = static_cast<float>(gl_h_);
    const float fit = std::min({1.0f, cw * 0.7f / static_cast<float>(w), ch * 0.7f / static_cast<float>(h)});
    const float pw = std::round(static_cast<float>(w) * fit), ph = std::round(static_cast<float>(h) * fit);
    insertPresetIntoEntry("blit(" + name + ", " + state::formatMaslNumber(std::round((cw - pw) * 0.5f)) + ", " + state::formatMaslNumber(std::round((ch - ph) * 0.5f)) + ", " +
                          state::formatMaslNumber(pw) + ", " + state::formatMaslNumber(ph) + ")");
}

void MaslStudioView::addLyrics(const state::Track& track) {
    auto lines = state::lyricLines(track.vocal.notes);
    for (auto& l : lines) {
        l.start_sec = std::max(0.0f, l.start_sec + static_cast<float>(project_.masl.time_offset_sec));
        l.end_sec += static_cast<float>(project_.masl.time_offset_sec);
    }
    if (lines.empty()) { studio_.complain("The notes of " + track.name + " have no words yet"); return; }
    int line = 0;
    if (!editEntry("write the words", [&](std::string& s) {
            const auto res = state::writeLyrics(s, lines, activeShotNameAt(last_eval_t_));
            line = res.inserted_line;
            return res.inserted;
        })) return;
    const masl_info_t info = masl_get_info(masl_engine_);
    if (info.total_duration_sec < lines.back().end_sec) fitToSong();
    seekStage(lines.front().start_sec + std::min(0.4f, (lines.front().end_sec - lines.front().start_sec) * 0.5f));
    if (line > 0) pickUnits({line});
    studio_.say(std::to_string(lines.size()) + (lines.size() == 1u ? " line" : " lines") + " of words. Each is there while it is sung.");
}

void MaslStudioView::fitToSong() {
    double end = 0.0;
    for (const auto& t : project_.tracks) {
        for (const auto& c : t.clips) end = std::max(end, c.start_sec + c.duration_sec);
        for (const auto& n : t.midi.notes) end = std::max(end, n.start_sec + n.duration_sec);
        for (const auto& n : t.vocal.notes) end = std::max(end, n.start_sec + n.duration_sec);
    }
    if (end <= 0.0) { studio_.complain("The song is still empty, so it has no length"); return; }
    const std::uint32_t shots = compiled_ok_ ? masl_get_shot_count(masl_engine_) : 0u;
    auto& entry = entryTab();
    if (shots == 0u || shots != state::parseMaslShots(entry.text).size()) { studio_.complain("The shots of this script have lengths or transitions that only the script can change"); return; }
    const auto song = static_cast<float>(end + project_.masl.time_offset_sec);
    if (!state::fitToSong(entry.text, song, masl_get_shot_start_sec(masl_engine_, shots - 1u))) { studio_.complain("The song ends before the last shot begins"); return; }
    scriptChanged();
    char text[64];
    std::snprintf(text, sizeof(text), "The animation now lasts %.1f seconds, like the song", static_cast<double>(song));
    studio_.say(text);
}

} // namespace melovio::ui

// Several elements of the 2D stage at once: picking, groups, lining up, and the list that says what is in front.
#include "MaslStudioView.hpp"

#include "Widgets.hpp"

#include "../app/Skin.hpp"
#include "../app/Theme.hpp"
#include "../state/MaslSourcePatcher.hpp"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <set>
#include <utility>

namespace melovio::ui {

namespace state = melovio::state;

namespace {
/// A movement on the canvas, as it counts in front of a transform.
ImVec2 before(const float m[4], float dx, float dy) {
    const float det = m[0] * m[3] - m[1] * m[2];
    if (std::fabs(det) < 1e-6f) return ImVec2(dx, dy);
    return ImVec2((m[3] * dx - m[2] * dy) / det, (m[0] * dy - m[1] * dx) / det);
}
ImU32 faint(ImVec4 color, float alpha) { color.w *= alpha; return ImGui::ColorConvertFloat4ToU32(color); }
} // namespace

MaslScriptTab& MaslStudioView::entryTab() {
    entry_tab_ = std::clamp(entry_tab_, 0, static_cast<int>(tabs_.size()) - 1);
    return tabs_[static_cast<std::size_t>(entry_tab_)];
}

void MaslStudioView::followPicked() {
    const auto& entry = entryTab();
    const std::string& text = entry.text;
    if (entry.uid != picked_uid_) {
        picked_uid_ = entry.uid;
        picked_.clear();
        selected_source_line_ = inside_group_ = 0;
        picked_text_ = text;
        groups_ = state::findMaslGroups(text);
    }
    if (text != picked_text_) {
        for (int& p : picked_) p = state::followLine(picked_text_, text, p);
        if (selected_source_line_ > 0) selected_source_line_ = state::followLine(picked_text_, text, selected_source_line_);
        if (inside_group_ > 0) inside_group_ = state::followLine(picked_text_, text, inside_group_);
        picked_text_ = text;
        groups_ = state::findMaslGroups(text);
    }
    // Other places choose or let go of a single element.
    if (selected_source_line_ > 0) { if (picked_.size() != 1u || picked_[0] != selected_source_line_) picked_ = {selected_source_line_}; }
    else if (picked_.size() == 1u && !state::maslUnitAt(text, picked_[0]).group) picked_.clear();
}

void MaslStudioView::pickUnits(std::vector<int> units) {
    std::sort(units.begin(), units.end());
    units.erase(std::unique(units.begin(), units.end()), units.end());
    picked_ = std::move(units);
    picked_text_ = entryTab().text;
    picked_uid_ = entryTab().uid;
    groups_ = state::findMaslGroups(picked_text_);
    selected_source_line_ = picked_.size() == 1u && !state::maslUnitAt(picked_text_, picked_[0]).group ? picked_[0] : 0;
}

bool MaslStudioView::isPicked(int unit) const { return std::find(picked_.begin(), picked_.end(), unit) != picked_.end(); }

int MaslStudioView::unitUnderMouse(int line, bool inside) const {
    const int outer = state::maslGroupAround(groups_, line, true);
    return outer == 0 || inside || outer == inside_group_ ? line : outer;
}

bool MaslStudioView::unitBounds(int unit, float out[4]) const {
    int last = unit;
    for (const auto& g : groups_) if (g.unit.line == unit) last = g.unit.last_line;
    bool found = false;
    for (const auto& it : frame_pick_items_) {
        if (it.source_line < unit || it.source_line > last) continue;
        for (int i = 0; i < 2; ++i) {
            out[i] = found ? std::min(out[i], it.bbox[i]) : it.bbox[i];
            out[i + 2] = found ? std::max(out[i + 2], it.bbox[i + 2]) : it.bbox[i + 2];
        }
        found = true;
    }
    return found;
}

bool MaslStudioView::editEntry(const char* what, const std::function<bool(std::string&)>& change) {
    auto& entry = entryTab();
    const std::string old = entry.text;
    const bool worked = compiled_ok_;
    if (!change(entry.text)) {
        entry.text = old;
        studio_.complain(std::string("Can't ") + what + ": it shares its line with other code. Change it in the script.");
        return false;
    }
    compileCurrentScript();
    if (worked && !compiled_ok_) {
        studio_.complain(std::string("Can't ") + what + " here, because the script needs them where they are: " + compile_error_);
        entry.text = old;
        compileCurrentScript();
        return false;
    }
    entry.dirty = true;
    entry.editor.reload();
    return true;
}

bool MaslStudioView::shiftPicked(const std::string& from, float dx, float dy, bool snap) {
    auto& entry = entryTab();
    if (snap && picked_.size() > 1u) { dx = std::round(dx / 10.0f) * 10.0f; dy = std::round(dy / 10.0f) * 10.0f; snap = false; }
    std::vector<state::MaslShift> shifts;
    for (const int unit : picked_) {
        float m[4] = {1.0f, 0.0f, 0.0f, 1.0f};
        const auto item = std::find_if(frame_pick_items_.begin(), frame_pick_items_.end(), [&](const ViewportPickItem& i) { return i.source_line == unit; });
        if (item != frame_pick_items_.end()) std::copy(item->page, item->page + 4, m);
        else {
            // A group stands in what the groups around it do.
            for (int g = unit, guard = 0; g > 0 && guard < 64; ++guard) {
                const auto at = std::find_if(groups_.begin(), groups_.end(), [&](const state::MaslGroup& i) { return i.unit.line == g; });
                if (at == groups_.end()) break;
                g = at->parent;
                const auto around = std::find_if(groups_.begin(), groups_.end(), [&](const state::MaslGroup& i) { return i.unit.line == g; });
                if (around == groups_.end() || !around->plain) continue;
                const float a = around->turn * 0.01745329f, c = std::cos(a) * around->size, s = std::sin(a) * around->size;
                const float n[4] = {c * m[0] - s * m[1], s * m[0] + c * m[1], c * m[2] - s * m[3], s * m[2] + c * m[3]};
                std::copy(n, n + 4, m);
            }
        }
        const ImVec2 d = before(m, dx, dy);
        shifts.push_back({unit, d.x, d.y});
    }
    std::string text = from;
    const float w = static_cast<float>(std::max<std::uint32_t>(1u, gl_w_)), h = static_cast<float>(std::max<std::uint32_t>(1u, gl_h_));
    if ((dx != 0.0f || dy != 0.0f) && !state::shiftMaslUnitsAt(text, shifts, w, h, shot_time_, snap ? 10.0f : 0.0f)) {
        studio_.complain("This is drawn from a list of points. Group it (Ctrl+G), then the group can be moved.");
        return false;
    }
    if (text == entry.text) return true;
    entry.text = std::move(text);
    entry.dirty = true;
    picked_text_ = entry.text;
    groups_ = state::findMaslGroups(picked_text_);
    entry.editor.reload();
    compileCurrentScript();
    return true;
}

void MaslStudioView::groupPicked() {
    if (picked_.empty()) return;
    float all[4]{}, b[4];
    bool any = false;
    for (const int unit : picked_) {
        if (!unitBounds(unit, b)) continue;
        for (int i = 0; i < 2; ++i) { all[i] = any ? std::min(all[i], b[i]) : b[i]; all[i + 2] = any ? std::max(all[i + 2], b[i + 2]) : b[i + 2]; }
        any = true;
    }
    int line = 0;
    const std::string name = "Group " + std::to_string(groups_.size() + 1u);
    if (editEntry("group these", [&](std::string& s) { return (line = state::groupMaslUnits(s, picked_, std::round((all[0] + all[2]) * 0.5f), std::round((all[1] + all[3]) * 0.5f), name)) > 0; })) {
        inside_group_ = 0;
        pickUnits({line});
    }
}

void MaslStudioView::ungroupPicked() {
    std::vector<int> groups;
    for (const int unit : picked_) if (std::any_of(groups_.begin(), groups_.end(), [&](const state::MaslGroup& g) { return g.unit.line == unit; })) groups.push_back(unit);
    if (groups.empty() && !picked_.empty())
        if (const int around = state::maslGroupAround(groups_, picked_[0], false); around > 0) groups.push_back(around);
    if (groups.empty()) return;
    std::vector<int> parts;
    if (editEntry("take this group apart", [&](std::string& s) {
            for (auto g = groups.rbegin(); g != groups.rend(); ++g) {       // from the bottom, so that the lines above stay right
                const auto lines = static_cast<int>(std::count(s.begin(), s.end(), '\n'));
                auto now = state::ungroupMasl(s, *g);
                if (now.empty()) return false;
                for (int& p : parts) p += static_cast<int>(std::count(s.begin(), s.end(), '\n')) - lines;
                parts.insert(parts.end(), now.begin(), now.end());
            }
            return true;
        })) {
        inside_group_ = 0;
        pickUnits(std::move(parts));
    }
}

void MaslStudioView::duplicatePicked() {
    std::vector<int> copies;
    if (picked_.empty() || !editEntry("duplicate these", [&](std::string& s) { return !(copies = state::duplicateMaslUnits(s, picked_)).empty(); })) return;
    pickUnits(copies);
    std::vector<state::MaslShift> by;
    for (const int c : copies) by.push_back({c, 24.0f, 24.0f});        // so that one sees that there are two
    auto& entry = entryTab();
    if (state::shiftMaslUnits(entry.text, by, static_cast<float>(gl_w_), static_cast<float>(gl_h_))) { picked_text_ = entry.text; compileCurrentScript(); }
}

void MaslStudioView::deletePicked() {
    if (picked_.empty() || !editEntry("delete these", [&](std::string& s) { return state::deleteMaslUnits(s, picked_); })) return;
    inside_group_ = 0;
    pickUnits({});
}

void MaslStudioView::alignPicked(int how) {
    struct Box { int unit; float b[4]; };
    std::vector<Box> boxes;
    for (const int unit : picked_) { Box box{unit, {}}; if (unitBounds(unit, box.b)) boxes.push_back(box); }
    if (boxes.size() < 2u) return;
    const std::size_t axis = how == 7 || (how >= 3 && how <= 5) ? 1u : 0u;
    float lo = boxes[0].b[axis], hi = boxes[0].b[axis + 2u], filled = 0.0f;
    for (const auto& b : boxes) { lo = std::min(lo, b.b[axis]); hi = std::max(hi, b.b[axis + 2u]); filled += b.b[axis + 2u] - b.b[axis]; }
    std::sort(boxes.begin(), boxes.end(), [&](const Box& a, const Box& b) { return a.b[axis] + a.b[axis + 2u] < b.b[axis] + b.b[axis + 2u]; });
    const float gap = (hi - lo - filled) / static_cast<float>(boxes.size() - 1u);
    float next = lo;
    const auto picked = picked_;
    for (const auto& b : boxes) {
        const float from = b.b[axis], size = b.b[axis + 2u] - from;
        const int place = how % 3;
        const float to = how >= 6 ? next : place == 0 ? lo : place == 1 ? (lo + hi - size) * 0.5f : hi - size;
        next += size + gap;
        if (std::fabs(to - from) < 0.01f) continue;
        picked_ = {b.unit};
        shiftPicked(entryTab().text, axis == 0u ? to - from : 0.0f, axis == 1u ? to - from : 0.0f, false);
    }
    pickUnits(picked);
}

void MaslStudioView::renderStageHandles(ImVec2 image_min, ImVec2 scale, float cw, float ch, bool hovered, bool clicked) {
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const auto toScreen = [&](float x, float y) { return ImVec2(image_min.x + x * scale.x, image_min.y + y * scale.y); };
    const ImVec2 mouse((io.MousePos.x - image_min.x) / scale.x, (io.MousePos.y - image_min.y) / scale.y);
    const ImU32 accent = ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentPrimary);
    const ImU32 violet = ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentAnimate);
    const auto moved = [](const float m[6], float x, float y) { return ImVec2(m[0] * x + m[2] * y + m[4], m[1] * x + m[3] * y + m[5]); };
    // What fills the whole canvas is chosen by clicking, but dragging over it draws a frame around other things.
    const auto background = [&](const ViewportPickItem& i) { return i.bbox[0] <= cw * 0.01f && i.bbox[1] <= ch * 0.01f && i.bbox[2] >= cw * 0.99f && i.bbox[3] >= ch * 0.99f; };
    const auto under = [&]() -> const ViewportPickItem* {
        const float pad = 6.0f / std::max(0.1f, scale.x);
        for (auto it = frame_pick_items_.rbegin(); it != frame_pick_items_.rend(); ++it)
            if (mouse.x >= it->bbox[0] - pad && mouse.x <= it->bbox[2] + pad && mouse.y >= it->bbox[1] - pad && mouse.y <= it->bbox[3] + pad) return &*it;
        return nullptr;
    };
    const auto itemOf = [&](int line) {
        const auto at = std::find_if(frame_pick_items_.begin(), frame_pick_items_.end(), [&](const ViewportPickItem& i) { return i.source_line == line; });
        return at == frame_pick_items_.end() ? nullptr : &*at;
    };

    // ---- Handles of a single element or group
    struct Handle { GizmoHandle what; ImVec2 at; };
    std::vector<Handle> handles;
    const ViewportPickItem* item = selected_source_line_ > 0 ? itemOf(selected_source_line_) : nullptr;
    const auto group = std::find_if(groups_.begin(), groups_.end(), [&](const state::MaslGroup& g) { return picked_.size() == 1u && g.unit.line == picked_[0]; });
    ImVec2 pivot{};
    float box[4]{};
    if (item) {
        const auto call = state::parseMaslCallAtLine(entryTab().text, item->source_line);
        const auto value = [&](std::size_t arg, float dim, float& out) {
            const auto* a = call.positional(arg);
            if (!a) return false;
            if (const auto track = state::keyframesOf(entryTab().text, *a)) { out = state::evalMaslKeyframeTrack(*track, shot_time_); return true; }
            if (!a->is_numeric && !a->is_dim_ratio) return false;
            out = a->is_numeric ? a->numeric_val : a->dim_ratio * dim;
            return true;
        };
        const float* b = item->bbox;
        if (call.valid && call.fn_name == "circle") handles.push_back({GizmoHandle::CircleRadius, toScreen(b[2], (b[1] + b[3]) * 0.5f)});
        else if (call.valid && call.fn_name == "line") {
            float x = 0.0f, y = 0.0f;
            if (value(0u, cw, x) && value(1u, ch, y)) { const ImVec2 p = moved(item->xform, x, y); handles.push_back({GizmoHandle::LineP0, toScreen(p.x, p.y)}); }
            if (value(2u, cw, x) && value(3u, ch, y)) { const ImVec2 p = moved(item->xform, x, y); handles.push_back({GizmoHandle::LineP1, toScreen(p.x, p.y)}); }
        } else if (call.valid && call.fn_name == "text") {
            if (call.named("size")) handles.push_back({GizmoHandle::ResizeSE, toScreen(b[2], b[3])});
        } else if (call.valid && call.hasSize()) {
            float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
            const auto at = static_cast<std::size_t>(std::max(0, call.positionIndex()));
            const bool known = value(at, cw, x) && value(at + 1u, ch, y) && value(at + 2u, cw, w) && value(at + 3u, ch, h);
            const auto corner = [&](GizmoHandle what, bool right, bool low) {
                const ImVec2 p = known ? moved(item->xform, right ? x + w : x, low ? y + h : y) : ImVec2(b[right ? 2 : 0], b[low ? 3 : 1]);
                handles.push_back({what, toScreen(p.x, p.y)});
            };
            corner(GizmoHandle::ResizeNW, false, false);
            corner(GizmoHandle::ResizeNE, true, false);
            corner(GizmoHandle::ResizeSW, false, true);
            corner(GizmoHandle::ResizeSE, true, true);
        }
    } else if (group != groups_.end() && group->plain && unitBounds(group->unit.line, box)) {
        pivot = ImVec2((box[0] + box[2]) * 0.5f, (box[1] + box[3]) * 0.5f);
        // The point that it turns around is where its own numbers put it.
        for (const auto& i : frame_pick_items_)
            if (i.source_line >= group->unit.line && i.source_line <= group->unit.last_line && state::maslGroupAround(groups_, i.source_line, false) == group->unit.line) { pivot = moved(i.page, group->px, group->py); break; }
        for (const auto& [x, y] : {std::pair{0, 1}, std::pair{2, 1}, std::pair{0, 3}, std::pair{2, 3}}) handles.push_back({GizmoHandle::GroupSize, toScreen(box[x], box[y])});
        const ImVec2 top = toScreen((box[0] + box[2]) * 0.5f, box[1]);
        handles.push_back({GizmoHandle::GroupTurn, top.y - 26.0f > image_min.y ? ImVec2(top.x, top.y - 26.0f) : ImVec2(top.x, toScreen(0.0f, box[3]).y + 26.0f)});
    }

    // ---- The mouse goes down
    if (clicked) {
        gizmo_drag_start_canvas_ = mouse;
        gizmo_start_source_ = entryTab().text;
        gizmo_drag_moved_ = false;
        pick_on_release_ = 0;
        active_gizmo_ = GizmoHandle::None;
        for (const auto& h : handles) if (std::fabs(io.MousePos.x - h.at.x) <= 9.0f && std::fabs(io.MousePos.y - h.at.y) <= 9.0f) { active_gizmo_ = h.what; break; }
        if (active_gizmo_ != GizmoHandle::None) {
            if (item) { std::copy(item->bbox, item->bbox + 4, gizmo_start_bbox_); std::copy(item->xform, item->xform + 6, gizmo_xform_); std::copy(item->page, item->page + 6, gizmo_page_); }
            else { drag_group_ = *group; gizmo_start_bbox_[0] = pivot.x; gizmo_start_bbox_[1] = pivot.y; }
        } else if (const auto* hit = under(); (!hit || background(*hit)) && !io.KeyShift && !io.KeyCtrl && std::any_of(groups_.begin(), groups_.end(), [&](const state::MaslGroup& g) {
                       float b[4];       // between the elements of a chosen group
                       return isPicked(g.unit.line) && unitBounds(g.unit.line, b) && mouse.x >= b[0] && mouse.x <= b[2] && mouse.y >= b[1] && mouse.y <= b[3];
                   })) {
            active_gizmo_ = GizmoHandle::Move;
        } else if (hit) {
            const bool twice = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
            if (twice) inside_group_ = state::maslGroupAround(groups_, hit->source_line, true);
            else if (inside_group_ > 0 && state::maslGroupAround(groups_, hit->source_line, true) != inside_group_) inside_group_ = 0;
            const int unit = unitUnderMouse(hit->source_line, twice);
            if (io.KeyShift || io.KeyCtrl) {
                auto now = picked_;
                if (const auto at = std::find(now.begin(), now.end(), unit); at != now.end()) now.erase(at);
                else now.push_back(unit);
                pickUnits(std::move(now));
            } else if (background(*hit)) {
                active_gizmo_ = GizmoHandle::Marquee;
                pick_on_release_ = unit;
            } else {
                if (isPicked(unit)) pick_on_release_ = unit;
                else pickUnits({unit});
                active_gizmo_ = GizmoHandle::Move;
            }
        } else {
            inside_group_ = 0;
            active_gizmo_ = GizmoHandle::Marquee;
        }
    }

    // ---- It is dragged, and let go
    if (active_gizmo_ != GizmoHandle::None) {
        const ImVec2 by(mouse.x - gizmo_drag_start_canvas_.x, mouse.y - gizmo_drag_start_canvas_.y);
        if (std::hypot(by.x * scale.x, by.y * scale.y) > 3.0f) gizmo_drag_moved_ = true;
        const bool snap = snap_to_grid_ || io.KeyShift;
        if (active_gizmo_ == GizmoHandle::Marquee) {
            const ImVec2 lo(std::min(mouse.x, gizmo_drag_start_canvas_.x), std::min(mouse.y, gizmo_drag_start_canvas_.y)), hi(std::max(mouse.x, gizmo_drag_start_canvas_.x), std::max(mouse.y, gizmo_drag_start_canvas_.y));
            if (gizmo_drag_moved_) {
                dl->AddRectFilled(toScreen(lo.x, lo.y), toScreen(hi.x, hi.y), faint(melovio::app::palette::kAccentPrimary, 0.12f));
                dl->AddRect(toScreen(lo.x, lo.y), toScreen(hi.x, hi.y), accent);
            }
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                std::vector<int> now;
                if (io.KeyShift || io.KeyCtrl) now = picked_;
                if (!gizmo_drag_moved_) { if (pick_on_release_ > 0) now.push_back(pick_on_release_); }
                else for (const auto& i : frame_pick_items_)
                    if (!background(i) && i.bbox[0] <= hi.x && i.bbox[2] >= lo.x && i.bbox[1] <= hi.y && i.bbox[3] >= lo.y) now.push_back(unitUnderMouse(i.source_line, false));
                pickUnits(std::move(now));
            }
        } else if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (!gizmo_drag_moved_) {}
            else if (active_gizmo_ == GizmoHandle::Move) { if (!shiftPicked(gizmo_start_source_, by.x, by.y, snap)) active_gizmo_ = GizmoHandle::None; }
            else if (active_gizmo_ == GizmoHandle::GroupSize || active_gizmo_ == GizmoHandle::GroupTurn) {
                const ImVec2 c(gizmo_start_bbox_[0], gizmo_start_bbox_[1]), a(gizmo_drag_start_canvas_.x - c.x, gizmo_drag_start_canvas_.y - c.y), b(mouse.x - c.x, mouse.y - c.y);
                float size = drag_group_.size, turn = drag_group_.turn;
                if (active_gizmo_ == GizmoHandle::GroupSize) {
                    size = std::clamp(size * std::hypot(b.x, b.y) / std::max(1.0f, std::hypot(a.x, a.y)), 0.02f, 50.0f);
                    if (snap) size = std::max(0.1f, std::round(size * 10.0f) / 10.0f);
                } else {
                    turn = std::remainder(turn + (std::atan2(b.y, b.x) - std::atan2(a.y, a.x)) * 57.29578f, 360.0f);
                    if (snap) turn = std::round(turn / 15.0f) * 15.0f;
                }
                auto& entry = entryTab();
                std::string text = gizmo_start_source_;
                if (state::setMaslGroup(text, drag_group_.unit.line, drag_group_.x, drag_group_.y, turn, size) && text != entry.text) {
                    entry.text = std::move(text);
                    entry.dirty = true;
                    entry.editor.reload();
                    compileCurrentScript();
                }
            } else applyGizmoDrag(mouse, cw, ch, snap);
        } else if (!gizmo_drag_moved_ && pick_on_release_ > 0) pickUnits({pick_on_release_});
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) { active_gizmo_ = GizmoHandle::None; pick_on_release_ = 0; }
    }

    // ---- What is seen of it
    const auto pill = [&](ImVec2 at, const std::string& text, ImU32 color) {
        const ImVec2 size = ImGui::CalcTextSize(text.c_str());
        const ImVec2 p(at.x, std::max(image_min.y + 2.0f, at.y - size.y - 6.0f));
        dl->AddRectFilled(p, ImVec2(p.x + size.x + 10.0f, p.y + size.y + 4.0f), skin32(19, 20, 24, 235), 3.0f);
        dl->AddRect(p, ImVec2(p.x + size.x + 10.0f, p.y + size.y + 4.0f), color, 3.0f);
        dl->AddText(ImVec2(p.x + 5.0f, p.y + 2.0f), color, text.c_str());
    };
    const auto title = [&](int unit) {
        for (const auto& g : groups_) if (g.unit.line == unit) return g.unit.name.empty() ? std::string("group") : g.unit.name;
        const auto* i = itemOf(unit);
        return i ? i->label : std::string("element");
    };
    if (hovered && active_gizmo_ == GizmoHandle::None) {
        if (const auto* over = under()) {
            const int unit = unitUnderMouse(over->source_line, false);
            if (float b[4]; !isPicked(unit) && unitBounds(unit, b)) {
                dl->AddRect(toScreen(b[0], b[1]), toScreen(b[2], b[3]), violet, 2.0f, 0, 1.5f);
                pill(toScreen(b[0], b[1]), title(unit), violet);
            }
        }
        for (const auto& h : handles) if (std::fabs(io.MousePos.x - h.at.x) <= 9.0f && std::fabs(io.MousePos.y - h.at.y) <= 9.0f)
            ImGui::SetMouseCursor(h.what == GizmoHandle::GroupTurn ? ImGuiMouseCursor_Hand : h.what == GizmoHandle::ResizeNE || h.what == GizmoHandle::ResizeSW ? ImGuiMouseCursor_ResizeNESW : ImGuiMouseCursor_ResizeNWSE);
    }
    if (float b[4]; inside_group_ > 0 && !isPicked(inside_group_) && unitBounds(inside_group_, b)) dl->AddRect(toScreen(b[0], b[1]), toScreen(b[2], b[3]), faint(melovio::app::palette::kAccentAnimate, 0.5f), 2.0f);
    for (const int unit : picked_) {
        float b[4];
        if (!unitBounds(unit, b)) continue;
        dl->AddRectFilled(toScreen(b[0], b[1]), toScreen(b[2], b[3]), faint(melovio::app::palette::kAccentPrimary, 0.07f), 2.0f);
        dl->AddRect(toScreen(b[0], b[1]), toScreen(b[2], b[3]), accent, 2.0f, 0, 2.0f);
        if (picked_.size() == 1u) pill(toScreen(b[0], b[1]), title(unit), accent);
    }
    for (const auto& h : handles) {
        if (h.what == GizmoHandle::GroupTurn) {
            dl->AddLine(ImVec2(h.at.x, h.at.y < toScreen(0.0f, box[1]).y ? toScreen(0.0f, box[1]).y : toScreen(0.0f, box[3]).y), h.at, accent, 1.5f);
            dl->AddCircleFilled(h.at, 6.0f, skin32(19, 20, 24, 240));
            dl->AddCircle(h.at, 6.0f, accent, 0, 1.8f);
            continue;
        }
        dl->AddRectFilled(ImVec2(h.at.x - 5.0f, h.at.y - 5.0f), ImVec2(h.at.x + 5.0f, h.at.y + 5.0f), skin32(19, 20, 24, 240), 1.5f);
        dl->AddRect(ImVec2(h.at.x - 5.0f, h.at.y - 5.0f), ImVec2(h.at.x + 5.0f, h.at.y + 5.0f), accent, 1.5f, 0, 1.8f);
    }

    if (!io.WantTextInput && active_gizmo_ == GizmoHandle::None && (hovered || ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows))) stageKeys();
}

void MaslStudioView::stageKeys() {
    const ImGuiIO& io = ImGui::GetIO();
    const auto key = [](ImGuiKey k, bool repeat = false) { return ImGui::IsKeyPressed(k, repeat); };
    if (io.KeyCtrl) {
        if (key(ImGuiKey_A)) {
            std::vector<int> all;
            for (const auto& it : frame_pick_items_) if (state::maslUnitAt(entryTab().text, it.source_line).valid) all.push_back(unitUnderMouse(it.source_line, false));
            pickUnits(std::move(all));
        } else if (key(ImGuiKey_G)) { if (io.KeyShift) ungroupPicked(); else groupPicked(); }
        else if (key(ImGuiKey_D)) duplicatePicked();
        return;
    }
    if (picked_.empty()) return;
    if (key(ImGuiKey_Escape)) { if (inside_group_ > 0) pickUnits({std::exchange(inside_group_, 0)}); else pickUnits({}); return; }
    if (key(ImGuiKey_Delete) || key(ImGuiKey_Backspace)) { deletePicked(); return; }
    const float step = io.KeyShift ? 10.0f : 1.0f;
    float dx = 0.0f, dy = 0.0f;
    if (key(ImGuiKey_LeftArrow, true)) dx -= step;
    if (key(ImGuiKey_RightArrow, true)) dx += step;
    if (key(ImGuiKey_UpArrow, true)) dy -= step;
    if (key(ImGuiKey_DownArrow, true)) dy += step;
    if (dx != 0.0f || dy != 0.0f) shiftPicked(entryTab().text, dx, dy, false);
}

void MaslStudioView::renderPickedInspector(float canvas_w, float canvas_h) {
    (void)canvas_w; (void)canvas_h;
    const auto group = std::find_if(groups_.begin(), groups_.end(), [&](const state::MaslGroup& g) { return picked_.size() == 1u && g.unit.line == picked_[0]; });
    const bool has_group = std::any_of(groups_.begin(), groups_.end(), [&](const state::MaslGroup& g) { return isPicked(g.unit.line); });
    if (group == groups_.end()) ImGui::Text("%zu elements", picked_.size());
    else {
        if (group_name_of_ != group->unit.line) { group_name_of_ = group->unit.line; group_name_ = group->unit.name; }
        ImGui::SetNextItemWidth(-1.0f);
        inputText("##groupname", group_name_, "Name of the group");
        const bool named = ImGui::IsItemDeactivatedAfterEdit();
        if (!ImGui::IsItemActive() && !named) group_name_ = group->unit.name;
        if (named) { const int line = group->unit.line; const std::string name = group_name_; (void)editEntry("rename this", [&](std::string& s) { return state::renameMaslGroup(s, line, name); }); return; }
    }
    if (picked_.size() > 1u) {
        if (primaryButton("Group")) { groupPicked(); return; }
        hint("Ctrl+G. They then move, turn and grow together.");
        ImGui::SameLine();
    }
    if (has_group) { if (ImGui::Button("Ungroup")) { ungroupPicked(); return; } hint("Ctrl+Shift+G"); ImGui::SameLine(); }
    if (ImGui::Button("Duplicate")) { duplicatePicked(); return; }
    ImGui::SameLine();
    if (ImGui::Button("Delete")) { deletePicked(); return; }

    if (group != groups_.end()) {
        if (group->plain) {
            auto g = *group;
            bool changed = false;
            ImGui::PushItemWidth(std::max(90.0f, ImGui::GetContentRegionAvail().x * 0.62f));
            float at[2] = {g.x, g.y};
            if (ImGui::DragFloat2("Position", at, 1.0f, 0.0f, 0.0f, "%.0f")) changed = true;
            changed = ImGui::DragFloat("Turn", &g.turn, 0.5f, -360.0f, 360.0f, "%.1f°") || changed;
            float percent = g.size * 100.0f;
            changed = ImGui::DragFloat("Size", &percent, 0.5f, 1.0f, 1000.0f, "%.0f %%") || changed;
            ImGui::PopItemWidth();
            if (changed) {
                auto& entry = entryTab();
                if (state::setMaslGroup(entry.text, g.unit.line, at[0], at[1], g.turn, percent * 0.01f)) { entry.dirty = true; entry.editor.reload(); compileCurrentScript(); }
                return;
            }
        } else ImGui::TextDisabled("Turned and sized in the script");
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("Double-click an element to change only that one.");
        ImGui::PopStyleColor();
    }
    if (picked_.size() > 1u) {
        static constexpr std::array<std::pair<const char*, const char*>, 8> kHow = {{{"Left", "Line up the left edges"}, {"Center", "Line up the middles, side to side"}, {"Right", "Line up the right edges"},
            {"Top", "Line up the top edges"}, {"Middle", "Line up the middles, up and down"}, {"Bottom", "Line up the bottom edges"}, {"Across", "The same space between all, side to side"}, {"Down", "The same space between all, up and down"}}};
        ImGui::SeparatorText("Line up");
        for (int i = 0; i < static_cast<int>(kHow.size()); ++i) {
            if (i == 6) ImGui::SeparatorText("Spread out");
            else if (i % 3) ImGui::SameLine();
            if (i == 7) ImGui::SameLine();
            ImGui::BeginDisabled(i >= 6 && picked_.size() < 3u);
            const bool pressed = ImGui::Button(kHow[static_cast<std::size_t>(i)].first);
            ImGui::EndDisabled();
            hint(kHow[static_cast<std::size_t>(i)].second);
            if (pressed) { alignPicked(i); return; }
        }
    }
    // Colors that all of them share a name for.
    const std::string& text = entryTab().text;
    bool title = false;
    for (const auto& [key, label] : {std::pair{"fill", "Fill"}, std::pair{"stroke", "Outline"}, std::pair{"color", "Color"}}) {
        const state::MaslParsedArg* found = nullptr;
        state::ParsedMaslCall call;
        for (const int unit : picked_) {
            const auto u = state::maslUnitAt(text, unit);
            for (int l = u.line; u.valid && l <= u.last_line && !found; ++l) { call = state::parseMaslCallAtLine(text, l); found = call.valid ? call.named(key) : nullptr; }
            if (found) break;
        }
        if (!found) continue;
        if (!title) { ImGui::SeparatorText("Colors of all of them"); title = true; }
        float rgba[4] = {1.0f, 1.0f, 1.0f, 1.0f};
        (void)state::maslColorOf(text, *found, rgba);
        if (ImGui::ColorEdit4(label, rgba, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaBar)) {
            auto& entry = entryTab();
            if (state::recolorMaslUnits(entry.text, picked_, key, state::formatMaslColor(rgba, rgba[3] < 0.995f)) > 0) { entry.dirty = true; entry.editor.reload(); compileCurrentScript(); }
            return;
        }
    }
}

void MaslStudioView::renderElementList() {
    if (!ImGui::CollapsingHeader("Elements###Frame Elements", ImGuiTreeNodeFlags_DefaultOpen)) return;
    if (frame_pick_items_.empty()) {
        ImGui::TextDisabled("Nothing is drawn at this moment.");
        return;
    }
    hint("What is further up is in front. Drag to change that.");
    const std::string text = entryTab().text;
    struct Row { int line; int depth; bool group; };
    std::vector<Row> rows;
    std::set<int> seen;
    for (auto it = frame_pick_items_.rbegin(); it != frame_pick_items_.rend(); ++it) {
        std::vector<int> around;
        for (const auto& g : groups_) if (g.unit.line < it->source_line && it->source_line <= g.unit.last_line) around.push_back(g.unit.line);
        for (std::size_t d = 0u; d < around.size(); ++d) if (seen.insert(around[d]).second) rows.push_back({around[d], static_cast<int>(d), true});
        if (seen.insert(it->source_line).second) rows.push_back({it->source_line, static_cast<int>(around.size()), false});
    }
    ImGui::BeginChild("##ElementRows", ImVec2(0.0f, ImGui::GetTextLineHeightWithSpacing() * std::clamp(static_cast<float>(rows.size()), 3.0f, 9.0f) + ImGui::GetStyle().WindowPadding.y * 2.0f), ImGuiChildFlags_Borders);
    std::function<void()> then;             // after the list, since it changes what is shown
    const float h = ImGui::GetTextLineHeight();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (const auto& r : rows) {
        ImGui::PushID(r.line);
        const auto unit = state::maslUnitAt(text, r.line);
        const auto call = r.group ? state::ParsedMaslCall{} : state::parseMaslCallAtLine(text, r.line);
        std::string name = r.group ? (unit.name.empty() ? "Group" : unit.name) : unit.valid ? unit.name : "element";
        if (!r.group) name = state::elementName(name);
        if (!r.group && !name.empty()) name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
        if (call.valid && !call.args.empty() && call.args[0].is_string) name = "\"" + call.args[0].string_val + "\"";
        // Long texts end before the line number.
        if (const float most = ImGui::GetContentRegionAvail().x - h * 4.5f - static_cast<float>(r.depth) * 12.0f; ImGui::CalcTextSize(name.c_str()).x > most) {
            while (name.size() > 4u && ImGui::CalcTextSize((name + "...").c_str()).x > most) do name.pop_back(); while (!name.empty() && (static_cast<unsigned char>(name.back()) & 0xC0u) == 0x80u);
            name += "...";
        }
        if (r.depth) ImGui::Indent(static_cast<float>(r.depth) * 12.0f);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const bool movable = unit.valid && unit.alone;
        const bool clicked = ImGui::Selectable(("         " + name + "##element").c_str(), isPicked(r.line), ImGuiSelectableFlags_AllowOverlap);
        const ImVec2 low = ImGui::GetItemRectMin(), high = ImGui::GetItemRectMax();
        // A grip, and the color.
        const ImU32 dim = ImGui::GetColorU32(ImGuiCol_TextDisabled);
        if (movable) for (int y = 0; y < 3; ++y) for (int x = 0; x < 2; ++x) dl->AddCircleFilled(ImVec2(at.x + 3.0f + static_cast<float>(x) * 4.5f, at.y + h * (0.25f + 0.25f * static_cast<float>(y))), 1.2f, dim);
        if (r.group) dl->AddRect(ImVec2(at.x + 14.0f, at.y + h * 0.2f), ImVec2(at.x + 14.0f + h * 0.6f, at.y + h * 0.8f), dim, 1.0f);
        else for (const char* key : {"fill", "color", "stroke"}) {
            const auto* c = call.valid ? call.named(key) : nullptr;
            float rgb[4];
            if (!c || !state::maslColorOf(text, *c, rgb)) continue;
            dl->AddRectFilled(ImVec2(at.x + 14.0f, at.y + h * 0.2f), ImVec2(at.x + 14.0f + h * 0.6f, at.y + h * 0.8f), ImGui::ColorConvertFloat4ToU32(ImVec4(rgb[0], rgb[1], rgb[2], 1.0f)), 2.0f);
            break;
        }
        if (clicked) {
            inside_group_ = state::maslGroupAround(groups_, r.line, true);
            if (ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyShift) {
                auto now = picked_;
                if (const auto p = std::find(now.begin(), now.end(), r.line); p != now.end()) now.erase(p);
                else now.push_back(r.line);
                pickUnits(std::move(now));
            } else pickUnits({r.line});
        }
        if (movable && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoHoldToOpenOthers)) {
            ImGui::SetDragDropPayload("MASL_UNIT", &r.line, sizeof(r.line));
            const bool several = isPicked(r.line) && picked_.size() > 1u;
            if (several) ImGui::Text("%zu elements", picked_.size());
            else ImGui::TextUnformatted(name.c_str());
            ImGui::EndDragDropSource();
        }
        if (movable && ImGui::BeginDragDropTarget()) {
            const bool in_front = ImGui::GetMousePos().y < (low.y + high.y) * 0.5f;
            if (const auto* pl = ImGui::AcceptDragDropPayload("MASL_UNIT", ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect); pl && pl->DataSize == sizeof(int)) {
                const float y = in_front ? low.y : high.y;
                dl->AddLine(ImVec2(low.x, y), ImVec2(high.x, y), ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentPrimary), 2.5f);
                if (pl->IsDelivery()) {
                    const int from = *static_cast<const int*>(pl->Data);
                    const auto moved = isPicked(from) ? picked_ : std::vector<int>{from};
                    then = [this, moved, to = r.line, in_front] {
                        for (const int m : moved) {
                            const auto u = state::maslUnitAt(entryTab().text, m);
                            if (to >= u.line && to <= u.last_line) return;       // onto itself
                        }
                        std::vector<int> now;
                        if (editEntry("move this", [&](std::string& s) { return !(now = state::reorderMaslUnits(s, moved, to, in_front)).empty(); })) { inside_group_ = 0; pickUnits(now); }
                    };
                }
            }
            ImGui::EndDragDropTarget();
        }
        if (ImGui::BeginPopupContextItem("##elementmenu")) {
            if (ImGui::IsWindowAppearing() && !isPicked(r.line)) pickUnits({r.line});
            const int first = rows.front().line, last = rows.back().line;
            const auto moveTo = [&](int target, bool in_front) {
                then = [this, target, in_front] {
                    std::vector<int> now;
                    if (!isPicked(target) && editEntry("move this", [&](std::string& s) { return !(now = state::reorderMaslUnits(s, picked_, target, in_front)).empty(); })) pickUnits(now);
                };
            };
            if (ImGui::MenuItem("To the front", nullptr, false, movable && r.line != first)) moveTo(rows.front().line, true);
            if (ImGui::MenuItem("To the back", nullptr, false, movable && r.line != last)) moveTo(rows.back().line, false);
            ImGui::Separator();
            if (ImGui::MenuItem("Group", "Ctrl+G", false, movable)) then = [this] { groupPicked(); };
            if (ImGui::MenuItem("Ungroup", "Ctrl+Shift+G", false, r.group)) then = [this] { ungroupPicked(); };
            if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, movable)) then = [this] { duplicatePicked(); };
            if (ImGui::MenuItem("Delete", "Del", false, movable)) then = [this] { deletePicked(); };
            ImGui::Separator();
            if (ImGui::MenuItem("Show it in the script")) { active_tab_ = pending_select_tab_ = entry_tab_; entryTab().editor.goToLine(r.line); ImGui::SetWindowFocus("###MASL Script Editor"); }
            ImGui::EndPopup();
        }
        char number[16];
        std::snprintf(number, sizeof(number), "%d", r.line);
        const float w = ImGui::CalcTextSize(number).x;
        if (high.x - low.x > w + 120.0f) dl->AddText(ImVec2(high.x - w - 4.0f, at.y), ImGui::GetColorU32(ImGuiCol_TextDisabled, 0.6f), number);
        if (r.depth) ImGui::Unindent(static_cast<float>(r.depth) * 12.0f);
        ImGui::PopID();
    }
    ImGui::EndChild();
    if (then) then();
}

} // namespace melovio::ui

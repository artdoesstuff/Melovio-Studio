#include "NodeGraphView.hpp"

#include "../app/Theme.hpp"
#include "Widgets.hpp"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>

namespace melovio::ui {

namespace {

constexpr float kNodeWidth = 176.0f;
constexpr float kHeaderHeight = 26.0f;
constexpr float kRowHeight = 22.0f;
constexpr float kNodePadBottom = 10.0f;
constexpr float kPinRadius = 5.5f;

ImU32 pinColor(state::PinType t) noexcept {
    switch (t) {
        case state::PinType::Float: return ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentPrimary);
        case state::PinType::Vec2:  return ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentBlue);
        case state::PinType::Color: return ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentKeyframe);
        default:                    return IM_COL32(200, 200, 210, 255);
    }
}

ImU32 categoryColor(state::NodeCategory c) noexcept {
    switch (c) {
        case state::NodeCategory::Input:   return IM_COL32(36, 128, 120, 255);
        case state::NodeCategory::Math:    return IM_COL32(52, 98, 168, 255);
        case state::NodeCategory::Pattern: return IM_COL32(98, 72, 168, 255);
        case state::NodeCategory::Color:   return IM_COL32(158, 114, 38, 255);
        case state::NodeCategory::Output:  return IM_COL32(168, 56, 86, 255);
        default:                           return IM_COL32(72, 76, 92, 255);
    }
}

float nodeBodyHeight(const state::NodeDef* def) noexcept {
    const std::size_t rows = def ? std::max(def->inputs.size(), def->outputs.size()) : 1u;
    return kHeaderHeight + 8.0f + static_cast<float>(std::max<std::size_t>(1u, rows)) * kRowHeight + kNodePadBottom;
}

bool isOutputNodeType(const std::string& type_id) noexcept {
    return type_id == "output_draw" || type_id == "output_post";
}

void drawBezierLink(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float thickness) {
    const float dx = std::max(40.0f, std::fabs(b.x - a.x) * 0.5f);
    dl->AddBezierCubic(a, ImVec2(a.x + dx, a.y), ImVec2(b.x - dx, b.y), b, col, thickness);
}

void renderAddNodeMenu(const std::function<void(const char*)>& on_add) {
    static constexpr state::NodeCategory kCats[] = {
        state::NodeCategory::Input,
        state::NodeCategory::Math,
        state::NodeCategory::Pattern,
        state::NodeCategory::Color,
        state::NodeCategory::Output,
    };
    const auto& defs = state::allVisualNodeDefs();
    for (state::NodeCategory cat : kCats) {
        if (ImGui::BeginMenu(state::nodeCategoryName(cat))) {
            for (const auto& d : defs) {
                if (d.category != cat) continue;
                if (ImGui::MenuItem(d.title)) on_add(d.type_id);
            }
            ImGui::EndMenu();
        }
    }
}

} // namespace

NodeGraphView::NodeGraphView() {
    loadStarterDraw();
}

void NodeGraphView::loadStarterDraw() {
    doc_ = state::makeStarterDrawGraph();
    file_path_.clear();
    dirty_ = false;
    selected_node_id_ = doc_.nodes.empty() ? 0u : doc_.nodes.front().id;
    pan_ = ImVec2(32.0f, 32.0f);
    zoom_ = 1.0f;
    recompile();
    status_msg_ = "Loaded starter draw shader graph";
}

void NodeGraphView::loadStarterPost() {
    doc_ = state::makeStarterPostGraph();
    file_path_.clear();
    dirty_ = false;
    selected_node_id_ = doc_.nodes.empty() ? 0u : doc_.nodes.front().id;
    pan_ = ImVec2(32.0f, 32.0f);
    zoom_ = 1.0f;
    recompile();
    status_msg_ = "Loaded starter post-FX shader graph";
}

void NodeGraphView::recompile() {
    const auto res = state::compileVisualGraphToMssl(doc_);
    if (res.ok) {
        last_error_.clear();
    } else {
        last_error_ = res.error;
    }
}

state::GraphNode* NodeGraphView::findNode(std::uint32_t id) {
    for (auto& n : doc_.nodes) if (n.id == id) return &n;
    return nullptr;
}

const state::GraphNode* NodeGraphView::findNode(std::uint32_t id) const {
    for (const auto& n : doc_.nodes) if (n.id == id) return &n;
    return nullptr;
}

void NodeGraphView::addNodeAt(const char* type_id, float gx, float gy) {
    const std::uint32_t nid = state::nextVisualNodeId(doc_);
    doc_.nodes.push_back(state::makeVisualNode(nid, type_id, gx, gy));
    selected_node_id_ = nid;
    dirty_ = true;
    recompile();
    status_msg_ = std::string("Added node: ") + type_id;
}

void NodeGraphView::removeNode(std::uint32_t node_id) {
    auto it = std::find_if(doc_.nodes.begin(), doc_.nodes.end(),
                           [node_id](const state::GraphNode& n) { return n.id == node_id; });
    if (it == doc_.nodes.end()) return;
    if (isOutputNodeType(it->type_id)) {
        status_msg_ = "Cannot delete the Output node";
        return;
    }
    doc_.links.erase(std::remove_if(doc_.links.begin(), doc_.links.end(),
                                    [node_id](const state::GraphLink& lk) {
                                        return lk.from_node == node_id || lk.to_node == node_id;
                                    }),
                     doc_.links.end());
    doc_.nodes.erase(it);
    if (selected_node_id_ == node_id) selected_node_id_ = 0u;
    dirty_ = true;
    recompile();
}

void NodeGraphView::removeInputLink(std::uint32_t to_node, std::uint32_t to_pin) {
    const std::size_t before = doc_.links.size();
    doc_.links.erase(std::remove_if(doc_.links.begin(), doc_.links.end(),
                                    [to_node, to_pin](const state::GraphLink& lk) {
                                        return lk.to_node == to_node && lk.to_pin == to_pin;
                                    }),
                     doc_.links.end());
    if (doc_.links.size() != before) {
        dirty_ = true;
        recompile();
    }
}

void NodeGraphView::addLinkIfValid(std::uint32_t from_node, std::uint32_t from_pin,
                                   std::uint32_t to_node, std::uint32_t to_pin) {
    const auto* fn = findNode(from_node);
    const auto* tn = findNode(to_node);
    if (!fn || !tn) return;
    const auto* fdef = state::findVisualNodeDef(fn->type_id);
    const auto* tdef = state::findVisualNodeDef(tn->type_id);
    if (!fdef || !tdef) return;
    if (from_pin >= fdef->outputs.size() || to_pin >= tdef->inputs.size()) return;
    if (!state::visualPinsCompatible(fdef->outputs[from_pin].type, tdef->inputs[to_pin].type)) {
        status_msg_ = std::string("Pin mismatch: cannot wire ") +
                      state::pinTypeName(fdef->outputs[from_pin].type) + " -> " +
                      state::pinTypeName(tdef->inputs[to_pin].type);
        return;
    }
    if (state::visualGraphWouldCreateCycle(doc_, from_node, to_node)) {
        status_msg_ = "Rejected wire: would create a cycle";
        return;
    }
    // Replace existing wire into that input pin
    doc_.links.erase(std::remove_if(doc_.links.begin(), doc_.links.end(),
                                    [to_node, to_pin](const state::GraphLink& lk) {
                                        return lk.to_node == to_node && lk.to_pin == to_pin;
                                    }),
                     doc_.links.end());
    doc_.links.push_back({state::nextVisualLinkId(doc_), from_node, from_pin, to_node, to_pin});
    dirty_ = true;
    recompile();
    status_msg_ = "Connected wire";
}

bool NodeGraphView::openFromFile(const std::string& path) {
    state::VisualGraphDoc loaded;
    std::string err;
    if (!state::loadVisualGraphCask(path, loaded, err)) {
        last_error_ = "Failed to load .msvsm: " + err;
        status_msg_ = "Load failed";
        return false;
    }
    doc_ = std::move(loaded);
    file_path_ = path;
    dirty_ = false;
    selected_node_id_ = doc_.nodes.empty() ? 0u : doc_.nodes.front().id;
    recompile();
    status_msg_ = "Opened " + std::filesystem::path(path).filename().string();
    return true;
}

bool NodeGraphView::saveToFile(const std::string& path) {
    recompile();
    std::string err;
    if (!state::saveVisualGraphCask(path, doc_, err)) {
        last_error_ = "Failed to save .msvsm: " + err;
        status_msg_ = "Save failed";
        return false;
    }
    file_path_ = path;
    dirty_ = false;
    status_msg_ = "Saved " + std::filesystem::path(path).filename().string() + " (Cask v1)";
    return true;
}

bool NodeGraphView::saveCurrent() {
    if (file_path_.empty()) return false;
    return saveToFile(file_path_);
}

NodeGraphActions NodeGraphView::renderCanvas() {
    NodeGraphActions actions{};
    const bool prev_dirty = dirty_;
    const std::string prev_mssl = doc_.compiled_mssl;

    // ---- Toolbar ----
    if (ImGui::Button("New##ng")) ImGui::OpenPopup("##NgNewPopup");
    if (ImGui::BeginPopup("##NgNewPopup")) {
        if (ImGui::MenuItem("Draw Shader Graph")) { loadStarterDraw(); actions.graph_changed = true; }
        if (ImGui::MenuItem("Post-FX Shader Graph")) { loadStarterPost(); actions.graph_changed = true; }
        ImGui::EndPopup();
    }
    flow("Open...##ng");
    if (ImGui::Button("Open...##ng")) actions.request_open = true;
    flow("Save##ng");
    if (ImGui::Button("Save##ng")) {
        if (!saveCurrent()) actions.request_save_as = true;
    }
    flow("Save As...##ng");
    if (ImGui::Button("Save As...##ng")) actions.request_save_as = true;
    flow("+ Add Node");
    if (ImGui::Button("+ Add Node")) {
        context_spawn_pos_ = ImVec2((120.0f - pan_.x) / zoom_, (120.0f - pan_.y) / zoom_);
        ImGui::OpenPopup("##NgAddNodeBtn");
    }
    if (ImGui::BeginPopup("##NgAddNodeBtn")) {
        renderAddNodeMenu([&](const char* type_id) { addNodeAt(type_id, context_spawn_pos_.x, context_spawn_pos_.y); });
        ImGui::EndPopup();
    }
    flow("Eject .mssl");
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.29f, 0.23f, 0.50f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.37f, 0.30f, 0.64f, 1.0f));
    if (ImGui::Button("Eject .mssl")) {
        recompile();
        actions.request_eject_mssl = true;
    }
    ImGui::PopStyleColor(2);
    hint("Open generated .mssl code in a new script editor tab.");
    flow("Preview");
    if (ImGui::Checkbox("Preview", &preview_in_viewport_)) {
        actions.graph_changed = true;
    }
    hint("Show live visual graph shader output inside MASL Live Viewport.");
    flow("Reset View");
    if (ImGui::Button("Reset View")) { pan_ = ImVec2(32.0f, 32.0f); zoom_ = 1.0f; }

    // Status strip
    if (!last_error_.empty()) {
        ImGui::TextColored(melovio::app::palette::kAccentRose, "Error: %s", last_error_.c_str());
    } else {
        ImGui::TextDisabled("%s%s  |  %s  |  %zu nodes, %zu links  |  %.0f%%  |  %s",
                            file_path_.empty() ? (doc_.name + ".msvsm (unsaved)").c_str()
                                               : std::filesystem::path(file_path_).filename().string().c_str(),
                            dirty_ ? "*" : "",
                            doc_.graph_kind.c_str(),
                            doc_.nodes.size(), doc_.links.size(),
                            zoom_ * 100.0f,
                            status_msg_.c_str());
    }

    // ---- Canvas ----
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const ImVec2 csize(std::max(120.0f, avail.x), std::max(120.0f, avail.y));
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 cend(origin.x + csize.x, origin.y + csize.y);

    ImGui::InvisibleButton("##NgCanvasArea", csize,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight);
    const bool canvas_hovered = ImGui::IsItemHovered();
    const bool canvas_active = ImGui::IsItemActive();
    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 mouse = io.MousePos;

    auto g2s = [&](float gx, float gy) -> ImVec2 {
        return ImVec2(origin.x + pan_.x + gx * zoom_, origin.y + pan_.y + gy * zoom_);
    };
    auto s2g = [&](ImVec2 s) -> ImVec2 {
        return ImVec2((s.x - origin.x - pan_.x) / zoom_, (s.y - origin.y - pan_.y) / zoom_);
    };

    // Zoom with wheel (anchor at mouse)
    if (canvas_hovered && std::fabs(io.MouseWheel) > 1e-4f) {
        const ImVec2 before = s2g(mouse);
        zoom_ = std::clamp(zoom_ * std::pow(1.12f, io.MouseWheel), 0.45f, 1.85f);
        pan_.x = (mouse.x - origin.x) - before.x * zoom_;
        pan_.y = (mouse.y - origin.y) - before.y * zoom_;
    }

    // Pan with middle drag or Alt+left drag
    if (canvas_active && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) ||
                          (io.KeyAlt && ImGui::IsMouseDragging(ImGuiMouseButton_Left)))) {
        pan_.x += io.MouseDelta.x;
        pan_.y += io.MouseDelta.y;
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(origin, cend, true);
    dl->AddRectFilled(origin, cend, IM_COL32(12, 13, 17, 255), 5.0f);

    // Minor / major grid
    const float gstep = 32.0f * zoom_;
    if (gstep >= 8.0f) {
        const float ox = std::fmod(pan_.x, gstep);
        const float oy = std::fmod(pan_.y, gstep);
        for (float x = ox; x < csize.x; x += gstep) dl->AddLine(ImVec2(origin.x + x, origin.y), ImVec2(origin.x + x, cend.y), IM_COL32(28, 31, 40, 140));
        for (float y = oy; y < csize.y; y += gstep) dl->AddLine(ImVec2(origin.x, origin.y + y), ImVec2(cend.x, origin.y + y), IM_COL32(28, 31, 40, 140));
    }
    const float mstep = 128.0f * zoom_;
    if (mstep >= 20.0f) {
        const float ox = std::fmod(pan_.x, mstep);
        const float oy = std::fmod(pan_.y, mstep);
        for (float x = ox; x < csize.x; x += mstep) dl->AddLine(ImVec2(origin.x + x, origin.y), ImVec2(origin.x + x, cend.y), IM_COL32(42, 46, 59, 170));
        for (float y = oy; y < csize.y; y += mstep) dl->AddLine(ImVec2(origin.x, origin.y + y), ImVec2(cend.x, origin.y + y), IM_COL32(42, 46, 59, 170));
    }

    auto pinPos = [&](const state::GraphNode& n, std::uint32_t pin_idx, bool is_output) -> ImVec2 {
        const float y = n.y + kHeaderHeight + 8.0f + (static_cast<float>(pin_idx) + 0.5f) * kRowHeight;
        const float x = is_output ? (n.x + kNodeWidth) : n.x;
        return g2s(x, y);
    };

    // Draw existing links
    for (const auto& lk : doc_.links) {
        const auto* fn = findNode(lk.from_node);
        const auto* tn = findNode(lk.to_node);
        if (!fn || !tn) continue;
        const auto* fdef = state::findVisualNodeDef(fn->type_id);
        const ImU32 col = (fdef && lk.from_pin < fdef->outputs.size())
            ? pinColor(fdef->outputs[lk.from_pin].type)
            : IM_COL32(180, 180, 195, 220);
        drawBezierLink(dl, pinPos(*fn, lk.from_pin, true), pinPos(*tn, lk.to_pin, false), col, std::max(1.5f, 2.3f * zoom_));
    }

    // Track pin hover for click/drop interactions
    bool hit_any_pin = false;
    std::uint32_t hov_node = 0u;
    std::uint32_t hov_pin = 0u;
    bool hov_is_out = false;

    bool hit_any_node = false;
    std::uint32_t hit_node_id = 0u;
    bool hit_node_header = false;

    const float pin_hit_r = std::max(9.0f, 11.0f * zoom_);
    for (auto it = doc_.nodes.rbegin(); it != doc_.nodes.rend(); ++it) {
        const auto& n = *it;
        const auto* def = state::findVisualNodeDef(n.type_id);
        if (!def) continue;
        for (std::uint32_t i = 0u; i < static_cast<std::uint32_t>(def->inputs.size()); ++i) {
            const ImVec2 pp = pinPos(n, i, false);
            const float d2 = (mouse.x - pp.x) * (mouse.x - pp.x) + (mouse.y - pp.y) * (mouse.y - pp.y);
            if (d2 <= pin_hit_r * pin_hit_r) { hit_any_pin = true; hov_node = n.id; hov_pin = i; hov_is_out = false; break; }
        }
        if (hit_any_pin) break;
        for (std::uint32_t i = 0u; i < static_cast<std::uint32_t>(def->outputs.size()); ++i) {
            const ImVec2 pp = pinPos(n, i, true);
            const float d2 = (mouse.x - pp.x) * (mouse.x - pp.x) + (mouse.y - pp.y) * (mouse.y - pp.y);
            if (d2 <= pin_hit_r * pin_hit_r) { hit_any_pin = true; hov_node = n.id; hov_pin = i; hov_is_out = true; break; }
        }
        if (hit_any_pin) break;

        const ImVec2 nmin = g2s(n.x, n.y);
        const ImVec2 nmax = g2s(n.x + kNodeWidth, n.y + nodeBodyHeight(def));
        if (!hit_any_node && mouse.x >= nmin.x && mouse.x <= nmax.x && mouse.y >= nmin.y && mouse.y <= nmax.y) {
            hit_any_node = true;
            hit_node_id = n.id;
            hit_node_header = (mouse.y <= nmin.y + kHeaderHeight * zoom_);
        }
    }

    // Handle left mouse press on pin / node / empty canvas
    if (canvas_hovered && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (hit_any_pin) {
            dragging_pin_ = true;
            drag_node_id_ = hov_node;
            drag_pin_idx_ = hov_pin;
            drag_is_output_ = hov_is_out;
        } else if (hit_any_node) {
            selected_node_id_ = hit_node_id;
            if (hit_node_header) {
                if (const auto* n = findNode(hit_node_id)) {
                    const ImVec2 gp = s2g(mouse);
                    dragging_node_id_ = hit_node_id;
                    node_drag_offset_ = ImVec2(n->x - gp.x, n->y - gp.y);
                }
            }
        } else {
            selected_node_id_ = 0u;
        }
    }

    // Right-click input pin to disconnect, or empty canvas to spawn a node
    if (canvas_hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        if (hit_any_pin && !hov_is_out) {
            removeInputLink(hov_node, hov_pin);
            status_msg_ = "Disconnected wire";
        } else if (!hit_any_node) {
            context_spawn_pos_ = s2g(mouse);
            ImGui::OpenPopup("##NgCanvasCtx");
        }
    }

    // Active node dragging
    if (dragging_node_id_ != 0u) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (auto* n = findNode(dragging_node_id_)) {
                const ImVec2 gp = s2g(mouse);
                n->x = gp.x + node_drag_offset_.x;
                n->y = gp.y + node_drag_offset_.y;
            }
        } else {
            dragging_node_id_ = 0u;
            dirty_ = true;
        }
    }

    // Active pin drag wire + release
    if (dragging_pin_) {
        if (const auto* dn = findNode(drag_node_id_)) {
            const auto* ddef = state::findVisualNodeDef(dn->type_id);
            const ImVec2 start_p = pinPos(*dn, drag_pin_idx_, drag_is_output_);
            ImU32 wcol = IM_COL32(236, 239, 245, 220);
            if (ddef) {
                if (drag_is_output_ && drag_pin_idx_ < ddef->outputs.size()) wcol = pinColor(ddef->outputs[drag_pin_idx_].type);
                if (!drag_is_output_ && drag_pin_idx_ < ddef->inputs.size()) wcol = pinColor(ddef->inputs[drag_pin_idx_].type);
            }
            if (drag_is_output_) drawBezierLink(dl, start_p, mouse, wcol, 2.2f);
            else drawBezierLink(dl, mouse, start_p, wcol, 2.2f);
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (hit_any_pin && hov_node != drag_node_id_ && hov_is_out != drag_is_output_) {
                if (drag_is_output_) addLinkIfValid(drag_node_id_, drag_pin_idx_, hov_node, hov_pin);
                else addLinkIfValid(hov_node, hov_pin, drag_node_id_, drag_pin_idx_);
            }
            dragging_pin_ = false;
        }
    }

    // Delete selected node on Delete key (when canvas is focused/hovered)
    if (canvas_hovered && selected_node_id_ != 0u && ImGui::IsKeyPressed(ImGuiKey_Delete)) {
        removeNode(selected_node_id_);
    }

    // Draw nodes
    const float r_card = 6.0f * zoom_;
    for (const auto& n : doc_.nodes) {
        const auto* def = state::findVisualNodeDef(n.type_id);
        if (!def) continue;
        const bool sel = (n.id == selected_node_id_);
        const ImVec2 nmin = g2s(n.x, n.y);
        const ImVec2 nmax = g2s(n.x + kNodeWidth, n.y + nodeBodyHeight(def));
        const ImVec2 hmax(nmax.x, nmin.y + kHeaderHeight * zoom_);

        // Shadow & card body
        dl->AddRectFilled(ImVec2(nmin.x + 2.0f, nmin.y + 3.0f), ImVec2(nmax.x + 2.0f, nmax.y + 3.0f), IM_COL32(0, 0, 0, 90), r_card);
        dl->AddRectFilled(nmin, nmax, IM_COL32(26, 28, 34, 245), r_card);
        dl->AddRectFilled(nmin, hmax, categoryColor(def->category), r_card, ImDrawFlags_RoundCornersTop);
        dl->AddRect(nmin, nmax, sel ? ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentAnimate)
                                    : IM_COL32(52, 57, 72, 230), r_card, 0, sel ? 2.2f : 1.0f);

        // Title + compact badge
        const float font_px = std::max(9.0f, ImGui::GetFontSize() * zoom_);
        ImFont* f = ImGui::GetFont();
        dl->AddText(f, font_px, ImVec2(nmin.x + 8.0f * zoom_, nmin.y + 5.0f * zoom_), IM_COL32(242, 244, 248, 255), def->title);

        if (n.type_id == "color_const" && n.params.size() >= 2u) {
            const auto& col = n.params[1].num;
            const ImVec2 s0(nmax.x - 22.0f * zoom_, nmin.y + 6.0f * zoom_);
            const ImVec2 s1(nmax.x - 8.0f * zoom_, nmin.y + 20.0f * zoom_);
            dl->AddRectFilled(s0, s1, ImGui::ColorConvertFloat4ToU32(ImVec4(col[0], col[1], col[2], col[3])), 3.0f);
            dl->AddRect(s0, s1, IM_COL32(255, 255, 255, 160), 3.0f);
        }

        // Inputs
        for (std::uint32_t i = 0u; i < static_cast<std::uint32_t>(def->inputs.size()); ++i) {
            const ImVec2 pp = pinPos(n, i, false);
            const ImU32 pc = pinColor(def->inputs[i].type);
            const bool is_h = hit_any_pin && hov_node == n.id && hov_pin == i && !hov_is_out;
            dl->AddCircleFilled(pp, (is_h ? kPinRadius + 1.8f : kPinRadius) * zoom_, pc);
            dl->AddCircle(pp, (is_h ? kPinRadius + 1.8f : kPinRadius) * zoom_, IM_COL32(12, 13, 17, 255), 0, 1.5f);
            dl->AddText(f, font_px * 0.88f, ImVec2(pp.x + 10.0f * zoom_, pp.y - font_px * 0.48f),
                        IM_COL32(204, 210, 224, 235), def->inputs[i].name);
        }
        // Outputs
        for (std::uint32_t i = 0u; i < static_cast<std::uint32_t>(def->outputs.size()); ++i) {
            const ImVec2 pp = pinPos(n, i, true);
            const ImU32 pc = pinColor(def->outputs[i].type);
            const bool is_h = hit_any_pin && hov_node == n.id && hov_pin == i && hov_is_out;
            dl->AddCircleFilled(pp, (is_h ? kPinRadius + 1.8f : kPinRadius) * zoom_, pc);
            dl->AddCircle(pp, (is_h ? kPinRadius + 1.8f : kPinRadius) * zoom_, IM_COL32(12, 13, 17, 255), 0, 1.5f);
            const ImVec2 tsz = f->CalcTextSizeA(font_px * 0.88f, FLT_MAX, 0.0f, def->outputs[i].name);
            dl->AddText(f, font_px * 0.88f, ImVec2(pp.x - 10.0f * zoom_ - tsz.x, pp.y - font_px * 0.48f),
                        IM_COL32(226, 230, 240, 245), def->outputs[i].name);
        }
    }

    dl->PopClipRect();

    // Right-click spawn menu
    if (ImGui::BeginPopup("##NgCanvasCtx")) {
        ImGui::TextDisabled("Add Node");
        ImGui::Separator();
        renderAddNodeMenu([&](const char* type_id) { addNodeAt(type_id, context_spawn_pos_.x, context_spawn_pos_.y); });
        ImGui::EndPopup();
    }

    if (dirty_ != prev_dirty || doc_.compiled_mssl != prev_mssl) {
        actions.graph_changed = true;
    }
    return actions;
}

bool NodeGraphView::renderSelectedNodeInspector() {
    auto* n = findNode(selected_node_id_);
    if (!n) return false;
    const auto* def = state::findVisualNodeDef(n->type_id);
    if (!def) return false;

    bool changed = false;
    ImGui::TextColored(melovio::app::palette::kAccentAnimate, "Node: %s (#%u)", def->title, n->id);

    for (std::size_t i = 0u; i < n->params.size(); ++i) {
        auto& p = n->params[i];
        ImGui::PushID(static_cast<int>(i));
        if (p.kind == state::kParamFloat) {
            if (ImGui::DragFloat(p.name.c_str(), &p.num[0], 0.05f, -100.0f, 100.0f, "%.3f")) changed = true;
        } else if (p.kind == state::kParamColor) {
            if (ImGui::ColorEdit4(p.name.c_str(), p.num.data(), ImGuiColorEditFlags_NoInputs)) changed = true;
        } else if (p.kind == state::kParamString) {
            if (n->type_id == "math" && p.name == "op") {
                static constexpr std::array<const char*, 8> kOps = {{"add", "sub", "mul", "div", "pow", "min", "max", "mod"}};
                int cur = 2;
                for (int k = 0; k < static_cast<int>(kOps.size()); ++k) if (p.str == kOps[k]) cur = k;
                if (combo("Op", cur, kOps)) { p.str = kOps[cur]; changed = true; }
            } else if (n->type_id == "trig" && p.name == "op") {
                static constexpr std::array<const char*, 5> kOps = {{"sin01", "sin", "cos", "fract", "abs"}};
                int cur = 0;
                for (int k = 0; k < static_cast<int>(kOps.size()); ++k) if (p.str == kOps[k]) cur = k;
                if (combo("Wave", cur, kOps)) { p.str = kOps[cur]; changed = true; }
            } else if (n->type_id == "noise" && p.name == "mode") {
                static constexpr std::array<const char*, 3> kOps = {{"fbm", "noise", "voronoi"}};
                int cur = 0;
                for (int k = 0; k < static_cast<int>(kOps.size()); ++k) if (p.str == kOps[k]) cur = k;
                if (combo("Mode", cur, kOps)) { p.str = kOps[cur]; changed = true; }
            } else if (n->type_id == "sdf_shape" && p.name == "shape") {
                static constexpr std::array<const char*, 3> kOps = {{"ring", "circle", "box"}};
                int cur = 0;
                for (int k = 0; k < static_cast<int>(kOps.size()); ++k) if (p.str == kOps[k]) cur = k;
                if (combo("Shape", cur, kOps)) { p.str = kOps[cur]; changed = true; }
            } else {
                p.str.reserve(64u);
                if (inputText(p.name.c_str(), p.str, "Optional exported name")) changed = true;
            }
        }
        ImGui::PopID();
    }

    if (!isOutputNodeType(n->type_id)) {
        ImGui::Spacing();
        if (ImGui::SmallButton("Delete Node")) {
            removeNode(n->id);
            changed = true;
        }
    }

    if (changed) {
        dirty_ = true;
        recompile();
    }
    return changed;
}

} // namespace melovio::ui

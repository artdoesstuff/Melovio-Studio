#include "NodeGraphView.hpp"
#include "../app/Skin.hpp"

#include "../app/Theme.hpp"
#include "Widgets.hpp"
#include "../state/Fuzzy.hpp"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace melovio::ui {

namespace {

constexpr float kNodeWidth = 176.0f;
constexpr float kHeaderHeight = 26.0f;
constexpr float kRowHeight = 22.0f;
constexpr float kNodePadBottom = 10.0f;
constexpr float kPinRadius = 5.5f;
constexpr float kZoomMin = 0.35f;

ImU32 pinColor(state::PinType t) noexcept {
    switch (t) {
        case state::PinType::Float: return ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentPrimary);
        case state::PinType::Vec2:  return ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentBlue);
        case state::PinType::Color: return ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentKeyframe);
        case state::PinType::Shape: return ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentAnimate);
        case state::PinType::Material: return ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentRose);
        default:                    return skin32(200, 200, 210, 255);
    }
}

ImU32 categoryColor(state::NodeCategory c) noexcept {
    switch (c) {
        case state::NodeCategory::Input:   return skin32(36, 128, 120, 255);
        case state::NodeCategory::Math:    return skin32(52, 98, 168, 255);
        case state::NodeCategory::Pattern: return skin32(98, 72, 168, 255);
        case state::NodeCategory::Color:   return skin32(158, 114, 38, 255);
        case state::NodeCategory::Output:  return skin32(168, 56, 86, 255);
        case state::NodeCategory::Music:   return skin32(46, 124, 72, 255);
        case state::NodeCategory::Coords:  return skin32(44, 116, 148, 255);
        case state::NodeCategory::Picture: return skin32(148, 84, 44, 255);
        case state::NodeCategory::Shape3D: return skin32(132, 66, 140, 255);
        default:                           return skin32(72, 76, 92, 255);
    }
}

float nodeBodyHeight(const state::NodeDef* def) noexcept {
    const std::size_t rows = def ? std::max(def->inputs.size(), def->outputs.size()) : 1u;
    return kHeaderHeight + 8.0f + static_cast<float>(std::max<std::size_t>(1u, rows)) * kRowHeight + kNodePadBottom;
}

bool isOutputNodeType(const std::string& type_id) noexcept {
    return type_id == "output_draw" || type_id == "output_post" || type_id == "output_object";
}

void drawBezierLink(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float thickness) {
    const float dx = std::max(40.0f, std::fabs(b.x - a.x) * 0.5f);
    dl->AddBezierCubic(a, ImVec2(a.x + dx, a.y), ImVec2(b.x - dx, b.y), b, col, thickness);
}

} // namespace

NodeGraphView::NodeGraphView() {
    loadStarterDraw();
}

void NodeGraphView::loaded(state::VisualGraphDoc doc, const char* message) {
    doc_ = std::move(doc);
    file_path_.clear();
    dirty_ = false;
    select(doc_.nodes.empty() ? 0u : doc_.nodes.front().id);
    recompile();
    fit_ = true;
    status_msg_ = message;
}

void NodeGraphView::loadStarterDraw() { loaded(state::makeStarterDrawGraph(), "New draw shader"); }
void NodeGraphView::loadStarterPost() { loaded(state::makeStarterPostGraph(), "New post shader"); }
void NodeGraphView::loadStarterObject() { loaded(state::makeStarterObjectGraph(), "New 3D object"); }

void NodeGraphView::showAll(ImVec2 canvas) {
    zoom_ = 1.0f;
    pan_ = ImVec2(32.0f, 32.0f);
    if (doc_.nodes.empty()) return;
    ImVec2 lo(FLT_MAX, FLT_MAX), hi(-FLT_MAX, -FLT_MAX);
    for (const auto& n : doc_.nodes) {
        lo = ImVec2(std::min(lo.x, n.x), std::min(lo.y, n.y));
        hi = ImVec2(std::max(hi.x, n.x + kNodeWidth), std::max(hi.y, n.y + nodeBodyHeight(state::findVisualNodeDef(n.type_id))));
    }
    zoom_ = std::clamp(std::min((canvas.x - 48.0f) / std::max(1.0f, hi.x - lo.x), (canvas.y - 48.0f) / std::max(1.0f, hi.y - lo.y)), kZoomMin, 1.0f);
    pan_ = ImVec2((canvas.x - (hi.x + lo.x) * zoom_) * 0.5f, (canvas.y - (hi.y + lo.y) * zoom_) * 0.5f);
}

void NodeGraphView::removeSelected() {
    const auto ids = selected_;
    for (const auto id : ids) removeNode(id);
    select(0u);
}

void NodeGraphView::copySelected() {
    auto copied = state::copyVisualNodes(doc_, selected_);
    if (copied.nodes.empty()) return;
    copied_ = std::move(copied);
    status_msg_ = copied_.nodes.size() == 1u ? "Copied a node" : "Copied " + std::to_string(copied_.nodes.size()) + " nodes";
}

void NodeGraphView::paste(const state::VisualGraphDoc& copied, float dx, float dy) {
    const auto made = state::pasteVisualNodes(doc_, copied, dx, dy);
    if (made.empty()) return;
    selected_ = made;
    selected_node_id_ = *made.begin();
    dirty_ = true;
    recompile();
}

void NodeGraphView::renderAddNodePopup(const char* popup_id) {
    ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 20.0f, 0.0f));
    if (!ImGui::BeginPopup(popup_id)) return;
    if (ImGui::IsWindowAppearing()) {
        search_.clear();
        search_at_ = 0;
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (inputText("##find", search_, "Find a node")) search_at_ = 0;

    // A wire that was dropped wants a pin of its own type at the other end.
    const state::GraphNode* from = wire_waiting_ ? findNode(drag_node_id_) : nullptr;
    const state::NodeDef* fdef = from ? state::findVisualNodeDef(from->type_id) : nullptr;
    const auto& pins = fdef ? (drag_is_output_ ? fdef->outputs : fdef->inputs) : std::vector<state::PinDef>{};
    const auto fitting = [&](const state::NodeDef& d) -> int {
        if (!fdef || drag_pin_idx_ >= pins.size()) return 0;
        const auto& other = drag_is_output_ ? d.inputs : d.outputs;
        for (std::size_t i = 0u; i < other.size(); ++i) if (other[i].type == pins[drag_pin_idx_].type) return static_cast<int>(i);
        return -1;
    };
    std::vector<std::pair<int, const state::NodeDef*>> found;
    for (const auto& d : state::allVisualNodeDefs()) {
        if (!state::visualNodeFits(d, doc_.graph_kind) || fitting(d) < 0) continue;
        const int score = search_.empty() ? 1 : state::fuzzyScore(search_, std::string(d.title) + " " + state::nodeCategoryName(d.category));
        if (score > 0) found.emplace_back(score, &d);
    }
    if (search_.empty()) std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.second->category < b.second->category; });
    else std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });

    const int count = static_cast<int>(found.size());
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) search_at_ = std::min(count - 1, search_at_ + 1);
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) search_at_ = std::max(0, search_at_ - 1);
    const state::NodeDef* chosen = nullptr;
    if (count && (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)))
        chosen = found[static_cast<std::size_t>(std::clamp(search_at_, 0, count - 1))].second;

    ImGui::BeginChild("##list", ImVec2(0.0f, ImGui::GetTextLineHeightWithSpacing() * 14.0f));
    state::NodeCategory shown{};
    for (int i = 0; i < count; ++i) {
        const auto& d = *found[static_cast<std::size_t>(i)].second;
        if (search_.empty() && (i == 0 || d.category != shown)) {
            shown = d.category;
            ImGui::TextDisabled("%s", state::nodeCategoryName(shown));
        }
        if (ImGui::Selectable(d.title, i == search_at_)) chosen = &d;
        if (i == search_at_ && (ImGui::IsKeyPressed(ImGuiKey_DownArrow) || ImGui::IsKeyPressed(ImGuiKey_UpArrow))) ImGui::SetScrollHereY();
        if (!search_.empty()) {
            ImGui::SameLine(ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(state::nodeCategoryName(d.category)).x);
            ImGui::TextDisabled("%s", state::nodeCategoryName(d.category));
        }
    }
    if (!count) ImGui::TextDisabled("No node fits.");
    ImGui::EndChild();

    if (chosen) {
        const int pin = fitting(*chosen);
        const bool wire = fdef != nullptr, out = drag_is_output_;
        addNodeAt(chosen->type_id, context_spawn_pos_.x, context_spawn_pos_.y);
        const auto made = selected_node_id_;
        if (wire && out) addLinkIfValid(drag_node_id_, drag_pin_idx_, made, static_cast<std::uint32_t>(pin));
        else if (wire) addLinkIfValid(made, static_cast<std::uint32_t>(pin), drag_node_id_, drag_pin_idx_);
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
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
    select(nid);
    dirty_ = true;
    recompile();
    const auto* def = state::findVisualNodeDef(type_id);
    status_msg_ = std::string("Added ") + (def ? def->title : type_id);
}

void NodeGraphView::removeNode(std::uint32_t node_id) {
    auto it = std::find_if(doc_.nodes.begin(), doc_.nodes.end(),
                           [node_id](const state::GraphNode& n) { return n.id == node_id; });
    if (it == doc_.nodes.end()) return;
    if (isOutputNodeType(it->type_id)) {
        status_msg_ = "A graph needs its output";
        return;
    }
    doc_.links.erase(std::remove_if(doc_.links.begin(), doc_.links.end(),
                                    [node_id](const state::GraphLink& lk) {
                                        return lk.from_node == node_id || lk.to_node == node_id;
                                    }),
                     doc_.links.end());
    doc_.nodes.erase(it);
    selected_.erase(node_id);
    if (selected_node_id_ == node_id) selected_node_id_ = selected_.empty() ? 0u : *selected_.begin();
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

std::string NodeGraphView::snapshot() const {
    const auto bytes = cask::serialize(doc_, cask::SaveOptions{false, false});
    return {bytes.begin(), bytes.end()};
}

void NodeGraphView::restore(const std::string& snapshot) {
    try {
        doc_ = cask::deserialize<state::VisualGraphDoc>(reinterpret_cast<const std::uint8_t*>(snapshot.data()), snapshot.size());
    } catch (const cask::Error&) {
        return;     // never happens: it is our own snapshot
    }
    std::erase_if(selected_, [&](std::uint32_t id) { return !findNode(id); });
    if (!findNode(selected_node_id_)) selected_node_id_ = selected_.empty() ? 0u : *selected_.begin();
    dirty_ = true;
    recompile();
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
    select(doc_.nodes.empty() ? 0u : doc_.nodes.front().id);
    recompile();
    fit_ = true;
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
        if (ImGui::MenuItem("Shader that draws")) { loadStarterDraw(); actions.graph_changed = true; }
        if (ImGui::MenuItem("Effect on the whole picture")) { loadStarterPost(); actions.graph_changed = true; }
        if (ImGui::MenuItem("3D object")) { loadStarterObject(); actions.graph_changed = true; }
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
        context_spawn_pos_ = ImVec2((canvas_size_.x * 0.4f - pan_.x) / zoom_, (canvas_size_.y * 0.4f - pan_.y) / zoom_);
        wire_waiting_ = false;
        ImGui::OpenPopup("##NgAddNodeBtn");
    }
    hint("Space or a double click on the empty area does the same.");
    renderAddNodePopup("##NgAddNodeBtn");
    const char* eject = is3D() ? "Make .msobj" : "Make .mssl";
    flow(eject);
    ImGui::PushStyleColor(ImGuiCol_Button, skin4(0.29f, 0.23f, 0.50f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, skin4(0.37f, 0.30f, 0.64f, 1.0f));
    if (ImGui::Button(eject)) {
        recompile();
        actions.request_eject_mssl = true;
    }
    ImGui::PopStyleColor(2);
    hint("Opens the code that the graph stands for in a new tab of the script editor.");
    flow("Preview");
    if (ImGui::Checkbox("Preview", &preview_in_viewport_)) {
        actions.graph_changed = true;
    }
    hint(is3D() ? "Shows the object in the 3D view." : "Shows the shader on the stage.");
    flow("Show All");
    if (ImGui::Button("Show All")) showAll(canvas_size_);

    // Status strip
    if (!last_error_.empty()) {
        ImGui::TextColored(melovio::app::palette::kAccentRose, "Error: %s", last_error_.c_str());
    } else {
        ImGui::TextDisabled("%s%s  |  %s  |  %zu nodes, %zu links  |  %.0f%%  |  %s",
                            file_path_.empty() ? (doc_.name + ".msvsm (unsaved)").c_str()
                                               : std::filesystem::path(file_path_).filename().string().c_str(),
                            dirty_ ? "*" : "",
                            is3D() ? "3D object" : doc_.graph_kind == "shader_post" ? "effect" : "shader",
                            doc_.nodes.size(), doc_.links.size(),
                            zoom_ * 100.0f,
                            status_msg_.c_str());
    }

    // ---- Canvas ----
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const ImVec2 csize(std::max(120.0f, avail.x), std::max(120.0f, avail.y));
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    canvas_size_ = csize;
    // The screen gets its size over the first frames, and a graph that is shown then would stay small and half outside.
    if (fit_) {
        showAll(csize);
        settled_ = csize.x == fitted_size_.x && csize.y == fitted_size_.y ? settled_ + 1 : 0;
        fitted_size_ = csize;
        if (settled_ > 3 || ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::GetIO().MouseWheel != 0.0f) { fit_ = false; settled_ = 0; }
    }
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
        zoom_ = std::clamp(zoom_ * std::pow(1.12f, io.MouseWheel), kZoomMin, 1.85f);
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
    dl->AddRectFilled(origin, cend, skin32(12, 13, 17, 255), 5.0f);

    // Minor / major grid
    const float gstep = 32.0f * zoom_;
    if (gstep >= 8.0f) {
        const float ox = std::fmod(pan_.x, gstep);
        const float oy = std::fmod(pan_.y, gstep);
        for (float x = ox; x < csize.x; x += gstep) dl->AddLine(ImVec2(origin.x + x, origin.y), ImVec2(origin.x + x, cend.y), skin32(28, 31, 40, 140));
        for (float y = oy; y < csize.y; y += gstep) dl->AddLine(ImVec2(origin.x, origin.y + y), ImVec2(cend.x, origin.y + y), skin32(28, 31, 40, 140));
    }
    const float mstep = 128.0f * zoom_;
    if (mstep >= 20.0f) {
        const float ox = std::fmod(pan_.x, mstep);
        const float oy = std::fmod(pan_.y, mstep);
        for (float x = ox; x < csize.x; x += mstep) dl->AddLine(ImVec2(origin.x + x, origin.y), ImVec2(origin.x + x, cend.y), skin32(42, 46, 59, 170));
        for (float y = oy; y < csize.y; y += mstep) dl->AddLine(ImVec2(origin.x, origin.y + y), ImVec2(cend.x, origin.y + y), skin32(42, 46, 59, 170));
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
            : skin32(180, 180, 195, 220);
        drawBezierLink(dl, pinPos(*fn, lk.from_pin, true), pinPos(*tn, lk.to_pin, false), col, std::max(1.5f, 2.3f * zoom_));
    }

    // Track pin hover for click/drop interactions
    bool hit_any_pin = false;
    std::uint32_t hov_node = 0u;
    std::uint32_t hov_pin = 0u;
    bool hov_is_out = false;

    bool hit_any_node = false;
    std::uint32_t hit_node_id = 0u;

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
        }
    }

    bool add_node = false;      // open the list of nodes where the mouse is

    // Handle left mouse press on pin / node / empty canvas
    if (canvas_hovered && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (hit_any_pin) {
            dragging_pin_ = true;
            drag_node_id_ = hov_node;
            drag_pin_idx_ = hov_pin;
            drag_is_output_ = hov_is_out;
        } else if (hit_any_node) {
            const bool more = io.KeyShift || io.KeyCtrl;
            if (more && selected_.count(hit_node_id)) {
                selected_.erase(hit_node_id);
                if (selected_node_id_ == hit_node_id) selected_node_id_ = selected_.empty() ? 0u : *selected_.begin();
            } else {
                if (!more && !selected_.count(hit_node_id)) selected_.clear();
                selected_.insert(hit_node_id);
                selected_node_id_ = hit_node_id;
                dragging_nodes_ = true;
            }
        } else if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            add_node = true;
        } else {
            if (!io.KeyShift && !io.KeyCtrl) select(0u);
            marquee_ = true;
            marquee_from_ = s2g(mouse);
        }
    }

    // Right-click input pin to disconnect, or empty canvas to spawn a node
    if (canvas_hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        if (hit_any_pin && !hov_is_out) {
            removeInputLink(hov_node, hov_pin);
            status_msg_ = "Disconnected wire";
        } else if (hit_any_node) {
            if (!selected_.count(hit_node_id)) select(hit_node_id);
            selected_node_id_ = hit_node_id;
            ImGui::OpenPopup("##NgNodeCtx");
        } else {
            add_node = true;
        }
    }

    // Move all chosen nodes
    if (dragging_nodes_) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            dragging_nodes_ = false;
        } else if (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f) {
            for (auto& n : doc_.nodes) {
                if (!selected_.count(n.id)) continue;
                n.x += io.MouseDelta.x / zoom_;
                n.y += io.MouseDelta.y / zoom_;
            }
            dirty_ = true;
        }
    }

    // Draw a frame around what is to be chosen
    if (marquee_) {
        const ImVec2 a = g2s(marquee_from_.x, marquee_from_.y);
        const ImVec2 lo(std::min(a.x, mouse.x), std::min(a.y, mouse.y)), hi(std::max(a.x, mouse.x), std::max(a.y, mouse.y));
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) marquee_ = false;
        if (hi.x - lo.x > 4.0f || hi.y - lo.y > 4.0f) {
            if (!io.KeyShift && !io.KeyCtrl) selected_.clear();
            for (const auto& n : doc_.nodes) {
                const ImVec2 nmin = g2s(n.x, n.y), nmax = g2s(n.x + kNodeWidth, n.y + nodeBodyHeight(state::findVisualNodeDef(n.type_id)));
                if (nmin.x < hi.x && nmax.x > lo.x && nmin.y < hi.y && nmax.y > lo.y) selected_.insert(n.id);
            }
            if (!selected_.count(selected_node_id_)) selected_node_id_ = selected_.empty() ? 0u : *selected_.begin();
            ImVec4 tint = melovio::app::palette::kAccentAnimate;
            dl->AddRect(lo, hi, ImGui::ColorConvertFloat4ToU32(tint), 2.0f);
            tint.w = 0.14f;
            dl->AddRectFilled(lo, hi, ImGui::ColorConvertFloat4ToU32(tint), 2.0f);
        }
    }

    // Active pin drag wire + release
    if (dragging_pin_) {
        if (const auto* dn = findNode(drag_node_id_)) {
            const auto* ddef = state::findVisualNodeDef(dn->type_id);
            const ImVec2 start_p = pinPos(*dn, drag_pin_idx_, drag_is_output_);
            ImU32 wcol = skin32(236, 239, 245, 220);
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
            } else if (!hit_any_pin && !hit_any_node && canvas_hovered) {
                context_spawn_pos_ = s2g(mouse);        // dropped on nothing: what should be there?
                if (!drag_is_output_) context_spawn_pos_.x -= kNodeWidth;
                wire_waiting_ = true;
                ImGui::OpenPopup("##NgCanvasCtx");
            }
            dragging_pin_ = false;
        }
    }

    takes_space_ = canvas_hovered && ImGui::IsWindowFocused();
    if (takes_space_ && !io.WantTextInput) {
        const bool ctrl = io.KeyCtrl && !io.KeyShift && !io.KeyAlt;
        if (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace)) removeSelected();
        else if (ctrl && ImGui::IsKeyPressed(ImGuiKey_C, false)) copySelected();
        else if (ctrl && ImGui::IsKeyPressed(ImGuiKey_X, false)) { copySelected(); removeSelected(); }
        else if (ctrl && ImGui::IsKeyPressed(ImGuiKey_V, false) && !copied_.nodes.empty()) {
            const ImVec2 at = s2g(mouse);
            float x = FLT_MAX, y = FLT_MAX;
            for (const auto& n : copied_.nodes) { x = std::min(x, n.x); y = std::min(y, n.y); }
            paste(copied_, at.x - x, at.y - y);
        } else if (ctrl && ImGui::IsKeyPressed(ImGuiKey_D, false)) paste(state::copyVisualNodes(doc_, selected_), 28.0f, 28.0f);
        else if (ctrl && ImGui::IsKeyPressed(ImGuiKey_A, false)) { for (const auto& n : doc_.nodes) selected_.insert(n.id); }
        else if (!io.KeyCtrl && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_F, false)) showAll(csize);
        else if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Space, false)) add_node = true;
    }
    if (add_node) {
        context_spawn_pos_ = s2g(mouse);
        wire_waiting_ = false;
        ImGui::OpenPopup("##NgCanvasCtx");
    }

    const auto wired = [&](std::uint32_t node, std::uint32_t pin) {
        return std::any_of(doc_.links.begin(), doc_.links.end(), [&](const auto& lk) { return lk.to_node == node && lk.to_pin == pin; });
    };

    // Draw nodes
    const float r_card = 6.0f * zoom_;
    for (const auto& n : doc_.nodes) {
        const auto* def = state::findVisualNodeDef(n.type_id);
        if (!def) continue;
        const bool sel = selected_.count(n.id) != 0u;
        const ImVec2 nmin = g2s(n.x, n.y);
        const ImVec2 nmax = g2s(n.x + kNodeWidth, n.y + nodeBodyHeight(def));
        const ImVec2 hmax(nmax.x, nmin.y + kHeaderHeight * zoom_);

        // Shadow & card body
        dl->AddRectFilled(ImVec2(nmin.x + 2.0f, nmin.y + 3.0f), ImVec2(nmax.x + 2.0f, nmax.y + 3.0f), skin32(0, 0, 0, 90), r_card);
        dl->AddRectFilled(nmin, nmax, skin32(26, 28, 34, 245), r_card);
        dl->AddRectFilled(nmin, hmax, categoryColor(def->category), r_card, ImDrawFlags_RoundCornersTop);
        dl->AddRect(nmin, nmax, sel ? ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentAnimate)
                                    : skin32(52, 57, 72, 230), r_card, 0, sel ? 2.2f : 1.0f);

        // Title + compact badge
        const float font_px = std::max(9.0f, ImGui::GetFontSize() * zoom_);
        ImFont* f = ImGui::GetFont();
        dl->AddText(f, font_px, ImVec2(nmin.x + 8.0f * zoom_, nmin.y + 5.0f * zoom_), skin32(242, 244, 248, 255), def->title);

        if (n.type_id == "color_const" && n.params.size() >= 2u) {
            const auto& col = n.params[1].num;
            const ImVec2 s0(nmax.x - 22.0f * zoom_, nmin.y + 6.0f * zoom_);
            const ImVec2 s1(nmax.x - 8.0f * zoom_, nmin.y + 20.0f * zoom_);
            dl->AddRectFilled(s0, s1, ImGui::ColorConvertFloat4ToU32(ImVec4(col[0], col[1], col[2], col[3])), 3.0f);
            dl->AddRect(s0, s1, skin32(255, 255, 255, 160), 3.0f);
        }

        // Inputs
        for (std::uint32_t i = 0u; i < static_cast<std::uint32_t>(def->inputs.size()); ++i) {
            const ImVec2 pp = pinPos(n, i, false);
            const ImU32 pc = pinColor(def->inputs[i].type);
            const bool is_h = hit_any_pin && hov_node == n.id && hov_pin == i && !hov_is_out;
            dl->AddCircleFilled(pp, (is_h ? kPinRadius + 1.8f : kPinRadius) * zoom_, pc);
            dl->AddCircle(pp, (is_h ? kPinRadius + 1.8f : kPinRadius) * zoom_, skin32(12, 13, 17, 255), 0, 1.5f);
            dl->AddText(f, font_px * 0.88f, ImVec2(pp.x + 10.0f * zoom_, pp.y - font_px * 0.48f),
                        skin32(204, 210, 224, 235), def->inputs[i].name);
            // What it is without a wire
            if (def->inputs[i].type == state::PinType::Float && i >= def->outputs.size()) {
                for (const auto& p : n.params) {
                    if (p.name != def->inputs[i].name || wired(n.id, i)) continue;
                    char value[32];
                    std::snprintf(value, sizeof(value), "%.3g", static_cast<double>(p.num[0]));
                    const ImVec2 size = f->CalcTextSizeA(font_px * 0.88f, FLT_MAX, 0.0f, value);
                    dl->AddText(f, font_px * 0.88f, ImVec2(nmax.x - 10.0f * zoom_ - size.x, pp.y - font_px * 0.48f), skin32(140, 148, 168, 235), value);
                }
            }
        }
        // Outputs
        for (std::uint32_t i = 0u; i < static_cast<std::uint32_t>(def->outputs.size()); ++i) {
            const ImVec2 pp = pinPos(n, i, true);
            const ImU32 pc = pinColor(def->outputs[i].type);
            const bool is_h = hit_any_pin && hov_node == n.id && hov_pin == i && hov_is_out;
            dl->AddCircleFilled(pp, (is_h ? kPinRadius + 1.8f : kPinRadius) * zoom_, pc);
            dl->AddCircle(pp, (is_h ? kPinRadius + 1.8f : kPinRadius) * zoom_, skin32(12, 13, 17, 255), 0, 1.5f);
            const ImVec2 tsz = f->CalcTextSizeA(font_px * 0.88f, FLT_MAX, 0.0f, def->outputs[i].name);
            dl->AddText(f, font_px * 0.88f, ImVec2(pp.x - 10.0f * zoom_ - tsz.x, pp.y - font_px * 0.48f),
                        skin32(226, 230, 240, 245), def->outputs[i].name);
        }
    }

    dl->PopClipRect();

    renderAddNodePopup("##NgCanvasCtx");
    if (ImGui::BeginPopup("##NgNodeCtx")) {
        if (ImGui::MenuItem("Copy", "Ctrl+C")) copySelected();
        if (ImGui::MenuItem("Duplicate", "Ctrl+D")) paste(state::copyVisualNodes(doc_, selected_), 28.0f, 28.0f);
        if (ImGui::MenuItem("Delete", "Del")) removeSelected();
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
    ImGui::TextColored(melovio::app::palette::kAccentAnimate, selected_.size() > 1u ? "%s and %zu more" : "%s", def->title, selected_.size() - 1u);

    for (std::size_t i = 0u; i < n->params.size(); ++i) {
        auto& p = n->params[i];
        ImGui::PushID(static_cast<int>(i));
        if (p.kind == state::kParamFloat) {
            // A wire goes before the value that is set here.
            bool wired = false;
            for (std::uint32_t pin = 0u; pin < def->inputs.size(); ++pin)
                for (const auto& lk : doc_.links) wired |= p.name == def->inputs[pin].name && lk.to_node == n->id && lk.to_pin == pin;
            ImGui::BeginDisabled(wired);
            if (ImGui::DragFloat(p.name.c_str(), &p.num[0], std::clamp(std::fabs(p.num[0]) * 0.01f, 0.005f, 1.0f), -10000.0f, 10000.0f, "%.3f")) changed = true;
            ImGui::EndDisabled();
            if (n->type_id == "float_const" && p.name == "max") hint("With a name and a range from min to max, the value becomes a slider in the Inspector of the finished shader.");
        } else if (p.kind == state::kParamColor) {
            if (ImGui::ColorEdit4(p.name.c_str(), p.num.data(), ImGuiColorEditFlags_NoInputs)) changed = true;
        } else if (p.kind == state::kParamString) {
            const auto names = state::visualParamChoices(n->type_id, p.name);
            if (!names.empty()) {
                if (ImGui::BeginCombo(p.name.c_str(), p.str.c_str())) {
                    for (const char* name : names) if (ImGui::Selectable(name, p.str == name)) { p.str = name; changed = true; }
                    ImGui::EndCombo();
                }
            } else {
                p.str.reserve(64u);
                if (inputText(p.name.c_str(), p.str, "Name, to set it from outside")) changed = true;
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

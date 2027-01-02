// Controls for the values in shaders and 3D files, and the handles in the 3D view.
#include "MaslStudioView.hpp"

#include "Widgets.hpp"

#include "../app/Theme.hpp"
#include "../state/MaslSourcePatcher.hpp"
#include "../state/SourceParams.hpp"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>

namespace melovio::ui {

using melovio::state::SourceBlock;
using melovio::state::SourceField;

namespace {
/// How far one pixel of dragging goes: small values are changed finely.
float dragSpeed(const SourceField& f, float v) {
    if (f.name == "fov" || f.name == "rot") return 0.5f;
    return std::clamp(std::fabs(v) * 0.01f, 0.005f, 1.0f);
}
const char* blockTitle(const std::string& kind) {
    if (kind == "param") return "Values of the shader";
    if (kind == "camera3d") return "Camera";
    if (kind == "light") return "Light";
    if (kind == "sky") return "Sky";
    if (kind == "fog") return "Fog";
    if (kind == "place") return "Object";
    return "Material";
}
} // namespace

bool MaslStudioView::renderSourceControls(MaslScriptTab& tab) {
    if (tab.too_large) return false;
    const auto blocks = melovio::state::findSourceBlocks(tab.text);
    bool changed = false;
    int id = 0;
    for (std::size_t b = 0u; b < blocks.size() && !changed; ++b) {
        const SourceBlock& block = blocks[b];
        ImGui::PushID(static_cast<int>(b));
        const bool chosen = selected_block_uid_ == tab.uid && selected_block_ == static_cast<int>(b);
        if (chosen) ImGui::PushStyleColor(ImGuiCol_Text, melovio::app::palette::kAccentPrimary);
        const std::string title = std::string(blockTitle(block.kind)) + (block.name.empty() ? "" : ": " + block.name) + "###block";
        const bool open = ImGui::CollapsingHeader(title.c_str(), block.kind == "param" || block.kind == "place" || chosen ? ImGuiTreeNodeFlags_DefaultOpen : 0);
        if (chosen) ImGui::PopStyleColor();
        if (ImGui::IsItemClicked()) { selected_block_uid_ = tab.uid; selected_block_ = static_cast<int>(b); }
        if (ImGui::BeginPopupContextItem("##blockmenu")) {
            if (ImGui::MenuItem("Show it in the script")) { tab.editor.goToLine(block.line); ImGui::SetWindowFocus("###MASL Script Editor"); }
            ImGui::EndPopup();
        }
        if (!open) { ImGui::PopID(); continue; }
        ImGui::PushItemWidth(std::max(90.0f, ImGui::GetContentRegionAvail().x * 0.62f));
        for (const SourceField& f : block.fields) {
            ImGui::PushID(id++);
            if (f.kind == SourceField::Kind::Color) {
                auto c = f.color;
                if (ImGui::ColorEdit4(f.name.c_str(), c.data(), ImGuiColorEditFlags_NoInputs | (f.color[3] < 1.0f ? ImGuiColorEditFlags_AlphaBar : ImGuiColorEditFlags_NoAlpha))) {
                    melovio::state::patchSource(tab.text, f.begin, f.end, melovio::state::sourceColor(c));
                    changed = true;
                }
            } else if (f.kind == SourceField::Kind::Numbers) {
                const float width = ImGui::CalcItemWidth();
                const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
                const float each = (width - gap * static_cast<float>(f.parts.size() - 1u)) / static_cast<float>(f.parts.size());
                for (std::size_t p = 0u; p < f.parts.size() && !changed; ++p) {
                    if (p) ImGui::SameLine(0.0f, gap);
                    ImGui::PushID(static_cast<int>(p));
                    ImGui::SetNextItemWidth(each);
                    const auto& part = f.parts[p];
                    float v = part.value;
                    if (!part.number) {
                        ImGui::BeginDisabled();
                        ImGui::Button("moving", ImVec2(each, 0.0f));
                        ImGui::EndDisabled();
                        hint(tab.text.substr(part.begin, part.end - part.begin).c_str());
                    } else if (f.ranged ? sliderFloat("##v", &v, f.low, f.high, "%.3g") : ImGui::DragFloat("##v", &v, dragSpeed(f, v), 0.0f, 0.0f, "%.3g")) {
                        melovio::state::patchSource(tab.text, part.begin, part.end, melovio::state::sourceNumber(v));
                        changed = true;
                    }
                    ImGui::PopID();
                }
                ImGui::SameLine(0.0f, gap);
                ImGui::TextUnformatted(f.name.c_str());
            } else {
                ImGui::TextDisabled("%s", f.name.c_str());
                ImGui::SameLine();
                ImGui::TextDisabled("%s", f.text.c_str());
                hint("Computed or a name: change it in the script.");
            }
            ImGui::PopID();
            if (changed) break;         // the places in the text are no longer right
        }
        ImGui::PopItemWidth();
        ImGui::PopID();
    }
    if (blocks.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("Nothing to set yet. In a shader, \"param speed: 1.8 // 0..5\" gives a slider and \"color glow: #38D9C8\" a color.");
        ImGui::PopStyleColor();
    }
    if (changed) sourceChanged(tab);
    return changed;
}

void MaslStudioView::sourceChanged(MaslScriptTab& tab) {
    tab.dirty = true;
    tab.editor.reload();
    if (tabLanguage(tab) == CodeLanguage::Mssl) compileActiveMssl(tab);     // 3D files are compiled when they are shown
}

void MaslStudioView::renderLinkedShader(const std::string& line) {
    // shader_rect(..., "glow.mssl", ...): its values are here too.
    const auto end = line.find(".mssl\"");
    const auto begin = end == std::string::npos ? end : line.rfind('"', end);
    if (begin == std::string::npos) return;
    const std::string file = line.substr(begin + 1u, end + 5u - begin - 1u);
    const auto same = [&](const std::string& path) { return std::filesystem::path(path).filename() == std::filesystem::path(file).filename(); };
    ImGui::Spacing();
    ImGui::SeparatorText(file.c_str());
    for (auto& tab : tabs_) {
        if (!same(tab.path.empty() ? tab.title : tab.path)) continue;
        renderSourceControls(tab);
        if (!tab.path.empty() && tab.dirty) {
            if (primaryButton("Save the shader")) {
                const int was = active_tab_;
                active_tab_ = static_cast<int>(&tab - tabs_.data());
                saveCurrentScript();
                active_tab_ = was;
                compileCurrentScript();
            }
            hint("The stage reads the shader from its file, so changes show there once it is saved.");
        }
        return;
    }
    const auto& entry = tabs_[static_cast<std::size_t>(entry_tab_)];
    const auto path = entry.path.empty() ? std::filesystem::path(file) : std::filesystem::path(entry.path).parent_path() / file;
    if (ImGui::Button("Open it to change its values")) {
        const int was = active_tab_;
        if (loadFileIntoTab(path.string(), false, false)) { active_tab_ = was; pending_select_tab_ = was; }
        else studio_.complain("Could not open " + file);
    }
}

bool MaslStudioView::renderSceneHandles(const SceneCamera& cam, ImVec2 image_min, ImVec2 image_max) {
    if (sdf3d_tab_ < 0 || static_cast<std::size_t>(sdf3d_tab_) >= tabs_.size()) return false;
    auto& tab = tabs_[static_cast<std::size_t>(sdf3d_tab_)];
    if (tabLanguage(tab) != CodeLanguage::MsScene3D) return false;
    const auto blocks = melovio::state::findSourceBlocks(tab.text);

    using Vec = std::array<float, 3>;
    const auto dot = [](const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    const float half_h = (image_max.y - image_min.y) * 0.5f;
    const ImVec2 mid((image_min.x + image_max.x) * 0.5f, image_min.y + half_h);
    const float focal = 1.0f / std::tan(cam.fov * 0.5f * 3.14159265f / 180.0f);
    const auto project = [&](const Vec& p, ImVec2& out) {
        const Vec d{p[0] - cam.pos[0], p[1] - cam.pos[1], p[2] - cam.pos[2]};
        const float z = dot(d, cam.forward);
        if (z < 0.05f) return false;
        out = ImVec2(mid.x + dot(d, cam.right) * focal / z * half_h, mid.y - dot(d, cam.up) * focal / z * half_h);
        return true;
    };

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImGuiIO& io = ImGui::GetIO();
    const bool hovered = ImGui::IsItemHovered();
    const bool clicked = hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    const auto distance = [&](ImVec2 p) { return std::hypot(io.MousePos.x - p.x, io.MousePos.y - p.y); };
    const ImVec4 axis_color[3] = {melovio::app::palette::kAccentRose, melovio::app::palette::kAccentEmerald, melovio::app::palette::kAccentBlue};

    if (handle_axis_ >= 0 && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) handle_axis_ = -1;
    dl->PushClipRect(image_min, image_max, true);
    int nearest = -1;
    float least = 16.0f;
    bool busy = handle_axis_ >= 0;
    const SourceField::Part* moved_part = nullptr;
    float moved_to = 0.0f;
    for (std::size_t b = 0u; b < blocks.size(); ++b) {
        const bool lamp = blocks[b].kind == "light";
        if (blocks[b].kind != "place" && !lamp) continue;
        const SourceField* pos = blocks[b].field("pos");
        if (lamp && !pos) continue;
        Vec at{};
        if (pos) for (std::size_t i = 0u; i < std::min<std::size_t>(3u, pos->parts.size()); ++i) at[i] = pos->parts[i].value;
        ImVec2 c;
        if (!project(at, c)) continue;
        const bool chosen = selected_block_uid_ == tab.uid && selected_block_ == static_cast<int>(b);
        if (distance(c) < least) { least = distance(c); nearest = static_cast<int>(b); }
        dl->AddCircleFilled(c, chosen ? 5.0f : 4.0f, chosen ? skin32(255, 255, 255, 255) : skin32(200, 208, 224, 150));
        if (lamp) dl->AddCircle(c, 8.0f, ImGui::ColorConvertFloat4ToU32(melovio::app::palette::kAccentKeyframe), 0, 1.5f);
        if (!chosen || !pos || pos->parts.size() != 3u) continue;

        const Vec to{at[0] - cam.pos[0], at[1] - cam.pos[1], at[2] - cam.pos[2]};
        const float reach = std::max(0.1f, dot(to, cam.forward)) * 0.2f;       // the same size on the screen from everywhere
        for (int axis = 0; axis < 3; ++axis) {
            const auto& part = pos->parts[static_cast<std::size_t>(axis)];
            Vec tip = at;
            tip[static_cast<std::size_t>(axis)] += reach;
            ImVec2 t;
            if (!project(tip, t)) continue;
            const ImVec2 along(t.x - c.x, t.y - c.y);
            const float length = std::hypot(along.x, along.y);
            const bool near_tip = hovered && distance(t) < 11.0f && part.number;
            ImVec4 col = axis_color[axis];
            if (!part.number) col.w = 0.25f;            // it moves by itself
            const ImU32 c32 = ImGui::ColorConvertFloat4ToU32(col);
            dl->AddLine(c, t, c32, near_tip || handle_axis_ == axis ? 4.0f : 2.5f);
            dl->AddCircleFilled(t, near_tip || handle_axis_ == axis ? 7.5f : 6.0f, c32);
            if (near_tip) busy = true;
            if (near_tip && clicked) handle_axis_ = axis;
            if (handle_axis_ == axis && length > 4.0f && (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)) {
                const float moved = (io.MouseDelta.x * along.x + io.MouseDelta.y * along.y) / (length * length) * reach;
                moved_part = &part;
                moved_to = part.value + moved;
            }
        }
    }
    dl->PopClipRect();
    if (moved_part) {
        melovio::state::patchSource(tab.text, moved_part->begin, moved_part->end, melovio::state::sourceNumber(moved_to));
        sourceChanged(tab);
        return true;
    }
    if (clicked && !busy && nearest >= 0) {
        selected_block_uid_ = tab.uid;
        selected_block_ = nearest;
        busy = true;
    }
    return busy;
}

} // namespace melovio::ui

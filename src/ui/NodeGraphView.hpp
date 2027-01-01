#pragma once

#include "../state/VisualGraph.hpp"

#include <imgui.h>

#include <cstdint>
#include <string>

namespace melovio::ui {

struct NodeGraphActions {
    bool request_open = false;
    bool request_save_as = false;
    bool request_eject_mssl = false;
    bool graph_changed = false;
};

/// Interactive Dear ImGui node graph editor for `.msvsm` (Cask v1) visual shaders compiling live to `.mssl`.
class NodeGraphView {
public:
    NodeGraphView();

    /// Renders the toolbar and zoomable/pannable node canvas inside the currently open panel.
    NodeGraphActions renderCanvas();

    /// Renders property controls for the currently selected node (used by MASL Inspector). Returns true if edited.
    bool renderSelectedNodeInspector();

    bool hasSelectedNode() const noexcept { return selected_node_id_ != 0u; }

    void loadStarterDraw();
    void loadStarterPost();
    bool openFromFile(const std::string& path);
    bool saveToFile(const std::string& path);
    bool saveCurrent();

    const std::string& compiledMssl() const noexcept { return doc_.compiled_mssl; }
    const std::string& graphName() const noexcept { return doc_.name; }
    const std::string& filePath() const noexcept { return file_path_; }
    const std::string& lastError() const noexcept { return last_error_; }
    bool isDirty() const noexcept { return dirty_; }
    bool previewEnabled() const noexcept { return preview_in_viewport_; }
    void setPreviewEnabled(bool v) noexcept { preview_in_viewport_ = v; }

private:
    void recompile();
    void addNodeAt(const char* type_id, float gx, float gy);
    void removeNode(std::uint32_t node_id);
    void removeInputLink(std::uint32_t to_node, std::uint32_t to_pin);
    void addLinkIfValid(std::uint32_t from_node, std::uint32_t from_pin,
                        std::uint32_t to_node, std::uint32_t to_pin);
    state::GraphNode* findNode(std::uint32_t id);
    const state::GraphNode* findNode(std::uint32_t id) const;

    state::VisualGraphDoc doc_;
    std::string file_path_;
    bool dirty_ = false;
    bool preview_in_viewport_ = false;
    std::uint32_t selected_node_id_ = 0u;
    std::uint32_t dragging_node_id_ = 0u;
    ImVec2 node_drag_offset_{0.0f, 0.0f};

    // Pin wiring drag state
    bool dragging_pin_ = false;
    std::uint32_t drag_node_id_ = 0u;
    std::uint32_t drag_pin_idx_ = 0u;
    bool drag_is_output_ = true;

    ImVec2 pan_{40.0f, 36.0f};
    float zoom_ = 1.0f;
    ImVec2 context_spawn_pos_{200.0f, 160.0f};

    std::string last_error_;
    std::string status_msg_;
};

} // namespace melovio::ui

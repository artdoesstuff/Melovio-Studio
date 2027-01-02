#pragma once

#include "../state/VisualGraph.hpp"

#include <imgui.h>

#include <cstdint>
#include <set>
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

    /// The whole graph as text that restore() takes, for undo.
    std::string snapshot() const;
    void restore(const std::string& snapshot);

    bool hasSelectedNode() const noexcept { return selected_node_id_ != 0u; }

    void loadStarterDraw();
    void loadStarterPost();
    void loadStarterObject();
    bool openFromFile(const std::string& path);
    bool saveToFile(const std::string& path);
    bool saveCurrent();

    const std::string& compiledMssl() const noexcept { return doc_.compiled_mssl; }
    /// The graph makes a 3D object, so the 3D view shows it instead of the stage.
    bool is3D() const noexcept { return doc_.graph_kind == "sdf3d"; }
    const std::string& graphName() const noexcept { return doc_.name; }
    /// The mouse is over the graph, where Space opens the menu of nodes.
    bool takesSpace() const noexcept { return takes_space_; }
    const std::string& filePath() const noexcept { return file_path_; }
    const std::string& lastError() const noexcept { return last_error_; }
    bool isDirty() const noexcept { return dirty_; }
    bool previewEnabled() const noexcept { return preview_in_viewport_; }
    void setPreviewEnabled(bool v) noexcept { preview_in_viewport_ = v; }

private:
    void recompile();
    void loaded(state::VisualGraphDoc doc, const char* message);
    void addNodeAt(const char* type_id, float gx, float gy);
    void select(std::uint32_t id) { selected_node_id_ = id; selected_ = id ? std::set<std::uint32_t>{id} : std::set<std::uint32_t>{}; }
    void removeSelected();
    void copySelected();
    void paste(const state::VisualGraphDoc& copied, float dx, float dy);
    void showAll(ImVec2 canvas);
    /// The list of nodes with a search box. After a wire was dropped, only what it fits, and it is connected.
    void renderAddNodePopup(const char* popup_id);
    void removeNode(std::uint32_t node_id);
    void removeInputLink(std::uint32_t to_node, std::uint32_t to_pin);
    void addLinkIfValid(std::uint32_t from_node, std::uint32_t from_pin,
                        std::uint32_t to_node, std::uint32_t to_pin);
    state::GraphNode* findNode(std::uint32_t id);
    const state::GraphNode* findNode(std::uint32_t id) const;

    state::VisualGraphDoc doc_;
    std::string file_path_;
    bool dirty_ = false;
    bool takes_space_ = false;
    bool preview_in_viewport_ = false;
    std::uint32_t selected_node_id_ = 0u;
    std::set<std::uint32_t> selected_;      ///< all that are chosen, selected_node_id_ too
    state::VisualGraphDoc copied_;
    bool dragging_nodes_ = false;
    bool marquee_ = false;
    ImVec2 marquee_from_{0.0f, 0.0f};       ///< in the graph's coordinates

    std::string search_;
    int search_at_ = 0;
    bool wire_waiting_ = false;             ///< the node that is chosen from the list is to be connected
    ImVec2 canvas_size_{640.0f, 400.0f};
    bool fit_ = true;                       ///< show the whole graph once it is drawn
    int settled_ = 0;                       ///< frames in which the canvas kept its size
    ImVec2 fitted_size_{};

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

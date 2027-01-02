#pragma once

// Headless model, forward-compatible Cask v1 serializer, node registry, and .mssl codegen for .msvsm visual graphs.

#include <Cask.hpp>

#include <array>
#include <cstdint>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

/// CASK_STRUCT with a fixed wire name so C++ refactors never break saved .msvsm files.
#define MSVSM_CASK_STRUCT(TYPE, FILE_NAME, ...) \
    namespace cask { \
    template <> \
    struct TypeTag<TYPE> { \
        using _cask_type = TYPE; \
        static std::uint64_t hash() noexcept { \
            std::uint64_t h = ::cask::detail::fnv1a_str(::cask::detail::FNV1A64_OFFSET, "struct:" FILE_NAME "{"); \
            CASK_DETAIL_FOR_EACH(CASK_DETAIL_HASH_FIELD, __VA_ARGS__) \
            return ::cask::detail::fnv1a_update(h, '}'); \
        } \
    }; \
    template <> \
    struct Serializer<TYPE> { \
        static void write(::cask::detail::ByteWriter& _cask_w, const TYPE& _cask_v) { \
            ::cask::detail::ScopeGuard _cask_guard(_cask_w); \
            CASK_DETAIL_FOR_EACH(CASK_DETAIL_WRITE_FIELD, __VA_ARGS__) \
        } \
        static TYPE read(::cask::detail::ByteReader& _cask_in) { \
            ::cask::detail::ScopeGuard _cask_guard(_cask_in); \
            TYPE _cask_r{}; \
            CASK_DETAIL_FOR_EACH(CASK_DETAIL_READ_FIELD, __VA_ARGS__) \
            return _cask_r; \
        } \
    }; \
    }

namespace melovio::state {

enum class PinType : std::uint8_t {
    Float = 0u,
    Vec2  = 1u,
    Color = 2u,
    Shape = 3u,
    Material = 4u
};

enum class NodeCategory : std::uint8_t {
    Input   = 0u,
    Math    = 1u,
    Pattern = 2u,
    Color   = 3u,
    Output  = 4u,
    Music   = 5u,
    Coords  = 6u,
    Picture = 7u,
    Shape3D = 8u
};

/// Parameter kinds stored inside GraphParam::kind.
inline constexpr std::uint8_t kParamFloat  = 0u;
inline constexpr std::uint8_t kParamVec2   = 1u;
inline constexpr std::uint8_t kParamColor  = 2u;
inline constexpr std::uint8_t kParamString = 3u;

struct GraphParam {
    std::string name;
    std::uint8_t kind = kParamFloat;
    std::array<float, 4> num{0.0f, 0.0f, 0.0f, 1.0f};
    std::string str;
};

struct GraphNode {
    std::uint32_t id = 0u;
    std::string type_id;
    float x = 0.0f;
    float y = 0.0f;
    std::vector<GraphParam> params;
};

struct GraphLink {
    std::uint32_t id = 0u;
    std::uint32_t from_node = 0u;
    std::uint32_t from_pin = 0u;
    std::uint32_t to_node = 0u;
    std::uint32_t to_pin = 0u;
};

struct VisualGraphDoc {
    std::uint32_t version = 1u;
    std::string name = "visual_shader";
    std::string graph_kind = "shader_draw"; // "shader_draw" | "shader_post" | "sdf3d"
    std::vector<GraphNode> nodes;
    std::vector<GraphLink> links;
    std::string compiled_mssl;              ///< .msobj text if graph_kind is "sdf3d"
};

struct PinDef {
    const char* name;
    PinType type;
};

struct NodeDef {
    const char* type_id;
    const char* title;
    NodeCategory category;
    std::vector<PinDef> inputs;
    std::vector<PinDef> outputs;
    std::vector<GraphParam> default_params;
};

struct VisualGraphCompileResult {
    bool ok = false;
    std::string mssl;
    std::string error;
};

const std::vector<NodeDef>& allVisualNodeDefs();
const NodeDef* findVisualNodeDef(std::string_view type_id);
/// What a text setting of a node may be, or nothing if it is free.
std::span<const char* const> visualParamChoices(std::string_view type_id, std::string_view param) noexcept;
const char* nodeCategoryName(NodeCategory cat) noexcept;
const char* pinTypeName(PinType t) noexcept;

/// Returns true if connecting output pin of type `from` to input pin of type `to` is allowed.
bool visualPinsCompatible(PinType from, PinType to) noexcept;

/// Checks whether adding an edge from_node -> to_node would introduce a cycle in the DAG.
bool visualGraphWouldCreateCycle(const VisualGraphDoc& doc, std::uint32_t from_node, std::uint32_t to_node);

/// Creates a new GraphNode initialized with default params from the node registry.
GraphNode makeVisualNode(std::uint32_t id, std::string_view type_id, float x, float y);

/// Allocates the next unused node/link ID inside `doc`.
std::uint32_t nextVisualNodeId(const VisualGraphDoc& doc) noexcept;
std::uint32_t nextVisualLinkId(const VisualGraphDoc& doc) noexcept;

/// Compiles `doc` into MASL-style `.mssl` code and updates `doc.compiled_mssl` and `doc.graph_kind`.
/// A graph with a 3D Output becomes `.msobj` code.
VisualGraphCompileResult compileVisualGraphToMssl(VisualGraphDoc& doc);
VisualGraphCompileResult compileVisualGraphToMsObj(VisualGraphDoc& doc);

/// The chosen nodes and the wires between them, without outputs, for copying.
VisualGraphDoc copyVisualNodes(const VisualGraphDoc& doc, const std::set<std::uint32_t>& ids);
/// Adds copied nodes, moved by (dx, dy), and returns their new ids.
std::set<std::uint32_t> pasteVisualNodes(VisualGraphDoc& doc, const VisualGraphDoc& copied, float dx, float dy);
/// Whether a node can do something in a graph of this kind.
bool visualNodeFits(const NodeDef& def, std::string_view graph_kind) noexcept;

/// Starter graphs demonstrating draw & post shader pipelines.
VisualGraphDoc makeStarterDrawGraph();
VisualGraphDoc makeStarterPostGraph();
VisualGraphDoc makeStarterObjectGraph();

/// Cask v1 persistence for `.msvsm` files.
bool saveVisualGraphCask(const std::string& path, VisualGraphDoc& doc, std::string& err);
bool loadVisualGraphCask(const std::string& path, VisualGraphDoc& out_doc, std::string& err);

/// Utility for checking if a path ends with `.msvsm` (case-insensitive).
bool isMsvsmPath(std::string_view path) noexcept;

} // namespace melovio::state

MSVSM_CASK_STRUCT(melovio::state::GraphParam,     "msvsm.Param",          name, kind, num, str)
MSVSM_CASK_STRUCT(melovio::state::GraphNode,      "msvsm.Node",           id, type_id, x, y, params)
MSVSM_CASK_STRUCT(melovio::state::GraphLink,      "msvsm.Link",           id, from_node, from_pin, to_node, to_pin)
MSVSM_CASK_STRUCT(melovio::state::VisualGraphDoc, "msvsm.VisualGraphDoc", version, name, graph_kind, nodes, links, compiled_mssl)

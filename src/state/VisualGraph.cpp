#include "VisualGraph.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <span>
#include <unordered_map>
#include <unordered_set>

namespace melovio::state {

namespace {

std::string fmtFloat(float v) {
    if (!std::isfinite(v)) return "0.0";
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%.4f", double(v));
    std::string s(buf);
    while (s.size() > 3 && s.back() == '0' && s[s.size() - 2] != '.') s.pop_back();
    if (s.find('.') == std::string::npos) s += ".0";
    return s;
}

std::string fmtHex(const std::array<float, 4>& rgba) {
    auto ch = [](float f) -> unsigned {
        return static_cast<unsigned>(std::clamp(static_cast<int>(std::lround(f * 255.0f)), 0, 255));
    };
    char buf[16];
    std::snprintf(buf, sizeof(buf), "#%02X%02X%02X%02X", ch(rgba[0]), ch(rgba[1]), ch(rgba[2]), ch(rgba[3]));
    return buf;
}

std::string sanitizeIdent(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (char c : raw) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (std::isalnum(u) || c == '_') out.push_back(c);
    }
    if (!out.empty() && std::isdigit(static_cast<unsigned char>(out[0]))) {
        out.insert(out.begin(), '_');
    }
    return out;
}

const GraphParam* findParam(const GraphNode& node, std::string_view pname) {
    for (const auto& p : node.params) {
        if (p.name == pname) return &p;
    }
    return nullptr;
}

float paramFloat(const GraphNode& node, std::string_view pname, float fallback) {
    if (const GraphParam* p = findParam(node, pname)) return p->num[0];
    return fallback;
}

std::array<float, 4> paramColor(const GraphNode& node, std::string_view pname, std::array<float, 4> fallback) {
    if (const GraphParam* p = findParam(node, pname)) return p->num;
    return fallback;
}

std::string paramStr(const GraphNode& node, std::string_view pname, const char* fallback) {
    if (const GraphParam* p = findParam(node, pname)) return p->str;
    return fallback ? std::string(fallback) : std::string{};
}

const GraphLink* findInputLink(const VisualGraphDoc& doc, std::uint32_t to_node, std::uint32_t to_pin) {
    for (const auto& lk : doc.links) {
        if (lk.to_node == to_node && lk.to_pin == to_pin) return &lk;
    }
    return nullptr;
}

const GraphNode* findNodeById(const VisualGraphDoc& doc, std::uint32_t id) {
    for (const auto& n : doc.nodes) {
        if (n.id == id) return &n;
    }
    return nullptr;
}

std::string pinVar(std::uint32_t node_id, const char* pin_name) {
    return "n" + std::to_string(node_id) + "_" + pin_name;
}

GraphParam makeFloatP(const char* name, float v) {
    GraphParam p;
    p.name = name;
    p.kind = kParamFloat;
    p.num = {v, 0.0f, 0.0f, 1.0f};
    return p;
}

GraphParam makeColorP(const char* name, float r, float g, float b, float a = 1.0f) {
    GraphParam p;
    p.name = name;
    p.kind = kParamColor;
    p.num = {r, g, b, a};
    return p;
}

GraphParam makeStrP(const char* name, const char* val) {
    GraphParam p;
    p.name = name;
    p.kind = kParamString;
    p.str = val;
    return p;
}

std::string nodeOutExpr(std::uint32_t node_id, std::uint32_t pin_idx, const NodeDef* def) {
    if (!def || pin_idx >= def->outputs.size()) return "0.0";
    return pinVar(node_id, def->outputs[pin_idx].name);
}

/// How an input that has no wire is filled in: with the node's own value of that name, where it has one.
std::string ownInput(const GraphNode& node, std::string_view pin, const char* fallback) {
    const GraphParam* p = findParam(node, pin);
    if (!p) return fallback;
    return p->kind == kParamColor ? fmtHex(p->num) : fmtFloat(p->num[0]);
}

} // namespace

const std::vector<NodeDef>& allVisualNodeDefs() {
    static const std::vector<NodeDef> kDefs = {
        // ---- Input ----
        {"uv", "UV Coords", NodeCategory::Input, {},
         {{"uv", PinType::Vec2}, {"centered", PinType::Vec2}}, {}},
        {"time", "Time", NodeCategory::Input, {},
         {{"time", PinType::Float}, {"sin_t", PinType::Float}}, {}},
        {"audio", "Audio Envelopes", NodeCategory::Input, {},
         {{"level", PinType::Float}, {"bass", PinType::Float}, {"mid", PinType::Float},
          {"high", PinType::Float}, {"beat", PinType::Float}}, {}},
        {"float_const", "Float / Param", NodeCategory::Input, {},
         {{"val", PinType::Float}},
         {makeStrP("name", ""), makeFloatP("value", 1.0f), makeFloatP("min", 0.0f), makeFloatP("max", 0.0f)}},
        {"color_const", "Color", NodeCategory::Input, {},
         {{"col", PinType::Color}},
         {makeStrP("name", ""), makeColorP("rgba", 0.22f, 0.85f, 0.78f, 1.0f)}},
        {"sample_post", "Post Input", NodeCategory::Input,
         {{"uv", PinType::Vec2}},
         {{"col", PinType::Color}, {"alpha", PinType::Float}}, {}},

        // ---- Math ----
        {"math", "Math Op", NodeCategory::Math,
         {{"a", PinType::Float}, {"b", PinType::Float}},
         {{"out", PinType::Float}},
         {makeStrP("op", "mul"), makeFloatP("a", 0.0f), makeFloatP("b", 1.0f)}},
        {"trig", "Wave / Trig", NodeCategory::Math,
         {{"x", PinType::Float}, {"freq", PinType::Float}, {"phase", PinType::Float}},
         {{"out", PinType::Float}},
         {makeStrP("op", "sin01"), makeFloatP("freq", 1.0f), makeFloatP("phase", 0.0f)}},
        {"smoothstep", "Smoothstep", NodeCategory::Math,
         {{"edge0", PinType::Float}, {"edge1", PinType::Float}, {"x", PinType::Float}},
         {{"out", PinType::Float}}, {makeFloatP("edge0", 0.0f), makeFloatP("edge1", 1.0f), makeFloatP("x", 0.5f)}},
        {"vec2_split", "Split Vec2", NodeCategory::Math,
         {{"v", PinType::Vec2}},
         {{"x", PinType::Float}, {"y", PinType::Float}, {"len", PinType::Float}}, {}},
        {"vec2_make", "Make Vec2", NodeCategory::Math,
         {{"x", PinType::Float}, {"y", PinType::Float}},
         {{"v", PinType::Vec2}}, {makeFloatP("x", 0.0f), makeFloatP("y", 0.0f)}},

        // ---- Pattern / SDF ----
        {"noise", "Noise / FBM", NodeCategory::Pattern,
         {{"p", PinType::Vec2}, {"scale", PinType::Float}},
         {{"val", PinType::Float}},
         {makeStrP("mode", "fbm"), makeFloatP("scale", 6.0f)}},
        {"sdf_shape", "2D SDF Shape", NodeCategory::Pattern,
         {{"p", PinType::Vec2}, {"radius", PinType::Float}, {"width", PinType::Float}},
         {{"dist", PinType::Float}, {"mask", PinType::Float}},
         {makeStrP("shape", "ring"), makeFloatP("radius", 0.55f), makeFloatP("width", 0.1f)}},

        // ---- Color ----
        {"mix_color", "Mix Color", NodeCategory::Color,
         {{"a", PinType::Color}, {"b", PinType::Color}, {"t", PinType::Float}},
         {{"col", PinType::Color}}, {makeFloatP("t", 0.5f)}},
        {"hsv_color", "HSV Color", NodeCategory::Color,
         {{"h", PinType::Float}, {"s", PinType::Float}, {"v", PinType::Float}},
         {{"col", PinType::Color}}, {makeFloatP("h", 0.5f), makeFloatP("s", 0.8f), makeFloatP("v", 0.95f)}},

        // ---- Music ----
        {"audio_band", "Audio Band", NodeCategory::Music, {},
         {{"val", PinType::Float}},
         {makeStrP("band", "bass"), makeFloatP("floor", 0.05f), makeFloatP("gain", 1.5f)}},
        {"beat_pulse", "Beat Pulse", NodeCategory::Music,
         {{"strength", PinType::Float}, {"decay", PinType::Float}},
         {{"pulse", PinType::Float}, {"scale", PinType::Float}},
         {makeFloatP("strength", 1.0f), makeFloatP("decay", 2.0f)}},
        {"bpm_clock", "BPM Clock", NodeCategory::Music,
         {{"bpm", PinType::Float}},
         {{"beats", PinType::Float}, {"phase", PinType::Float}, {"pulse", PinType::Float}, {"bar", PinType::Float}},
         {makeFloatP("bpm", 120.0f), makeFloatP("beats_per_bar", 4.0f)}},

        // ---- More math ----
        {"remap", "Remap Range", NodeCategory::Math,
         {{"x", PinType::Float}, {"from_low", PinType::Float}, {"from_high", PinType::Float},
          {"to_low", PinType::Float}, {"to_high", PinType::Float}},
         {{"out", PinType::Float}},
         {makeFloatP("x", 0.5f), makeFloatP("from_low", 0.0f), makeFloatP("from_high", 1.0f),
          makeFloatP("to_low", 0.0f), makeFloatP("to_high", 1.0f)}},
        {"mix_float", "Mix Value", NodeCategory::Math,
         {{"a", PinType::Float}, {"b", PinType::Float}, {"t", PinType::Float}},
         {{"out", PinType::Float}},
         {makeFloatP("a", 0.0f), makeFloatP("b", 1.0f), makeFloatP("t", 0.5f)}},

        // ---- Coordinates ----
        {"uv_polar", "Polar Coords", NodeCategory::Coords,
         {{"p", PinType::Vec2}},
         {{"polar", PinType::Vec2}, {"angle", PinType::Float}, {"radius", PinType::Float}}, {}},
        {"uv_tile", "Tile", NodeCategory::Coords,
         {{"uv", PinType::Vec2}, {"x", PinType::Float}, {"y", PinType::Float}},
         {{"uv", PinType::Vec2}, {"cell", PinType::Vec2}, {"random", PinType::Float}},
         {makeFloatP("x", 4.0f), makeFloatP("y", 4.0f)}},
        {"uv_rotate", "Rotate", NodeCategory::Coords,
         {{"uv", PinType::Vec2}, {"degrees", PinType::Float}},
         {{"uv", PinType::Vec2}},
         {makeFloatP("degrees", 45.0f), makeFloatP("around", 0.5f)}},
        {"uv_zoom", "Zoom", NodeCategory::Coords,
         {{"uv", PinType::Vec2}, {"zoom", PinType::Float}},
         {{"uv", PinType::Vec2}},
         {makeFloatP("zoom", 1.5f), makeFloatP("around", 0.5f)}},
        {"uv_warp", "Warp", NodeCategory::Coords,
         {{"uv", PinType::Vec2}, {"amount", PinType::Float}, {"scale", PinType::Float}, {"time", PinType::Float}},
         {{"uv", PinType::Vec2}},
         {makeFloatP("amount", 0.15f), makeFloatP("scale", 3.0f)}},
        {"uv_kaleido", "Kaleidoscope", NodeCategory::Coords,
         {{"p", PinType::Vec2}, {"sides", PinType::Float}, {"turn", PinType::Float}},
         {{"p", PinType::Vec2}},
         {makeFloatP("sides", 6.0f), makeFloatP("turn", 0.0f)}},
        {"uv_pixelate", "Pixelate", NodeCategory::Coords,
         {{"uv", PinType::Vec2}, {"cells", PinType::Float}},
         {{"uv", PinType::Vec2}},
         {makeFloatP("cells", 64.0f)}},

        // ---- More patterns ----
        {"stripes", "Stripes", NodeCategory::Pattern,
         {{"uv", PinType::Vec2}, {"count", PinType::Float}, {"shift", PinType::Float}},
         {{"val", PinType::Float}},
         {makeFloatP("count", 10.0f), makeFloatP("shift", 0.0f), makeFloatP("softness", 0.1f)}},
        {"checker", "Checkerboard", NodeCategory::Pattern,
         {{"uv", PinType::Vec2}, {"count", PinType::Float}},
         {{"val", PinType::Float}},
         {makeFloatP("count", 8.0f)}},
        {"glow", "Glow", NodeCategory::Pattern,
         {{"dist", PinType::Float}, {"size", PinType::Float}, {"strength", PinType::Float}},
         {{"val", PinType::Float}},
         {makeFloatP("size", 0.06f), makeFloatP("strength", 1.0f)}},

        // ---- More color ----
        {"ramp", "Color Ramp", NodeCategory::Color,
         {{"t", PinType::Float}},
         {{"col", PinType::Color}},
         {makeColorP("low", 0.06f, 0.07f, 0.16f), makeColorP("middle", 0.59f, 0.47f, 1.0f), makeColorP("high", 1.0f, 0.84f, 0.55f),
          makeFloatP("center", 0.5f)}},
        {"blend", "Blend Colors", NodeCategory::Color,
         {{"base", PinType::Color}, {"top", PinType::Color}, {"amount", PinType::Float}},
         {{"col", PinType::Color}},
         {makeStrP("mode", "screen"), makeFloatP("amount", 1.0f)}},
        {"adjust", "Adjust Color", NodeCategory::Color,
         {{"col", PinType::Color}, {"brightness", PinType::Float}, {"contrast", PinType::Float}, {"saturation", PinType::Float}},
         {{"col", PinType::Color}},
         {makeFloatP("brightness", 1.0f), makeFloatP("contrast", 1.0f), makeFloatP("saturation", 1.0f)}},
        {"posterize", "Posterize", NodeCategory::Color,
         {{"col", PinType::Color}, {"steps", PinType::Float}},
         {{"col", PinType::Color}},
         {makeFloatP("steps", 5.0f)}},
        {"tonemap", "Tone Map", NodeCategory::Color,
         {{"col", PinType::Color}, {"exposure", PinType::Float}},
         {{"col", PinType::Color}},
         {makeStrP("mode", "aces"), makeFloatP("exposure", 1.0f)}},
        {"color_split", "Split Color", NodeCategory::Color,
         {{"col", PinType::Color}},
         {{"r", PinType::Float}, {"g", PinType::Float}, {"b", PinType::Float}, {"light", PinType::Float}}, {}},

        // ---- Picture ----
        {"post_blur", "Blur", NodeCategory::Picture,
         {{"uv", PinType::Vec2}, {"pixels", PinType::Float}},
         {{"col", PinType::Color}},
         {makeFloatP("pixels", 6.0f)}},
        {"post_edge", "Edges", NodeCategory::Picture,
         {{"uv", PinType::Vec2}, {"strength", PinType::Float}},
         {{"edge", PinType::Float}},
         {makeFloatP("strength", 2.0f)}},
        {"post_chroma", "Chromatic Shift", NodeCategory::Picture,
         {{"uv", PinType::Vec2}, {"amount", PinType::Float}},
         {{"col", PinType::Color}},
         {makeFloatP("amount", 0.01f)}},
        {"post_vignette", "Vignette", NodeCategory::Picture,
         {{"col", PinType::Color}, {"amount", PinType::Float}},
         {{"col", PinType::Color}},
         {makeFloatP("amount", 0.6f)}},
        {"post_grain", "Film Grain", NodeCategory::Picture,
         {{"col", PinType::Color}, {"amount", PinType::Float}},
         {{"col", PinType::Color}},
         {makeFloatP("amount", 0.06f)}},

        // ---- 3D ----
        {"shape3d", "3D Shape", NodeCategory::Shape3D,
         {{"size", PinType::Float}, {"height", PinType::Float}, {"detail", PinType::Float}, {"material", PinType::Material}},
         {{"shape", PinType::Shape}},
         {makeStrP("shape", "sphere"), makeFloatP("size", 0.5f), makeFloatP("height", 1.0f), makeFloatP("detail", 0.15f)}},
        {"flat3d", "Extruded Shape", NodeCategory::Shape3D,
         {{"size", PinType::Float}, {"corners", PinType::Float}, {"depth", PinType::Float}, {"material", PinType::Material}},
         {{"shape", PinType::Shape}},
         {makeStrP("shape", "star"), makeFloatP("size", 0.6f), makeFloatP("corners", 5.0f), makeFloatP("depth", 0.3f)}},
        {"material3d", "3D Material", NodeCategory::Shape3D, {},
         {{"material", PinType::Material}},
         {makeStrP("style", "pbr"), makeColorP("color", 0.22f, 0.85f, 0.78f), makeFloatP("glow", 0.0f),
          makeFloatP("roughness", 0.42f), makeFloatP("metallic", 0.15f)}},
        {"combine3d", "Combine Shapes", NodeCategory::Shape3D,
         {{"a", PinType::Shape}, {"b", PinType::Shape}, {"c", PinType::Shape}, {"smooth", PinType::Float}},
         {{"shape", PinType::Shape}},
         {makeStrP("how", "smooth_union"), makeFloatP("smooth", 0.2f)}},
        {"transform3d", "Move, Turn, Scale", NodeCategory::Shape3D,
         {{"shape", PinType::Shape}, {"x", PinType::Float}, {"y", PinType::Float}, {"z", PinType::Float},
          {"turn_x", PinType::Float}, {"turn_y", PinType::Float}, {"turn_z", PinType::Float}, {"scale", PinType::Float}},
         {{"shape", PinType::Shape}},
         {makeFloatP("x", 0.0f), makeFloatP("y", 0.0f), makeFloatP("z", 0.0f),
          makeFloatP("turn_x", 0.0f), makeFloatP("turn_y", 0.0f), makeFloatP("turn_z", 0.0f), makeFloatP("scale", 1.0f)}},
        {"deform3d", "Deform Shape", NodeCategory::Shape3D,
         {{"shape", PinType::Shape}, {"amount", PinType::Float}, {"detail", PinType::Float}},
         {{"shape", PinType::Shape}},
         {makeStrP("how", "noise"), makeFloatP("amount", 0.1f), makeFloatP("detail", 5.0f)}},
        {"repeat3d", "Repeat Shape", NodeCategory::Shape3D,
         {{"shape", PinType::Shape}, {"every_x", PinType::Float}, {"every_y", PinType::Float}, {"every_z", PinType::Float}},
         {{"shape", PinType::Shape}},
         {makeFloatP("every_x", 2.0f), makeFloatP("every_y", 0.0f), makeFloatP("every_z", 2.0f)}},

        // ---- Output ----
        {"output_object", "3D Output", NodeCategory::Output,
         {{"shape", PinType::Shape}}, {}, {}},
        {"output_draw", "Draw Output", NodeCategory::Output,
         {{"color", PinType::Color}, {"alpha", PinType::Float}}, {}, {}},
        {"output_post", "Post Output", NodeCategory::Output,
         {{"color", PinType::Color}, {"alpha", PinType::Float}}, {}, {}},
    };
    return kDefs;
}

const NodeDef* findVisualNodeDef(std::string_view type_id) {
    for (const auto& d : allVisualNodeDefs()) {
        if (d.type_id == type_id) return &d;
    }
    return nullptr;
}

std::span<const char* const> visualParamChoices(std::string_view type_id, std::string_view param) noexcept {
    struct Choices { std::string_view type, param; std::vector<const char*> names; };
    static const std::vector<Choices> kChoices = {
        {"math", "op", {"add", "sub", "mul", "div", "pow", "min", "max", "mod"}},
        {"trig", "op", {"sin01", "sin", "cos", "fract", "abs"}},
        {"noise", "mode", {"fbm", "noise", "voronoi"}},
        {"sdf_shape", "shape", {"ring", "circle", "box"}},
        {"audio_band", "band", {"level", "bass", "mid", "high", "beat"}},
        {"blend", "mode", {"screen", "add", "multiply", "overlay", "lighten", "normal"}},
        {"tonemap", "mode", {"aces", "reinhard"}},
        {"shape3d", "shape", {"sphere", "box", "cylinder", "cone", "capsule", "torus", "octahedron", "hex_prism", "link"}},
        {"flat3d", "shape", {"star", "polygon", "circle", "rect"}},
        {"material3d", "style", {"pbr", "toon", "emissive", "glass", "matte", "metal"}},
        {"combine3d", "how", {"smooth_union", "union", "subtract", "smooth_subtract", "intersect", "smooth_intersect"}},
        {"deform3d", "how", {"noise", "displace", "twist", "bend"}},
    };
    for (const auto& c : kChoices) if (c.type == type_id && c.param == param) return c.names;
    return {};
}

const char* nodeCategoryName(NodeCategory cat) noexcept {
    switch (cat) {
        case NodeCategory::Input:   return "Input";
        case NodeCategory::Math:    return "Math";
        case NodeCategory::Pattern: return "Pattern / SDF";
        case NodeCategory::Color:   return "Color";
        case NodeCategory::Output:  return "Output";
        case NodeCategory::Music:   return "Music";
        case NodeCategory::Coords:  return "Coordinates";
        case NodeCategory::Picture: return "Picture (post)";
        case NodeCategory::Shape3D: return "3D";
        default:                    return "Other";
    }
}

const char* pinTypeName(PinType t) noexcept {
    switch (t) {
        case PinType::Float: return "float";
        case PinType::Vec2:  return "vec2";
        case PinType::Color: return "color";
        case PinType::Shape: return "3D shape";
        case PinType::Material: return "material";
        default:             return "any";
    }
}

bool visualPinsCompatible(PinType from, PinType to) noexcept {
    return from == to;
}

bool visualGraphWouldCreateCycle(const VisualGraphDoc& doc, std::uint32_t from_node, std::uint32_t to_node) {
    if (from_node == to_node) return true;
    // Check if `from_node` is reachable going forward from `to_node`.
    std::vector<std::uint32_t> stack{to_node};
    std::unordered_set<std::uint32_t> visited;
    while (!stack.empty()) {
        const std::uint32_t cur = stack.back();
        stack.pop_back();
        if (cur == from_node) return true;
        if (!visited.insert(cur).second) continue;
        for (const auto& lk : doc.links) {
            if (lk.from_node == cur) stack.push_back(lk.to_node);
        }
    }
    return false;
}

GraphNode makeVisualNode(std::uint32_t id, std::string_view type_id, float x, float y) {
    GraphNode n;
    n.id = id;
    n.type_id = std::string(type_id);
    n.x = x;
    n.y = y;
    if (const NodeDef* def = findVisualNodeDef(type_id)) {
        n.params = def->default_params;
    }
    return n;
}

std::uint32_t nextVisualNodeId(const VisualGraphDoc& doc) noexcept {
    std::uint32_t m = 0u;
    for (const auto& n : doc.nodes) m = std::max(m, n.id);
    return m + 1u;
}

std::uint32_t nextVisualLinkId(const VisualGraphDoc& doc) noexcept {
    std::uint32_t m = 0u;
    for (const auto& lk : doc.links) m = std::max(m, lk.id);
    return m + 1u;
}

namespace {

/// The music, coordinates, color and picture nodes. False if the node is none of them.
template <typename In>
bool emitMoreNodes(std::ostringstream& os, const GraphNode& n, In in) {
    const std::string& t = n.type_id;
    const auto v = [&](const char* name) { return pinVar(n.id, name); };
    const auto let = [&](const char* name, const char* type, const std::string& expr) {
        os << "    let " << v(name) << ": " << type << " = " << expr << "\n";
    };
    const auto own = [&](const char* name, float fallback) { return fmtFloat(paramFloat(n, name, fallback)); };

    if (t == "audio_band") {
        std::string band = paramStr(n, "band", "bass");
        if (band == "level" || (band != "bass" && band != "mid" && band != "high" && band != "beat")) band = "audio_level";
        let("val", "float", "clamp((" + band + " - " + own("floor", 0.05f) + ") * " + own("gain", 1.5f) + ", 0.0, 1.0)");
    } else if (t == "beat_pulse") {
        const std::string strength = in(0u, "1.0"), decay = in(1u, "2.0");
        let("pulse", "float", "pow(clamp(beat, 0.0, 1.0), max(" + decay + ", 0.01)) * " + strength);
        let("scale", "float", "1.0 + " + v("pulse") + " * 0.25");
    } else if (t == "bpm_clock") {
        const float bar = std::max(1.0f, paramFloat(n, "beats_per_bar", 4.0f));
        let("beats", "float", "time * (" + in(0u, "120.0") + ") / 60.0");
        let("phase", "float", "fract(" + v("beats") + ")");
        let("pulse", "float", "exp(-4.0 * " + v("phase") + ")");
        let("bar", "float", "fract(" + v("beats") + " / " + fmtFloat(bar) + ")");
    } else if (t == "remap") {
        const std::string x = in(0u, "0.5"), a = in(1u, "0.0"), b = in(2u, "1.0"), c = in(3u, "0.0"), d = in(4u, "1.0");
        let("span", "float", b + " - (" + a + ")");
        let("part", "float", "(" + x + " - (" + a + ")) / (abs(" + v("span") + ") < 0.0001 ? 0.0001 : " + v("span") + ")");
        let("out", "float", "mix(" + c + ", " + d + ", clamp(" + v("part") + ", 0.0, 1.0))");
    } else if (t == "mix_float") {
        let("out", "float", "mix(" + in(0u, "0.0") + ", " + in(1u, "1.0") + ", " + in(2u, "0.5") + ")");
    } else if (t == "uv_polar") {
        let("in", "vec2", in(0u, "(uv - vec2(0.5, 0.5)) * 2.0"));
        let("angle", "float", "atan(" + v("in") + ".y, " + v("in") + ".x + 0.000001)");
        let("radius", "float", "length(" + v("in") + ")");
        let("polar", "vec2", "vec2(" + v("angle") + " / 6.2831853 + 0.5, " + v("radius") + ")");
    } else if (t == "uv_tile") {
        let("in", "vec2", in(0u, "uv") + " * vec2(" + in(1u, "4.0") + ", " + in(2u, "4.0") + ")");
        let("uv", "vec2", "fract(" + v("in") + ")");
        let("cell", "vec2", "floor(" + v("in") + ")");
        let("random", "float", "hash(" + v("cell") + ")");
    } else if (t == "uv_rotate") {
        const std::string mid = own("around", 0.5f);
        let("in", "vec2", in(0u, "uv") + " - vec2(" + mid + ", " + mid + ")");
        let("ang", "float", "(" + in(1u, "45.0") + ") * 0.0174532925");
        let("uv", "vec2", "vec2(" + v("in") + ".x * cos(" + v("ang") + ") - " + v("in") + ".y * sin(" + v("ang") + "), " +
                          v("in") + ".x * sin(" + v("ang") + ") + " + v("in") + ".y * cos(" + v("ang") + ")) + vec2(" + mid + ", " + mid + ")");
    } else if (t == "uv_zoom") {
        const std::string mid = own("around", 0.5f);
        let("uv", "vec2", "(" + in(0u, "uv") + " - vec2(" + mid + ", " + mid + ")) / max(" + in(1u, "1.5") + ", 0.001) + vec2(" + mid + ", " + mid + ")");
    } else if (t == "uv_warp") {
        let("in", "vec2", in(0u, "uv"));
        let("at", "vec2", v("in") + " * (" + in(2u, "3.0") + ") + vec2(" + in(3u, "time") + " * 0.2, 0.0)");
        let("uv", "vec2", v("in") + " + (vec2(fbm(" + v("at") + "), fbm(" + v("at") + " + vec2(5.2, 1.3))) - vec2(0.5, 0.5)) * (" + in(1u, "0.15") + ")");
    } else if (t == "uv_kaleido") {
        let("in", "vec2", in(0u, "(uv - vec2(0.5, 0.5)) * 2.0"));
        let("slice", "float", "6.2831853 / max(floor(" + in(1u, "6.0") + "), 1.0)");
        let("ang", "float", "atan(" + v("in") + ".y, " + v("in") + ".x + 0.000001) + (" + in(2u, "0.0") + ") * 0.0174532925");
        let("fold", "float", "abs(mod(" + v("ang") + ", " + v("slice") + ") - " + v("slice") + " * 0.5)");
        let("p", "vec2", "vec2(cos(" + v("fold") + "), sin(" + v("fold") + ")) * length(" + v("in") + ")");
    } else if (t == "uv_pixelate") {
        let("n", "vec2", "vec2(max(" + in(1u, "64.0") + ", 1.0), max(" + in(1u, "64.0") + " * resolution.y / max(resolution.x, 1.0), 1.0))");
        let("uv", "vec2", "(floor(" + in(0u, "uv") + " * " + v("n") + ") + vec2(0.5, 0.5)) / " + v("n"));
    } else if (t == "stripes") {
        let("in", "vec2", in(0u, "uv"));
        let("wave", "float", "abs(fract(" + v("in") + ".x * (" + in(1u, "10.0") + ") + " + in(2u, "0.0") + ") * 2.0 - 1.0)");
        const std::string soft = fmtFloat(std::clamp(paramFloat(n, "softness", 0.1f), 0.001f, 0.5f));
        let("val", "float", "smoothstep(0.5 - " + soft + ", 0.5 + " + soft + ", " + v("wave") + ")");
    } else if (t == "checker") {
        let("at", "vec2", "floor(" + in(0u, "uv") + " * (" + in(1u, "8.0") + "))");
        let("val", "float", "mod(" + v("at") + ".x + " + v("at") + ".y, 2.0)");
    } else if (t == "glow") {
        let("val", "float", "min((" + in(1u, "0.06") + ") / max(abs(" + in(0u, "0.1") + "), 0.001) * (" + in(2u, "1.0") + "), 4.0)");
    } else if (t == "ramp") {
        const std::string mid = fmtFloat(std::clamp(paramFloat(n, "center", 0.5f), 0.01f, 0.99f));
        const auto color = [&](const char* name) { return fmtHex(paramColor(n, name, {1.0f, 1.0f, 1.0f, 1.0f})); };
        let("x", "float", "clamp(" + in(0u, "uv.x") + ", 0.0, 1.0)");
        let("first", "vec4", "mix(" + color("low") + ", " + color("middle") + ", clamp(" + v("x") + " / " + mid + ", 0.0, 1.0))");
        let("col", "vec4", "mix(" + v("first") + ", " + color("high") + ", clamp((" + v("x") + " - " + mid + ") / (1.0 - " + mid + "), 0.0, 1.0))");
    } else if (t == "blend") {
        let("base", "vec4", in(0u, "#0B0C0FFF"));
        let("top", "vec4", in(1u, "#38D9C8FF"));
        const std::string a = v("base"), b = v("top"), mode = paramStr(n, "mode", "screen");
        std::string both = b;
        if (mode == "add")           both = a + " + " + b;
        else if (mode == "multiply") both = a + " * " + b;
        else if (mode == "overlay")  both = "mix(2.0 * " + a + " * " + b + ", vec4(1.0, 1.0, 1.0, 1.0) - 2.0 * (vec4(1.0, 1.0, 1.0, 1.0) - " + a +
                                            ") * (vec4(1.0, 1.0, 1.0, 1.0) - " + b + "), step(vec4(0.5, 0.5, 0.5, 0.5), " + a + "))";
        else if (mode == "lighten")  both = "max(" + a + ", " + b + ")";
        else if (mode == "screen")   both = a + " + " + b + " - " + a + " * " + b;
        let("both", "vec4", both);
        let("col", "vec4", "with_alpha(mix(" + a + ", " + v("both") + ", clamp(" + in(2u, "1.0") + ", 0.0, 1.0)), " + a + ".a)");
    } else if (t == "adjust") {
        let("in", "vec4", in(0u, "#38D9C8FF"));
        let("gray", "float", "dot(" + v("in") + ".rgb, vec3(0.2126, 0.7152, 0.0722))");
        let("sat", "vec4", "mix(vec4(" + v("gray") + ", " + v("gray") + ", " + v("gray") + ", 1.0), " + v("in") + ", " + in(3u, "1.0") + ")");
        let("con", "vec4", "(" + v("sat") + " - vec4(0.5, 0.5, 0.5, 0.5)) * (" + in(2u, "1.0") + ") + vec4(0.5, 0.5, 0.5, 0.5)");
        let("col", "vec4", "with_alpha(clamp(" + v("con") + " * (" + in(1u, "1.0") + "), 0.0, 1.0), " + v("in") + ".a)");
    } else if (t == "posterize") {
        let("in", "vec4", in(0u, "#38D9C8FF"));
        let("n", "float", "max(floor(" + in(1u, "5.0") + ") - 1.0, 1.0)");
        let("col", "vec4", "with_alpha(floor(" + v("in") + " * " + v("n") + " + vec4(0.5, 0.5, 0.5, 0.5)) / " + v("n") + ", " + v("in") + ".a)");
    } else if (t == "tonemap") {
        let("in", "vec4", in(0u, "#38D9C8FF"));
        let("x", "vec4", "max(" + v("in") + " * (" + in(1u, "1.0") + "), 0.0)");
        const std::string x = v("x");
        let("col", "vec4", paramStr(n, "mode", "aces") == "reinhard"
            ? "with_alpha(" + x + " / (" + x + " + 1.0), " + v("in") + ".a)"
            : "with_alpha(clamp((" + x + " * (2.51 * " + x + " + 0.03)) / (" + x + " * (2.43 * " + x + " + 0.59) + 0.14), 0.0, 1.0), " + v("in") + ".a)");
    } else if (t == "color_split") {
        let("in", "vec4", in(0u, "#38D9C8FF"));
        let("r", "float", v("in") + ".r");
        let("g", "float", v("in") + ".g");
        let("b", "float", v("in") + ".b");
        let("light", "float", "dot(" + v("in") + ".rgb, vec3(0.2126, 0.7152, 0.0722))");
    } else if (t == "post_blur") {
        // Two rings of samples, the inner one counting more.
        let("at", "vec2", in(0u, "uv"));
        let("d", "vec2", "vec2(" + in(1u, "6.0") + ", " + in(1u, "6.0") + ") / max(resolution, vec2(1.0, 1.0))");
        std::string sum = "sample(" + v("at") + ") * 4.0";
        for (int i = 0; i < 8; ++i) {
            const double a = i * 0.785398163;
            const std::string dir = "vec2(" + fmtFloat(static_cast<float>(std::cos(a))) + ", " + fmtFloat(static_cast<float>(std::sin(a))) + ")";
            sum += " + sample(" + v("at") + " + " + v("d") + " * " + dir + " * 0.5) * 2.0 + sample(" + v("at") + " + " + v("d") + " * " + dir + ")";
        }
        let("col", "vec4", "(" + sum + ") / 28.0");
    } else if (t == "post_edge") {
        let("at", "vec2", in(0u, "uv"));
        let("d", "vec2", "vec2(1.0, 1.0) / max(resolution, vec2(1.0, 1.0))");
        let("dx", "vec4", "sample(" + v("at") + " + vec2(" + v("d") + ".x, 0.0)) - sample(" + v("at") + " - vec2(" + v("d") + ".x, 0.0))");
        let("dy", "vec4", "sample(" + v("at") + " + vec2(0.0, " + v("d") + ".y)) - sample(" + v("at") + " - vec2(0.0, " + v("d") + ".y))");
        let("edge", "float", "clamp((length(" + v("dx") + ".rgb) + length(" + v("dy") + ".rgb)) * (" + in(1u, "2.0") + "), 0.0, 1.0)");
    } else if (t == "post_chroma") {
        let("at", "vec2", in(0u, "uv"));
        let("d", "vec2", "(" + v("at") + " - vec2(0.5, 0.5)) * (" + in(1u, "0.01") + ") * 2.0");
        let("mid", "vec4", "sample(" + v("at") + ")");
        let("col", "vec4", "vec4(sample(" + v("at") + " + " + v("d") + ").r, " + v("mid") + ".g, sample(" + v("at") + " - " + v("d") + ").b, " + v("mid") + ".a)");
    } else if (t == "post_vignette") {
        let("in", "vec4", in(0u, "sample(uv)"));
        let("dark", "float", "1.0 - smoothstep(0.35, 0.85, length(uv - vec2(0.5, 0.5))) * clamp(" + in(1u, "0.6") + ", 0.0, 1.0)");
        let("col", "vec4", "with_alpha(" + v("in") + " * " + v("dark") + ", " + v("in") + ".a)");
    } else if (t == "post_grain") {
        let("in", "vec4", in(0u, "sample(uv)"));
        let("g", "float", "(hash(floor(uv * resolution) + vec2(fract(time) * 91.7, fract(time * 1.7) * 53.1)) - 0.5) * (" + in(1u, "0.06") + ")");
        let("col", "vec4", "with_alpha(clamp(" + v("in") + " + vec4(" + v("g") + ", " + v("g") + ", " + v("g") + ", 0.0), 0.0, 1.0), " + v("in") + ".a)");
    } else {
        return false;
    }
    return true;
}

} // namespace

VisualGraphCompileResult compileVisualGraphToMsObj(VisualGraphDoc& doc) {
    VisualGraphCompileResult res;
    const GraphNode* out = nullptr;
    for (const auto& n : doc.nodes) if (n.type_id == "output_object") { out = &n; break; }
    if (!out) { res.error = "The graph has no 3D Output."; return res; }
    doc.graph_kind = "sdf3d";

    std::string materials;
    std::unordered_set<std::uint32_t> made;
    std::size_t written = 0u;       // a shape that is used several times is written several times
    int depth = 0;

    const auto source = [&](const GraphNode& node, std::uint32_t pin, std::uint32_t& out_pin) -> const GraphNode* {
        const GraphLink* lk = findInputLink(doc, node.id, pin);
        if (!lk) return nullptr;
        out_pin = lk->from_pin;
        return findNodeById(doc, lk->from_node);
    };

    // A number as an expression, since 3D files have no variables.
    const auto number = [&](auto& self, const GraphNode& node, std::uint32_t pin, const char* fallback) -> std::string {
        std::uint32_t from_pin = 0u;
        const NodeDef* def = findVisualNodeDef(node.type_id);
        const GraphNode* src = source(node, pin, from_pin);
        if (!src) return def && pin < def->inputs.size() ? ownInput(node, def->inputs[pin].name, fallback) : fallback;
        if (!res.error.empty()) return "0.0";
        if (++depth > 64 || ++written > 20000u) { res.error = "The graph is too deep."; return "0.0"; }
        const auto in = [&](std::uint32_t p, const char* f) { return self(self, *src, p, f); };
        const std::string& t = src->type_id;
        std::string e;
        if (t == "float_const") e = fmtFloat(paramFloat(*src, "value", 1.0f));
        else if (t == "time") e = from_pin == 0u ? "time" : "(sin(time) * 0.5 + 0.5)";
        else if (t == "audio") e = std::array<const char*, 5>{"audio", "bass", "mid", "high", "beat"}[std::min(from_pin, 4u)];
        else if (t == "audio_band") {
            std::string band = paramStr(*src, "band", "bass");
            if (band == "level") band = "audio";
            e = "clamp((" + band + " - " + fmtFloat(paramFloat(*src, "floor", 0.05f)) + ") * " + fmtFloat(paramFloat(*src, "gain", 1.5f)) + ", 0.0, 1.0)";
        } else if (t == "beat_pulse") {
            e = "(pow(clamp(beat, 0.0, 1.0), max(" + in(1u, "2.0") + ", 0.01)) * " + in(0u, "1.0") + ")";
            if (from_pin == 1u) e = "(1.0 + " + e + " * 0.25)";
        } else if (t == "bpm_clock") {
            const std::string beats = "(time * (" + in(0u, "120.0") + ") / 60.0)";
            e = from_pin == 0u ? beats : from_pin == 1u ? "fract(" + beats + ")" : from_pin == 2u ? "exp(-4.0 * fract(" + beats + "))"
              : "fract(" + beats + " / " + fmtFloat(std::max(1.0f, paramFloat(*src, "beats_per_bar", 4.0f))) + ")";
        } else if (t == "math") {
            const std::string a = in(0u, "0.0"), b = in(1u, "1.0"), op = paramStr(*src, "op", "mul");
            e = op == "add" ? "(" + a + " + " + b + ")" : op == "sub" ? "(" + a + " - " + b + ")"
              : op == "div" ? "(" + a + " / max(" + b + ", 0.0001))" : op == "pow" ? "pow(max(" + a + ", 0.0), " + b + ")"
              : op == "min" || op == "max" ? op + "(" + a + ", " + b + ")" : op == "mod" ? "mod(" + a + ", max(" + b + ", 0.0001))"
              : "(" + a + " * " + b + ")";
        } else if (t == "trig") {
            const std::string arg = "(" + in(0u, "time") + " * " + in(1u, "1.0") + " + " + in(2u, "0.0") + ")", op = paramStr(*src, "op", "sin01");
            e = op == "sin" || op == "cos" || op == "fract" || op == "abs" ? op + arg : "(sin" + arg + " * 0.5 + 0.5)";
        } else if (t == "smoothstep") e = "smoothstep(" + in(0u, "0.0") + ", " + in(1u, "1.0") + ", " + in(2u, "0.5") + ")";
        else if (t == "mix_float") e = "mix(" + in(0u, "0.0") + ", " + in(1u, "1.0") + ", " + in(2u, "0.5") + ")";
        else if (t == "remap") {
            const std::string a = in(1u, "0.0");
            e = "mix(" + in(3u, "0.0") + ", " + in(4u, "1.0") + ", clamp((" + in(0u, "0.5") + " - (" + a + ")) / (" + in(2u, "1.0") + " - (" + a + ") + 0.00001), 0.0, 1.0))";
        } else {
            const NodeDef* sdef = findVisualNodeDef(t);
            res.error = std::string("\"") + (sdef ? sdef->title : t.c_str()) + "\" works on pixels and cannot be used in a 3D graph.";
        }
        --depth;
        if (e.size() > 4000u) { res.error = "The graph is too deep."; e.clear(); }
        return e;
    };
    const auto material = [&](const GraphNode& node, std::uint32_t pin) -> std::string {
        std::uint32_t from_pin = 0u;
        const GraphNode* src = source(node, pin, from_pin);
        if (!src || src->type_id != "material3d") return {};
        const std::string name = "m" + std::to_string(src->id);
        if (made.insert(src->id).second) {
            auto color = paramColor(*src, "color", {0.22f, 0.85f, 0.78f, 1.0f});
            color[3] = 1.0f;
            materials += "  material " + name + " { color: " + fmtHex(color).substr(0u, 7u) + ", style: " + paramStr(*src, "style", "pbr") +
                         ", glow: " + fmtFloat(paramFloat(*src, "glow", 0.0f)) + ", roughness: " + fmtFloat(paramFloat(*src, "roughness", 0.42f)) +
                         ", metallic: " + fmtFloat(paramFloat(*src, "metallic", 0.15f)) + " }\n";
        }
        return ", mat: " + name;
    };
    const auto shape = [&](auto& self, const GraphNode& node, std::uint32_t pin, const std::string& indent) -> std::string {
        std::uint32_t from_pin = 0u;
        const GraphNode* src = source(node, pin, from_pin);
        if (!src || !res.error.empty()) return {};
        if (++depth > 40 || ++written > 400u) { res.error = "The graph is too deep or uses a shape too many times."; return {}; }
        const std::string inner = indent + "  ";
        const std::string& t = src->type_id;
        const auto num = [&](std::uint32_t p, const char* f) { return number(number, *src, p, f); };
        const auto wrap = [&](const std::string& head, const std::string& body) { return body.empty() ? std::string{} : indent + head + " {\n" + body + indent + "}\n"; };
        std::string s;
        if (t == "shape3d") {
            const std::string kind = paramStr(*src, "shape", "sphere"), r = num(0u, "0.5"), h = num(1u, "1.0"), d = num(2u, "0.15"), m = material(*src, 3u);
            const std::string wide = "(" + r + ") * 2.0";
            s = kind == "box" ? "rounded_box(size: (" + wide + ", " + h + ", " + wide + "), round: " + d + m + ")"
              : kind == "cylinder" || kind == "cone" || kind == "capsule" || kind == "hex_prism" ? kind + "(r: " + r + ", h: " + h + m + ")"
              : kind == "torus" ? "torus(major: " + r + ", minor: " + d + m + ")"
              : kind == "link" ? "link(length: " + h + ", major: " + r + ", minor: " + d + m + ")"
              : kind == "octahedron" ? "octahedron(r: " + r + m + ")" : "sphere(r: " + r + m + ")";
            s = indent + s + "\n";
        } else if (t == "flat3d") {
            const std::string kind = paramStr(*src, "shape", "star"), r = num(0u, "0.6"), c = num(1u, "5.0"), h = num(2u, "0.3"), m = material(*src, 3u);
            s = kind == "circle" ? "circle(r: " + r + m + ")" : kind == "rect" ? "rect(w: (" + r + ") * 2.0, h: " + r + m + ")"
              : kind == "polygon" ? "polygon(r: " + r + ", sides: " + c + m + ")" : "star(r: " + r + ", points: " + c + ", inner: 0.45" + m + ")";
            s = indent + "extrude(h: " + h + ") { " + s + " }\n";
        } else if (t == "combine3d") {
            const std::string how = paramStr(*src, "how", "smooth_union");
            const std::string parts = self(self, *src, 0u, inner) + self(self, *src, 1u, inner) + self(self, *src, 2u, inner);
            s = wrap(how.rfind("smooth", 0) == 0 ? how + "(k: " + num(3u, "0.2") + ")" : how, parts);
        } else if (t == "transform3d") {
            const std::string body = self(self, *src, 0u, inner + "    ");
            if (!body.empty())
                s = indent + "translate(pos: (" + num(1u, "0.0") + ", " + num(2u, "0.0") + ", " + num(3u, "0.0") + ")) {\n" +
                    inner + "rotate(rot: (" + num(4u, "0.0") + ", " + num(5u, "0.0") + ", " + num(6u, "0.0") + ")) {\n" +
                    inner + "  scale(s: " + num(7u, "1.0") + ") {\n" + body + inner + "  }\n" + inner + "}\n" + indent + "}\n";
        } else if (t == "deform3d") {
            const std::string how = paramStr(*src, "how", "noise"), a = num(1u, "0.1");
            s = wrap(how == "twist" || how == "bend" ? how + "(k: " + a + ")" : how + "(amp: " + a + ", freq: " + num(2u, "5.0") + ")", self(self, *src, 0u, inner));
        } else if (t == "repeat3d") {
            s = wrap("repeat(period: (" + num(1u, "2.0") + ", " + num(2u, "0.0") + ", " + num(3u, "2.0") + "))", self(self, *src, 0u, inner));
        }
        --depth;
        return s;
    };

    const std::string body = shape(shape, *out, 0u, "  ");
    if (!res.error.empty()) return res;
    if (body.empty()) { res.error = "Connect a shape to the 3D Output."; return res; }
    res.mssl = "// Generated from Melovio Visual Graph (.msvsm)\nobject \"" + (doc.name.empty() ? std::string("visual_object") : doc.name) + "\" {\n" + materials + body + "}\n";
    doc.compiled_mssl = res.mssl;
    res.ok = true;
    return res;
}

VisualGraphCompileResult compileVisualGraphToMssl(VisualGraphDoc& doc) {
    VisualGraphCompileResult res;

    for (const auto& n : doc.nodes)
        if (n.type_id == "output_object") return compileVisualGraphToMsObj(doc);

    // Locate output node (prefer output_draw or output_post matching doc.graph_kind)
    const GraphNode* out_node = nullptr;
    for (const auto& n : doc.nodes) {
        if (n.type_id == "output_draw" || n.type_id == "output_post") {
            if (!out_node) out_node = &n;
            if ((doc.graph_kind == "shader_post" && n.type_id == "output_post") ||
                (doc.graph_kind != "shader_post" && n.type_id == "output_draw")) {
                out_node = &n;
                break;
            }
        }
    }
    if (!out_node) {
        res.error = "Visual graph has no Output node (add Draw Output or Post Output).";
        return res;
    }

    const bool is_post = (out_node->type_id == "output_post");
    doc.graph_kind = is_post ? "shader_post" : "shader_draw";

    // Topological DFS from output node with cycle detection
    std::vector<const GraphNode*> order;
    std::unordered_map<std::uint32_t, int> state; // 0=unvisited, 1=visiting, 2=done
    bool has_cycle = false;

    auto visit = [&](auto& self, std::uint32_t nid) -> void {
        if (has_cycle) return;
        const int st = state[nid];
        if (st == 2) return;
        if (st == 1) { has_cycle = true; return; }
        const GraphNode* node = findNodeById(doc, nid);
        if (!node) return;
        state[nid] = 1;
        if (const NodeDef* def = findVisualNodeDef(node->type_id)) {
            for (std::uint32_t pi = 0u; pi < static_cast<std::uint32_t>(def->inputs.size()); ++pi) {
                if (const GraphLink* lk = findInputLink(doc, nid, pi)) {
                    self(self, lk->from_node);
                }
            }
        }
        state[nid] = 2;
        order.push_back(node);
    };
    visit(visit, out_node->id);
    if (has_cycle) {
        res.error = "Cycle detected in visual node graph.";
        return res;
    }

    auto readIn = [&](const GraphNode& node, std::uint32_t pin_idx, const char* fallback) -> std::string {
        const GraphLink* lk = findInputLink(doc, node.id, pin_idx);
        const NodeDef* own = findVisualNodeDef(node.type_id);
        if (!lk) return own && pin_idx < own->inputs.size() ? ownInput(node, own->inputs[pin_idx].name, fallback) : fallback;
        const GraphNode* src = findNodeById(doc, lk->from_node);
        if (!src) return fallback;
        const NodeDef* sdef = findVisualNodeDef(src->type_id);
        return nodeOutExpr(src->id, lk->from_pin, sdef);
    };

    // Gather exported params & colors from reachable constant nodes (respect slot caps: 16 draw / 4 post params, 8 colors)
    std::ostringstream decls;
    std::unordered_map<std::uint32_t, std::string> exported_param_names;
    std::unordered_map<std::uint32_t, std::string> exported_color_names;
    std::unordered_set<std::string> used_names;
    int param_count = 0;
    const int max_params = is_post ? 4 : 16;
    int color_count = 0;

    for (const GraphNode* n : order) {
        if (n->type_id == "float_const" && param_count < max_params) {
            std::string pname = sanitizeIdent(paramStr(*n, "name", ""));
            if (!pname.empty() && used_names.insert(pname).second) {
                decls << "  param " << pname << ": " << fmtFloat(paramFloat(*n, "value", 1.0f));
                // The Inspector makes a slider of it.
                const float low = paramFloat(*n, "min", 0.0f), high = paramFloat(*n, "max", 0.0f);
                if (high > low) decls << " // " << fmtFloat(low) << ".." << fmtFloat(high);
                decls << "\n";
                exported_param_names[n->id] = pname;
                ++param_count;
            }
        } else if (n->type_id == "color_const" && color_count < 8) {
            std::string cname = sanitizeIdent(paramStr(*n, "name", ""));
            if (!cname.empty() && used_names.insert(cname).second) {
                decls << "  color " << cname << ": " << fmtHex(paramColor(*n, "rgba", {0.22f, 0.85f, 0.78f, 1.0f})) << "\n";
                exported_color_names[n->id] = cname;
                ++color_count;
            }
        }
    }

    // Emit MASL-style .mssl
    std::ostringstream mssl;
    mssl << "// Generated from Melovio Visual Graph (.msvsm · Cask v1)\n";
    mssl << "shader \"" << (doc.name.empty() ? "visual_shader" : doc.name) << "\" ("
         << (is_post ? "post" : "draw") << ") {\n";
    mssl << decls.str();
    if (!decls.str().empty()) mssl << "\n";
    mssl << "  pixel {\n";

    for (const GraphNode* n : order) {
        const std::uint32_t id = n->id;
        const std::string& t = n->type_id;

        if (t == "uv") {
            mssl << "    let " << pinVar(id, "uv") << ": vec2 = uv\n";
            mssl << "    let " << pinVar(id, "centered") << ": vec2 = (uv - vec2(0.5, 0.5)) * 2.0\n";
        } else if (t == "time") {
            mssl << "    let " << pinVar(id, "time") << ": float = time\n";
            mssl << "    let " << pinVar(id, "sin_t") << ": float = sin(time) * 0.5 + 0.5\n";
        } else if (t == "audio") {
            mssl << "    let " << pinVar(id, "level") << ": float = audio_level\n";
            mssl << "    let " << pinVar(id, "bass") << ": float = bass\n";
            mssl << "    let " << pinVar(id, "mid") << ": float = mid\n";
            mssl << "    let " << pinVar(id, "high") << ": float = high\n";
            mssl << "    let " << pinVar(id, "beat") << ": float = beat\n";
        } else if (t == "float_const") {
            auto eit = exported_param_names.find(id);
            const std::string rhs = (eit != exported_param_names.end())
                ? eit->second
                : fmtFloat(paramFloat(*n, "value", 1.0f));
            mssl << "    let " << pinVar(id, "val") << ": float = " << rhs << "\n";
        } else if (t == "color_const") {
            auto eit = exported_color_names.find(id);
            const std::string rhs = (eit != exported_color_names.end())
                ? eit->second
                : fmtHex(paramColor(*n, "rgba", {0.22f, 0.85f, 0.78f, 1.0f}));
            mssl << "    let " << pinVar(id, "col") << ": vec4 = " << rhs << "\n";
        } else if (t == "sample_post") {
            const std::string in_uv = readIn(*n, 0u, "uv");
            mssl << "    let " << pinVar(id, "col") << ": vec4 = sample(" << in_uv << ")\n";
            mssl << "    let " << pinVar(id, "alpha") << ": float = " << pinVar(id, "col") << ".a\n";
        } else if (t == "math") {
            const std::string a = readIn(*n, 0u, "0.0");
            const std::string b = readIn(*n, 1u, "1.0");
            const std::string op = paramStr(*n, "op", "mul");
            std::string expr;
            if (op == "add")      expr = "(" + a + " + " + b + ")";
            else if (op == "sub") expr = "(" + a + " - " + b + ")";
            else if (op == "div") expr = "(" + a + " / max(" + b + ", 0.0001))";
            else if (op == "pow") expr = "pow(max(" + a + ", 0.0), " + b + ")";
            else if (op == "min") expr = "min(" + a + ", " + b + ")";
            else if (op == "max") expr = "max(" + a + ", " + b + ")";
            else if (op == "mod") expr = "mod(" + a + ", max(" + b + ", 0.0001))";
            else                  expr = "(" + a + " * " + b + ")";
            mssl << "    let " << pinVar(id, "out") << ": float = " << expr << "\n";
        } else if (t == "trig") {
            const std::string x = readIn(*n, 0u, "time");
            const std::string freq = readIn(*n, 1u, "1.0");
            const std::string phase = readIn(*n, 2u, "0.0");
            const std::string arg = "(" + x + " * " + freq + " + " + phase + ")";
            const std::string op = paramStr(*n, "op", "sin01");
            std::string expr;
            if (op == "sin")        expr = "sin(" + arg + ")";
            else if (op == "cos")   expr = "cos(" + arg + ")";
            else if (op == "fract") expr = "fract(" + arg + ")";
            else if (op == "abs")   expr = "abs(" + arg + ")";
            else                    expr = "(sin(" + arg + ") * 0.5 + 0.5)";
            mssl << "    let " << pinVar(id, "out") << ": float = " << expr << "\n";
        } else if (t == "smoothstep") {
            const std::string e0 = readIn(*n, 0u, "0.0");
            const std::string e1 = readIn(*n, 1u, "1.0");
            const std::string x = readIn(*n, 2u, "0.5");
            mssl << "    let " << pinVar(id, "out") << ": float = smoothstep(" << e0 << ", " << e1 << ", " << x << ")\n";
        } else if (t == "vec2_split") {
            const std::string v = readIn(*n, 0u, "uv");
            mssl << "    let " << pinVar(id, "x") << ": float = " << v << ".x\n";
            mssl << "    let " << pinVar(id, "y") << ": float = " << v << ".y\n";
            mssl << "    let " << pinVar(id, "len") << ": float = length(" << v << ")\n";
        } else if (t == "vec2_make") {
            const std::string x = readIn(*n, 0u, "0.0");
            const std::string y = readIn(*n, 1u, "0.0");
            mssl << "    let " << pinVar(id, "v") << ": vec2 = vec2(" << x << ", " << y << ")\n";
        } else if (t == "noise") {
            const std::string p = readIn(*n, 0u, "uv");
            const std::string sc = readIn(*n, 1u, "6.0");
            const std::string mode = paramStr(*n, "mode", "fbm");
            const std::string fn = (mode == "noise" || mode == "voronoi") ? mode : "fbm";
            mssl << "    let " << pinVar(id, "val") << ": float = " << fn << "(" << p << " * " << sc << ")\n";
        } else if (t == "sdf_shape") {
            const std::string p = readIn(*n, 0u, "(uv - vec2(0.5, 0.5)) * 2.0");
            const std::string r = readIn(*n, 1u, "0.55");
            const std::string w = readIn(*n, 2u, "0.10");
            const std::string shape = paramStr(*n, "shape", "ring");
            std::string dist_expr;
            if (shape == "circle")   dist_expr = "sdf_circle(" + p + ", " + r + ")";
            else if (shape == "box") dist_expr = "sdf_box(" + p + ", vec2(" + r + ", " + r + "))";
            else                     dist_expr = "sdf_ring(" + p + ", " + r + ", " + w + ")";
            mssl << "    let " << pinVar(id, "dist") << ": float = " << dist_expr << "\n";
            mssl << "    let " << pinVar(id, "mask") << ": float = 1.0 - smoothstep(0.0, 0.02, " << pinVar(id, "dist") << ")\n";
        } else if (t == "mix_color") {
            const std::string a = readIn(*n, 0u, "#0B0C0FFF");
            const std::string b = readIn(*n, 1u, "#38D9C8FF");
            const std::string k = readIn(*n, 2u, "0.5");
            mssl << "    let " << pinVar(id, "col") << ": vec4 = mix(" << a << ", " << b << ", clamp(" << k << ", 0.0, 1.0))\n";
        } else if (t == "hsv_color") {
            const std::string h = readIn(*n, 0u, "0.5");
            const std::string s = readIn(*n, 1u, "0.8");
            const std::string v = readIn(*n, 2u, "0.95");
            mssl << "    let " << pinVar(id, "col") << ": vec4 = hsv(" << h << ", " << s << ", " << v << ")\n";
        } else if (emitMoreNodes(mssl, *n, [&](std::uint32_t pin, const char* fallback) { return readIn(*n, pin, fallback); })) {
            // one of the later packs
        } else if (t == "output_draw" || t == "output_post") {
            const std::string col = readIn(*n, 0u, is_post ? "sample(uv)" : "#0B0C0FFF");
            const bool has_alpha = (findInputLink(doc, id, 1u) != nullptr);
            if (has_alpha) {
                const std::string a = readIn(*n, 1u, "1.0");
                mssl << "    out with_alpha(" << col << ", clamp(" << a << ", 0.0, 1.0))\n";
            } else {
                mssl << "    out " << col << "\n";
            }
        }
    }

    mssl << "  }\n}\n";
    doc.compiled_mssl = mssl.str();
    res.ok = true;
    res.mssl = doc.compiled_mssl;
    return res;
}

VisualGraphDoc copyVisualNodes(const VisualGraphDoc& doc, const std::set<std::uint32_t>& ids) {
    VisualGraphDoc out;
    out.graph_kind = doc.graph_kind;
    std::unordered_set<std::uint32_t> taken;
    for (const auto& n : doc.nodes) {
        const NodeDef* def = findVisualNodeDef(n.type_id);
        if (!ids.count(n.id) || !def || def->category == NodeCategory::Output) continue;
        out.nodes.push_back(n);
        taken.insert(n.id);
    }
    for (const auto& lk : doc.links) if (taken.count(lk.from_node) && taken.count(lk.to_node)) out.links.push_back(lk);
    return out;
}

std::set<std::uint32_t> pasteVisualNodes(VisualGraphDoc& doc, const VisualGraphDoc& copied, float dx, float dy) {
    std::set<std::uint32_t> made;
    std::unordered_map<std::uint32_t, std::uint32_t> ids;
    std::unordered_set<std::string> names;      // a value can be exported under a name only once
    for (const auto& n : doc.nodes) if (const auto name = paramStr(n, "name", ""); !name.empty()) names.insert(name);
    for (GraphNode n : copied.nodes) {
        const std::uint32_t id = nextVisualNodeId(doc);
        ids[n.id] = id;
        n.id = id;
        n.x += dx;
        n.y += dy;
        for (auto& p : n.params) {
            if (p.name != "name" || p.str.empty()) continue;
            std::string stem = p.str;
            while (stem.size() > 1u && std::isdigit(static_cast<unsigned char>(stem.back()))) stem.pop_back();
            for (int i = 2; !names.insert(p.str).second; ++i) p.str = stem + std::to_string(i);
        }
        doc.nodes.push_back(std::move(n));
        made.insert(id);
    }
    for (const auto& lk : copied.links)
        if (ids.count(lk.from_node) && ids.count(lk.to_node))
            doc.links.push_back({nextVisualLinkId(doc), ids[lk.from_node], lk.from_pin, ids[lk.to_node], lk.to_pin});
    return made;
}

bool visualNodeFits(const NodeDef& def, std::string_view graph_kind) noexcept {
    const std::string_view t = def.type_id;
    if (def.category == NodeCategory::Output) return false;     // a graph has its output from the start
    if (graph_kind != "sdf3d") return def.category != NodeCategory::Shape3D && (def.category != NodeCategory::Picture || graph_kind == "shader_post") &&
                                      (t != "sample_post" || graph_kind == "shader_post");
    return def.category == NodeCategory::Shape3D || def.category == NodeCategory::Music ||
           (def.category == NodeCategory::Math && t != "vec2_split" && t != "vec2_make") || t == "time" || t == "audio" || t == "float_const";
}

VisualGraphDoc makeStarterDrawGraph() {
    VisualGraphDoc doc;
    doc.name = "neon_ring_waves";
    doc.graph_kind = "shader_draw";

    auto add = [&](std::uint32_t id, const char* type_id, float x, float y) -> GraphNode& {
        doc.nodes.push_back(makeVisualNode(id, type_id, x, y));
        return doc.nodes.back();
    };
    auto link = [&](std::uint32_t id, std::uint32_t fn, std::uint32_t fp, std::uint32_t tn, std::uint32_t tp) {
        doc.links.push_back({id, fn, fp, tn, tp});
    };

    add(1, "uv", 40.0f, 60.0f);
    add(2, "time", 40.0f, 200.0f);
    auto& freq = add(3, "float_const", 40.0f, 320.0f);
    freq.params[0].str = "wave_speed";
    freq.params[1].num[0] = 2.2f;

    auto& wave = add(4, "trig", 260.0f, 210.0f);
    wave.params[0].str = "sin01";

    auto& c_bg = add(5, "color_const", 260.0f, 360.0f);
    c_bg.params[0].str = "deep_col";
    c_bg.params[1].num = {0.06f, 0.07f, 0.11f, 1.0f};

    auto& c_fg = add(6, "color_const", 260.0f, 470.0f);
    c_fg.params[0].str = "glow_col";
    c_fg.params[1].num = {0.22f, 0.85f, 0.78f, 1.0f};

    auto& ring = add(7, "sdf_shape", 260.0f, 40.0f);
    ring.params[0].str = "ring";

    add(8, "mix_color", 510.0f, 220.0f);
    add(9, "output_draw", 760.0f, 160.0f);

    link(1, 1, 1, 7, 0); // uv.centered -> ring.p
    link(2, 2, 0, 4, 0); // time.time -> wave.x
    link(3, 3, 0, 4, 1); // freq.val -> wave.freq
    link(4, 5, 0, 8, 0); // deep_col -> mix.a
    link(5, 6, 0, 8, 1); // glow_col -> mix.b
    link(6, 7, 1, 8, 2); // ring.mask -> mix.t (mix with wave below if desired)
    link(7, 8, 0, 9, 0); // mix.col -> output.color
    // Connect wave to ring radius for lively animation
    link(8, 4, 0, 7, 1); // wave.out -> ring.radius

    compileVisualGraphToMssl(doc);
    return doc;
}

VisualGraphDoc makeStarterPostGraph() {
    VisualGraphDoc doc;
    doc.name = "audio_tint_post";
    doc.graph_kind = "shader_post";

    auto add = [&](std::uint32_t id, const char* type_id, float x, float y) -> GraphNode& {
        doc.nodes.push_back(makeVisualNode(id, type_id, x, y));
        return doc.nodes.back();
    };
    auto link = [&](std::uint32_t id, std::uint32_t fn, std::uint32_t fp, std::uint32_t tn, std::uint32_t tp) {
        doc.links.push_back({id, fn, fp, tn, tp});
    };

    add(1, "uv", 40.0f, 80.0f);
    add(2, "sample_post", 250.0f, 80.0f);
    add(3, "time", 40.0f, 220.0f);
    auto& tint = add(4, "color_const", 250.0f, 310.0f);
    tint.params[0].str = "tint_col";
    tint.params[1].num = {0.59f, 0.47f, 1.0f, 1.0f};
    add(5, "trig", 250.0f, 200.0f);
    add(6, "mix_color", 500.0f, 160.0f);
    add(7, "output_post", 750.0f, 160.0f);

    link(1, 1, 0, 2, 0); // uv -> sample_post.uv
    link(2, 3, 0, 5, 0); // time -> trig.x
    link(3, 2, 0, 6, 0); // sample_post.col -> mix.a
    link(4, 4, 0, 6, 1); // tint_col -> mix.b
    link(5, 5, 0, 6, 2); // trig.out -> mix.t
    link(6, 6, 0, 7, 0); // mix.col -> output.color
    link(7, 2, 1, 7, 1); // sample_post.alpha -> output.alpha

    compileVisualGraphToMssl(doc);
    return doc;
}

VisualGraphDoc makeStarterObjectGraph() {
    VisualGraphDoc doc;
    doc.name = "pulsing_gem";
    doc.graph_kind = "sdf3d";
    const auto add = [&](std::uint32_t id, const char* type_id, float x, float y) -> GraphNode& {
        doc.nodes.push_back(makeVisualNode(id, type_id, x, y));
        return doc.nodes.back();
    };
    const auto set = [](GraphNode& n, std::string_view name, float v) { for (auto& p : n.params) if (p.name == name) p.num[0] = v; };
    const auto choose = [](GraphNode& n, std::string_view name, const char* v) { for (auto& p : n.params) if (p.name == name) p.str = v; };
    const auto link = [&](std::uint32_t fn, std::uint32_t fp, std::uint32_t tn, std::uint32_t tp) {
        doc.links.push_back({nextVisualLinkId(doc), fn, fp, tn, tp});
    };
    add(1, "beat_pulse", 40.0f, 40.0f);
    add(2, "material3d", 40.0f, 170.0f);
    auto& gold = add(3, "material3d", 40.0f, 270.0f);
    choose(gold, "style", "metal");
    for (auto& p : gold.params) if (p.name == "color") p.num = {1.0f, 0.78f, 0.42f, 1.0f};
    auto& gem = add(4, "shape3d", 280.0f, 90.0f);
    choose(gem, "shape", "octahedron");
    set(gem, "size", 0.7f);
    auto& ring = add(5, "shape3d", 280.0f, 260.0f);
    choose(ring, "shape", "torus");
    set(ring, "size", 1.0f);
    set(ring, "detail", 0.07f);
    add(6, "time", 280.0f, 420.0f);
    set(add(7, "math", 510.0f, 420.0f), "b", 40.0f);
    auto& both = add(8, "combine3d", 520.0f, 140.0f);
    choose(both, "how", "union");
    add(9, "transform3d", 760.0f, 140.0f);
    add(10, "output_object", 1000.0f, 180.0f);
    link(2, 0, 4, 3); link(3, 0, 5, 3); link(4, 0, 8, 0); link(5, 0, 8, 1); link(8, 0, 9, 0);
    link(1, 1, 9, 7); link(6, 0, 7, 0); link(7, 0, 9, 5); link(9, 0, 10, 0);
    compileVisualGraphToMssl(doc);
    return doc;
}

bool saveVisualGraphCask(const std::string& path, VisualGraphDoc& doc, std::string& err) {
    if (doc.compiled_mssl.empty()) {
        const auto cr = compileVisualGraphToMssl(doc);
        if (!cr.ok) {
            err = cr.error;
            return false;
        }
    }
    const auto r = cask::try_save(path, doc, cask::SaveOptions{true, false});
    if (!r.ok()) {
        err = r.error();
        return false;
    }
    return true;
}

bool loadVisualGraphCask(const std::string& path, VisualGraphDoc& out_doc, std::string& err) {
    auto r = cask::try_load<VisualGraphDoc>(path);
    if (!r.ok()) {
        err = r.error();
        return false;
    }
    out_doc = std::move(r.value());
    // Nodes have got more settings since. They start at what was used before.
    for (auto& n : out_doc.nodes)
        if (const NodeDef* def = findVisualNodeDef(n.type_id))
            for (const auto& p : def->default_params)
                if (!findParam(n, p.name)) n.params.push_back(p);
    return true;
}

bool isMsvsmPath(std::string_view path) noexcept {
    const std::size_t dot = path.find_last_of('.');
    if (dot == std::string_view::npos) return false;
    const std::string_view ext = path.substr(dot);
    if (ext.size() != 6u) return false;
    auto eq = [](char a, char b) noexcept {
        return std::tolower(static_cast<unsigned char>(a)) == static_cast<unsigned char>(b);
    };
    return eq(ext[0], '.') && eq(ext[1], 'm') && eq(ext[2], 's') &&
           eq(ext[3], 'v') && eq(ext[4], 's') && eq(ext[5], 'm');
}

} // namespace melovio::state

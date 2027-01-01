#include "VisualGraph.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>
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
         {makeStrP("name", ""), makeFloatP("value", 1.0f)}},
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
         {makeStrP("op", "mul")}},
        {"trig", "Wave / Trig", NodeCategory::Math,
         {{"x", PinType::Float}, {"freq", PinType::Float}, {"phase", PinType::Float}},
         {{"out", PinType::Float}},
         {makeStrP("op", "sin01")}},
        {"smoothstep", "Smoothstep", NodeCategory::Math,
         {{"edge0", PinType::Float}, {"edge1", PinType::Float}, {"x", PinType::Float}},
         {{"out", PinType::Float}}, {}},
        {"vec2_split", "Split Vec2", NodeCategory::Math,
         {{"v", PinType::Vec2}},
         {{"x", PinType::Float}, {"y", PinType::Float}, {"len", PinType::Float}}, {}},
        {"vec2_make", "Make Vec2", NodeCategory::Math,
         {{"x", PinType::Float}, {"y", PinType::Float}},
         {{"v", PinType::Vec2}}, {}},

        // ---- Pattern / SDF ----
        {"noise", "Noise / FBM", NodeCategory::Pattern,
         {{"p", PinType::Vec2}, {"scale", PinType::Float}},
         {{"val", PinType::Float}},
         {makeStrP("mode", "fbm")}},
        {"sdf_shape", "2D SDF Shape", NodeCategory::Pattern,
         {{"p", PinType::Vec2}, {"radius", PinType::Float}, {"width", PinType::Float}},
         {{"dist", PinType::Float}, {"mask", PinType::Float}},
         {makeStrP("shape", "ring")}},

        // ---- Color ----
        {"mix_color", "Mix Color", NodeCategory::Color,
         {{"a", PinType::Color}, {"b", PinType::Color}, {"t", PinType::Float}},
         {{"col", PinType::Color}}, {}},
        {"hsv_color", "HSV Color", NodeCategory::Color,
         {{"h", PinType::Float}, {"s", PinType::Float}, {"v", PinType::Float}},
         {{"col", PinType::Color}}, {}},

        // ---- Output ----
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

const char* nodeCategoryName(NodeCategory cat) noexcept {
    switch (cat) {
        case NodeCategory::Input:   return "Input";
        case NodeCategory::Math:    return "Math";
        case NodeCategory::Pattern: return "Pattern / SDF";
        case NodeCategory::Color:   return "Color";
        case NodeCategory::Output:  return "Output";
        default:                    return "Other";
    }
}

const char* pinTypeName(PinType t) noexcept {
    switch (t) {
        case PinType::Float: return "float";
        case PinType::Vec2:  return "vec2";
        case PinType::Color: return "color";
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

VisualGraphCompileResult compileVisualGraphToMssl(VisualGraphDoc& doc) {
    VisualGraphCompileResult res;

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
        if (!lk) return fallback;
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
                decls << "  param " << pname << ": " << fmtFloat(paramFloat(*n, "value", 1.0f)) << "\n";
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

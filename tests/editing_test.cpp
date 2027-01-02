// Changing 3D scenes, 2D drawings and sound scenes with controls instead of code.
#include "check.hpp"
#include "state/MaslArrange.hpp"
#include "state/MaslSourcePatcher.hpp"
#include "state/SceneEdit.hpp"
#include "state/ScenePart.hpp"

#include <wauvio/sfx/scenes/scene.hpp>

#ifdef MELOVIO_HAS_MASL
#include <masl.h>
#endif

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace melovio::state;

static bool near(float a, float b, float by = 1e-3f) { return std::fabs(a - b) < by; }
static bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

#ifdef MELOVIO_HAS_MASL
static masl_engine_t* engine() {
    static masl_engine_t* e = masl_create(4u * 1024u * 1024u);
    return e;
}
static bool compiles3D(const std::string& s, bool scene = true) {
    const bool ok = masl_compile_sdf3d_preview(engine(), s.data(), s.size(), scene, nullptr, nullptr, nullptr, 0u);
    if (!ok) std::fprintf(stderr, "%s\n%s\n", masl_get_error(engine()), s.c_str());
    if (const char* dir = std::getenv("MELOVIO_GLSL_DIR"); ok && dir) {
        static int n = 0;
        std::ofstream(std::filesystem::path(dir) / ("scene_" + std::to_string(n++) + ".frag")) << masl_get_transpiled_glsl(engine());
    }
    return ok;
}
static bool compiles2D(const std::string& s) {
    const bool ok = masl_compile(engine(), s.data(), s.size()) && masl_eval_frame(engine(), 0.5f) != nullptr;
    if (!ok) std::fprintf(stderr, "%s\n%s\n", masl_get_error(engine()), s.c_str());
    return ok;
}
/// The bounds of what a line draws.
static bool bounds(int line, float out[4]) {
    for (std::uint32_t i = 0u; i < masl_get_draw_cmd_count(engine()); ++i) {
        std::uint32_t l = 0u, type = 0u;
        if (masl_get_draw_cmd_bounds(engine(), i, out, &l, &type) && static_cast<int>(l) == line) return true;
    }
    return false;
}
#else
static bool compiles3D(const std::string&, bool = true) { return true; }
static bool compiles2D(const std::string&) { return true; }
#endif

static int expressions() {
    CHECK(shiftedExpression("1.5", 2.0f) == "3.5");
    CHECK(shiftedExpression("-1.5", 2.0f) == "0.5");
    CHECK(shiftedExpression("sin(time)", 2.0f) == "sin(time) + 2.0");
    CHECK(shiftedExpression("sin(time) + 2.0", -2.0f) == "sin(time)");
    CHECK(shiftedExpression("sin(time) + 2.0", -3.0f) == "sin(time) - 1.0");
    CHECK(shiftedExpression("a * -2", 1.0f) == "a * -2 + 1.0");
    CHECK(shiftedExpression("a - b", 1.0f) == "a - b + 1.0");
    CHECK(shiftedExpression("0 -> 50 over 0..1 ease quint_out", 4.0f) == "(0 -> 50 over 0..1 ease quint_out) + 4.0");
    CHECK(shiftedExpression("(0 -> 50 over 0..1) + 4.0", 4.0f) == "(0 -> 50 over 0..1) + 8.0");
    const SceneClock clock{2.0f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f};
    float v = 0.0f;
    CHECK(evalSceneExpression("sin(time * 2.0) * 0.15 + 1", clock, v) && near(v, std::sin(4.0f) * 0.15f + 1.0f));
    CHECK(evalSceneExpression("-(3 - 1) * mix(0, 10, 0.5) % 7", clock, v) && near(v, 4.0f));
    CHECK(evalSceneExpression("bass * 2 + clamp(time, 0, 1)", clock, v) && near(v, 2.0f));
    CHECK(!evalSceneExpression("id.x * 2", clock, v));
    CHECK(!evalSceneExpression("1 +", clock, v));
    CHECK(!evalSceneExpression(std::string(5000u, '('), clock, v));
    return 0;
}

static int readsScenes() {
    const std::string text = "// place no { }\nimport \"toy.msobj\"\nobject \"gem one\" {\n  material a { color: #FFF, style: toon }\n  smooth_union(k: 0.2) { sphere(0.5, mat: a) box(1, 2, 3) }\n}\n"
                             "scene \"s\" {\n  sky { top: #30405A }\n  light l { kind: point, pos: (1, 2, 3) }\n  place toy\n  group arm {\n    rot: (0, 90, 0)\n    place toy { pos: (1, 0, 0) }\n    pos: (0, 1, 0)\n    scale: 2\n  }\n  place toy { pos: (sin(time), 0, -2) }\n}\n";
    const auto items = readScene(text);
    std::string kinds;
    for (const auto& i : items) kinds += i.kind + ":" + i.name + " ";
    CHECK(kinds == "object:gem one material:a shape:smooth_union shape:sphere shape:box scene:s sky: light:l place:toy group:arm place:toy place:toy ");
    CHECK(items[3].parent == 2 && items[3].field("r") && items[3].field("mat") && items[4].field("z")->parts[0].value == 3.0f);
    CHECK(items[10].parent == 9 && items[9].field("pos") && items[9].field("rot") && items[10].line == 13);
    CHECK(scenePlaceNumber(items, 8) == 0 && scenePlaceNumber(items, 11) == 2 && scenePlaceAt(items, 1) == 10 && scenePlaceAt(items, 3) == -1);
    // The group turns by 90 degrees around y, doubles, and lifts by one.
    const SceneClock clock;
    const Vec3 p = scenePosition(text, items, 10, clock);
    CHECK(near(p[1], 1.0f) && near(std::fabs(p[2]), 2.0f) && near(p[0], 0.0f));
    const Vec3 d = sceneDirectionInside(text, items, 10, {0.0f, 1.0f, p[2]}, clock);
    CHECK(near(d[0], 1.0f) && near(d[1], 0.5f) && near(d[2], 0.0f));
    for (std::size_t cut = 0u; cut < text.size(); ++cut) (void)readScene(std::string_view(text).substr(0u, cut));
    (void)readScene(std::string(20000u, '{'));
    std::string deep;
    for (int i = 0; i < 5000; ++i) deep += "group {";
    (void)readScene(deep);
    return 0;
}

static int buildsScenes() {
    const SceneClock clock{1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    for (const auto& shape : sceneShapes()) {
        std::string text = emptyScene("one");
        const int i = addSceneShape(text, shape, {1.0f, shape.rest, -2.0f});
        CHECK(i >= 0 && readScene(text)[static_cast<std::size_t>(i)].name == std::string(shape.id) + "_1");
        CHECK(compiles3D(text));
    }
    std::string text = emptyScene("my_scene");
    const std::string empty = text;
    const auto items = [&] { return readScene(text); };
    const auto at = [&](int i) { return items()[static_cast<std::size_t>(i)]; };
    const int cube = addSceneShape(text, sceneShapes()[0], {0.0f, 0.5f, 0.0f});
    CHECK(sceneObjectOf(items(), cube) >= 0);
    shiftSceneVector(text, at(cube), "pos", {1.0f, 0.0f, -0.5f});
    CHECK(has(text, "place cube_1 { pos: (1.0, 0.5, -0.5)"));
    growSceneItem(text, at(cube), {2.0f, 2.0f, 2.0f});
    CHECK(has(text, "scale: (2.0, 2.0, 2.0)"));

    // What moves by itself keeps moving.
    setSceneMotion(text, cube, SceneMotion::Spin, clock);
    setSceneMotion(text, cube, SceneMotion::Bob, clock);
    setSceneMotion(text, cube, SceneMotion::Pulse, clock);
    CHECK(has(text, "rot: (0.0, time * 40.0, 0.0)") && has(text, "sin(time * 2.0) * 0.15 + 0.5") && has(text, "bass * 0.5 + 2.0"));
    CHECK(compiles3D(text));
    shiftSceneVector(text, at(cube), "pos", {0.0f, 1.0f, 0.0f});
    CHECK(has(text, "sin(time * 2.0) * 0.15 + 1.5"));
    setSceneMotion(text, cube, SceneMotion::Still, clock);
    CHECK(has(text, "rot: (0.0, 40.0, 0.0)") && !has(text, "time") && !has(text, "bass"));

    const int twin = duplicateSceneItem(text, cube, {0.5f, 0.0f, 0.0f});
    CHECK(twin > cube && at(twin).name == "cube_2" && sceneObjectOf(items(), twin) >= 0 && has(text, "pos: (1.5, "));
    CHECK(compiles3D(text));
    const int lamp = addSceneLight(text, true, {2.0f, 2.0f, 0.0f});
    CHECK(lamp >= 0 && at(lamp).name == "lamp_1");
    CHECK(duplicateSceneItem(text, lamp, {1.0f, 0.0f, 0.0f}) >= 0 && has(text, "light lamp_2"));
    setSceneCamera(text, {1.0f, 2.0f, 3.0f}, {0.0f, 0.0f, 0.0f}, 40.0f);
    CHECK(has(text, "camera3d main { pos: (1.0, 2.0, 3.0), target: (0.0, 0.0, 0.0), fov: 40.0 }"));
    CHECK(compiles3D(text));
    while (true) {
        const auto all = items();
        int victim = -1;
        for (std::size_t i = 0u; i < all.size(); ++i) if (all[i].kind == "place" || (all[i].kind == "light" && all[i].name != "sun")) victim = static_cast<int>(i);
        if (victim < 0) break;
        CHECK(removeSceneItem(text, victim));
    }
    CHECK(!has(text, "object") && !has(text, "cube") && !has(text, "lamp"));

    // Written by hand, in other ways.
    text = "import \"toy.msobj\"\nscene \"s\" {\n  place toy\n  place toy {\n    rot: (0, 1, 0) // turned\n  }\n  place toy { scale: 2 }\n  group {\n    place toy { }\n  }\n}\n";
    const std::string toy = "object \"toy\" { sphere(r: 1) }\n";
    const auto fine = [&] { return compiles3D(toy + text.substr(text.find('\n') + 1u)); };
    for (int n = 0; n < 4; ++n) shiftSceneVector(text, at(scenePlaceAt(items(), n)), "pos", {1.0f, 0.0f, 0.0f});
    CHECK(has(text, "place toy { pos: (1.0, 0.0, 0.0) }\n") && has(text, "// turned\n    pos: (1.0, 0.0, 0.0)\n  }") && has(text, "{ scale: 2, pos: (1.0, 0.0, 0.0) }") && fine());
    const int group = scenePlaceAt(items(), 3) - 1;
    CHECK(at(group).kind == "group");
    shiftSceneVector(text, at(group), "pos", {0.0f, 3.0f, 0.0f});
    CHECK(at(group).field("pos") && fine());
    growSceneItem(text, at(scenePlaceAt(items(), 2)), {1.0f, 3.0f, 1.0f});
    CHECK(has(text, "scale: (2.0, 6.0, 2.0)") && fine());
    const int copy = duplicateSceneItem(text, scenePlaceAt(items(), 1), {0.0f, 0.0f, 1.0f});    // not made here: both show the same object
    CHECK(at(copy).name == "toy" && has(text, "pos: (1.0, 0.0, 1.0)") && fine());
    CHECK(addSceneObject(text, "sub/car.msobj", "car", {}) >= 0 && has(text, "import \"sub/car.msobj\"\nscene"));
    CHECK(addSceneObject(text, "sub/car.msobj", "two words", {}) < 0);
    std::string object = "object \"x\" { sphere(r: 1) }";
    CHECK(addSceneShape(object, sceneShapes()[0], {}) < 0 && object == "object \"x\" { sphere(r: 1) }");
    return 0;
}

#ifdef MELOVIO_HAS_MASL
static int picksPlaces() {
    std::string text = emptyScene("s");
    addSceneShape(text, sceneShapes()[0], {0.0f, 0.5f, 0.0f});
    addSceneShape(text, sceneShapes()[1], {2.0f, 0.5f, 0.0f});
    CHECK(compiles3D(text));
    const std::string glsl = masl_get_transpiled_glsl(engine());
    CHECK(has(glsl, "gWho = 2.0;") && has(glsl, "shadingMode == 3"));
    const float rgb[3] = {1.0f, 0.5f, 0.0f}, pos[3] = {3.0f, 2.0f, 5.0f}, target[3] = {};
    masl_set_sdf3d_preview_selection(engine(), 1, rgb);
    masl_set_sdf3d_preview_camera(engine(), pos, target, 50.0f, false, 3);
    CHECK(masl_eval_frame(engine(), 0.0f) != nullptr);
    masl_set_sdf3d_preview_selection(engine(), -1, nullptr);
    return 0;
}
#endif

static const char* const kDrawing = R"MASL(canvas 1280x720 @ 60fps
shot "a" (2.0s) {
  layer back {
    rect(0, 0, width, height, fill: #0B0C0F)
  }
  layer front {
    let U = height / 720.0
    circle(300, 200, r: 50, fill: #FF0000)
    text("Say \"hi\" )(", width * 0.5, 100 + 20 * U,
         size: 40, color: #ECEFF5)
    rect(600, 300, 100, 80, fill: #00FF00, stroke: #FFFFFF) // a box
    line(10, 10, 60, 10, width: 4, color: #FFFFFF)
    path(fill: #FFFFFF) { move_to(0, 0) line_to(20, 0) line_to(20, 20) close() }
    if time > 5.0 { circle(1, 1, r: 2) }
  }
}
)MASL";

static int movesByPhysics() {
    const SceneClock clock{1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    for (const auto& e : sceneEmitters()) {
        std::string text = emptyScene("one");
        const int i = addSceneEmitter(text, e, {1.0f, 0.0f, 0.0f});
        CHECK(i >= 0 && readScene(text)[static_cast<std::size_t>(i)].field("pos") && compiles3D(text));
        const int twin = duplicateSceneItem(text, i, {1.0f, 0.0f, 0.0f});
        CHECK(twin > i && readScene(text)[static_cast<std::size_t>(twin)].name == std::string(e.id) + "_2" && compiles3D(text));
    }
    std::string text = emptyScene("s");
    const auto items = [&] { return readScene(text); };
    const auto at = [&](int i) { return items()[static_cast<std::size_t>(i)]; };
    const auto count = [&](std::string_view kind) { const auto all = items(); return std::count_if(all.begin(), all.end(), [&](const SceneItem& i) { return i.kind == kind; }); };

    // Effects are collected in one post { }, and are changed like shapes.
    addSceneShape(text, sceneShapes()[1], {});
    CHECK(addSceneEffect(text, "bloom(threshold: 0.7)") >= 0);
    const int dark = addSceneEffect(text, "vignette(0.5)");
    CHECK(dark >= 0 && count("post") == 1 && at(dark).kind == "effect" && at(dark).name == "vignette" && at(dark).field("strength") && compiles3D(text));
    CHECK(removeSceneItem(text, dark) && !has(text, "vignette") && compiles3D(text));
    std::string brief = "scene \"s\" { sphere(r: 1)  post { bloom(0.5) } }";
    CHECK(addSceneEffect(brief, "grain(0.1)") >= 0 && compiles3D(brief));

    // A spinning cube of double size falls: it stands still, and the scene gets a ground.
    text = emptyScene("s");
    const int first = addSceneShape(text, sceneShapes()[0], {0.0f, 2.0f, 0.0f});
    growSceneItem(text, at(first), {2.0f, 2.0f, 2.0f});
    setSceneMotion(text, first, SceneMotion::Spin, clock);
    CHECK(makeSceneBody(text, first, {}, clock));
    const auto placeOf = [&](const char* name) { const auto all = items(); for (std::size_t i = 0u; i < all.size(); ++i) if (all[i].kind == "place" && all[i].name == name) return static_cast<int>(i); return -1; };
    CHECK(has(text, "body: box") && has(text, "size: (2.0, 2.0, 2.0)") && !has(text, "time *") && count("physics") == 1 && compiles3D(text));
    addSceneShape(text, sceneShapes()[1], {2.0f, 3.0f, 0.0f});
    CHECK(makeSceneBody(text, placeOf("ball_1"), {}, clock) && has(text, "body: ball, r: 0.5") && count("physics") == 1 && compiles3D(text));
    // Made larger, its body grows with it.
    std::string larger = text;
    growSceneItem(larger, at(placeOf("cube_1")), {1.5f, 1.0f, 1.0f});
    CHECK(has(larger, "scale: (3.0, 2.0, 2.0)") && has(larger, "size: (3.0, 2.0, 2.0)") && compiles3D(larger));
    larger = text;
    growSceneItem(larger, at(placeOf("ball_1")), {2.0f, 2.0f, 2.0f});
    CHECK(has(larger, "body: ball, r: 1") && compiles3D(larger));
    const int spring = addSceneSpring(text, placeOf("cube_1"));
    CHECK(spring >= 0 && at(spring).kind == "spring" && at(spring).name == "cube_1" && at(spring).field("to") && compiles3D(text));
    CHECK(addSceneKick(text, placeOf("cube_1")) >= 0 && has(text, "kick cube_1 {") && compiles3D(text));
    // A copy has an id of its own.
    CHECK(duplicateSceneItem(text, placeOf("cube_1"), {3.0f, 0.0f, 0.0f}) >= 0 && compiles3D(text));
    text.insert(text.rfind('}'), "  emitter dust { on: cube_1, rate: 20 }\n  spring cube_1 ball_1 { length: 1 }\n");
    CHECK(!compiles3D("scene { emitter dust { on: nobody } }") && count("spring") == 2);
    freeSceneBody(text, placeOf("cube_1"));
    CHECK(count("spring") == 0 && count("kick") == 0 && !at(placeOf("cube_1")).field("body") && !at(placeOf("cube_1")).field("size") && has(text, "emitter dust { pos: (0.0, 2.0, 0.0)") && compiles3D(text));
    CHECK(removeSceneItem(text, placeOf("ball_1")) && compiles3D(text));

    // What can't fall stays as it is.
    text = emptyScene("s");
    const int floor = addSceneShape(text, *std::find_if(sceneShapes().begin(), sceneShapes().end(), [](const SceneShape& s) { return std::string_view(s.id) == "floor"; }), {});
    const std::string before = text;
    CHECK(!makeSceneBody(text, floor, {}, clock) && text == before);
    text = "object a { sphere(r: 1) }\nscene {\n  place a { pos: (id.x, 1, 0) }\n}\n";
    const std::string odd = text;
    CHECK(!makeSceneBody(text, 3, {}, clock) && text == odd);
    return 0;
}

static int remembersScripts() {
    MaslIndex index;
    std::string s = kDrawing;
    for (int round = 0; round < 2; ++round) {
        const auto& x = index.of(s);
        CHECK(x.source() == s);
        for (int l = -1; l < 20; ++l) {
            const auto a = index.unit(l), b = maslUnitAt(s, l);
            const auto c = index.call(l), d = parseMaslCallAtLine(s, l);
            CHECK(a.valid == b.valid && a.begin == b.begin && a.end == b.end && a.last_line == b.last_line && a.name == b.name && a.alone == b.alone);
            CHECK(c.valid == d.valid && c.fn_name == d.fn_name && c.args.size() == d.args.size() && c.rparen_pos == d.rparen_pos);
        }
        CHECK(index.shots().size() == parseMaslShots(s).size() && index.groups().size() == findMaslGroups(s).size());
        s.insert(s.find("  layer front"), "  layer more {\n    group { circle(1, 1, r: 2) }\n  }\n");
    }
    return 0;
}

static int arrangesDrawings() {
    std::string s = kDrawing;
    CHECK(compiles2D(s));
    CHECK(maslUnitAt(s, 8).valid && maslUnitAt(s, 8).alone && maslUnitAt(s, 8).name == "circle");
    CHECK(maslUnitAt(s, 9).last_line == 10 && maslUnitAt(s, 11).alone && maslUnitAt(s, 13).name == "path" && maslUnitAt(s, 13).alone);
    CHECK(maslUnitAt(s, 14).valid && !maslUnitAt(s, 14).alone);
    CHECK(!maslUnitAt(s, 7).valid && !maslUnitAt(s, 0).valid && !maslUnitAt(s, 99).valid);

    // Order: the circle goes in front of the box, and then into the other layer.
    auto lines = reorderMaslUnits(s, {8}, 11, true);
    CHECK(lines == std::vector<int>{11} && maslUnitAt(s, 11).name == "circle" && maslUnitAt(s, 10).name == "rect" && compiles2D(s));
    lines = reorderMaslUnits(s, {11, 8}, 4, true);
    CHECK((lines == std::vector<int>{5, 7}) && maslUnitAt(s, 5).name == "text" && maslUnitAt(s, 7).name == "circle");
    CHECK(reorderMaslUnits(s, {5}, 5, true).empty());
    const std::string before = s;
    CHECK(reorderMaslUnits(s, {14}, 5, true).empty() && s == before);

    // Several at once. Positions that are computed keep what they compute.
    s = kDrawing;
    CHECK(shiftMaslUnits(s, {{8, 10.0f, 5.0f}, {9, 64.0f, 5.0f}, {12, 1.0f, 1.0f}}, 1280.0f, 720.0f));
    CHECK(has(s, "circle(310, 205, r: 50") && has(s, "width * 0.55, 105 + 20 * U") == false && has(s, "width * 0.55, 100 + 20 * U + 5.0,") && has(s, "line(11, 11, 61, 11,"));
    CHECK(compiles2D(s));
    CHECK(recolorMaslUnits(s, {8, 11}, "fill", "#123456") == 2 && recolorMaslUnits(s, {12}, "fill", "#123456") == 0);
    lines = duplicateMaslUnits(s, {8, 9});
    CHECK((lines == std::vector<int>{9, 12}) && maslUnitAt(s, 12).name == "text" && compiles2D(s));
    CHECK(deleteMaslUnits(s, lines) && maslUnitAt(s, 9).name == "text" && maslUnitAt(s, 11).name == "rect" && compiles2D(s));
    return 0;
}

static int groupsDrawings() {
    std::string s = kDrawing;
    const int line = groupMaslUnits(s, {11, 8}, 500.0f, 250.0f, "Pair");
    CHECK(line == 10 && maslUnitAt(s, line).group && maslUnitAt(s, line).name == "Pair" && maslUnitAt(s, 12).name == "circle" && maslUnitAt(s, 13).name == "rect");
    CHECK(compiles2D(s));
    auto groups = findMaslGroups(s);
    CHECK(groups.size() == 1u && groups[0].plain && groups[0].x == 500.0f && groups[0].px == 500.0f && maslGroupAround(groups, 13, true) == line && maslGroupAround(groups, 9, true) == 0);
#ifdef MELOVIO_HAS_MASL
    float b[4]{}, m[6]{};
    CHECK(bounds(12, b) && near(b[0], 250.0f) && near(b[1], 150.0f));
    CHECK(setMaslGroup(s, line, 520.0f, 250.0f, 90.0f, 2.0f) && compiles2D(s) && bounds(12, b));
    CHECK(near((b[0] + b[2]) * 0.5f, 620.0f, 0.1f) && near((b[1] + b[3]) * 0.5f, -150.0f, 0.1f) && near(b[2] - b[0], 200.0f, 0.1f));
    CHECK(masl_get_draw_cmd_transform(engine(), masl_get_draw_cmd_count(engine()) - 1u, m));
    // Taken apart, everything looks as before.
    auto parts = ungroupMasl(s, line);
    CHECK(parts.size() == 2u && compiles2D(s));
    float c[4]{};
    CHECK(maslUnitAt(s, parts[0]).group && bounds(parts[0] + 2, c));
    for (int i = 0; i < 4; ++i) CHECK(near(b[i], c[i], 0.1f));
#endif
    // Only moved: the elements take the movement themselves.
    s = kDrawing;
    const int moved = groupMaslUnits(s, {8, 11, 13}, 500.0f, 250.0f, "Three");
    CHECK(moved > 0 && shiftMaslUnits(s, {{moved, 10.0f, -5.0f}}, 1280.0f, 720.0f) && has(s, "translate(510, 245) rotate(0) scale(1.0) translate(-500, -250)"));
    CHECK(renameMaslGroup(s, moved, "My things") && maslUnitAt(s, moved).name == "My things" && compiles2D(s));
    const auto again = ungroupMasl(s, moved);
    CHECK(again.size() == 3u && has(s, "circle(310, 195,") && has(s, "rect(610, 295,") && has(s, "translate(10, -5)") && compiles2D(s));
    CHECK(maslUnitAt(s, again[2]).group);

    // Groups in groups, and one that was written by hand.
    s = kDrawing;
    const int inner = groupMaslUnits(s, {8, 9}, 0.0f, 0.0f, "Inner");
    const int outer = groupMaslUnits(s, {inner, maslUnitAt(s, inner).last_line + 1}, 0.0f, 0.0f, "Outer");
    groups = findMaslGroups(s);
    CHECK(groups.size() == 2u && groups[1].parent == outer && compiles2D(s));
    CHECK(maslGroupAround(groups, groups[1].unit.line + 2, true) == outer && maslGroupAround(groups, groups[1].unit.line + 2, false) == groups[1].unit.line);
    CHECK(ungroupMasl(s, outer).size() == 2u && compiles2D(s));
    s = "canvas 1280x720 @ 60fps\nshot \"a\" (2.0s) {\n  layer l {\n    group { translate(sin(time), 10) rect(0, 0, 10, 10, fill: #FFF) }\n    group {\n      rect(5, 5, 10, 10, fill: #FFF)\n    }\n  }\n}\n";
    CHECK(shiftMaslUnits(s, {{4, 3.0f, 3.0f}, {5, 2.0f, 0.0f}}, 1280.0f, 720.0f) && has(s, "translate(sin(time) + 3.0, 13.0)") && has(s, "translate(2, 0) rect(5, 5") && compiles2D(s));
    CHECK(ungroupMasl(s, 4).size() == 1u && compiles2D(s));
    for (std::size_t cut = 0u; cut < s.size(); cut += 3u) { const auto half = s.substr(0u, cut); (void)findMaslGroups(half); (void)maslUnitAt(half, 4); }
    return 0;
}

static int writesSceneParts() {
    namespace scenes = wauvio::sfx::scenes;
    // Every part of Wauvio survives being read and written.
    for (const auto& p : scenes::parts()) {
        const std::string text = scenePartText(p);
        const auto again = scenes::parse_part(text, p.id);
        CHECK(again.elements.size() == p.elements.size() && again.words == p.words && again.kind == p.kind && again.indoors == p.indoors && again.space_size == p.space_size && again.implies == p.implies);
        for (std::size_t i = 0u; i < p.elements.size(); ++i) {
            const auto &a = p.elements[i], &b = again.elements[i];
            CHECK(a.name == b.name && a.sounds == b.sounds && a.needs == b.needs && a.avoids == b.avoids && a.event == b.event && a.moves == b.moves && a.voices == b.voices);
            CHECK(near(static_cast<float>(a.level), static_cast<float>(b.level)) && a.count.hi == b.count.hi && a.gap.lo == b.gap.lo && a.dist.hi == b.dist.hi && a.dur.hi == b.dur.hi && a.swell == b.swell && a.walk == b.walk);
        }
        CHECK(scenePartText(again) == text);
    }
    CHECK(!sceneSoundNames().empty());
    const auto mine = newScenePart();
    CHECK(!scenes::parse_part(scenePartText(mine), "my_place").elements.empty());
    CHECK(scenePartFileName("my quiet pond") == "my_quiet_pond.wscene" && scenePartFileName("a.wscene") == "a.wscene");
    CHECK(scenePartExtras("kind place # mine\nbed a : rain_soft level:2=-40") == "comments and other versions" && scenePartExtras(scenePartText(mine)).empty());

    // Heard from the editor and read from its file, it is the same scene.
    const auto dir = std::filesystem::temp_directory_path() / "melovio_editing_test";
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "my_place.wscene") << scenePartText(mine);
    for (const char* words : {"", "rainy night", "home"}) {
        const auto a = sceneWithPart(mine, words, dir.string());
        const auto b = scenes::read(std::string(words) + " my_place.wscene", dir.string());
        CHECK(a.tags == b.tags && a.elements.size() == b.elements.size() && a.space_size == b.space_size && a.rate == b.rate);
    }
    const auto sound = scenes::render(sceneWithPart(mine, "", ""), 2.0, 22050, 1u);
    float peak = 0.0f;
    for (const float v : sound.L) peak = std::max(peak, std::fabs(v));
    CHECK(peak > 0.0005f && std::isfinite(peak));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    return 0;
}

static int followsText() {
    const std::string old = "a\nb\nc\nd\n";
    CHECK(followLine(old, "a\nx\ny\nb\nc\nd\n", 3) == 5);      // two lines more above it
    CHECK(followLine(old, "a\nx\ny\nb\nc\nd\n", 1) == 1);
    CHECK(followLine(old, "a\nc\nd\n", 4) == 3);
    CHECK(followLine(old, "a\nb\nc2\nd\n", 3) == 3);            // changed itself
    CHECK(followLine(old, "a\nb\nc2\nd\n", 4) == 4);

    const std::string s = "palette {\n  sky: #0000FF\n  ink:  #FF8000\n}\nrect(0, 0, 1, 1, fill: ink, stroke: with_alpha(sky, 0.5), color: other)\n";
    const auto call = parseMaslCallAtLine(s, 5);
    float c[4];
    CHECK(maslColorOf(s, *call.named("fill"), c) && near(c[0], 1.0f) && near(c[1], 128.0f / 255.0f) && near(c[3], 1.0f));
    CHECK(maslColorOf(s, *call.named("stroke"), c) && near(c[2], 1.0f) && near(c[3], 0.5f));
    CHECK(!maslColorOf(s, *call.named("color"), c));
    return 0;
}

int main() {
    RUN(expressions);
    RUN(readsScenes);
    RUN(buildsScenes);
#ifdef MELOVIO_HAS_MASL
    RUN(picksPlaces);
#endif
    RUN(movesByPhysics);
    RUN(remembersScripts);
    RUN(arrangesDrawings);
    RUN(groupsDrawings);
    RUN(writesSceneParts);
    RUN(followsText);
    return 0;
}

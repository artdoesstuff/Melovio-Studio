// Animating without writing code: keyframes in the place of a value, moving what a formula places, and a song's words.
#include "check.hpp"
#include "state/MaslMotion.hpp"

#include <masl.h>

#include <array>
#include <cmath>
#include <string>

using namespace melovio::state;

namespace {

const std::string kScript = "canvas 1000x500 @ 60fps\n"
                            "shot \"one\" (4s) {\n"
                            "  layer main {\n"
                            "    circle(width * 0.5, 100, 40 + 20 * bass, fill: #FFFFFF)\n"
                            "  }\n"
                            "}\n";

struct Engine {
    masl_engine_t* e = masl_create(4u * 1024u * 1024u);
    ~Engine() { masl_destroy(e); }
    bool compile(const std::string& s) { return masl_compile(e, s.data(), s.size()); }
    /// x0, y0, x1, y1 of a drawing at a moment.
    std::array<float, 4> box(float t, std::uint32_t which = 0u) {
        std::array<float, 4> b{};
        masl_eval_frame(e, t);
        masl_get_draw_cmd_bounds(e, which, b.data(), nullptr, nullptr);
        return b;
    }
};

bool near(float a, float b, float by = 0.6f) { return std::fabs(a - b) <= by; }

int keys() {
    std::string s = kScript;
    const auto arg = [&](std::size_t i) { return *parseMaslCallAtLine(s, 4).positional(i); };
    const auto put = [&](const MaslArgPatch& p) { applyMaslPatches(s, {p}); };

    put(withKey(s, arg(1), 100.0f, 0.5f));
    Engine e;
    CHECK(e.compile(s)); // one keyframe holds its value
    CHECK(near(e.box(0.0f)[1], 60.0f) && near(e.box(3.0f)[1], 60.0f));
    put(withKey(s, arg(1), 300.0f, 1.5f));
    put(withKey(s, arg(1), 320.0f, 1.505f)); // the same moment
    auto track = keyframesOf(s, arg(1));
    CHECK(track && track->stops.size() == 2u && keyAt(*track, 1.5f) == 1 && keyAt(*track, 1.0f) == -1);
    CHECK(e.compile(s));
    CHECK(near(e.box(0.5f)[1], 60.0f) && near(e.box(1.5f)[1], 280.0f) && near(e.box(1.0f)[1], 170.0f));
    put(withKey(s, arg(1), 0.0f, 0.0f)); // before the others
    CHECK(e.compile(s) && near(e.box(0.0f)[1], -40.0f));

    CHECK(!withoutKey(s, arg(1), 1.0f));
    for (const float t : {0.0f, 0.5f, 1.5f}) {
        const auto p = withoutKey(s, arg(1), t);
        CHECK(p.has_value());
        if (p) put(*p);
    }
    CHECK(arg(1).is_numeric && near(arg(1).numeric_val, 320.0f));
    return 0;
}

int moving() {
    std::string s = kScript;
    const auto arg = [&](std::size_t i) { return *parseMaslCallAtLine(s, 4).positional(i); };
    const auto put = [&](const MaslArgPatch& p) { applyMaslPatches(s, {p}); };
    Engine e;

    // A formula keeps reacting to the music and gets a number behind it, which then only changes.
    put(movedBy(s, arg(2), 40.0f, 15.0f, 0.0f, 1000.0f, 500.0f));
    CHECK(arg(2).raw_value.find("bass") != std::string::npos && e.compile(s) && near(e.box(0.0f)[3] - e.box(0.0f)[1], 110.0f));
    put(movedBy(s, arg(2), 55.0f, -25.0f, 0.0f, 1000.0f, 500.0f));
    CHECK(e.compile(s) && near(e.box(0.0f)[3] - e.box(0.0f)[1], 60.0f));
    put(movedBy(s, arg(2), 30.0f, 10.0f, 0.0f, 1000.0f, 500.0f));

    put(movedBy(s, arg(0), 500.0f, 100.0f, 0.0f, 1000.0f, 500.0f)); // still a share of the width
    CHECK(arg(0).is_dim_ratio && near(arg(0).dim_ratio, 0.6f, 0.001f));

    put({arg(1).value_start, arg(1).value_end, "time > 1 ? 100 : 200"});
    put(movedBy(s, arg(1), 200.0f, 50.0f, 0.0f, 1000.0f, 500.0f));
    CHECK(e.compile(s));
    CHECK(near((e.box(0.0f)[1] + e.box(0.0f)[3]) / 2.0f, 250.0f) && near((e.box(2.0f)[1] + e.box(2.0f)[3]) / 2.0f, 150.0f));

    put({arg(1).value_start, arg(1).value_end, "keyframes(0s: 100, 2s: 200)"}); // dragging at a moment sets a keyframe there
    put(movedBy(s, arg(1), 150.0f, 50.0f, 1.0f, 1000.0f, 500.0f));
    CHECK(keyframesOf(s, arg(1)) && keyframesOf(s, arg(1))->stops.size() == 3u);
    CHECK(e.compile(s) && near((e.box(1.0f)[1] + e.box(1.0f)[3]) / 2.0f, 200.0f));
    return 0;
}

int words() {
    const auto note = [](double at, double length, const char* lyric) {
        VocalNoteData n;
        n.start_sec = at;
        n.duration_sec = length;
        n.lyric = lyric;
        return n;
    };
    const auto lines = lyricLines({note(1.0, 0.5, "hel-"), note(1.5, 0.5, "lo"), note(2.0, 0.5, "you"), note(2.5, 0.5, "-"),
                                   note(5.0, 0.5, "あ"), note(5.5, 0.5, "い"), note(6.0, 0.2, "<breath>"), note(6.5, 0.5, "{\"x\"}")});
    CHECK((lines.size()) == (std::size_t{3}));
    if (lines.size() == 3u) {
        CHECK((lines[0].text) == (std::string("hello you")));
        CHECK((lines[1].text) == (std::string("あい")));
        CHECK(near(lines[0].start_sec, 1.0f, 0.001f) && near(lines[0].end_sec, 3.4f, 0.001f));
    }
    std::string s = kScript;
    const auto at = writeLyrics(s, lines);
    CHECK(at.inserted);
    const auto call = parseMaslCallAtLine(s, at.inserted_line);
    CHECK(call.valid && call.fn_name == "text");
    Engine e;
    CHECK(e.compile(s));
    if (const char* err = masl_get_error(e.e); err && *err) std::fprintf(stderr, "%s\n", err);
    masl_eval_frame(e.e, 2.0f);
    const auto shown = masl_get_draw_cmd_count(e.e);
    masl_eval_frame(e.e, 3.9f);
    CHECK(shown > masl_get_draw_cmd_count(e.e));

    // Again with other words: only the lists change.
    const std::string look = s.substr(s.find("shot \"one\""));
    CHECK(writeLyrics(s, {{"new", 0.0f, 1.0f}}).inserted);
    CHECK(s.substr(s.find("shot \"one\"")) == look && s.find("hello") == std::string::npos && e.compile(s));

    CHECK(fitToSong(s, 61.5f, 0.0f) && e.compile(s) && near(masl_get_shot_duration_sec(e.e, 0u), 61.5f, 0.01f));
    CHECK(!fitToSong(s, 3.0f, 5.0f));
    return 0;
}

int effectsAndPictures() {
    std::string s = kScript + "shot \"two\" (2s) { circle(50, 50, 10, fill: #FFFFFF) }\n";
    Engine e;
    for (const auto& k : maslEffectKinds()) {
        CHECK(addEffect(s, "one", k.code));
        if (!e.compile(s)) std::fprintf(stderr, "%s: %s\n", k.name, masl_get_error(e.e));
        CHECK(e.compile(s));
    }
    CHECK(addEffect(s, "two", "blur(radius: 3)") && e.compile(s));
    auto fx = shotEffects(s, "one");
    CHECK(fx.size() == maslEffectKinds().size() && shotEffects(s, "two").size() == 1u);
    for (std::size_t i = 0u; i < fx.size(); ++i) for (const auto& set : maslEffectKinds()[i].settings) CHECK(fx[i].named(set.key) != nullptr);
    CHECK(applyMaslPatches(s, {withKey(s, *fx[1].named("radius"), 4.0f, 1.0f)}) && e.compile(s));
    CHECK(trackName(s, parseMaslKeyframeTracks(s).front()) == "blur radius");
    while (!(fx = shotEffects(s, "one")).empty()) CHECK(removeCall(s, fx[0]));
    CHECK(e.compile(s) && shotEffects(s, "two").size() == 1u);

    const std::string a = nameAsset(s, "pics/My Photo (2).png"), b = nameAsset(s, "other/My Photo 2.png");
    CHECK(a == "pic_My_Photo_2" && b == "pic_My_Photo_2_2" && nameAsset(s, "pics/My Photo (2).png") == a);
    CHECK(insertMaslStatementInShot(s, "blit(" + a + ", 0, 0, 100, 80, rotate: 10)", "one").inserted);
    if (!e.compile(s)) std::fprintf(stderr, "%s\n%s\n", masl_get_error(e.e), s.c_str());
    CHECK(e.compile(s));
    return 0;
}

int presetsAndNames() {
    Engine e;
    for (std::size_t i = 0u; i < maslPresetCatalog().size(); ++i) {
        const std::string id = maslPresetCatalog()[i].id;
        if (id == "shader_layer" || id == "scene3d_layer") continue;       // these need a file
        std::string s = kScript;
        const auto at = insertMaslStatementInShot(s, formatMaslPreset(i, 400.0f, 200.0f, 1000.0f, 500.0f), "one");
        const auto call = parseMaslCallAtLine(s, at.inserted_line);
        CHECK(at.inserted && call.valid);
        if (!e.compile(s)) std::fprintf(stderr, "%s: %s\n", id.c_str(), masl_get_error(e.e));
        CHECK(e.compile(s));
        // Every value that is offered can be animated.
        for (const auto& v : motionValues(call)) {
            std::string t = s;
            if (const auto* a = find(call, v)) CHECK(applyMaslPatches(t, {withKey(t, *a, 1.0f, 0.5f)}));
            else CHECK(upsertMaslNamedArg(t, call, v.key, "keyframes(0.5s: 1)"));
            if (!e.compile(t)) std::fprintf(stderr, "%s %s: %s\n", id.c_str(), v.label.c_str(), masl_get_error(e.e));
            CHECK(e.compile(t));
            CHECK(trackName(t, parseMaslKeyframeTracks(t).front()).find(v.label) != std::string::npos);
        }
    }
    return 0;
}

} // namespace

int main() {
    RUN(keys);
    RUN(moving);
    RUN(words);
    RUN(effectsAndPictures);
    RUN(presetsAndNames);
    return 0;
}

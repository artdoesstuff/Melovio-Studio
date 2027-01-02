// Unit tests for export metadata (WAV + watermark + FFmpeg), spectrogram zoom, and code editor model.
#include "check.hpp"
#include "dsp/StftWorker.hpp"
#include "engine/OfflineExporter.hpp"
#include "state/ProjectState.hpp"
#include "state/VisualGraph.hpp"
#include "state/MaslSourcePatcher.hpp"
#include "state/MaslTimelineModel.hpp"
#include "engine/MaslVideoExporter.hpp"
#include "ui/CodeEditorModel.hpp"

#include <wauvio/core/watermark.hpp>
#include <wauvio/ext/files/converter.hpp>
#ifdef MELOVIO_HAS_MASL
#include <masl.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace melovio::state;
using namespace melovio::engine;
using namespace melovio::dsp;
using namespace melovio::ui;

static const fs::path kDir = fs::temp_directory_path() / "melovio_features_test";

static std::string readAllBytes(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

static bool hasFourCcSubchunk(const std::string& bytes, const char id[4], const std::string& expected_val) {
    std::string needle(id, 4);
    std::size_t pos = 0u;
    while ((pos = bytes.find(needle, pos)) != std::string::npos) {
        if (pos + 8u <= bytes.size() && bytes.find(expected_val, pos + 8u) < pos + 8u + expected_val.size() + 4u)
            return true;
        ++pos;
    }
    return false;
}

static Project makeShortToneProject() {
    Project p;
    p.name = "Credit Test";
    auto a = std::make_shared<AudioAsset>();
    a->id = p.allocateId();
    a->display_name = "sine";
    a->sample_rate = 48000u;
    a->left.resize(24000u);
    a->right.resize(24000u);
    for (std::size_t i = 0u; i < a->left.size(); ++i) {
        const float s = 0.25f * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(i) / 48000.0f);
        a->left[i] = s;
        a->right[i] = s;
    }
    a->provenance = wauvio::PROVENANCE_COMPOSE;
    p.registerAsset(a);

    Track tr = p.makeTrack(TrackType::Audio, "Lead Synth");
    tr.clips.push_back({p.allocateId(), "clip1", a->id, 0.0, 0.5});
    p.tracks.push_back(std::move(tr));
    return p;
}

static ExportMetadata sampleMetadata() {
    ExportMetadata m;
    m.title = "Starlight Over KL";
    m.artist = "ArtDoesStuff";
    m.composer = "Yune Composer";
    m.album = "Neon Horizons";
    m.album_artist = "ArtDoesStuff";
    m.genre = "Electronic";
    m.year = "2027";
    m.track = "1/8";
    m.copyright = "(c) 2027 ArtDoesStuff";
    m.comment = "Mixed in Melovio Studio";
    return m;
}

static int wavExportPreservesWatermarkAndWritesCredits() {
    const Project p = makeShortToneProject();
    ExportOptions opts;
    opts.output_path = (kDir / "credited.wav").string();
    opts.bit_depth = 24;
    opts.sample_rate = 48000u;
    opts.metadata = sampleMetadata();

    std::string err;
    CHECK(OfflineExporter::exportSync(p, opts, nullptr, &err));

    // Wauvio watermark chunk + LIST/INFO must remain valid!
    const auto wm = wauvio::watermark::read_wav_metadata_file(opts.output_path);
    CHECK(wm.has_wauv_chunk && wm.crc_valid && wm.has_list_info);
    CHECK(!wm.software_name.empty());
    CHECK(wm.comment_sig.find("WAUVIO_SIG=") != std::string::npos);

    const std::string raw = readAllBytes(opts.output_path);
    CHECK(hasFourCcSubchunk(raw, "INAM", opts.metadata.title));
    CHECK(hasFourCcSubchunk(raw, "IART", opts.metadata.artist));
    CHECK(hasFourCcSubchunk(raw, "IMUS", opts.metadata.composer));
    CHECK(hasFourCcSubchunk(raw, "IPRD", opts.metadata.album));
    CHECK(hasFourCcSubchunk(raw, "IGNR", opts.metadata.genre));
    CHECK(hasFourCcSubchunk(raw, "ICRD", opts.metadata.year));
    CHECK(hasFourCcSubchunk(raw, "ITRK", opts.metadata.track));
    CHECK(hasFourCcSubchunk(raw, "ICOP", opts.metadata.copyright));
    CHECK(hasFourCcSubchunk(raw, "ISBJ", opts.metadata.comment));

    // Verify ID3v2.4 chunk frames
    CHECK(raw.find("id3 ") != std::string::npos);
    CHECK(raw.find("TIT2") != std::string::npos);
    CHECK(raw.find("TPE1") != std::string::npos);
    CHECK(raw.find("TCOM") != std::string::npos);
    CHECK(raw.find("TALB") != std::string::npos);
    CHECK(raw.find("TPE2") != std::string::npos);
    CHECK(raw.find("TCON") != std::string::npos);
    CHECK(raw.find("TDRC") != std::string::npos);
    CHECK(raw.find("TRCK") != std::string::npos);
    CHECK(raw.find("TCOP") != std::string::npos);
    CHECK(raw.find("COMM") != std::string::npos);
    return 0;
}

static int ffmpegExportsWriteCredits() {
    if (!wauvio::files::ffmpeg_available()) return 0; // Skip gracefully if FFmpeg absent
    const Project p = makeShortToneProject();
    for (const char* ext : {".flac", ".mp3"}) {
        ExportOptions opts;
        opts.output_path = (kDir / (std::string("credited") + ext)).string();
        opts.bit_depth = 24;
        opts.sample_rate = 48000u;
        opts.metadata = sampleMetadata();
        std::string err;
        CHECK(OfflineExporter::exportSync(p, opts, nullptr, &err));

        const fs::path probe_out = kDir / (std::string("probe") + ext + ".txt");
        const std::string cmd = "ffprobe -v quiet -show_entries format_tags -of default=noprint_wrappers=1 \"" +
                                opts.output_path + "\" > \"" + probe_out.string() + "\"";
        CHECK(std::system(cmd.c_str()) == 0);
        const std::string tags = readAllBytes(probe_out);
        CHECK(tags.find("Starlight Over KL") != std::string::npos);
        CHECK(tags.find("ArtDoesStuff") != std::string::npos);
        CHECK(tags.find("Yune Composer") != std::string::npos);
        CHECK(tags.find("Neon Horizons") != std::string::npos);
        CHECK(tags.find("Electronic") != std::string::npos);
        CHECK(tags.find("Mixed in Melovio Studio") != std::string::npos);
        CHECK(tags.find("WAUVIO_SIG") != std::string::npos);
    }
    return 0;
}

static int spectrogramZoomSlicesTimeAndFrequency() {
    AudioAsset asset;
    asset.id = 42u;
    asset.sample_rate = 48000u;
    const std::size_t n = 48000u;
    asset.left.resize(n);
    asset.right.resize(n);
    for (std::size_t i = 0u; i < n; ++i) {
        const float freq = (i < n / 2u) ? 440.0f : 4000.0f;
        const float s = 0.7f * std::sin(2.0f * 3.14159265f * freq * static_cast<float>(i) / 48000.0f);
        asset.left[i] = s;
        asset.right[i] = s;
    }

    auto luma = [](const SpectrogramImage& img) {
        double sum = 0.0;
        for (std::size_t i = 0u; i + 3u < img.rgba.size(); i += 4u)
            sum += img.rgba[i] + img.rgba[i + 1u] + img.rgba[i + 2u];
        return sum / static_cast<double>(std::max<std::size_t>(1u, img.width * img.height));
    };

    SpectrogramSettings base;
    base.fft_size = 2048;
    base.scale = FreqScale::Linear;
    base.max_width = 128;
    base.height = 128;
    base.min_freq_hz = 200.0;
    base.max_freq_hz = 1200.0;

    // First half has 440 Hz (bright in 200-1200 Hz band); second half has 4000 Hz (dark in 200-1200 Hz band)
    auto low_first = base;
    low_first.start_sample = 4000u;
    low_first.end_sample = 20000u;
    auto img_low_first = StftWorker::computeSync(asset, low_first);
    CHECK(img_low_first->start_sample == 4000u && img_low_first->end_sample == 20000u);
    CHECK(std::fabs(img_low_first->min_freq_hz - 200.0) < 0.5 && std::fabs(img_low_first->max_freq_hz - 1200.0) < 0.5);

    auto low_second = base;
    low_second.start_sample = 28000u;
    low_second.end_sample = 44000u;
    auto img_low_second = StftWorker::computeSync(asset, low_second);
    CHECK(luma(*img_low_first) > luma(*img_low_second) * 2.0);

    // In 3000-5000 Hz band, second half (4000 Hz) must be much brighter than first half
    auto high_second = low_second;
    high_second.min_freq_hz = 3000.0;
    high_second.max_freq_hz = 5000.0;
    auto img_high_second = StftWorker::computeSync(asset, high_second);
    CHECK(luma(*img_high_second) > luma(*img_low_second) * 2.0);
    return 0;
}

static int codeModelTokenizesAndCompletes() {
    // MASL 0.7.1 tokenization
    bool block = false;
    const auto m1 = tokenizeLine(CodeLanguage::Masl, "import \"shared.masl\" // comment", block);
    CHECK(!block && !m1.empty());
    CHECK(m1[0].kind == TokenKind::Keyword);
    CHECK(m1[1].kind == TokenKind::String);
    CHECK(m1[2].kind == TokenKind::Comment);

    const auto m2 = tokenizeLine(CodeLanguage::Masl, "shader_rect(0, 0, width, height, color: #48E8D2)", block);
    bool saw_fn = false, saw_color = false, saw_param = false, saw_builtin = false;
    for (const auto& t : m2) {
        if (t.kind == TokenKind::Function) saw_fn = true;
        if (t.kind == TokenKind::Color) saw_color = true;
        if (t.kind == TokenKind::Param) saw_param = true;
        if (t.kind == TokenKind::Builtin) saw_builtin = true;
    }
    CHECK(saw_fn && saw_color && saw_param && saw_builtin);

    // Multi-line block comment state
    const auto bc1 = tokenizeLine(CodeLanguage::Masl, "/* start", block);
    CHECK(block && bc1.size() == 1u && bc1[0].kind == TokenKind::Comment);
    const auto bc2 = tokenizeLine(CodeLanguage::Masl, "end */ let x = 4bars", block);
    CHECK(!block && bc2.size() >= 3u && bc2[0].kind == TokenKind::Comment);

    // Wauvio Score tokenization
    bool sblock = false;
    const auto s1 = tokenizeLine(CodeLanguage::WauvioScore, "Cmaj7/2 @mf !stac # hi", sblock);
    bool saw_chord = false, saw_dyn = false, saw_art = false, saw_scomment = false;
    for (const auto& t : s1) {
        if (t.kind == TokenKind::NoteChord) saw_chord = true;
        if (t.kind == TokenKind::Builtin) saw_dyn = true;
        if (t.kind == TokenKind::Control) saw_art = true;
        if (t.kind == TokenKind::Comment) saw_scomment = true;
    }
    CHECK(saw_chord && saw_dyn && saw_art && saw_scomment);

    // Autocomplete & cross-script symbols
    const std::string masl_src = "palette {\n  neon_cyan: #48E8D2\n}\nfn my_helper(x) { return x }\n";
    const auto syms = extractDeclaredSymbols(CodeLanguage::Masl, masl_src);
    CHECK(std::find(syms.begin(), syms.end(), "neon_cyan") != syms.end());
    CHECK(std::find(syms.begin(), syms.end(), "my_helper") != syms.end());

    const std::string cursor_buf = "let v = my_h";
    const auto comps = collectCompletions(CodeLanguage::Masl, cursor_buf, cursor_buf.size(), {"my_helper"});
    CHECK(!comps.empty() && comps[0].label == "my_helper");

    const std::string score_buf = "fx=rev";
    const auto scomps = collectCompletions(CodeLanguage::WauvioScore, score_buf, score_buf.size(), {}, {"RhodesMarkI"});
    CHECK(!scomps.empty() && scomps[0].label == "reverb");

    const std::string dyn_buf = "@";
    const auto dcomps = collectCompletions(CodeLanguage::WauvioScore, dyn_buf, dyn_buf.size());
    CHECK(dcomps.size() >= 6u);

    // MASL 1.0 suite extension detection, tokenization & completion
    CHECK(detectCodeLanguageFromPath("fx/waves.mssl") == CodeLanguage::Mssl);
    CHECK(detectCodeLanguageFromPath("models/totem.MSSO") == CodeLanguage::Masl);
    CHECK(detectCodeLanguageFromPath("models/totem.msobj") == CodeLanguage::MsObj3D);
    CHECK(detectCodeLanguageFromPath("scenes/stage.msscene") == CodeLanguage::MsScene3D);
    CHECK(detectCodeLanguageFromPath("song.wscore") == CodeLanguage::WauvioScore);
    CHECK(detectCodeLanguageFromPath("main.masl") == CodeLanguage::Masl);

    bool mb = false;
    const auto mt1 = tokenizeLine(CodeLanguage::Mssl, "shader \"w\" { param speed: 1.5 }", mb);
    CHECK(!mt1.empty() && mt1[0].kind == TokenKind::Keyword && mt1[1].kind == TokenKind::String);
    const auto mssl_comps = collectCompletions(CodeLanguage::Mssl, "sdf_r", 5u);
    CHECK(!mssl_comps.empty() && mssl_comps[0].label == "sdf_ring");

    const auto ot1 = tokenizeLine(CodeLanguage::MsObj3D, "smooth_union(k: 0.2) { torus(major: 1) }", mb);
    CHECK(!ot1.empty() && ot1[0].kind == TokenKind::Keyword);
    const auto obj_syms = extractDeclaredSymbols(CodeLanguage::MsObj3D, "object totem {\n  material glow {}\n}");
    CHECK(std::find(obj_syms.begin(), obj_syms.end(), "totem") != obj_syms.end());
    CHECK(std::find(obj_syms.begin(), obj_syms.end(), "glow") != obj_syms.end());

    const auto st1 = tokenizeLine(CodeLanguage::MsScene3D, "camera3d main { pos: (0, 1, 4) }", mb);
    CHECK(!st1.empty() && st1[0].kind == TokenKind::Keyword);
    const auto sc_comps = collectCompletions(CodeLanguage::MsScene3D, "cam", 3u);
    CHECK(!sc_comps.empty() && sc_comps[0].label == "camera3d");
    return 0;
}

static int ideHelpersAutoCloseAndIndent() {
    CHECK(matchingCloseChar('{') == '}');
    CHECK(matchingCloseChar('(') == ')');
    CHECK(matchingCloseChar('[') == ']');
    CHECK(matchingCloseChar('"') == '"');
    CHECK(matchingCloseChar('a') == '\0');

    CHECK(shouldAutoClose('{', "", 0u));
    CHECK(shouldAutoClose('(', "fn foo)", 6u));
    CHECK(shouldAutoClose('[', "let a = \n", 8u));
    CHECK(!shouldAutoClose('(', "foobar", 3u));  // before 'b'
    CHECK(shouldAutoClose('"', "let s = ", 8u));
    CHECK(!shouldAutoClose('"', "let s = \"", 9u));
    CHECK(!shouldAutoClose('"', "let s = \\", 9u));
    CHECK(!shouldAutoClose('"', "word", 4u));
    CHECK(!shouldAutoClose('"', "\"\"", 1u));

    // Multi-line indent (forward selection)
    const std::string src = "a\nb\nc";
    const auto ind1 = indentLines(src, 0, 5, 5, 4);
    CHECK(ind1.changed && ind1.text == "    a\n    b\n    c");
    CHECK(ind1.sel_start == 4 && ind1.sel_end == 17 && ind1.cursor == 17);

    // Multi-line indent ending right after newline excludes trailing line
    const auto ind2 = indentLines("a\nb\nc", 0, 4, 4, 4);
    CHECK(ind2.changed && ind2.text == "    a\n    b\nc");

    // Multi-line unindent (spaces + tabs)
    const auto un1 = unindentLines("    a\n\tb\n  c", 0, 12, 12, 4);
    CHECK(un1.changed && un1.text == "a\nb\nc");
    CHECK(un1.sel_start == 0 && un1.sel_end == 5 && un1.cursor == 5);

    // Single-line unindent with no selection
    const auto un2 = unindentLines("    hello\nworld", 6, 6, 6, 4);
    CHECK(un2.changed && un2.text == "hello\nworld");
    CHECK(un2.cursor == 2 && un2.sel_start == 2 && un2.sel_end == 2);

    // No-op unindent when line has no leading whitespace
    const auto un3 = unindentLines("plain", 2, 2, 2, 4);
    CHECK(!un3.changed && un3.text == "plain");
    return 0;
}

#ifdef MELOVIO_HAS_MASL
static int masl10MsslAndUpgrades() {
    masl_engine_t* eng = masl_create(2u * 1024u * 1024u);
    CHECK(eng != nullptr);

    // 1. Draw .mssl transpilation (hex, type inference, fn, named-arg stripping, audio uniforms)
    const std::string draw_mssl = R"MSSL(
shader "waves" (draw) {
  param speed: 2.0
  color glow: #38D9C8
  color deep: #131418
  fn pulse_val(x) {
    return 0.5 + 0.5 * sin(x)
  }
  pixel {
    let p = uv - vec2(0.5, 0.5)
    let ring = sdf_ring(p, r: 0.25, width: 0.04)
    let k = pulse_val(uv.x * 8.0 + time * speed + bass)
    let col = mix(deep, glow, k)
    out with_alpha(col, 1.0 - smoothstep(0.0, 0.02, ring))
  }
}
)MSSL";
    CHECK(masl_compile_mssl_to_glsl(eng, draw_mssl.data(), draw_mssl.size(), true));
    const std::string draw_glsl = masl_get_transpiled_glsl(eng);
    CHECK(draw_glsl.find("#version 330 core") != std::string::npos);
    CHECK(draw_glsl.find("uAudio") != std::string::npos);
    CHECK(draw_glsl.find("uBeat") != std::string::npos);
    CHECK(draw_glsl.find("sdf_ring(p, 0.25, 0.04)") != std::string::npos);
    CHECK(draw_glsl.find("vec4 col = mix(deep, glow, k);") != std::string::npos);
    CHECK(draw_glsl.find("float pulse_val(float x)") != std::string::npos);

    // 2. Post .mssl transpilation (`sample(` -> `mssl_sample(` avoiding GLSL reserved keyword)
    const std::string post_mssl = R"MSSL(
shader "shift" (post) {
  param shift: 0.01
  pixel {
    let r = sample(uv + vec2(shift, 0.0)).r
    let g = sample(uv).g
    let b = sample(uv - vec2(shift, 0.0)).b
    out vec4(r, g, b, 1.0)
  }
}
)MSSL";
    CHECK(masl_compile_mssl_to_glsl(eng, post_mssl.data(), post_mssl.size(), false));
    const std::string post_glsl = masl_get_transpiled_glsl(eng);
    CHECK(post_glsl.find("mssl_sample(") != std::string::npos);
    CHECK(post_glsl.find("sample(") == post_glsl.find("mssl_sample(") + 5u);

    // Error reporting on missing pixel {} block
    const std::string bad_mssl = "shader \"broken\" (draw) { param x: 1.0 }";
    CHECK(!masl_compile_mssl_to_glsl(eng, bad_mssl.data(), bad_mssl.size(), true));
    CHECK(std::string(masl_get_error(eng)).find("pixel") != std::string::npos);

    // 3. Live preview compilation for both draw and post .mssl
    CHECK(masl_compile_mssl_preview(eng, draw_mssl.data(), draw_mssl.size()));
    CHECK(masl_eval_frame(eng, 0.5f) != nullptr);
    CHECK(masl_get_draw_cmd_count(eng) >= 1u);
    CHECK(masl_compile_mssl_preview(eng, post_mssl.data(), post_mssl.size()));
    CHECK(masl_eval_frame(eng, 0.5f) != nullptr);
    CHECK(masl_get_draw_cmd_count(eng) >= 2u);

    // 4. .masl script loading temp .mssl files with named args (draw + post)
    const fs::path wave_path = kDir / "wave.mssl";
    const fs::path fx_path = kDir / "fx.mssl";
    { std::ofstream f(wave_path); f << draw_mssl; }
    { std::ofstream f(fx_path); f << post_mssl; }
    const fs::path masl_path = kDir / "scene.masl";
    const std::string masl_src = R"MASL(
canvas 640x360 @ 60fps
shot "s1" (4s) {
  shader_rect(0, 0, width, height, "wave.mssl", speed: 2.5, glow: #38D9C8)
  post { shader("fx.mssl", shift: 0.02) }
}
)MASL";
    { std::ofstream f(masl_path); f << masl_src; }
    CHECK(masl_compile_with_path(eng, masl_src.data(), masl_src.size(), masl_path.string().c_str()));
    CHECK(masl_eval_frame(eng, 1.0f) != nullptr);
    CHECK(masl_get_draw_cmd_count(eng) == 1u);
    float bbox[4]{};
    uint32_t sline = 0u, ptype = 0u;
    CHECK(masl_get_draw_cmd_bounds(eng, 0u, bbox, &sline, &ptype));
    CHECK(sline == 4u);
    CHECK(std::fabs(bbox[2] - 640.0f) < 1.0f && std::fabs(bbox[3] - 360.0f) < 1.0f);

    // 5. 64-stop keyframes() (> old 32-stop limit)
    std::string kf_src = "canvas 640x360 @ 60fps\nshot \"kf\" (64s) {\n  let x = keyframes(";
    for (int i = 0; i < 64; ++i) {
        if (i > 0) kf_src += ", ";
        kf_src += std::to_string(i) + "s: " + std::to_string(i * 10);
    }
    kf_src += ")\n  rect(x, 10, 20, 20, fill: #FFFFFF)\n}\n";
    CHECK(masl_compile(eng, kf_src.data(), kf_src.size()));
    CHECK(masl_eval_frame(eng, 50.5f) != nullptr);
    CHECK(masl_get_draw_cmd_bounds(eng, 0u, bbox, &sline, &ptype));
    CHECK(std::fabs(bbox[0] - 505.0f) < 1.0f);
    CHECK(sline == 4u);

    // 6. cubic_bezier(t, x1, y1, x2, y2) easing builtin
    const std::string bez_src = R"MASL(
canvas 640x360 @ 60fps
shot "bez" (1s) {
  let e0 = cubic_bezier(0.0, 0.25, 0.1, 0.25, 1.0)
  let em = cubic_bezier(0.5, 0.25, 0.1, 0.25, 1.0)
  let e1 = cubic_bezier(1.0, 0.25, 0.1, 0.25, 1.0)
  rect(e0 * 100.0, 0, 10, 10, fill: #FFFFFF)
  rect(em * 100.0, 20, 10, 10, fill: #FFFFFF)
  rect(e1 * 100.0, 40, 10, 10, fill: #FFFFFF)
}
)MASL";
    CHECK(masl_compile(eng, bez_src.data(), bez_src.size()));
    CHECK(masl_eval_frame(eng, 0.2f) != nullptr);
    CHECK(masl_get_draw_cmd_count(eng) == 3u);
    CHECK(masl_get_draw_cmd_bounds(eng, 0u, bbox, &sline, &ptype));
    CHECK(std::fabs(bbox[0] - 0.0f) < 0.1f && sline == 7u);
    CHECK(masl_get_draw_cmd_bounds(eng, 1u, bbox, &sline, &ptype));
    CHECK(bbox[0] > 70.0f && bbox[0] < 90.0f && sline == 8u); // CSS ease at 0.5 is ~0.802
    CHECK(masl_get_draw_cmd_bounds(eng, 2u, bbox, &sline, &ptype));
    CHECK(std::fabs(bbox[0] - 100.0f) < 0.1f && sline == 9u);

    masl_destroy(eng);
    return 0;
}
#endif

static int declarationsAndColors() {
    const std::string masl = "palette {\n  mint: #48E8D2\n}\nassets {\n  logo: \"a.png\"\n}\n// fn pulse_it(t)\nfn pulse_it(t) { return t }\n"
                             "shot \"intro\" (4s) {\n  let k = pulse_it(time)\n  circle(1, 2, r: k, fill: mint)\n}\n";
    CHECK(findDeclarationLine(CodeLanguage::Masl, masl, "mint") == 2);
    CHECK(findDeclarationLine(CodeLanguage::Masl, masl, "logo") == 5);
    CHECK(findDeclarationLine(CodeLanguage::Masl, masl, "pulse_it") == 8);
    CHECK(findDeclarationLine(CodeLanguage::Masl, masl, "intro") == 9);
    CHECK(findDeclarationLine(CodeLanguage::Masl, masl, "k") == 10);
    CHECK(findDeclarationLine(CodeLanguage::Masl, masl, "circle") == 0);
    CHECK(findDeclarationLine(CodeLanguage::MsObj3D, "object \"gem\" {\n  material a { color: #FFF }\n  sphere(r: 1, mat: a)\n}", "a") == 2);
    float c[4];
    CHECK(parseHexColor("#F80", c) && c[0] == 1.0f && std::fabs(c[1] - 136.0f / 255.0f) < 1e-5f && c[3] == 1.0f);
    CHECK(parseHexColor("#11223380", c) && std::fabs(c[3] - 128.0f / 255.0f) < 1e-5f);
    CHECK(!parseHexColor("#12345", c) && !parseHexColor("#GGG", c) && !parseHexColor("", c));
    return 0;
}

// A curve of its own on a keyframe: the timeline and the engine agree on it.
static int bezierEasing() {
    std::string src = "canvas 1280x720 @ 60fps\nshot \"s\" (4s) {\n  let x = keyframes(0s: 0, 2s: 1000 ease bezier(0.8, 0, 0.9, 0.4), 3s: 0)\n"
                      "  circle(x, 100, r: 10, fill: #FFF)\n}\n";
    auto tracks = parseMaslKeyframeTracks(src);
    CHECK(tracks.size() == 1u && tracks[0].stops.size() == 3u);
    float c[4];
    CHECK(parseMaslEaseCurve(tracks[0].stops[1].ease, c) && c[0] == 0.8f && c[3] == 0.4f);
    CHECK(!parseMaslEaseCurve("quad_out", c) && !parseMaslEaseCurve("bezier(1, 2, 3)", c) && !parseMaslEaseCurve("bezier(1, 2, 3, x)", c));
    CHECK(formatMaslEaseCurve(-1.0f, 1.25f, 0.5f, -0.5f) == "bezier(0, 1.25, 0.5, -0.5)");
#ifdef MELOVIO_HAS_MASL
    masl_engine_t* eng = masl_create(1024u * 1024u);
    CHECK(masl_compile(eng, src.data(), src.size()));
    for (const float t : {0.3f, 1.0f, 1.7f, 2.5f}) {
        CHECK(masl_eval_frame(eng, t) != nullptr);
        float box[4];
        std::uint32_t line = 0u, type = 0u;
        bool found = false;
        for (std::uint32_t i = 0u; i < masl_get_draw_cmd_count(eng) && !found; ++i)
            if (masl_get_draw_cmd_bounds(eng, i, box, &line, &type) && line == 4u) found = true;
        CHECK(found);
        CHECK(std::fabs((box[0] + box[2]) * 0.5f - evalMaslKeyframeTrack(tracks[0], t)) < 3.0f);
    }
    for (const char* wrong : {"bezier(2, 0, 1, 1)", "bezier(0, 0, 1)", "bezier"}) {
        const std::string bad = "canvas 64x64 @ 60fps\nshot \"s\" (4s) {\n  let x = keyframes(0s: 0, 2s: 1 ease " + std::string(wrong) + ")\n}\n";
        CHECK(!masl_compile(eng, bad.data(), bad.size()));
    }
    masl_destroy(eng);
#endif
    auto stops = tracks[0].stops;
    stops[1].value = 5.0f;
    CHECK(patchMaslKeyframeTrack(src, tracks[0], stops));
    CHECK(src.find("2s: 5 ease bezier(0.8, 0, 0.9, 0.4), 3s: 0)") != std::string::npos);
    return 0;
}

// Every node in a graph of its own, and every choice of it, makes code that the transpiler takes.
static int visualGraphNodePacks() {
    for (const NodeDef& def : allVisualNodeDefs()) {
        const bool solid = def.category == NodeCategory::Shape3D;
        if (def.category == NodeCategory::Output || def.outputs.empty()) continue;
        std::vector<std::pair<std::string, std::string>> choices{{}};
        for (const auto& p : def.default_params)
            for (const char* c : visualParamChoices(def.type_id, p.name)) choices.emplace_back(p.name, c);
        for (const auto& [param, choice] : choices) for (std::uint32_t pin = 0u; pin < def.outputs.size(); ++pin) {
            VisualGraphDoc doc;
            doc.name = "one";
            doc.nodes.push_back(makeVisualNode(1u, def.type_id, 0.0f, 0.0f));
            for (auto& p : doc.nodes[0].params) if (p.name == param) p.str = choice;
            const auto type = def.outputs[pin].type;
            const auto add = [&](const char* t) { doc.nodes.push_back(makeVisualNode(nextVisualNodeId(doc), t, 0.0f, 0.0f)); return doc.nodes.back().id; };
            const auto link = [&](std::uint32_t f, std::uint32_t fp, std::uint32_t t, std::uint32_t tp) { doc.links.push_back({nextVisualLinkId(doc), f, fp, t, tp}); };
            if (solid) {
                const auto shape = type == PinType::Material ? add("shape3d") : 1u, out = add("output_object");
                if (shape != 1u) link(1u, pin, shape, 3u);
                link(shape, 0u, out, 0u);
                for (std::uint32_t i = 0u; i < def.inputs.size(); ++i) if (def.inputs[i].type == PinType::Shape) link(add("shape3d"), 0u, 1u, i);
            } else {
                const auto out = add(def.category == NodeCategory::Picture || std::string(def.type_id) == "sample_post" ? "output_post" : "output_draw");
                if (type == PinType::Color) link(1u, pin, out, 0u);
                else if (type == PinType::Float) link(1u, pin, out, 1u);
                else { const auto split = add("vec2_split"); link(1u, pin, split, 0u); link(split, 2u, out, 1u); }
            }
            const auto r = compileVisualGraphToMssl(doc);
            if (!r.ok) std::printf("%s %s: %s\n", def.type_id, choice.c_str(), r.error.c_str());
            CHECK(r.ok);
#ifdef MELOVIO_HAS_MASL
            masl_engine_t* eng = masl_create(1024u * 1024u);
            const bool ok = solid ? masl_compile_sdf3d_to_glsl(eng, r.mssl.data(), r.mssl.size(), false, nullptr)
                                  : masl_compile_mssl_preview(eng, r.mssl.data(), r.mssl.size());
            if (!ok) std::printf("%s %s: %s\n%s\n", def.type_id, choice.c_str(), masl_get_error(eng), r.mssl.c_str());
            // So that a shader compiler can look at it as well.
            if (const char* dir = std::getenv("MELOVIO_GLSL_DIR"))
                std::ofstream(fs::path(dir) / (std::string(def.type_id) + "_" + choice + "_" + std::to_string(pin) + ".frag")) << masl_get_transpiled_glsl(eng);
            masl_destroy(eng);
            CHECK(ok);
#endif
        }
    }

    // A range of an exported value is written down for the Inspector.
    VisualGraphDoc draw = makeStarterDrawGraph();
    for (auto& p : draw.nodes[2].params) if (p.name == "max") p.num[0] = 5.0f;
    CHECK(compileVisualGraphToMssl(draw).mssl.find("param wave_speed: 2.2 // 0.0..5.0") != std::string::npos);

    // Copies keep the wires between them and get names of their own.
    const auto copied = copyVisualNodes(draw, {2u, 3u, 4u, 9u});
    CHECK(copied.nodes.size() == 3u && copied.links.size() == 2u);
    const auto made = pasteVisualNodes(draw, copied, 10.0f, 20.0f);
    CHECK(made.size() == 3u && draw.nodes.size() == 12u && draw.links.size() == 10u);
    CHECK(draw.nodes[10].params[0].str == "wave_speed2" && draw.nodes[9].x == draw.nodes[1].x + 10.0f);

    // 3D graphs: pixels have no place there, and a shape that is doubled again and again comes to an end.
    VisualGraphDoc gem = makeStarterObjectGraph();
    CHECK(gem.graph_kind == "sdf3d" && gem.compiled_mssl.find("octahedron") != std::string::npos);
    gem.nodes.push_back(makeVisualNode(50u, "noise", 0.0f, 0.0f));
    gem.links.push_back({50u, 50u, 0u, 4u, 0u});
    const auto wrong = compileVisualGraphToMssl(gem);
    CHECK(!wrong.ok && wrong.error.find("pixels") != std::string::npos);
    VisualGraphDoc many;
    many.nodes.push_back(makeVisualNode(1u, "shape3d", 0.0f, 0.0f));
    for (std::uint32_t i = 2u; i < 32u; ++i) {
        many.nodes.push_back(makeVisualNode(i, "combine3d", 0.0f, 0.0f));
        many.links.push_back({i * 2u, i - 1u, 0u, i, 0u});
        many.links.push_back({i * 2u + 1u, i - 1u, 0u, i, 1u});
    }
    many.nodes.push_back(makeVisualNode(40u, "output_object", 0.0f, 0.0f));
    many.links.push_back({99u, 31u, 0u, 40u, 0u});
    CHECK(!compileVisualGraphToMssl(many).ok);
    return 0;
}

static int visualGraphCaskAndCodegen() {
    // 1. Starter draw & post graphs compile to valid .mssl
    VisualGraphDoc draw = makeStarterDrawGraph();
    CHECK(!draw.compiled_mssl.empty());
    CHECK(draw.graph_kind == "shader_draw");
    CHECK(draw.compiled_mssl.find("shader \"neon_ring_waves\" (draw)") != std::string::npos);

    VisualGraphDoc post = makeStarterPostGraph();
    CHECK(!post.compiled_mssl.empty());
    CHECK(post.graph_kind == "shader_post");
    CHECK(post.compiled_mssl.find("shader \"audio_tint_post\" (post)") != std::string::npos);

    // 2. Cycle detection rejects self-loops & indirect cycles, permits valid DAG edges
    CHECK(visualGraphWouldCreateCycle(draw, 1u, 1u));   // self-loop
    CHECK(visualGraphWouldCreateCycle(draw, 9u, 1u));   // output -> uv creates cycle
    CHECK(visualGraphWouldCreateCycle(draw, 8u, 2u));   // mix -> time creates cycle
    CHECK(!visualGraphWouldCreateCycle(draw, 2u, 7u));  // valid new forward edge

    // 3. Cask v1 .msvsm save/load round-trip preserves nodes, links, params & embedded compiled_mssl
    const fs::path msvsm_path = kDir / "test_shader.msvsm";
    std::string err;
    CHECK(saveVisualGraphCask(msvsm_path.string(), draw, err));
    CHECK(isMsvsmPath(msvsm_path.string()));
    CHECK(!isMsvsmPath("test_shader.mssl"));

    VisualGraphDoc loaded;
    CHECK(loadVisualGraphCask(msvsm_path.string(), loaded, err));
    CHECK(loaded.version == draw.version);
    CHECK(loaded.name == draw.name);
    CHECK(loaded.graph_kind == draw.graph_kind);
    CHECK(loaded.nodes.size() == draw.nodes.size());
    CHECK(loaded.links.size() == draw.links.size());
    CHECK(loaded.compiled_mssl == draw.compiled_mssl);
    CHECK(!loaded.nodes[2].params.empty() && loaded.nodes[2].params[0].str == "wave_speed");

    // 4. End-to-end: generated .mssl compiles cleanly through MASL 1.0 transpiler & live preview
#ifdef MELOVIO_HAS_MASL
    masl_engine_t* eng = masl_create(2u * 1024u * 1024u);
    CHECK(eng != nullptr);
    CHECK(masl_compile_mssl_to_glsl(eng, draw.compiled_mssl.data(), draw.compiled_mssl.size(), true));
    CHECK(masl_compile_mssl_preview(eng, draw.compiled_mssl.data(), draw.compiled_mssl.size()));
    CHECK(masl_eval_frame(eng, 0.5f) != nullptr);

    CHECK(masl_compile_mssl_to_glsl(eng, post.compiled_mssl.data(), post.compiled_mssl.size(), false));
    CHECK(masl_compile_mssl_preview(eng, post.compiled_mssl.data(), post.compiled_mssl.size()));
    CHECK(masl_eval_frame(eng, 0.5f) != nullptr);
    masl_destroy(eng);
#endif
    return 0;
}

int maslSourcePatcherAndPresets() {
    using namespace melovio::state;

    // 1. Preset catalog non-empty and formats cleanly at drop coords
    const auto& cat = maslPresetCatalog();
    CHECK(cat.size() >= 8u);
    for (std::size_t i = 0u; i < cat.size(); ++i) {
        const std::string code = formatMaslPreset(i, 420.0f, 310.0f, 1280.0f, 720.0f);
        CHECK(!code.empty());
    }
    const std::string drop_shader = formatMaslShaderDrop("neon.mssl", 640.0f, 360.0f, 1280.0f, 720.0f);
    CHECK(drop_shader.find("shader_rect(") == 0u);
    CHECK(drop_shader.find("\"neon.mssl\"") != std::string::npos);

    // 2. Smart shot/layer insertion returns exact 1-based line number
    std::string script = R"MASL(canvas 1280x720 @ 60fps
shot "intro" (2.0s) {
  layer bg {
    rect(0, 0, width, height, fill: #0B0C0F)
  }
  layer fg {
    text("Hello \"World\"", width * 0.5, height * 0.4, size: 64, color: #ECEFF5)
  }
}
)MASL";
    const std::string circle_stmt = formatMaslPreset(0u, 500.0f, 320.0f, 1280.0f, 720.0f);
    const MaslInsertResult ins = insertMaslStatementInShot(script, circle_stmt, "intro");
    CHECK(ins.inserted);
    CHECK(ins.inserted_line == 8);

    // 3. Call parser handles literals, ratios, hex colors, with_alpha(), and escaped strings
    const ParsedMaslCall txt_call = parseMaslCallAtLine(script, 7);
    CHECK(txt_call.valid && txt_call.fn_name == "text");
    CHECK(txt_call.positional(0) && txt_call.positional(0)->is_string &&
          txt_call.positional(0)->string_val == "Hello \"World\"");
    CHECK(txt_call.positional(1) && txt_call.positional(1)->is_dim_ratio &&
          txt_call.positional(1)->dim_axis == 'w' && std::fabs(txt_call.positional(1)->dim_ratio - 0.5f) < 1e-4f);
    CHECK(txt_call.named("size") && txt_call.named("size")->is_numeric &&
          std::fabs(txt_call.named("size")->numeric_val - 64.0f) < 1e-4f);
    CHECK(txt_call.named("color") && txt_call.named("color")->is_color &&
          !txt_call.named("color")->color_uses_with_alpha);

    const ParsedMaslCall cir_call = parseMaslCallAtLine(script, ins.inserted_line);
    CHECK(cir_call.valid && cir_call.fn_name == "circle");
    CHECK(cir_call.named("fill") && cir_call.named("fill")->is_color &&
          cir_call.named("fill")->color_uses_with_alpha);
    CHECK(cir_call.namedOrPositional("r", 2) && cir_call.namedOrPositional("r", 2)->is_numeric);

    // Multi-line call + upsert
    std::string multi = "rounded_rect(10, 20, 200, 100,\n  r: 12, fill: #38D9C8)\n";
    const ParsedMaslCall mc = parseMaslCallAtLine(multi, 1);
    CHECK(mc.valid && mc.fn_name == "rounded_rect");
    CHECK(mc.namedOrPositional("r", 4) && std::fabs(mc.namedOrPositional("r", 4)->numeric_val - 12.0f) < 1e-4f);
    CHECK(upsertMaslNamedArg(multi, mc, "stroke", "#9678FF"));
    CHECK(multi.find("stroke: #9678FF") != std::string::npos);

    // 4. End-to-end with MASL 1.0: compile, pick bounds at inserted_line, patch x/y/r/fill, re-check bbox, delete
#ifdef MELOVIO_HAS_MASL
    masl_engine_t* eng = masl_create(2u * 1024u * 1024u);
    CHECK(eng != nullptr);
    CHECK(masl_compile(eng, script.data(), script.size()));
    CHECK(masl_eval_frame(eng, 0.25f) != nullptr);

    const uint32_t initial_cmds = masl_get_draw_cmd_count(eng);
    bool found = false;
    for (uint32_t i = 0u; i < initial_cmds; ++i) {
        float bb[4]{};
        uint32_t sl = 0u, pt = 0u;
        if (masl_get_draw_cmd_bounds(eng, i, bb, &sl, &pt) && static_cast<int>(sl) == ins.inserted_line) {
            const float cx = (bb[0] + bb[2]) * 0.5f;
            const float cy = (bb[1] + bb[3]) * 0.5f;
            CHECK(std::fabs(cx - 500.0f) < 2.0f);
            CHECK(std::fabs(cy - 320.0f) < 2.0f);
            found = true;
            break;
        }
    }
    CHECK(found);

    // Patch position, radius, and fill atomically
    const ParsedMaslCall c2 = parseMaslCallAtLine(script, ins.inserted_line);
    const float new_col[4] = {0.95f, 0.72f, 0.29f, 0.80f};
    CHECK(applyMaslPatches(script, {
        {c2.positional(0)->value_start, c2.positional(0)->value_end, "740"},
        {c2.positional(1)->value_start, c2.positional(1)->value_end, "410"},
        {c2.named("r")->value_start, c2.named("r")->value_end, "80"},
        {c2.named("fill")->value_start, c2.named("fill")->value_end, formatMaslColor(new_col, true)},
    }));
    CHECK(masl_compile(eng, script.data(), script.size()));
    CHECK(masl_eval_frame(eng, 0.25f) != nullptr);
    bool found_moved = false;
    for (uint32_t i = 0u; i < masl_get_draw_cmd_count(eng); ++i) {
        float bb[4]{};
        uint32_t sl = 0u, pt = 0u;
        if (masl_get_draw_cmd_bounds(eng, i, bb, &sl, &pt) && static_cast<int>(sl) == ins.inserted_line) {
            CHECK(std::fabs((bb[0] + bb[2]) * 0.5f - 740.0f) < 2.0f);
            CHECK(std::fabs((bb[1] + bb[3]) * 0.5f - 410.0f) < 2.0f);
            CHECK(std::fabs((bb[2] - bb[0]) - 160.0f) < 3.0f);
            found_moved = true;
            break;
        }
    }
    CHECK(found_moved);

    // Delete the inserted circle and confirm command count drops
    CHECK(deleteMaslCallAtLine(script, ins.inserted_line));
    CHECK(masl_compile(eng, script.data(), script.size()));
    CHECK(masl_eval_frame(eng, 0.25f) != nullptr);
    CHECK(masl_get_draw_cmd_count(eng) < initial_cmds);
    masl_destroy(eng);
#endif
    return 0;
}

/// The timeline has to agree with MASL about when each shot begins, whatever its first line looks like.
int maslShotsOfEveryKind() {
    using namespace melovio::state;
    std::string script = R"MASL(canvas 1280x720 @ 60fps
bpm 128
shot "one" (4bars) transition crossfade(1b, ease: cubic_out) { background(#101010) }
shot "two" /* a { in a comment */ (4bars)
    transition wipe(0.5s, angle: 25, feather: 0.04, pad: true)
{ let y = keyframes(0b: 0, 4b: 100 ease quad_out) circle(200, y, 40, fill: #FFFFFF) }
shot "three" (3s) { background(#202020) }
shot "four" at 20s (8beats) transition dip_to_black(1s) { background(#303030) }
shot "five" (2.5) { background(#404040) }
)MASL";
    const auto agrees = [](const std::string& text, std::size_t count) {
        masl_engine_t* e = masl_create(2u * 1024u * 1024u);
        bool same = masl_compile(e, text.data(), text.size()) != 0;
        const auto shots = parseMaslShots(text);
        same = same && shots.size() == count && masl_get_shot_count(e) == count;
        for (std::uint32_t i = 0u; same && i < count; ++i)
            same = std::fabs(masl_get_shot_start_sec(e, i) - shots[i].start_sec) < 2e-3f && std::fabs(masl_get_shot_duration_sec(e, i) - shots[i].duration_sec) < 2e-3f;
        masl_destroy(e);
        return same;
    };
    CHECK(agrees(script, 5u));
    auto shots = parseMaslShots(script);
    CHECK(shots[0].transition == "crossfade" && shots[1].transition == "wipe" && shots[3].anchored && shots[4].transition.empty());

    // Beats and bars stay what they are, and a padded transition is not counted twice.
    CHECK(patchMaslShotDuration(script, 0u, 240.0f / 128.0f * 2.0f));
    CHECK(script.find("\"one\" (2bars) transition") != std::string::npos);
    const float padded = shots[1].duration_sec;
    CHECK(patchMaslShotDuration(script, 1u, padded));
    CHECK(std::fabs(parseMaslShots(script)[1].duration_sec - padded) < 2e-3f);
    auto keys = parseMaslKeyframeTracks(script);
    CHECK(keys.size() == 1u && std::fabs(keys[0].stops[1].time_sec - 4.0f * 60.0f / 128.0f) < 1e-3f);
    keys[0].stops[1].value = 50.0f;
    CHECK(patchMaslKeyframeTrack(script, keys[0], keys[0].stops));
    CHECK(script.find("keyframes(0b: 0, 4b: 50 ease quad_out)") != std::string::npos);
    CHECK(agrees(script, 5u));

    // Another kind keeps the options, a cut takes the words away.
    CHECK(setMaslShotTransition(script, 1u, "slide"));
    CHECK(script.find("transition slide(0.5s, angle: 25, feather: 0.04, pad: true)") != std::string::npos && agrees(script, 5u));
    CHECK(setMaslShotTransition(script, 1u, "") && parseMaslShots(script)[1].transition.empty() && agrees(script, 5u));
    CHECK(!setMaslShotTransition(script, 1u, ""));
    CHECK(setMaslShotTransition(script, 2u, "crossfade", 0.5f) && agrees(script, 5u));
    CHECK(swapMaslShots(script, 0u, 1u) && parseMaslShots(script)[0].name == "two" && agrees(script, 5u));

    // What is half typed is left out and does no harm.
    for (const char* half : {"shot", "shot \"a\"", "shot \"a\" at", "shot \"a\" at 3", "shot \"a\" (", "shot \"a\" (2s) transition", "shot \"a\" (2s) transition wipe",
                             "shot \"a\" (2s) transition wipe(", "shot \"a\" (2s) transition wipe(1s) ", "bpm", "bpm 0 shot \"a\" (1b) {", "shot \"a\" /*"})
        CHECK(parseMaslShots(half).empty() && parseMaslKeyframeTracks(half).empty());
    return 0;
}

int maslTimelineKeyframesAndVideoExport() {
    using namespace melovio::state;
    using namespace melovio::engine;

    // 1. Shot parsing, trimming, append, duplicate, swap, delete
    std::string script = R"MASL(canvas 1280x720 @ 60fps
shot "intro" (2.0s) {
  layer bg {
    rect(0, 0, width, height, fill: #0B0C0F)
  }
}
)MASL";
    CHECK(appendMaslShot(script, "outro", 3.5f));
    auto shots = parseMaslShots(script);
    CHECK(shots.size() == 2u);
    CHECK(shots[0].name == "intro" && std::fabs(shots[0].duration_sec - 2.0f) < 1e-3f);
    CHECK(shots[1].name == "outro" && std::fabs(shots[1].start_sec - 2.0f) < 1e-3f);
    CHECK(std::fabs(shots[1].duration_sec - 3.5f) < 1e-3f);

    CHECK(patchMaslShotDuration(script, 0u, 4.25f));
    shots = parseMaslShots(script);
    CHECK(std::fabs(shots[0].duration_sec - 4.25f) < 1e-3f);
    CHECK(std::fabs(shots[1].start_sec - 4.25f) < 1e-3f);

    CHECK(swapMaslShots(script, 0u, 1u));
    shots = parseMaslShots(script);
    CHECK(shots[0].name == "outro" && shots[1].name == "intro");

    CHECK(duplicateMaslShot(script, 0u));
    shots = parseMaslShots(script);
    CHECK(shots.size() == 3u && shots[1].name == "outro_copy");
    CHECK(deleteMaslShot(script, 1u));
    shots = parseMaslShots(script);
    CHECK(shots.size() == 2u);

    // 2. keyframes() insertion, parsing, eval, patching, and MASL 1.0 compile
    CHECK(maslEaseNames().size() == 17u);
    CHECK(insertStarterKeyframeTrack(script, "kf_alpha", "intro").inserted);
    auto kfs = parseMaslKeyframeTracks(script);
    CHECK(kfs.size() == 1u && kfs[0].label == "kf_alpha");
    CHECK(kfs[0].stops.size() == 3u);
    CHECK(std::fabs(evalMaslKeyframeTrack(kfs[0], 0.0f) - 0.0f) < 1e-3f);
    CHECK(std::fabs(evalMaslKeyframeTrack(kfs[0], 1.0f) - 1.0f) < 1e-3f);
    CHECK(evalMaslKeyframeTrack(kfs[0], 0.5f) > 0.6f); // quad_out accelerates early

    auto new_stops = kfs[0].stops;
    new_stops.push_back({3.0f, 0.9f, "cubic_inout"});
    CHECK(patchMaslKeyframeTrack(script, kfs[0], std::move(new_stops)));
    kfs = parseMaslKeyframeTracks(script);
    CHECK(kfs[0].stops.size() == 4u && kfs[0].stops[3].ease == "cubic_inout");

    // 3. cubic_bezier() insertion, parsing, eval, patching, and MASL 1.0 compile
    CHECK(insertStarterBezier(script, "bz_pop", "intro").inserted);
    auto bzs = parseMaslBezierCalls(script);
    CHECK(bzs.size() == 1u && bzs[0].label == "bz_pop");
    CHECK(std::fabs(evalCubicBezierCurve(0.0f, 0.22f, 1.0f, 0.36f, 1.0f)) < 1e-3f);
    CHECK(std::fabs(evalCubicBezierCurve(1.0f, 0.22f, 1.0f, 0.36f, 1.0f) - 1.0f) < 1e-3f);
    CHECK(patchMaslBezierCall(script, bzs[0], 0.34f, 1.4f, 0.64f, 1.0f));
    bzs = parseMaslBezierCalls(script);
    CHECK(std::fabs(bzs[0].y1 - 1.4f) < 1e-2f);

#ifdef MELOVIO_HAS_MASL
    masl_engine_t* eng = masl_create(2u * 1024u * 1024u);
    CHECK(eng != nullptr);
    CHECK(masl_compile(eng, script.data(), script.size()));
    CHECK(masl_get_shot_count(eng) == 2u);
    CHECK(masl_eval_frame(eng, 0.5f) != nullptr);
    masl_destroy(eng);
#endif

    // 4. FFmpeg MP4 command builder + real tiny encode if ffmpeg is installed
    VideoExportConfig cfg{};
    cfg.output_mp4 = (kDir / "phase4_test.mp4").string();
    cfg.width = 64u;
    cfg.height = 64u;
    cfg.fps = 30.0f;
    cfg.audio_path = (kDir / "fake.wav").string();
    cfg.metadata.title = "Phase 4 Test";
    cfg.metadata.artist = "Melovio";
    cfg.audio_start_sec = 1.5;
    cfg.duration_sec = 3.0;
    cfg.metadata.comment = "a \"quoted\" & $(risky) %PATH% `name`";
    const auto args = MaslVideoPipe::ffmpegArguments(cfg);
    CHECK(std::count(args.begin(), args.end(), "comment=" + cfg.metadata.comment) == 1);     // one argument, untouched
    std::string cmd;
    for (const auto& a : args) cmd += a + " ";
    CHECK(cmd.find("-itsoffset 1.5") != std::string::npos);
    CHECK(cmd.find("-t 3.0") != std::string::npos && cmd.find("-shortest") == std::string::npos);
    CHECK(melovio::platform::ChildProcess::windowsCommandLine({"a b", "c\"d", "e\\"}) == "\"a b\" \"c\\\"d\" \"e\\\\\"");
    CHECK(cmd.find("-f rawvideo -pix_fmt rgba") != std::string::npos);
    CHECK(cmd.find("pad=ceil(iw/2)*2:ceil(ih/2)*2") != std::string::npos);
    CHECK(cmd.find("-c:a aac") != std::string::npos);
    CHECK(cmd.find("title=Phase 4 Test") != std::string::npos);

    if (MaslVideoPipe::isFfmpegAvailable()) {
        cfg.audio_path.clear();
        MaslVideoPipe pipe;
        std::string err;
        CHECK(pipe.open(cfg, err));
        std::vector<uint8_t> rgba(64u * 64u * 4u, 200u);
        for (int f = 0; f < 6; ++f) {
            CHECK(pipe.writeRgbaFrame(rgba.data(), rgba.size(), err));
        }
        CHECK(pipe.close(err));
        CHECK(fs::exists(cfg.output_mp4) && fs::file_size(cfg.output_mp4) > 0u);
    }
    return 0;
}

#ifdef MELOVIO_HAS_MASL
int masl10Sdf3DAndScene3D() {
    const std::string obj_src = R"MSOBJ(
object "crystal_totem" {
  material accent { color: #9678FF, style: toon, glow: 0.45 }
  smooth_union(k: 0.18) {
    box(size: (0.8, 1.2, 0.8), round: 0.12)
    translate(0.0, 0.85, 0.0) {
      sphere(r: 0.45)
    }
  }
}
)MSOBJ";

    const std::string scene_src = R"MSSCENE(
import "crystal_totem.msobj"
scene "stage_01" {
  sky { top: #0B0C0F, bottom: #1A1C22 }
  fog { color: #131418, density: 0.06 }
  camera3d main { pos: (0, 1.6, 4.5), target: (0, 0.4, 0), fov: 50 }
  light key { kind: directional, dir: (-0.5, 0.8, 0.4), color: #ECEFF5 }
  light rim { kind: point, pos: (2.2, 1.4, -1.8), color: #38D9C8 }
  place crystal_totem {
    pos: (0, sin(time * 2.0) * 0.15, 0)
    rot: (0, time * 30, 0)
  }
}
)MSSCENE";

    masl_engine_t* eng = masl_create(2u * 1024u * 1024u);
    CHECK(eng != nullptr);

    // 1. Standalone .msobj compilation & GLSL verification
    CHECK(masl_compile_sdf3d_to_glsl(eng, obj_src.data(), obj_src.size(), false, nullptr));
    {
        // What is imported is only where the scene places it. An argument may begin with a parenthesis.
        const std::string thing = "object \"thing\" { sphere(r: (1.0 + sin(time)) * 0.5) }";
        const std::string scene = "import \"thing.msobj\"\nscene \"s\" { place thing { pos: (3, 0, 0) } }";
        const char* names[] = {"thing.msobj"};
        const char* sources[] = {thing.c_str()};
        CHECK(masl_compile_sdf3d_preview(eng, scene.data(), scene.size(), true, nullptr, names, sources, 1u));
        const std::string glsl = masl_get_transpiled_glsl(eng);
        const auto at = glsl.find("vec2 map_scene(");
        CHECK(at != std::string::npos && glsl.find("d0 = sdf_obj", at) != std::string::npos && glsl.find("d1 = sdf_obj", at) == std::string::npos);
    }
    const std::string obj_glsl = masl_get_transpiled_glsl(eng);
    CHECK(obj_glsl.find("map_scene") != std::string::npos);
    CHECK(obj_glsl.find("sdBox") != std::string::npos);
    CHECK(obj_glsl.find("sdSphere") != std::string::npos);
    CHECK(obj_glsl.find("opSmoothU") != std::string::npos);
    CHECK(obj_glsl.find("oColor") != std::string::npos);

    // 2. Preview + interactive camera override
    CHECK(masl_compile_sdf3d_preview(eng, obj_src.data(), obj_src.size(), false, nullptr, nullptr, nullptr, 0u));
    const float cpos[3] = {2.0f, 1.8f, 3.8f};
    const float ctgt[3] = {0.0f, 0.4f, 0.0f};
    masl_set_sdf3d_preview_camera(eng, cpos, ctgt, 45.0f, true, 1);
    CHECK(masl_eval_frame(eng, 0.5f) != nullptr);

    // 3. In-memory .msscene importing .msobj without disk files
    const char* mem_names[1] = {"crystal_totem.msobj"};
    const char* mem_srcs[1]  = {obj_src.c_str()};
    CHECK(masl_compile_sdf3d_preview(eng, scene_src.data(), scene_src.size(), true, nullptr, mem_names, mem_srcs, 1u));
    CHECK(masl_eval_frame(eng, 1.0f) != nullptr);

    // 4. End-to-end .masl calling scene3d() with external files on disk
    const fs::path obj_path = kDir / "crystal_totem.msobj";
    const fs::path scn_path = kDir / "stage_01.msscene";
    const fs::path masl_path = kDir / "scene3d_host.masl";
    { std::ofstream o(obj_path); o << obj_src; }
    { std::ofstream s(scn_path); s << scene_src; }
    const std::string masl_src = R"MASL(canvas 1280x720 @ 60fps
shot "main" (2.0s) {
  layer stage3d {
    scene3d(0, 0, width, height, "stage_01.msscene", grid: 0, shading: 0)
  }
}
)MASL";
    CHECK(masl_compile_with_path(eng, masl_src.data(), masl_src.size(), masl_path.string().c_str()));
    CHECK(masl_get_import_count(eng) >= 2u); // tracks stage_01.msscene AND crystal_totem.msobj
    CHECK(masl_eval_frame(eng, 0.25f) != nullptr);
    CHECK(masl_get_draw_cmd_count(eng) >= 1u);
    float bb[4]{};
    uint32_t sline = 0u, ptype = 0u;
    CHECK(masl_get_draw_cmd_bounds(eng, 0u, bb, &sline, &ptype));
    CHECK(ptype == 13u && sline > 0u); // PrimType::ShaderRect

    // 5. Invalid .msobj returns false with diagnostic
    const std::string bad_obj = "object \"broken\" { bogus_prim(1) }";
    CHECK(!masl_compile_sdf3d_to_glsl(eng, bad_obj.data(), bad_obj.size(), false, nullptr));
    CHECK(std::strlen(masl_get_error(eng)) > 0u);

    masl_destroy(eng);
    return 0;
}
#endif

int main() {
    fs::create_directories(kDir);
    RUN(wavExportPreservesWatermarkAndWritesCredits);
    RUN(ffmpegExportsWriteCredits);
    RUN(spectrogramZoomSlicesTimeAndFrequency);
    RUN(codeModelTokenizesAndCompletes);
    RUN(ideHelpersAutoCloseAndIndent);
#ifdef MELOVIO_HAS_MASL
    RUN(masl10MsslAndUpgrades);
    RUN(masl10Sdf3DAndScene3D);
#endif
    RUN(visualGraphCaskAndCodegen);
    RUN(visualGraphNodePacks);
    RUN(declarationsAndColors);
    RUN(bezierEasing);
    RUN(maslSourcePatcherAndPresets);
    RUN(maslShotsOfEveryKind);
    RUN(maslTimelineKeyframesAndVideoExport);
    std::error_code ec;
    fs::remove_all(kDir, ec);
    return 0;
}

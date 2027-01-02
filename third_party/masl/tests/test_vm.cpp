#include "masl.h"
#include "ir/masl_ir.hpp"
#include "font/masl_font.hpp"
#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

static std::string read_file(const char* p) {
    std::ifstream f(p);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

int main() {
    masl_engine_t* eng = masl_create(4 * 1024 * 1024);
    assert(eng != nullptr);

    // 1. Test trim/dash + cumulative PathSeg arc length
    {
        std::string src = read_file("tests/scripts/01_trim_dash.masl");
        assert(!src.empty());
        assert(masl_compile_with_path(eng, src.data(), src.size(), "tests/scripts/01_trim_dash.masl"));
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.4f));
        assert(pkt != nullptr);
        assert(pkt->command_count >= 3);
        assert(pkt->path_seg_count >= 1);
        assert(pkt->path_segments[pkt->path_seg_count - 1].pad > 10.0f);
    }

    // 2. Test gradients & clip blocks
    {
        std::string src = read_file("tests/scripts/02_grad_clip.masl");
        assert(masl_compile_with_path(eng, src.data(), src.size(), "tests/scripts/02_grad_clip.masl"));
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.2f));
        assert(pkt != nullptr);
        bool saw_begin = false, saw_end_shape = false, saw_end = false;
        for (uint32_t i = 0; i < pkt->command_count; ++i) {
            auto t = static_cast<masl::PrimType>(pkt->commands[i].type);
            if (t == masl::PrimType::BeginClip)    saw_begin = true;
            if (t == masl::PrimType::EndClipShape) saw_end_shape = true;
            if (t == masl::PrimType::EndClip)      saw_end = true;
        }
        assert(saw_begin && saw_end_shape && saw_end);
    }

    // 3. Test deterministic noise(x, y, z) and rand(seed) across forward/backward scrub
    {
        std::string src = read_file("tests/scripts/03_noise_rand.masl");
        assert(masl_compile_with_path(eng, src.data(), src.size(), "tests/scripts/03_noise_rand.masl"));
        const auto* pkt_a = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.3f));
        assert(pkt_a && pkt_a->command_count == 40);
        masl::DrawCmd first_snap = pkt_a->commands[0];

        assert(masl_eval_frame(eng, 0.1f) != nullptr);
        const auto* pkt_b = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.3f));
        assert(pkt_b && pkt_b->command_count == 40);
        assert(std::memcmp(&first_snap, &pkt_b->commands[0], sizeof(masl::DrawCmd)) == 0);
    }

    // 4. Test CSV/JSON loading + --var overrides
    {
        std::string src = read_file("tests/scripts/04_data_vars.masl");
        masl_set_var(eng, "title", "Q4");
        assert(masl_compile_with_path(eng, src.data(), src.size(), "tests/scripts/04_data_vars.masl"));
        const auto* pkt_q4 = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.2f));
        assert(pkt_q4 != nullptr);
        uint32_t cmds_q4 = pkt_q4->command_count;
        assert(cmds_q4 >= 16);
        assert(masl_get_import_count(eng) >= 2);
    }

    // 5. Test cached layer metadata
    {
        std::string src = read_file("tests/scripts/05_cache_layer.masl");
        assert(masl_compile_with_path(eng, src.data(), src.size(), "tests/scripts/05_cache_layer.masl"));
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.25f));
        assert(pkt && pkt->layer_count == 2);
        assert(pkt->layers[0].cache_static && pkt->layers[1].cache_static);
        assert(pkt->layers[0].cache_key != pkt->layers[1].cache_key);
        assert(std::fabs(pkt->layers[1].offset_x - 10.0f) < 1e-4f);
    }

    // 6. Test shot transition overlap continuity (no replay jump on shot B)
    {
        const char* trans_src = R"MASL(
canvas 320x180 @ 10fps
shot "A" (2.0s) transition crossfade(0.5s) {
  rect(0, 0, 10, 10, fill: #FFF)
}
shot "B" (2.0s) {
  circle(time * 100.0, 50, r: 10, fill: #F00)
}
)MASL";
        assert(masl_compile(eng, trans_src, std::strlen(trans_src)));
        masl_info_t info = masl_get_info(eng);
        assert(std::fabs(info.total_duration_sec - 3.5f) < 1e-4f);
        assert(std::fabs(masl_get_shot_start_sec(eng, 1) - 1.5f) < 1e-4f);

        const auto* pkt_mid = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 1.75f));
        assert(pkt_mid && pkt_mid->shot_count == 2);
        uint32_t b_cmd_mid = pkt_mid->layers[pkt_mid->shots[1].layer_offset].cmd_offset;
        assert(std::fabs(pkt_mid->commands[b_cmd_mid].geom[0] - 25.0f) < 1e-3f);

        const auto* pkt_after = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 2.0f));
        assert(pkt_after && pkt_after->shot_count == 1);
        assert(std::fabs(pkt_after->commands[0].geom[0] - 50.0f) < 1e-3f);
    }

    // 7. Test logical operators (&&, ||, !), else if, lexical loop scoping, #RGB, escapes & --var "007"
    {
        masl_clear_vars(eng);
        masl_set_var(eng, "code", "007");
        const char* lang_src = R"MASL(
canvas 320 x 180 @ 10fps
var code = "000"
shot "lang" (1.0s) {
  let x = 5
  let false_flag = 0
  if x > 0 && !(x == 10) {
    if false_flag == 1 || x == 5 {
      rect(10, 10, 20, 20, fill: #F0A)
    } else if x == 6 {
      rect(0, 0, 1, 1, fill: #000)
    }
  }
  text("ID: \"{code}\"", 10, 40, size: 16, color: #FFF)
  for k in 0..3 { let a = k }
  for k in 0..3 { let b = k }
}
)MASL";
        assert(masl_compile(eng, lang_src, std::strlen(lang_src)));
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.1f));
        assert(pkt != nullptr);
        // 1 rect + glyphs for `ID: "007"` (8 visible glyphs; space is skipped)
        assert(pkt->command_count == 9);
        assert(pkt->commands[0].fill_color == masl::pack_rgba(255, 0, 170, 255));
    }

    // 8. Test negative compiler checks: rig arity mismatch, bad hex color, unterminated string
    {
        const char* bad_rig = R"MASL(
canvas 320x180 @ 10fps
rig Box(x, y) { rect(x, y, 10, 10, fill: #FFF) }
shot "s" (1.0s) { Box(10) }
)MASL";
        assert(!masl_compile(eng, bad_rig, std::strlen(bad_rig)));

        const char* bad_hex = R"MASL(
canvas 320x180 @ 10fps
shot "s" (1.0s) { fill(#12345) }
)MASL";
        assert(!masl_compile(eng, bad_hex, std::strlen(bad_hex)));

        const char* bad_str = "canvas 320x180 @ 10fps\nshot \"unclosed (1.0s) {}\n";
        assert(!masl_compile(eng, bad_str, std::strlen(bad_str)));
    }

    // 9. Test HUD arena capacity guard
    {
        masl_engine_t* small_eng = masl_create(64 * 1024);
        const char* simple_src = "canvas 320x180 @ 10fps\nshot \"s\" (1.0s) { rect(0,0,10,10,fill:#FFF) }\n";
        assert(masl_compile(small_eng, simple_src, std::strlen(simple_src)));
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(small_eng, 0.0f));
        assert(pkt != nullptr && pkt->command_capacity < 1000);
        masl_hud_begin(small_eng);
        for (uint32_t i = 0; i < pkt->command_capacity + 50; ++i) {
            masl_hud_rect(small_eng, 0, 0, 5, 5, 0xFFFFFFFFu, 0, 0.0f);
        }
        masl_hud_end(small_eng);
        assert(pkt->command_count == pkt->command_capacity);
        masl_destroy(small_eng);
    }

    // 10. Test break/continue (with group transform safety), tan/atan2/lerp, and 4-quad cubic_to
    {
        const char* flow_src = R"MASL(
canvas 320x180 @ 10fps
shot "flow" (1.0s) {
  let sum = 0
  for i in 0..10 {
    group {
      translate(10, 0)
      if i == 1 { continue }
      if i == 4 { break }
      sum = sum + 1
    }
  }
  // sum should be 3 (i=0,2,3); xform stack must be balanced back to identity
  rect(sum * 10, lerp(10, 30, 0.5) + tan(0) + atan2(0, 1), 12, 12, fill: #FFF)
  path(stroke: #F00, width: 2) {
    move_to(0, 0)
    cubic_to(30, 100, 70, -100, 100, 0)
  }
}
)MASL";
        assert(masl_compile(eng, flow_src, std::strlen(flow_src)));
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.0f));
        assert(pkt && pkt->command_count == 2);
        assert(std::fabs(pkt->commands[0].geom[0] - 30.0f) < 1e-4f);
        assert(std::fabs(pkt->commands[0].geom[1] - 20.0f) < 1e-4f);
        assert(std::fabs(pkt->commands[0].xform[4]) < 1e-4f);
        assert(pkt->path_seg_count == 4);
    }

    // 11. Test UTF-8 decoding in text/captions (em-dash counts as 1 codepoint, not 3 bytes)
    {
        const char* utf8_src = "canvas 320x180 @ 10fps\nshot \"u\" (1.0s) { text(\"A\xE2\x80\x94" "B\", 10, 10, size: 20, color: #FFF) }\n";
        assert(masl_compile(eng, utf8_src, std::strlen(utf8_src)));
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.0f));
        assert(pkt && pkt->command_count == 3);
    }

    // 12. Test negative checks: missing font file, break outside loop, infinite loop guard
    {
        const char* bad_font = "canvas 320x180 @ 10fps\nfont \"nonexistent_font_xyz.ttf\"\nshot \"s\" (1.0s) {}\n";
        assert(!masl_compile(eng, bad_font, std::strlen(bad_font)));

        const char* bad_break = "canvas 320x180 @ 10fps\nshot \"s\" (1.0s) { break }\n";
        assert(!masl_compile(eng, bad_break, std::strlen(bad_break)));

        const char* inf_loop = "canvas 320x180 @ 10fps\nshot \"s\" (1.0s) { while 1 { let a = 1 } }\n";
        assert(masl_compile(eng, inf_loop, std::strlen(inf_loop)));
        assert(masl_eval_frame(eng, 0.0f) == nullptr);
    }

    // 13. Test masl_set_audio / masl_set_audio_offset + audio_level/bass reactivity
    {
        namespace fs = std::filesystem;
        fs::path wav_path = fs::temp_directory_path() / "masl_test_tone.wav";
        {
            constexpr uint32_t sr = 44100;
            constexpr uint32_t nsamples = sr / 2; // 0.5s
            constexpr uint32_t data_bytes = nsamples * 2;
            std::ofstream wf(wav_path, std::ios::binary);
            auto w32 = [&](uint32_t v) { wf.write(reinterpret_cast<const char*>(&v), 4); };
            auto w16 = [&](uint16_t v) { wf.write(reinterpret_cast<const char*>(&v), 2); };
            wf.write("RIFF", 4); w32(36 + data_bytes); wf.write("WAVE", 4);
            wf.write("fmt ", 4); w32(16); w16(1); w16(1); w32(sr); w32(sr * 2); w16(2); w16(16);
            wf.write("data", 4); w32(data_bytes);
            for (uint32_t i = 0; i < nsamples; ++i) {
                float s = 0.8f * std::sin(2.0f * 3.14159265f * 80.0f * float(i) / float(sr));
                int16_t pcm = static_cast<int16_t>(s * 32767.0f);
                wf.write(reinterpret_cast<const char*>(&pcm), 2);
            }
        }

        const char* audio_src = R"MASL(
canvas 320x180 @ 10fps
shot "a" (0.5s) {
  circle(160, 90, r: 20.0 + audio_level * 40.0 + bass * 20.0, fill: #FFF)
}
)MASL";
        assert(masl_set_audio(eng, wav_path.string().c_str(), 0.05f));
        assert(masl_compile(eng, audio_src, std::strlen(audio_src)));
        assert(std::string(masl_get_audio_path(eng)) == fs::weakly_canonical(wav_path).string());
        assert(std::fabs(masl_get_audio_offset(eng) - 0.05f) < 1e-4f);
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.2f));
        assert(pkt && pkt->command_count == 1);
        assert(pkt->commands[0].geom[2] > 40.0f);

        // Missing audio file must fail cleanly
        assert(masl_set_audio(eng, "nonexistent_audio_12345.ogg", 0.0f));
        assert(!masl_compile(eng, audio_src, std::strlen(audio_src)));
        masl_clear_audio(eng);
        std::error_code ec;
        fs::remove(wav_path, ec);
    }

    // 14. Test CPU-side cache:true skipping (consistent cmds & PathSegs across frames)
    {
        const char* cache_src = R"MASL(
canvas 320x180 @ 10fps
shot "c" (1.0s) {
  layer bg(cache: true, gain: 1.6, offset_x: time * 20.0) {
    fill(#101216)
    path(fill: #FFF) { move_to(10, 10) quad_to(40, 5, 70, 10) close() }
  }
  layer fg { circle(100 + time * 10, 80, r: 12, fill: #E24A33) }
}
)MASL";
        assert(masl_compile(eng, cache_src, std::strlen(cache_src)));
        const auto* p0 = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.0f));
        assert(p0 && p0->layer_count == 2 && p0->command_count == 2 && p0->path_seg_count == 2);
        assert(std::fabs(p0->layers[0].alpha_gain - 1.6f) < 1e-4f);
        const auto* p1 = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.5f));
        assert(p1 && p1->layer_count == 2 && p1->command_count == 2 && p1->path_seg_count == 2);
        assert(std::fabs(p1->layers[0].offset_x - 10.0f) < 1e-4f);
        assert(std::fabs(p1->commands[1].geom[0] - 105.0f) < 1e-4f);
    }

    // 15. Test value-returning fn, recursion, pingpong, spring, and ease()
    {
        const char* fn_src = R"MASL(
canvas 320x180 @ 10fps
fn fact(n) {
  if n <= 1 { return 1 }
  return n * fact(n - 1)
}
shot "f" (1.0s) {
  let x = fact(5) + pingpong(3.0, 2.0) + ease(0.5, quad_in) * 100.0
  let y = spring(0.5, 2.0, 0.5) * 100.0
  rect(x, y, 10, 10, fill: #FFF)
}
)MASL";
        assert(masl_compile(eng, fn_src, std::strlen(fn_src)));
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.0f));
        assert(pkt && pkt->command_count == 1);
        // fact(5)=120, pingpong(3,2)=1, ease(0.5, quad_in)*100=25 -> 146
        assert(std::fabs(pkt->commands[0].geom[0] - 146.0f) < 1e-3f);
        assert(pkt->commands[0].geom[1] > 50.0f);
    }

    // 16. Test multi-line & word-wrapped text()
    {
        const char* txt_src = R"MASL(
canvas 320x180 @ 10fps
shot "t" (1.0s) {
  text("Hello\nWorld wrap test", 160, 20, size: 20, align: center, tracking: 1.0, line_height: 1.4, max_width: 90.0, color: #FFF)
}
)MASL";
        assert(masl_compile(eng, txt_src, std::strlen(txt_src)));
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.0f));
        assert(pkt && pkt->command_count >= 14);
        // Last glyph Y must be lower than first glyph Y due to multi-line wrapping
        assert(pkt->commands[pkt->command_count - 1].geom[1] > pkt->commands[0].geom[1] + 20.0f);
    }

    // 17. Test 3-band audio (audio_mid, audio_high, beat)
    {
        const char* band_src = R"MASL(
canvas 320x180 @ 10fps
shot "b" (0.5s) {
  rect(audio_mid * 10, audio_high * 10, 10 + beat * 20, 10, fill: #FFF)
}
)MASL";
        assert(masl_compile(eng, band_src, std::strlen(band_src)));
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.1f));
        assert(pkt && pkt->command_count == 1);
    }

    // 18. Test camera rotate + shake, multi-stop gradients, SDF shadow, evenodd, cap:butt, hsl, trace
    {
        std::string src = read_file("tests/scripts/06_camera_fx.masl");
        assert(!src.empty());
        assert(masl_compile_with_path(eng, src.data(), src.size(), "tests/scripts/06_camera_fx.masl"));
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.25f));
        assert(pkt != nullptr);
        assert(pkt->aux_count >= 5); // 3 gradient stops + >=2 drop shadows
        assert(pkt->commands[0].flags & masl::PRIM_GRADIENT_MULTI);
        assert(pkt->commands[1].flags & masl::PRIM_HAS_SHADOW);
        assert(pkt->commands[2].flags & masl::PRIM_FILL_EVENODD);
        assert(pkt->commands[3].flags & masl::PRIM_CAP_BUTT);
    }

    // 19. Test hsl(), deg(), rad(), atan(), and rounded blit()
    {
        const char* ext_src = R"MASL(
canvas 320x180 @ 10fps
assets { badge: 1 }
shot "ext" (1.0s) {
  trace("angle_deg", deg(atan(1.0)))
  blit(badge, 10, 10, 64, 64, r: 12, shadow: (2, 4, 6, hsla(120, 1.0, 0.5, 0.8)))
  rect(100, 10, deg(rad(45.0)), 20, fill: hsl(0, 1.0, 0.5))
}
)MASL";
        assert(masl_compile(eng, ext_src, std::strlen(ext_src)));
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.0f));
        assert(pkt && pkt->command_count == 2);
        assert(std::fabs(pkt->commands[0].feather - 12.0f) < 1e-4f);
        assert(std::fabs(pkt->commands[1].geom[2] - 45.0f) < 1e-3f);
        assert(pkt->commands[1].fill_color == masl::pack_rgba(255, 0, 0, 255));
    }

    // 20. Test vertical Japanese (tategaki) text layout & UTF-8 codepoint emission
    {
        const char* jp_src =
            "canvas 640x480 @ 30fps\n"
            "shot \"jp\" (1.0s) {\n"
            "  text(\"\xE6\x9D\xB1\xE4\xBA\xAC\xE3\x83\xBC\", 320, 40, size: 40, vertical: true, color: #FFF)\n"
            "}\n";
        assert(masl_compile(eng, jp_src, std::strlen(jp_src)));
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.0f));
        assert(pkt && pkt->command_count == 3);
        assert(pkt->commands[0].flags & masl::PRIM_TEXT_VERTICAL);
        assert(pkt->commands[1].geom[1] > pkt->commands[0].geom[1] + 20.0f);
        // Third glyph 'ー' (U+30FC) must be rotated 90 degrees in vertical mode
        assert(std::fabs(pkt->commands[2].xform[1] - 1.0f) < 1e-4f);
    }

    // Test 21: v0.4 procedural pattern primitives (sunburst, stripes, halftone, grid_pattern, scanlines, rings_pattern)
    {
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            shot "s" (2.0s) {
                sunburst(0, 0, 1920, 1080, cx: 960, cy: 540, rays: 16, rot: time * 20, color_a: #FFD84D, color_b: #FF7A59)
                stripes(0, 0, 400, 400, period: 32, angle: 45, duty: 0.5, phase: time, color_a: #FFFFFF, color_b: #00000000)
                halftone(0, 0, 400, 400, cell: 16, radius: 0.3, angle: 30, color: #FF3388)
                grid_pattern(0, 0, 1920, 1080, cell: 64, line_w: 1.5, major_every: 4, color: #FFFFFF22, major_color: #FFFFFF55)
                scanlines(0, 0, 1920, 1080, spacing: 6, thickness: 2, phase: time * 10, color: #00000044)
                rings_pattern(0, 0, 1920, 1080, cx: 960, cy: 540, spacing: 90, line_w: 2.0, phase: time * 60, color: #88EEFF66)
            }
        )";
        if (!masl_compile(eng, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.5f));
        assert(pkt && pkt->command_count == 6);
        for (uint32_t i = 0; i < 6; ++i) {
            assert(pkt->commands[i].type == static_cast<uint32_t>(masl::PrimType::Pattern));
            assert(pkt->commands[i].asset_id == i);
        }
    }

    // Test 22: v0.4 parametric primitives (star, poly, arc) and skew() transform
    {
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            shot "s" (2.0s) {
                skew(15, 0)
                star(400, 400, 80, 35, points: 5, rot: 12, fill: #FFCC00, stroke: #FFFFFF, stroke_width: 3)
                poly(800, 400, 60, sides: 6, rot: 0, fill: #44DDFF)
                arc(1200, 400, 70, 0, 270, stroke: #FF4488, stroke_width: 6, dash: 10, gap: 6)
            }
        )";
        if (!masl_compile(eng, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.2f));
        assert(pkt && pkt->command_count == 3);
        assert(pkt->commands[0].type == static_cast<uint32_t>(masl::PrimType::Path));
        assert(pkt->commands[0].xform[2] > 0.25f);
        assert(pkt->commands[1].type == static_cast<uint32_t>(masl::PrimType::Path));
        assert(pkt->commands[2].type == static_cast<uint32_t>(masl::PrimType::Path));
        assert((pkt->commands[2].flags & masl::PRIM_HAS_DASH) != 0);
    }

    // Test 23: v0.4 pulse() and since_last() beat/event array helpers
    {
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            let beats = [0.5, 1.0, 1.5, 2.0]
            shot "s" (3.0s) {
                let p = pulse(time, beats, 0.2)
                let sl = since_last(time, beats)
                rect(p * 100, sl * 100, 10, 10, fill: #FFFFFF)
            }
        )";
        if (!masl_compile(eng, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 1.1f));
        assert(pkt && pkt->command_count == 1);
        assert(std::fabs(pkt->commands[0].geom[0] - 60.653f) < 0.5f);
        assert(std::fabs(pkt->commands[0].geom[1] - 10.0f) < 0.2f);
    }

    // Test 24: v0.4 post-processing ops (zoom_blur, glitch, grade, halftone_post)
    {
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            shot "s" (2.0s) {
                rect(0, 0, 1920, 1080, fill: #222233)
                post {
                    zoom_blur(strength: 0.12, cx: 0.5, cy: 0.5)
                    glitch(amount: 14, seed: time * 30, slices: 16)
                    grade(sat: 1.25, hue: 10, contrast: 1.08, lift: 0.02)
                    halftone_post(cell: 8, strength: 0.25)
                }
            }
        )";
        if (!masl_compile(eng, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.5f));
        assert(pkt && pkt->post_count == 4);
        assert(pkt->post_passes[0].op == masl::PostOpType::ZoomBlur);
        assert(pkt->post_passes[1].op == masl::PostOpType::Glitch);
        assert(pkt->post_passes[2].op == masl::PostOpType::ColorGrade);
        assert(pkt->post_passes[3].op == masl::PostOpType::HalftonePost);
    }

    // Test 25: v0.4 CpuLayerCache preserves multi-stop gradient AuxVec4 across cached frames
    {
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            shot "s" (2.0s) {
                layer bg(cache: true) {
                    gradient_rect(0, 0, 1920, 1080, stops: (#112233 @ 0.0, #445566 @ 0.5, #778899 @ 1.0), angle: 90)
                }
            }
        )";
        if (!masl_compile(eng, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        const auto* pkt0 = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.0f));
        assert(pkt0 && pkt0->aux_count == 3);
        const auto* pkt1 = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.5f));
        assert(pkt1 && pkt1->aux_count == 3);
        assert((pkt1->commands[0].flags & masl::PRIM_GRADIENT_MULTI) != 0);
        assert((pkt1->commands[0].asset_id >> 16) == 3);
    }

    // Test 26: v0.5 text() vertical gradient fill_end, 3D extrude, and double outer_stroke
    {
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            shot "s" (2.0s) {
                text("A", 960, 540, size: 120, color: #FFFFFF, fill_end: #FF2E7A,
                     stroke: #FFFFFF, stroke_width: 3, outer_stroke: #220618, outer_stroke_width: 5,
                     extrude: (8, 10, #12030C))
            }
        )";
        if (!masl_compile(eng, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.2f));
        assert(pkt && pkt->command_count > 15 && pkt->aux_count >= 1);
        const auto& last = pkt->commands[pkt->command_count - 1];
        assert((last.flags & masl::PRIM_GRADIENT_V) != 0 && last.asset_id == 1u);
    }

    // Test 27: v0.5 layer 3D perspective (persp_x, persp_y, fov)
    {
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            shot "s" (2.0s) {
                layer card(persp_x: 18, persp_y: -22, fov: 1.4) {
                    rect(400, 200, 1120, 680, fill: #FF2E7A)
                }
            }
        )";
        if (!masl_compile(eng, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.2f));
        assert(pkt && pkt->layer_count == 1);
        assert(std::fabs(pkt->layers[0].persp_x - 18.0f) < 1e-3f);
        assert(std::fabs(pkt->layers[0].persp_y - (-22.0f)) < 1e-3f);
        assert(std::fabs(pkt->layers[0].persp_fov - 1.4f) < 1e-3f);
    }

    // Test 28: v0.5 frame-feedback motion trail post-pass
    {
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            shot "s" (2.0s) {
                circle(960, 540, r: 80, fill: #FF2E7A)
                post {
                    trail(decay: 0.82, zoom: 1.02, dx: 2, dy: -1)
                }
            }
        )";
        if (!masl_compile(eng, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.2f));
        assert(pkt && pkt->post_count == 1 && pkt->post_passes[0].op == masl::PostOpType::Trail);
        assert(std::fabs(pkt->post_passes[0].params[0] - 0.82f) < 1e-3f);
    }

    // Test 29: v0.5 native procedural particle emitter
    {
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            shot "s" (2.0s) {
                particles(64, seed: 7, vx: 40, vy: -90, size: 8, shape: confetti, color: #FF2E7A, color_b: #FFD166)
            }
        )";
        if (!masl_compile(eng, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.5f));
        assert(pkt && pkt->command_count == 64);
    }

    // Test 30: v0.6 first-class color variables and ternary color expressions
    {
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            shot "s" (2.0s) {
                let flag = time > 0.5 ? 1.0 : 0.0
                let c = flag > 0.5 ? #FF0000 : #0000FF
                rect(0, 0, 100, 100, fill: c)
                rect(100, 0, 100, 100, fill: flag > 0.5 ? #00FF00 : #FFFF00)
            }
        )";
        if (!masl_compile(eng, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        const auto* pkt0 = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.2f));
        assert(pkt0 && pkt0->command_count == 2);
        assert(pkt0->commands[0].fill_color == masl::pack_rgba(0, 0, 255, 255));
        assert(pkt0->commands[1].fill_color == masl::pack_rgba(255, 255, 0, 255));
        const auto* pkt1 = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.8f));
        assert(pkt1->commands[0].fill_color == masl::pack_rgba(255, 0, 0, 255));
        assert(pkt1->commands[1].fill_color == masl::pack_rgba(0, 255, 0, 255));
    }

    // Test 31: v0.6 inverted clip mask (clip(invert: true)) and text-as-mask
    {
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            shot "s" (2.0s) {
                clip(invert: true) {
                    text("A", 960, 540, size: 200, align: center, valign: middle, color: #FFFFFF)
                } {
                    rect(0, 0, 1920, 1080, fill: #111111)
                }
            }
        )";
        if (!masl_compile(eng, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.1f));
        assert(pkt && pkt->command_count == 5);
        assert(pkt->commands[2].type == static_cast<uint32_t>(masl::PrimType::EndClipShape));
        assert((pkt->commands[2].flags & 1u) != 0u);
        assert((pkt->commands[1].flags & masl::PRIM_VALIGN_MIDDLE) != 0u);
    }

    // Test 32: v0.6 valign: middle shifts text Y upward by half height
    {
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            shot "s" (2.0s) {
                text("A", 500, 500, size: 100, align: center, color: #FFFFFF)
                text("A", 500, 500, size: 100, align: center, valign: middle, color: #FFFFFF)
            }
        )";
        if (!masl_compile(eng, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.1f));
        assert(pkt && pkt->command_count == 2);
        assert(std::fabs((pkt->commands[0].geom[1] - pkt->commands[1].geom[1]) - 50.0f) < 1.0f);
    }

    // Test 33: v0.6 post { refract(...) } glass refraction shader
    {
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            shot "s" (2.0s) {
                rect(0, 0, 1920, 1080, fill: #222222)
                post {
                    refract(strength: 12, scale: 16, seed: 3, mode: 0)
                }
            }
        )";
        if (!masl_compile(eng, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.1f));
        assert(pkt && pkt->post_count == 1 && pkt->post_passes[0].op == masl::PostOpType::Refract);
        assert(std::fabs(pkt->post_passes[0].params[0] - 12.0f) < 1e-3f);
    }

    // Test 34: v0.6.1 math QoL builtins (mod, ceil, fract, sign)
    {
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            shot "s" (1.0s) {
                rect(mod(7.5, 3.0), ceil(2.1), fract(3.75), sign(-4.0), fill: #FFFFFF)
            }
        )";
        if (!masl_compile(eng, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.1f));
        assert(pkt && pkt->command_count == 1);
        assert(std::fabs(pkt->commands[0].geom[0] - 1.5f) < 1e-4f);
        assert(std::fabs(pkt->commands[0].geom[1] - 3.0f) < 1e-4f);
        assert(std::fabs(pkt->commands[0].geom[2] - 0.75f) < 1e-4f);
        assert(std::fabs(pkt->commands[0].geom[3] - (-1.0f)) < 1e-4f);
    }

    // Test 35: v0.6.1 clear() and background() layer-clear aliases
    {
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            shot "s" (1.0s) {
                layer a { clear(#123456) }
                layer b { background(#654321) }
            }
        )";
        if (!masl_compile(eng, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.1f));
        assert(pkt && pkt->layer_count == 2 && pkt->layers[0].has_clear && pkt->layers[1].has_clear);
        assert(pkt->layers[0].clear_color == masl::pack_rgba(0x12, 0x34, 0x56, 0xFF));
        assert(pkt->layers[1].clear_color == masl::pack_rgba(0x65, 0x43, 0x21, 0xFF));
    }

    // Test 36: v0.6.1 CpuLayerCache rebases Glyph PRIM_GRADIENT_V aux index across cached frames
    {
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            shot "s" (2.0s) {
                layer bg_dyn {
                    gradient_rect(0, 0, 100, 100, stops: (#111111 @ 0.0, #222222 @ 0.5, #333333 @ 1.0))
                }
                layer cached_txt(cache: true) {
                    text("A", 500, 500, size: 80, color: #FFFFFF, fill_end: #FF2E7A)
                }
            }
        )";
        if (!masl_compile(eng, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        const auto* pkt0 = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.0f));
        assert(pkt0 && pkt0->aux_count == 4);
        assert(pkt0->commands[1].asset_id == 4u);
        const auto* pkt1 = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.5f));
        assert(pkt1 && pkt1->aux_count == 4);
        assert(pkt1->commands[1].asset_id == 4u);
    }

    // Test 37: v0.7 `size` is the em size, whatever the font's ascender/descender metrics are
    {
        // A new engine, so no font loaded by an earlier test is still active
        masl_engine_t* fresh = masl_create(8 * 1024 * 1024);
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            shot "s" (1.0s) {
                text("H", 500, 500, size: 100, color: #FFFFFF)
                text("H", 500, 500, size: 200, valign: middle, color: #FFFFFF)
                text("H", 500, 500, size: 100, vertical: true, align: left, color: #FFFFFF)
            }
        )";
        if (!masl_compile(fresh, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(fresh)); assert(false); }
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(fresh, 0.1f));
        assert(pkt && pkt->command_count == 3);
        assert(std::fabs(pkt->commands[1].geom[3] - 2.0f * pkt->commands[0].geom[3]) < 0.01f);

        masl::FontAtlas atlas;
        masl::build_default_font_atlas(atlas);
        const float asc = atlas.ascent, desc = atlas.descent;
        const float yoff = atlas.lookup_glyph('H').yoff;
        assert(asc > 0.0f && desc <= 0.0f && atlas.box_height() > 0.5f);
        assert(std::fabs(pkt->commands[0].geom[1] - (500.0f + (asc + yoff) * 100.0f)) < 0.01f);
        // valign: middle centres the ascender-to-descender box on y
        assert(std::fabs(pkt->commands[1].geom[1] - (500.0f + ((asc + desc) * 0.5f + yoff) * 200.0f)) < 0.01f);
        assert(std::fabs(pkt->commands[2].geom[1] - (550.0f + ((asc + desc) * 0.5f + yoff) * 100.0f)) < 0.01f);
        masl_destroy(fresh);
    }

    // Test 38: v0.7 post {} inside a layer is tagged for that layer, elsewhere for the shot
    {
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            shot "s" (1.0s) {
                layer a { rect(0, 0, 10, 10, fill: #FFFFFF) }
                layer b { rect(0, 0, 10, 10, fill: #FFFFFF) post { contrast(amount: 0.5) } }
                post { vignette(strength: 0.4) }
            }
            shot "implicit" (1.0s) {
                rect(0, 0, 10, 10, fill: #FFFFFF)
                post { vignette(strength: 0.4) }
            }
        )";
        if (!masl_compile(eng, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.1f));
        assert(pkt && pkt->layer_count == 2 && pkt->post_count == 2);
        assert(pkt->post_passes[0].op == masl::PostOpType::Contrast && pkt->post_passes[0].layer_tag == 2u);
        assert(pkt->post_passes[1].op == masl::PostOpType::Vignette && pkt->post_passes[1].layer_tag == 0u);
        pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 1.5f));
        assert(pkt && pkt->post_count == 1 && pkt->post_passes[0].layer_tag == 0u);
    }

    // Test 39: v0.7 cached layers replay their post passes on later frames
    {
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            shot "s" (2.0s) {
                if time > 0.4 { layer extra { rect(0, 0, 10, 10, fill: #FFFFFF) } }
                layer c(cache: true) { rect(0, 0, 10, 10, fill: #FFFFFF) post { contrast(amount: 0.5) } }
            }
            shot "t" (1.0s) {
                layer c(cache: true) { rect(0, 0, 10, 10, fill: #FFFFFF) post { contrast(amount: 0.5) } }
            }
        )";
        if (!masl_compile(eng, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        for (float t : {2.1f, 2.5f}) {
            const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, t));
            assert(pkt && pkt->post_count == 1 && pkt->post_passes[0].layer_tag == 1u);
            assert(std::fabs(pkt->post_passes[0].params[0] - 0.5f) < 1e-4f);
        }
    }

    // Test 40: v0.7 trail() inside a layer is reported instead of silently affecting the shot
    {
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            shot "s" (1.0s) { layer a { rect(0, 0, 10, 10, fill: #FFFFFF) post { trail(decay: 0.5) } } }
        )";
        assert(masl_compile(eng, src, std::strlen(src)));
        assert(masl_eval_frame(eng, 0.1f) == nullptr);
        assert(std::strstr(masl_get_error(eng), "trail()") != nullptr);
    }

    // Test 41: v0.7 shader_rect() parameters, colours, assets, shader reuse and cached-layer rebasing
    {
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            assets { host: 7 }
            shot "s" (2.0s) {
                layer dyn {
                    if time < 0.4 { rect(0, 0, 50, 50, fill: #FFFFFF, shadow: (4, 4, 4, #000000)) }
                }
                layer l(cache: true) {
                    shader_rect(1, 2, 3, 4, "tests/scripts/09_window_wall.frag", tex1: host, p0: 1.5, p15: 9, c0: #FF0000, c7: #11223344)
                    shader_rect(0, 0, 9, 9, "tests/scripts/09_window_wall.frag")
                }
            }
        )";
        if (!masl_compile(eng, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        for (float t : {0.1f, 0.2f, 0.5f}) {
            const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, t));
            assert(pkt && pkt->custom_shader_count == 1);
            const masl::DrawCmd& c = pkt->commands[pkt->command_count - 2];
            assert(c.type == static_cast<uint32_t>(masl::PrimType::ShaderRect));
            assert(c.geom[0] == 1.0f && c.geom[3] == 4.0f && c.params[0] == 0.0f && c.params[1] == 7.0f);
            assert(c.stroke_color + 12u == pkt->aux_count);
            const masl::AuxVec4* aux = pkt->aux_vec4 + c.stroke_color;
            assert(aux[0].x == 1.5f && aux[3].w == 9.0f);
            uint32_t cols[8];
            std::memcpy(cols, aux + 4, sizeof(cols));
            assert(cols[0] == masl::pack_rgba(255, 0, 0) && cols[1] == 0u);
            assert(cols[7] == masl::pack_rgba(0x11, 0x22, 0x33, 0x44));
        }
        const char* bad = R"(
            canvas 1920x1080 @ 60fps
            shot "s" (1.0s) { shader_rect(0, 0, 9, 9, "tests/scripts/09_window_wall.frag", p16: 1) }
        )";
        assert(!masl_compile(eng, bad, std::strlen(bad)));
        assert(std::strstr(masl_get_error(eng), "p16") != nullptr);
    }

    // Test 42: pulse() and since_last() read the array they are given, not always the first one
    {
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            let first  = [0.25]
            let second = [0.5, 1.0, 1.5]
            let third  = [0.75]
            let words  = ["a", "b"]
            fn since(arr, t) { return since_last(t, arr) }
            shot "s" (3.0s) {
                rect(since_last(time, first), since_last(time, second), since_last(time, third), since(second, time), fill: #FFFFFF)
                rect(pulse(time, first, 0.2), pulse(time, second, 0.2), pulse(time, third, 0.2), since_last(time, words), fill: #FFFFFF)
            }
        )";
        if (!masl_compile(eng, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 1.1f));
        assert(pkt && pkt->command_count == 2);
        const float since[4] = {0.85f, 0.1f, 0.35f, 0.1f};
        for (int i = 0; i < 4; ++i) assert(std::fabs(pkt->commands[0].geom[i] - since[i]) < 1e-4f);
        for (int i = 0; i < 3; ++i) assert(std::fabs(pkt->commands[1].geom[i] - std::exp(-since[i] / 0.2f)) < 1e-4f);
        assert(pkt->commands[1].geom[3] == 999.0f);  // a string array holds no times
    }

    // Test 43: rotate, scale and opacity of a drawing call, around its own middle; a single keyframe holds
    {
        const char* src = R"(
            canvas 1920x1080 @ 60fps
            shot "s" (3.0s) {
                rect(100, 200, 80, 40, fill: #FFFFFF, rotate: 90, shadow: (0, 4, 8, #000000), opacity: 0.5)
                group { translate(50, 0) scale(2, 1)
                    circle(10, 20, 5, scale: keyframes(1s: 3), fill: #FF000080) }
                text("Hi there", 400, 300, size: 50, color: #FFFFFF, align: center, opacity: time, rotate: 180)
                mist(0, 0, 10, 10, scale: 48, opacity: 0, color: #FFFFFF)
                rect(0, 0, 9, 9, fill: #FFFFFF)
            }
        )";
        if (!masl_compile(eng, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.25f));
        assert(pkt && pkt->command_count > 5);
        float box[4];
        const auto near = [&](float a, float b) { return std::fabs(a - b) < 0.01f; };
        assert(masl_get_draw_cmd_bounds(eng, 0, box, nullptr, nullptr));
        assert(near(box[0], 120) && near(box[1], 180) && near(box[2], 160) && near(box[3], 260));
        assert((pkt->commands[0].fill_color >> 24) == 128u);
        uint32_t shadow;
        std::memcpy(&shadow, &pkt->aux_vec4[(pkt->commands[0].flags >> 16) - 1].w, 4);
        assert((shadow >> 24) == 128u);
        assert(masl_get_draw_cmd_bounds(eng, 1, box, nullptr, nullptr));
        assert(near(box[0], 40) && near(box[2], 100) && near(box[1], 5) && near(box[3], 35));
        assert((pkt->commands[1].fill_color >> 24) == 0x80u);
        float page[6];
        assert(masl_get_draw_cmd_page(eng, 1, page) && near(page[0], 2) && near(page[1], 0) && near(page[3], 1) && near(page[4], 50) && near(page[5], 0));
        assert(masl_get_draw_cmd_page(eng, 0, page) && near(page[0], 1) && near(page[2], 0) && near(page[4], 0) && near(page[5], 0));
        assert((pkt->commands[2].fill_color >> 24) == 64u && pkt->commands[2].xform[0] < -0.99f);
        const auto& last = pkt->commands[pkt->command_count - 1];
        assert((last.fill_color >> 24) == 255u && last.xform[0] == 1.0f);
        assert((pkt->commands[pkt->command_count - 2].fill_color >> 24) == 0u);
        const char* twice = R"(canvas 100x100 @ 60fps
            shot "s" (1s) { rect(0, 0, 9, 9, fill: #FFFFFF, opacity: 1, opacity: 0) })";
        assert(!masl_compile(eng, twice, std::strlen(twice)) && std::strstr(masl_get_error(eng), "twice"));
    }

    // 44. Particles and physics: the same picture whether the clock jumps there or runs there
    {
        const char* src = R"(canvas 640x360 @ 60fps
            bpm 120
            emitter dust(rate: 100, life: (0.5, 1), speed: (10, 50), spread: 180, color: #FFCC44)
            shot "s" (8s) {
                physics(gravity: 900, floor: 320, left: 0, right: 640) {
                    let a = box(300, 300, 40, 40)
                    let b = box(310, 200, 40, 40, angle: 20)
                    for i in 0..5 { ball(100 + i * 20, 50, 10, vx: 100) }
                    let p = ball(560, 120, 14)
                    spring(p, x: 560, y: 40, length: 60)
                    kick(a, at: 2b, every: 3s, vx: 200, vy: -500, spin: 200)
                }
                for i in 0..body_count() { circle(body_x(i), body_y(i), r: 4 + abs(body_rot(i)) * 0.001, fill: #FFFFFF) }
                emitter(body_x(b), body_y(b), like: dust)
                emitter(100, 300, burst: 30, every: 1b, life: 1, speed: 200, gravity: 500, floor: 320, shape: confetti)
            })";
        if (!masl_compile(eng, src, std::strlen(src))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        const auto shown = [](masl_engine_t* e, float t) {
            const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(e, t));
            if (!pkt) std::fprintf(stderr, "EVAL ERR: %s\n", masl_get_error(e));
            assert(pkt && pkt->command_count > 8u);
            return std::string(reinterpret_cast<const char*>(pkt->commands), pkt->command_count * sizeof(masl::DrawCmd));
        };
        masl_engine_t* other = masl_create(4 * 1024 * 1024);
        assert(masl_compile(other, src, std::strlen(src)));
        const std::string jumped = shown(other, 5.5f);
        std::string       played;
        for (int i = 0; i <= 330; ++i) played = shown(eng, float(i) / 60.0f);
        assert(played == jumped);
        const std::string early = shown(other, 1.25f);
        shown(other, 7.9f);
        assert(shown(other, 1.25f) == early && shown(eng, 1.25f) == early);
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 7.5f));
        for (uint32_t i = 0; i < 8u; ++i) {        // nothing fell out of the room
            const float* at = pkt->commands[i].geom;
            assert(at[0] > 0.0f && at[0] < 640.0f && at[1] < 320.0f);
        }
        masl_destroy(other);

        // A tower that nothing touches stands still
        const char* tower = R"(canvas 640x1080 @ 60fps
            shot "s" (8s) {
                physics(gravity: 1400, floor: 1040, bounce: 0.1, friction: 0.6) { for i in 0..10 { box(300, 1005 - i * 70, 110, 70) } }
                for i in 0..10 { circle(body_x(i), body_y(i), r: 4, fill: #FFFFFF) }
            })";
        assert(masl_compile(eng, tower, std::strlen(tower)));
        pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 7.5f));
        assert(pkt && pkt->command_count == 10u);
        for (uint32_t i = 0; i < 10u; ++i) assert(std::fabs(pkt->commands[i].geom[0] - 300.0f) < 10.0f && std::fabs(pkt->commands[i].geom[1] - (1005.0f - 70.0f * float(i))) < 10.0f);

        // Each particle knows its number, and an emitter can have begun before the shot
        const char* numbers = R"(canvas 640x360 @ 60fps
            shot "s" (4s) { emitter(particle * 10, 50, burst: 5, life: 1, speed: 0, size: 5)  emitter(5, 300, at: -1s, rate: 10, life: 1, speed: 0, size: 5) })";
        if (!masl_compile(eng, numbers, std::strlen(numbers))) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(eng)); assert(false); }
        pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 0.05f));
        assert(pkt && pkt->command_count == 15u);
        for (uint32_t i = 0; i < 5u; ++i) assert(pkt->commands[i].geom[0] == 10.0f * float(i));

        // A particle that was left behind does not follow
        const char* trail = R"(canvas 640x360 @ 60fps
            shot "s" (4s) { emitter(time * 100, 50, rate: 10, life: 1, speed: 0, size: 5) })";
        assert(masl_compile(eng, trail, std::strlen(trail)));
        pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 2.05f));
        assert(pkt && pkt->command_count == 10u);
        for (uint32_t i = 0; i < 10u; ++i) assert(std::fabs(pkt->commands[i].geom[0] - (110.0f + 10.0f * float(i))) < 0.1f);

        for (const char* wrong : {
            R"(shot "s" (1s) { physics() { ball(time, 0, 5) } })", R"(shot "s" (1s) { physics() { rect(0, 0, 5, 5) } })",
            R"(shot "s" (1s) { physics() { ball(1, 2) } })", R"(shot "s" (1s) { circle(particle, 0, r: 4) })", R"(shot "s" (1s) { emitter(1, 2, rate: particle) })", R"(shot "s" (1s) { emitter(1, 2, rat: 4) })",
            R"(shot "s" (1s) { emitter(1, 2, like: nothing) })", R"(shot "s" (1s) { emitter(1) })", R"(shot "s" (1s) { emitter(1, 2, rate: 1, rate: 2) })" }) {
            assert(!masl_compile(eng, wrong, std::strlen(wrong)));
        }
        const char* own = R"(rig emitter(x) { circle(x, 0, r: 5, fill: #FFFFFF) } shot "s" (1s) { emitter(1) })";     // older scripts can have one
        assert(masl_compile(eng, own, std::strlen(own)));
    }

    // 45. 3D scenes: numbers change without a new shader, and bodies, particles and effects reach the renderer
    {
        std::string scene = R"(object cube { box(size: (1, 1, 1)) }
            emitter dust { rate: 50, life: 1, color: #FFAA00 }
            scene {
                camera3d main { pos: (0, 2, 7), target: (0, 1, 0), fov: 45 }
                physics { gravity: 9.8, floor: 0 }
                place cube { body: box, id: a, size: 1, pos: (0, 3, 0) }
                place cube { pos: (2, 0.5, 0), rot: (0, 30, 0) }
                kick a { at: 2b, vel: (0, 5, 0) }
                emitter { like: dust, on: a }
                post { dof(focus: 7), bloom(threshold: 0.5), depth_glow(strength: 1) }
            })";
        const auto compiled = [&](masl_engine_t* e) {
            if (!masl_compile_sdf3d_preview(e, scene.data(), scene.size(), true, "", nullptr, nullptr, 0)) { std::fprintf(stderr, "COMPILE ERR: %s\n", masl_get_error(e)); assert(false); }
            return std::string(masl_get_transpiled_glsl(e));
        };
        masl_set_live_values(eng, true);
        const std::string before = compiled(eng);
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 1.5f));
        assert(pkt && pkt->shader_live && pkt->shader_live_count[0] > 10u && pkt->commands[0].fill_color > 0u);
        const masl::AuxVec4* more = pkt->aux_vec4 + pkt->commands[0].stroke_color + 6;
        assert(more[0].x == 6.0f && more[0].y >= 4.0f + 2.0f * 40.0f);
        const float height = more[7].y;
        assert(height > 0.45f && height < 3.0f);
        scene.replace(scene.find("(2, 0.5, 0)"), 11, "(-2, 1, 3)");
        scene.replace(scene.find("(0, 30, 0)"), 10, "(5, -40, 0)");
        assert(compiled(eng) == before);
        masl_set_live_values(eng, false);
        const std::string fixed = compiled(eng);
        assert(fixed.find("uLive") == std::string::npos && before.find("uLive") != std::string::npos);
    }

    // 46. Particle packs hold what they need, and nothing else
    {
        const char* pack = R"(palette { gold: #FFD166 } emitter fairy(rate: 60, life: 1, color: gold, shape: glow) rig puff(x, y) { emitter(x, y, burst: 9, life: 2) })";
        const char* made = masl_make_pack(eng, pack, std::strlen(pack), "");
        assert(made && std::strcmp(made, pack) == 0);
        assert(masl_compile_with_path(eng, pack, std::strlen(pack), "fairy.msprt"));       // alone, it shows what is in it
        const auto* pkt = static_cast<const masl::FramePacket*>(masl_eval_frame(eng, 1.5f));
        assert(pkt && pkt->command_count > 60u);
        for (const char* wrong : {
            R"(shot "s" (1s) { })", R"(let a = load_csv("a.csv"))", R"(assets { a: "../a.png" })", R"(assets { a: "/a.png" })", R"(import "b.masl")",
            R"(rig r(x) { shader_rect(0, 0, 1, 1, "a.frag") })", R"(rig r(x) { scene3d(0, 0, 1, 1, "a.msscene") })", R"(font "a.ttf")", R"(audio "a.wav")",
            R"(assets { a: "data:image/png;base64,AAAA" })" }) {
            assert(!masl_compile_with_path(eng, wrong, std::strlen(wrong), "wrong.msprt"));
            assert(!masl_make_pack(eng, wrong, std::strlen(wrong), ""));
        }
        std::string deep = "rig r(x) { let a = " + std::string(100000, '(');
        assert(!masl_compile_with_path(eng, deep.data(), deep.size(), "deep.msprt") && std::strstr(masl_get_error(eng), "deep"));
    }

    masl_destroy(eng);
    std::printf("[masl_vm_tests] All 46 VM/compiler regression tests passed.\n");
    return 0;
}

#include "DslDocs.hpp"
#include "../app/Skin.hpp"

#include "Widgets.hpp"
#include "../app/Theme.hpp"

#include <imgui.h>

#include <algorithm>
#include <vector>

namespace melovio::ui {

namespace {

struct DocEntry {
    const char* heading;
    const char* summary;
    const char* code;
};

struct DocSection {
    const char* title;
    const char* note;
    std::vector<DocEntry> entries;
};

const std::vector<DocSection>& wauvioScoreSections() {
    static const std::vector<DocSection> kSections = {
        {"1. Header Directives", "Global song properties placed at the top of a .wscore file.", {
            {"Song metadata & tempo", "Title, author, BPM, meter, key, swing (0..1), genre, mastering, and smart ducking.",
             "title \"Neon Sketch\"\nauthor \"Your Name\"\ntempo 124\nmeter 4/4\nkey C minor\nswing 0.12\ngenre \"lofi\" strength=0.8\nmaster warm lufs=-14\nsmart_duck on"},
            {"Mid-song changes", "Change tempo, meter, or key at a beat position.",
             "tempo 90 at 16b over 8b\nmeter 3/4 at 32b\nkey A minor at 32b"},
        }},
        {"2. Tracks & Options", "Track types: track (instrument), drums (kit), vocal (Yune). Options follow the source name.", {
            {"Instrument & drum tracks", "Source can be any built-in Wauvio instrument/alias, drum kit, or .winst file path.",
             "track keys : RhodesMarkI gain=0.72 pan=-0.2 oct=3 transpose=0 gate=0.9 {\n    Cm7/2 Fm7/2 | Abmaj7/2 Gdom7/2\n}\ndrums kit : Kit808 gain=0.85 {\n    use beat*4\n}"},
            {"Mute, solo & genre opt-out", "Keep a track untouched by the score's genre, or mute/solo it.",
             "track pad : WarmPad gain=0.6 genre=off mute {\n    Cmaj7/1\n}"},
        }},
        {"3. Notes, Durations & Chords", "Durations persist until changed. | barlines are visual separators.", {
            {"Note syntax", "/1 whole, /2 half, /4 quarter, /8 eighth, /16 sixteenth, . dotted, t triplet, b beats.",
             "C4/4 E4 G4/8. A4/16 r/4 -/2 | m60/1.5b\n(C4 E4 G4)/2   # explicit chord\nC4~E4/4        # portamento glide"},
            {"Chord symbols & repeats", "Letter + number alone (G7) is a note; use Gdom7/Gdom9 for dominant chords.",
             "Cmaj7/1 | Am7/1 | Dm7/2 Gdom7/2\n[Cm7/2 Fm7/2]*4"},
            {"Tuplets", "Play notes inside [ ... ] in a custom ratio (swing leaves tuplets alone).",
             "[G4/8 A4 B4]3:2 D5/4\n[E5/16 D5 B4 A4 G4]5:4*2"},
        }},
        {"4. Dynamics, Articulations & Feel", "Control loudness, articulation, micro-timing, and per-note expression.", {
            {"Dynamics & articulations", "Stand alone for state, or attach right onto a note.",
             "@mf C4/4@ff!stac D4/4!legato E4/4 expr=0.85 pan=-0.2"},
            {"expr & timing rows", "One value per note/chord below a line (rests & ties skipped). timing is ms offset (len:-30 releases early).",
             "@mf r/8 E4 G4/4. A4/8 B4/4\nexpr    0.8 1.1  0.9  1.2\ntiming  0   12   -8   5:-30"},
        }},
        {"5. Strums, Arpeggios & Guitar Voicing", "Write chords for their full length and describe how they are played.", {
            {"Guitar strumming", "D/U down/up, d/u softer, x muted, . ring. Counted from the strum line.",
             "voicing guitar\nstrum D.DU.UDU 8 30ms\nG/1 | D/1 | Em7/1 | Cadd9/1\nstrum off"},
            {"Arpeggios", "Orders: up, down, updown, downup, random, or 1-based string numbers.",
             "arp updown 16 oct=2 gate=0.6 ring\nAm7/1 | Fmaj7/1\narp 1(46)3546(35)3 8 ring\nG/1 | D/1"},
        }},
        {"6. Grooves", "Add swing and human pocket to the whole score or a single track.", {
            {"Built-in grooves", "human, laidback, push, shuffle, funk, lofi, mpc50..mpc75. Optional amount 0..1.",
             "groove laidback 0.7\n# Inside a track:\ngroove off"},
            {"Custom groove", "Define a named groove once and apply it anywhere.",
             "groove pocket : swing=56 snare=14 hat=-4 loose=4 level=1,0.75,0.9,0.75\ngroove pocket"},
        }},
        {"7. Drums & Euclidean Rhythms", "X=ff, x=mf, o=p, g=pp, .=rest. Blank lines or --- advance to the next phrase.", {
            {"Step grids & E(k,n[,rot])", "Common lanes: kick, snare, hat, ohat, clap, rim, crash, ride, ltom/mtom/htom, clave, shaker.",
             "pattern beat {\n    kick   E(4,16)\n    snare  .... X... .... X...\n    hat    E(11,16) @p\n    clave  E(5,16,2)*2\n}\ndrums kit : Kit808 levels snare=0.8 hat=0.5 {\n    use beat*4\n}"},
        }},
        {"8. Yune Vocals & Speech", "Sing lyrics with kana, romaji, kanji, IPA {k a}, or speak with say.", {
            {"Vocal track", "Supports vib=, novib, porta=, orn=, persona, phrasing, double, harmony, chain=.",
             "vocal lead : yune gain=0.95 natural=0.65 chain=pop {\n    double 1\n    harmony -5 -0.35 0.5\n    @mf F#4:よ/4 A4:ぞ/4 B4~C#5:ら/2\n    say \"はい、チーズ\" 1.4\n}"},
        }},
        {"9. FX Shorthands (20 effects)", "Attach with fx=... on tracks or master_fx in the header.", {
            {"Core & mixing FX", "reverb, delay, chorus, eq, comp, limiter, gate, sat, crush, trem, autopan, width, utility, room, softlimit.",
             "fx=eq(hp=90,high=2) comp(th=-18,ratio=4) reverb(decay=1.8,mix=0.25)\nfx=delay(ms=242,fb=0.32,mix=0.22) chorus(rate=0.6,mix=0.25)"},
            {"Album / mastering FX", "tape, vinyl, shimmer, deess, transient.",
             "fx=tape(wow=7,flutter=2.5,drive=8,tone=11000,hiss=-62)\nfx=vinyl(crackle=0.4,pops=0.3,warp=4)\nfx=shimmer(amount=0.5,mix=0.35,decay=5,octaves=1)\nfx=deess(amount=8,freq=5000,th=-12) transient(attack=6,sustain=0)"},
        }},
        {"10. Patterns, Sections & Arrange", "Reuse phrases and assemble full songs cleanly.", {
            {"Song structure", "Without arrange, sections play once in written order. Repeat counts go up to 256.",
             "section verse bars=4 {\n    track bass : ElectricBassFinger {\n        C2/2 G2/2 | A1/2 E2/2 | F1/2 C2/2 | G1/2 D2/2\n    }\n}\narrange verse verse*2"},
        }},
        {"11. SFX, Emoji & Living Scenes", "Trigger built-in/custom .wsfx sounds, emoji sounds, and generative ambience.", {
            {"SFX & Emoji", "at= is beats (or at=2.5s for seconds). Emoji play synthesized sounds and are never sung.",
             "sfx hit : \"cinematic_impact\" at=0.0 dur=1.5 gain=0.5\nemoji 🥑 : \"splat\" pan=0.3\nemoji 🔔 gain=0.6"},
            {"Living background scenes", "Evolving generative environments that never loop.",
             "scene \"rainy street at night\" at=0 fade=3 gain=0.7\nscene off at=64"},
        }},
    };
    return kSections;
}

const std::vector<DocSection>& maslSections() {
    static const std::vector<DocSection> kSections = {
        {"1. Canvas, BPM & Top-Level", "MASL v1.0 scripts compile deterministically to bytecode and render via OpenGL 3.3 SDF.", {
            {"Script header", "Define canvas size, frame rate, tempo clock, palette, assets, and fonts.",
             "canvas 1920x1080 @ 60fps\nbpm 128\n\npalette {\n  bg:     #0B0D14\n  accent: #48E8D2\n  ink:    #F2F5FA\n}\n\nassets {\n  logo: \"logo.png\"\n}"},
            {"Template variables", "Top-level var values can be overridden by hosts via masl_set_var().",
             "var title = \"MELOVIO\"\nvar energy = 1.0"},
        }},
        {"2. Cross-Script Imports & Modules", "Split palettes, rigs, functions, and shots across multiple .masl files.", {
            {"Importing modules", "Paths resolve relative to the current script. Use multiple tabs in Melovio Studio to edit imported files side-by-side.",
             "import \"shared/palette.masl\"\nimport \"rigs/hud.masl\"\n// Avoid circular imports; each file is imported once."},
            {"Reusable rig & fn", "rig draws reusable geometry; fn returns computed values.",
             "fn pulse_scale(t, amt) {\n  return 1.0 + spring(t, 3.0, 0.45) * amt\n}\n\nrig badge(x, y, label) {\n  rounded_rect(x - 90, y - 24, 180, 48, r: 10, fill: accent)\n  text(label, x, y, size: 22, align: center, valign: middle, color: bg)\n}"},
        }},
        {"3. Clocks, Time Units & Built-ins", "Use seconds, beats, or bars anywhere a duration or anchor is expected.", {
            {"Time literals & clocks", "time is shot-relative; global_time is timeline-global. Beat/bar units use bpm.",
             "// Units: 1.5s, 2b, 4beats, 4bars, 250ms\nlet k = sin(song_beat * pi) * 0.5 + 0.5\nlet u = height / 720.0\n// Built-ins: time, global_time, duration, frame, width, height, song_beat, song_bar, pi"},
        }},
        {"4. Colors, Arrays & Control Flow", "Colors are first-class values inside let, ternaries, and rig/fn params.", {
            {"Color helpers", "Hex literals support #RGB, #RGBA, #RRGGBB, #RRGGBBAA.",
             "let c1 = with_alpha(#48E8D2, 0.5)\nlet c2 = mix_color(#FF3E7F, #48E8D2, 0.5)\nlet c3 = hsla(global_time * 40, 0.8, 0.6, 1.0)"},
            {"Arrays & loops", "Float and string arrays, if/else, for, while, break, continue.",
             "let pts = [120, 360, 600, 840]\nfor i in 0..len(pts) {\n  circle(pts[i], height * 0.5, r: 28, fill: i % 2 == 0 ? accent : #E86098)\n}"},
        }},
        {"5. Shapes, Paths & Particles", "GPU anti-aliased SDF primitives with dash:, gap:, trim:, and shadow:.", {
            {"Basic & parametric shapes", "rect, rounded_rect, gradient_rect, radial_gradient, circle, line, star, poly, arc.",
             "gradient_rect(0, 0, width, height, stops: (#0B0D14 @ 0.0, #182238 @ 1.0), angle: 135)\nstar(width * 0.5, height * 0.5, 140, 60, points: 5, rot: time * 20, fill: #FF3E7F)\narc(width * 0.5, height * 0.5, 220, -90, 210, stroke: accent, stroke_width: 6, dash: 18, gap: 10)"},
            {"Vector path {} & particles", "Exact quadratic/cubic Beziers; particles support circle, diamond, confetti, petal.",
             "path(stroke: accent, stroke_width: 4, trim: (0.0, clamp(time, 0, 1))) {\n  move_to(120, 360)\n  for i in 1..6 {\n    quad_to(120 + i * 150 - 75, 220 + (i % 2) * 280, 120 + i * 150, 360)\n  }\n}\nparticles(60, seed: 7, x: 0, y: 0, w: width, h: height, vy: 60, size: 6, shape: petal, color: #FF9CC2)"},
        }},
        {"6. Procedural Pattern Shaders", "Single-draw-call anti-aliased background fills.", {
            {"Pattern builtins", "sunburst, stripes, halftone, grid_pattern, scanlines, rings_pattern.",
             "grid_pattern(0, 0, width, height, cell: 80, line_w: 1.5, major_every: 4, color: #243048, major_color: #3A4E78)\nsunburst(0, 0, width, height, cx: width * 0.5, cy: height * 0.5, rays: 16, rot: time * 12, color_a: #101420, color_b: #1B243A)\nrings_pattern(0, 0, width, height, cx: width * 0.5, cy: height * 0.5, spacing: 64, line_w: 2, phase: time * 2, color: accent)"},
        }},
        {"7. Typography & Vertical CJK (v0.7)", "In MASL 0.7+, size: is the font's em size (like CSS/Pillow). Multi-font slots up to 8.", {
            {"Text styling & tategaki", "Supports fill_end:, stroke:, outer_stroke:, extrude:, valign: middle, vertical: true, format interpolation.",
             "font serif \"NotoSerifCJK-Bold.ttc\"\ntext(\"MELOVIO\", width * 0.5, height * 0.45, size: 120, align: center, valign: middle,\n     color: #FFFFFF, fill_end: #48E8D2, stroke: #0B0D14, stroke_width: 4)\ntext(\"「わかるよね？」\", width - 120, height * 0.5, size: 56, font: serif, vertical: true, align: center, color: #F3EFE6)"},
            {"Text helpers", "Measure and inspect glyphs dynamically.",
             "let w = measure_text(\"Hello\", 48)\nlet n = glyph_count(\"さくら\")\nlet g = glyph_at(\"さくら\", 0)"},
        }},
        {"8. Layers, 3D Perspective & Clips", "Blend modes: normal, multiply, screen, overlay, mask, cutout, add.", {
            {"3D layer & cache", "cache: true caches static layers on GPU. Transforms: translate, rotate, scale, skew.",
             "layer floor(persp_x: 62, fov: 1.3, blend: screen, opacity: 0.6) {\n  grid_pattern(0, height * 0.55, width, height * 0.45, cell: 72)\n}\ngroup {\n  translate(width * 0.5, height * 0.5)\n  rotate(time * 25)\n  rect(-80, -80, 160, 160, fill: accent)\n}"},
            {"Stencil clip & invert", "Use clip(invert: true) to punch holes or text masks out of shapes.",
             "clip(invert: true) {\n  text(\"MASL\", width * 0.5, height * 0.5, size: 220, align: center, valign: middle, color: #FFFFFF)\n} {\n  rect(200, 180, width - 400, height - 360, fill: #F3EFE6)\n}"},
        }},
        {"9. Shots, Camera & Transitions", "Anchor shots explicitly with at TIME so they stay locked to music.", {
            {"Shot, camera & transition", "Transitions: crossfade, dip, wipe, slide. pad: true prevents overlap drift.",
             "shot \"chorus\" (4bars) at 16b {\n  camera { zoom: 1.04 + beat * 0.03, pan: (0, 0), rotate: sin(time) * 1.5, shake: (beat * 8, 24) }\n  clear(#0B0D14)\n}\ntransition(wipe, 0.5s, angle: 25, feather: 0.04, ease: cubic_out, pad: true)"},
        }},
        {"10. Audio Reactivity & CSV/SRT Data", "Use built-in audio envelopes or load beat/lyric files relative to the script.", {
            {"Envelopes & event timing", "Envelopes: audio_level, bass, audio_mid, audio_high, beat. pulse() / since_last() run in O(log N).",
             "audio \"track.mp3\"\nlet kicks  = load_csv(\"data/kicks.csv\", col: \"t\")\nlet lyrics = load_srt(\"subs.srt\", col: \"text\")\nlet k  = pulse(global_time, kicks, 0.14)\nlet dt = since_last(global_time, kicks)"},
        }},
        {"11. Math, Easing, Springs & Keyframes", "17 easing curves, curves of your own, damped spring physics and keyframe timelines.", {
            {"Easing & keyframes", "Eases: linear, sine_*, quad_*, cubic_*, quint_*, back_out/inout, elastic_out, bounce_out.",
             "let p = spring(time - 0.15, 3.0, 0.48)\nlet e = ease(clamp(time / 1.2, 0.0, 1.0), quint_out)\nlet v = keyframes(0.0: 0, 0.5: 120 ease cubic_out, 1.0: 100)"},
            {"Curves of your own", "ease bezier(x1, y1, x2, y2) works wherever an easing does, like CSS's cubic-bezier(). x1 and x2 are from 0 to 1. In the Timeline's Curves view, choose the keyframe and drag the two handles.",
             "let x = keyframes(0s: 0, 1.2s: 640 ease bezier(0.34, 1.4, 0.64, 1), 2s: 600)\nlet y = 0 -> 200 over 0s..1s ease bezier(0.4, 0, 0.2, 1)"},
        }},
        {"12. Post-Processing & Custom GLSL (v0.7)", "In MASL 0.7+, post {} inside a layer {} affects only that layer! trail() is shot-only.", {
            {"Built-in post passes", "bloom, vignette, grain, contrast, zoom_blur, glitch, grade, halftone_post, trail, refract, chromatic_shift, blur, posterize, threshold, letterbox.",
             "post {\n  bloom(threshold: 0.7, intensity: 0.5, radius: 1.4)\n  vignette(strength: 0.35, exponent: 2.0)\n  grain(amount: 0.03, seed: floor(time * 24))\n}"},
            {"Per-layer shader() & shader_rect()", "No more 16-shader limit; shader files auto-reload when edited.",
             "layer scene {\n  shader_rect(0, 0, width, height, \"shaders/bg.frag\", tex0: logo, p0: global_time, c0: accent)\n  post { shader(\"shaders/melt.frag\", p0: 0.6, p1: global_time) }\n}\nlayer lyrics {\n  text(\"Untouched lyrics\", width * 0.5, 140, size: 72, align: center, color: #FFFFFF)\n}"},
        }},
    };
    return kSections;
}

const std::vector<DocSection>& msslSections() {
    static const std::vector<DocSection> kSections = {
        {"1. Shader Structure (.mssl)", "Plain-text MASL-style shader language that transpiles cleanly to GLSL 330 for shader_rect() and post { shader(...) }.", {
            {"Draw shader template", "Shares MASL syntax: // comments, let, #RRGGBB, key: value, and { } blocks. Named params map automatically to p0..p15 / c0..c7 / tex0..tex3.",
             "shader \"neon_waves\" (draw) {\n  param speed: 1.8\n  param density: 12.0\n  color glow: #38D9C8\n  color deep: #131418\n\n  pixel {\n    let wave = sin(uv.x * density + time * speed) * 0.5 + 0.5\n    out mix(deep, glow, wave)\n  }\n}"},
            {"Post-FX shader template", "Use (post) mode to process the current layer or whole shot using sample(uv).",
             "shader \"chroma_pulse\" (post) {\n  param shift: 0.006\n  pixel {\n    let r = sample(uv + vec2(shift * bass, 0.0)).r\n    let g = sample(uv).g\n    let b = sample(uv - vec2(shift * bass, 0.0)).b\n    out vec4(r, g, b, sample(uv).a)\n  }\n}"},
        }},
        {"2. Built-in Uniforms & Audio Sync", "Automatically injected by the .mssl transpiler.", {
            {"Coordinates & time", "uv (0..1), pos (pixel coords), resolution (vec2), time / global_time, frame.",
             "let p = (pos - resolution * 0.5) / resolution.y\nlet d = length(p) - (0.3 + beat * 0.08)"},
            {"Audio-reactive values", "audio_level, bass, mid, high, and beat envelope bindings from MASL/Melovio.",
             "let pulse = 0.5 + 0.5 * clamp(bass, 0.0, 1.0)"},
        }},
        {"Values in the Inspector", "Every param and color of a shader has a control in the Inspector.", {
            {"Sliders", "A range in a comment after a param makes a slider of it.",
             "param speed: 1.8    // 0..5\nparam zoom: 1.0     // 0.5..4\ncolor glow: #38D9C8"},
        }},
        {"3. Helper Functions & Palette", "MASL-compatible math, color, and 2D SDF helpers.", {
            {"Colors & SDF helpers", "rgb(), rgba(), hsv(), with_alpha(), sdf_circle(), sdf_box(), sdf_ring(), sdf_line(), hash(), noise(), fbm(), voronoi(). GLSL's own functions work as well.",
             "let ring = sdf_ring(uv - vec2(0.5, 0.5), r: 0.25, width: 0.02)\nlet col = with_alpha(#9678FF, smoothstep(0.02, 0.0, ring))"},
        }},
    };
    return kSections;
}

const std::vector<DocSection>& msObj3DSections() {
    static const std::vector<DocSection> kSections = {
        {"1. Procedural 3D Objects (.msobj)", "Plain-text MASL-style 3D SDF objects. No FBX or .blend meshes — built from primitives, transforms, and CSG booleans.", {
            {"Object & material block", "Define reusable objects with material presets (pbr, toon, emissive, glass, matte, metal).",
             "object \"crystal_totem\" {\n  material accent { color: #9678FF, style: toon, glow: 0.45 }\n\n  smooth_union(k: 0.18) {\n    box(size: (0.8, 1.2, 0.8), round: 0.12)\n    translate(0.0, 0.85, 0.0) {\n      sphere(r: 0.45)\n    }\n  }\n}"},
        }},
        {"2. Primitives & Booleans", "Exact and smooth SDF operations inspired by MASL block syntax.", {
            {"Primitives", "box, rounded_box, sphere, cylinder, torus, cone, capsule, plane, ellipsoid, octahedron, hex_prism, tri_prism, capped_cone, round_cone, link.",
             "torus(major: 1.0, minor: 0.22)\ncapsule(h: 1.2, r: 0.25)\nround_cone(r1: 0.4, r2: 0.15, h: 0.7)\nlink(length: 0.5, major: 0.3, minor: 0.1)"},
            {"Flat shapes made solid", "circle, rect, polygon and star inside extrude (pulled along z) or revolve (turned around y).",
             "extrude(h: 0.3) {\n  star(r: 0.6, points: 5, inner: 0.45)\n}\nrevolve(offset: 0.5) {\n  rect(w: 0.1, h: 0.6, round: 0.03)\n}"},
            {"CSG & domain ops", "union, smooth_union, subtract, smooth_subtract, intersect, repeat, mirror, twist, bend, displace, noise.",
             "subtract {\n  sphere(r: 0.9)\n  box(size: (0.7, 0.7, 1.6))\n}\nrotate(0, time * 45, 0) {\n  octahedron(r: 0.6)\n}"},
            {"Numbers that differ", "Inside repeat, id.x, id.y and id.z count the copies. hash(n) is a fixed random number for n, noise(t) moves smoothly. Values: time, beat, audio, bass, mid, high, pi.",
             "repeat(period: (1.2, 0, 1.2)) {\n  box(size: (0.8, 0.4 + hash(id.x * 7 + id.z) + bass, 0.8), round: 0.05)\n}"},
        }},
    };
    return kSections;
}

const std::vector<DocSection>& msScene3DSections() {
    static const std::vector<DocSection> kSections = {
        {"1. 3D SDF Scenes (.msscene)", "Compose .msobj objects, camera3d, lights, sky, and fog using MASL-style syntax.", {
            {"Scene template", "Import .msobj modules and place animated instances driven by time, beat or the song's loudness. In the 3D view, click the dot of an object and drag its arrows to move it.",
             "import \"crystal_totem.msobj\"\n\nscene \"stage_01\" {\n  sky { top: #0B0C0F, bottom: #1A1C22 }\n  fog { color: #131418, density: 0.06 }\n\n  camera3d main { pos: (0, 1.6, 4.5), target: (0, 0.4, 0), fov: 50 }\n  light key { kind: directional, dir: (-0.5, 0.8, 0.4), color: #ECEFF5 }\n  light rim { kind: point, pos: (2.2, 1.4, -1.8), color: #38D9C8 }\n\n  place crystal_totem {\n    pos: (0, sin(time * 2.0) * 0.15, 0)\n    rot: (0, time * 30, 0)\n  }\n}"},
        }},
        {"Camera and sky", "Any number may be a calculation with time or beat.", {
            {"Moving camera, tone mapping", "tonemap: aces keeps bright light from burning out.",
             "sky { top: #30405A, bottom: #C8B8A8, tonemap: aces }\ncamera3d main { pos: (sin(time * 0.3) * 5, 1.6, cos(time * 0.3) * 5), target: (0, 0.4, 0), fov: 50 - beat * 3 }"},
        }},
        {"2. Using in .masl", "Composite any .msscene inside a MASL 1.0 layer with normal blend modes, clip {}, and post {}.", {
            {"scene3d() layer call", "Renders the raymarched SDF scene directly inside the shot pipeline.",
             "layer backdrop3d {\n  scene3d(0, 0, width, height, \"stage_01.msscene\")\n  post { bloom(threshold: 0.75, intensity: 0.35) }\n}"},
        }},
    };
    return kSections;
}

const std::vector<DocSection>& themeSections() {
    static const std::vector<DocSection> kSections = {
        {"1. Themes (.mstyle, .mtheme)", "A .mstyle file is a theme as text. The theme editor packs it with its fonts, images and shader into one .mtheme file for others. While a .mstyle file is chosen, saving it changes the window at once.", {
            {"A whole theme", "Everything may be left out. background, text and accent are enough, the other colors follow from them.", "theme \"Night Fair\" {\n  author = \"You\"\n  about = \"Lanterns in the dark\"\n}\npalette { lamp = #FF9A5A }\ncolors {\n  background = #160C22\n  text = #FFF0E4\n  accent = lamp\n  violet = turn(lamp, -90)\n}\nshape { rounding = 12  field_rounding = 9  window_opacity = 80% }\nfonts { ui = \"Rounded.ttf\", 16 }\nimages {\n  background = \"fair.png\", fit: cover, opacity: 60%\n  shader = \"stars.mssl\", opacity: 40%\n  logo = \"logo.png\"\n}"},
        }},
        {"2. Making colors", "Colors may be calculated from others.", {
            {"Functions", "mix, lighten, darken, saturate, desaturate, turn (the hue, in degrees), alpha, contrast, rgb, hsl.", "palette {\n  sea = #0E7C86\n  foam = mix(sea, #FFFFFF, 70%)\n  deep = darken(sea, 25%)\n  other = turn(sea, 180)\n  veil = alpha(sea, 40%)\n  on_sea = contrast(sea)\n}"},
        }},
        {"3. From the command line", "For checking and packing without the window.", {
            {"Check and pack", "Mistakes are shown with their line. --safe-theme starts with the built-in theme, and Ctrl+Shift+F12 goes back to it in the app.",
             "melovio_studio --check-theme my.mstyle\nmelovio_studio --pack-theme my.mstyle my.mtheme\nmelovio_studio --safe-theme"},
        }},
    };
    return kSections;
}

const std::vector<DocSection>& msVsmSections() {
    static const std::vector<DocSection> kSections = {
        {"1. Visual Node Graph Format (.msvsm)", "Saved as forward-compatible Cask v1 binary data (atomic writes, CRC-32 checksum, LZ77 compression).", {
            {"Schema (stable across future node packs)", "Generic Node/Param/Link records let Melovio Studio add new node types without breaking existing .msvsm files.",
             "// Logical Cask v1 schema stored inside .msvsm:\nstruct VisualGraph {\n  uint32_t version = 1;\n  string   graph_kind;    // \"shader_draw\", \"shader_post\", \"sdf3d\"\n  vector<Node> nodes;     // id, type_id, x, y, vector<Param>\n  vector<Link> links;     // from_node, from_pin, to_node, to_pin\n  string   compiled_mssl; // ready-to-compile MASL-style shader output\n}"},
        }},
        {"2. Working with nodes", "New makes a shader, an effect on the whole picture, or a 3D object.", {
            {"Mouse and keys", "Space, a double click or a right click on the empty area lists the nodes: type to search. A wire that is dropped on the empty area lists only what fits and connects it. A right click on an input takes its wire off.",
             "Drag on empty area    choose several nodes\nShift or Ctrl+click   add to the choice\nCtrl+C, X, V, D       copy, cut, paste, duplicate\nDelete                remove\nF                     show the whole graph\nMiddle button, Alt    move the view\nWheel                 zoom"},
            {"Sliders for others", "Give a Float / Param node a name and a range from min to max. In the finished shader it is a param with a slider in the Inspector.",
             "param wave_speed: 2.2 // 0.0..5.0"},
            {"From graph to text", "Make .mssl or Make .msobj opens the code that the graph stands for. Changes there do not go back into the graph.",
             "// .msvsm -> .mssl (shaders) or .msobj (3D)"},
        }},
    };
    return kSections;
}

bool entryMatches(const DocSection& sec, const DocEntry& e, const std::string& filter) {
    if (filter.empty()) return true;
    return containsNoCase(sec.title, filter) ||
           containsNoCase(sec.note, filter) ||
           containsNoCase(e.heading, filter) ||
           containsNoCase(e.summary, filter) ||
           containsNoCase(e.code, filter);
}

const std::vector<DocSection>& sectionsForLang(DslDocLang lang) {
    switch (lang) {
        case DslDocLang::WauvioScore: return wauvioScoreSections();
        case DslDocLang::Mssl:        return msslSections();
        case DslDocLang::MsObj3D:     return msObj3DSections();
        case DslDocLang::MsScene3D:   return msScene3DSections();
        case DslDocLang::MsVsm:       return msVsmSections();
        case DslDocLang::Theme:       return themeSections();
        case DslDocLang::Masl:
        default:                      return maslSections();
    }
}

const char* titleForLang(DslDocLang lang) {
    switch (lang) {
        case DslDocLang::WauvioScore: return "Wauvio Score Reference (.wscore)";
        case DslDocLang::Mssl:        return "MSSL Shader Reference (.mssl)";
        case DslDocLang::MsObj3D:     return "3D SDF Object Reference (.msobj)";
        case DslDocLang::MsScene3D:   return "3D SDF Scene Reference (.msscene)";
        case DslDocLang::Theme:       return "Theme Reference (.mstyle, .mtheme)";
        case DslDocLang::MsVsm:       return "Visual Graph Reference (.msvsm · Cask)";
        case DslDocLang::Masl:
        default:                      return "MASL v1.0 Reference (.masl)";
    }
}

void renderDocEntries(DslDocLang lang,
                      std::string& search_filter,
                      const std::function<void(const char*)>& on_insert) {
    const auto& sections = sectionsForLang(lang);
    ImFont* mono = melovio::app::codeFont();
    int entry_uid = 0;
    bool any_shown = false;

    for (const auto& sec : sections) {
        bool sec_has_match = false;
        for (const auto& e : sec.entries) {
            if (entryMatches(sec, e, search_filter)) { sec_has_match = true; break; }
        }
        if (!sec_has_match) continue;
        any_shown = true;

        const ImGuiTreeNodeFlags tflags = search_filter.empty()
            ? (entry_uid == 0 ? ImGuiTreeNodeFlags_DefaultOpen : 0)
            : ImGuiTreeNodeFlags_DefaultOpen;
        if (ImGui::CollapsingHeader(sec.title, tflags)) {
            if (sec.note && sec.note[0]) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                ImGui::TextWrapped("%s", sec.note);
                ImGui::PopStyleColor();
            }
            for (const auto& e : sec.entries) {
                if (!entryMatches(sec, e, search_filter)) continue;
                ImGui::PushID(entry_uid++);
                ImGui::Spacing();
                ImGui::TextColored(melovio::app::palette::kAccentKeyframe, "%s", e.heading);
                if (e.summary && e.summary[0]) ImGui::TextWrapped("%s", e.summary);

                ImGui::PushStyleColor(ImGuiCol_ChildBg, skin4(0.055f, 0.059f, 0.075f, 1.0f));
                ImGui::BeginChild("##code", ImVec2(-1.0f, 0.0f),
                                  ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
                                  ImGuiWindowFlags_HorizontalScrollbar);
                ImGui::PushFont(mono);
                ImGui::TextUnformatted(e.code);
                ImGui::PopFont();
                ImGui::EndChild();
                ImGui::PopStyleColor();

                if (ImGui::SmallButton("Copy")) ImGui::SetClipboardText(e.code);
                if (on_insert) {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Insert")) on_insert(e.code);
                }
                ImGui::PopID();
            }
            ImGui::Spacing();
        } else {
            entry_uid += static_cast<int>(sec.entries.size());
        }
    }

    if (!any_shown) ImGui::TextDisabled("No documentation entries match \"%s\".", search_filter.c_str());
}

} // namespace

void renderDslDocs(const char* id,
                   DslDocLang lang,
                   ImVec2 size,
                   std::string& search_filter,
                   std::function<void(const char*)> on_insert) {
    ImGui::BeginChild(id, size, ImGuiChildFlags_Borders);
    ImGui::TextColored(melovio::app::palette::kAccentPrimary, "%s", titleForLang(lang));
    ImGui::SetNextItemWidth(-1.0f);
    inputText("##DocSearch", search_filter, "Filter docs (e.g. reverb, shader, sdf, cask)...");
    ImGui::Separator();
    renderDocEntries(lang, search_filter, on_insert);
    ImGui::EndChild();
}

void renderUnifiedDslDocs(const char* id,
                          DslDocLang& active_lang,
                          ImVec2 size,
                          std::string& search_filter,
                          std::function<void(const char*)> on_insert) {
    struct Pill { DslDocLang lang; const char* label; };
    static constexpr Pill kPills[] = {
        {DslDocLang::Masl,        "MASL 1.0"},
        {DslDocLang::Mssl,        "MSSL"},
        {DslDocLang::MsObj3D,     ".msobj"},
        {DslDocLang::MsScene3D,   ".msscene"},
        {DslDocLang::MsVsm,       ".msvsm"},
        {DslDocLang::WauvioScore, "Score"},
        {DslDocLang::Theme,       "Themes"},
    };

    ImGui::BeginChild(id, size, ImGuiChildFlags_Borders);
    for (int i = 0; i < static_cast<int>(sizeof(kPills) / sizeof(kPills[0])); ++i) {
        if (i > 0) flow(kPills[i].label, 4.0f);
        const bool sel = (active_lang == kPills[i].lang);
        const ImVec4 acc = (kPills[i].lang == DslDocLang::WauvioScore)
            ? melovio::app::palette::kAccentPrimary
            : melovio::app::palette::kAccentAnimate;
        ImGui::PushStyleColor(ImGuiCol_Button, sel ? melovio::app::accentFill(acc)
                                                   : skin4(0.137f, 0.149f, 0.184f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, sel ? skin4(0.95f, 0.96f, 0.98f, 1.0f)
                                                 : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        if (ImGui::SmallButton(kPills[i].label)) active_lang = kPills[i].lang;
        ImGui::PopStyleColor(2);
    }
    ImGui::Spacing();
    ImGui::TextColored(melovio::app::palette::kAccentPrimary, "%s", titleForLang(active_lang));
    ImGui::SetNextItemWidth(-1.0f);
    inputText("##UnifiedDocSearch", search_filter, "Filter docs (e.g. shader, torus, cask, clip)...");
    ImGui::Separator();
    renderDocEntries(active_lang, search_filter, on_insert);
    ImGui::EndChild();
}

} // namespace melovio::ui

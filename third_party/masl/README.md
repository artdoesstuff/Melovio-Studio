# MASL

**Motion Animation Scripting Language** — a deterministic C++17 bytecode VM and OpenGL 3.3 SDF motion-graphics engine for music videos, kinetic typography, and procedural 2D/2.5D animation.

Write human-readable `.masl` scripts with beat/bar timing, reusable rigs, procedural pattern shaders, CJK vertical typography, 3D layer perspective, inverted stencil clips, and custom GLSL post-processing—then preview live with hot-reload in `masl_player` or render straight to MP4 with `masl_export`.

---

## Features

- **Deterministic Scripting Language:** Variables, first-class colour expressions, ternaries, `if`/`for`/`while`, reusable `rig` blocks, value-returning `fn` functions, arrays, string arrays, and `import` modules.
- **Music & Data Sync:** `bpm` tempo clock with `b`/`beats`/`bars` time literals, real-time audio envelopes (`audio_level`, `bass`, `mid`, `high`, `beat` via miniaudio), `load_csv()`, `load_srt()`, and $O(\log N)$ `pulse()` / `since_last()` event-timing helpers.
- **GPU SDF Vector & Pattern Pipeline:** Anti-aliased `rect`, `rounded_rect`, `gradient_rect`, `radial_gradient`, `circle`, `line`, `star`, `poly`, `arc`, procedural `path {}` Beziers with `trim:`/`dash:`, native `particles()`, and single-draw-call pattern shaders (`sunburst`, `stripes`, `halftone`, `grid_pattern`, `scanlines`, `rings_pattern`).
- **Element Placement:** `rotate:` (degrees), `scale:` and `opacity:` on every drawing call except `shader_rect` and `scene3d` (`mist` takes no `scale:`), around the element's own middle.
- **Particles & Physics:** Deterministic emitters, `.msprt` particle packs, and simple rigid-body physics (balls, boxes, springs, kicks), in 2D and in 3D scenes.
- **3D Scenes:** Signed-distance objects (`.msobj`) and scenes (`.msscene`) with lights, fog, particles, physics, depth of field and post effects, drawn with `scene3d()`.
- **Typography & Vertical CJK:** Multi-slot named SDF fonts (up to 8 slots), vertical `tategaki` layout with automatic punctuation substitution, `valign: middle`, vertical gradient fills (`fill_end:`), single-pass SDF strokes, double outlines (`outer_stroke:`), 3D `extrude:`, and drop shadows.
- **Compositing & 2.5D:** Layers with blend modes (`normal`, `multiply`, `screen`, `overlay`, `mask`, `cutout`, `add`), Gaussian blur, static layer caching (`cache: true`), 3D perspective projection (`persp_x`, `persp_y`, `fov`), `skew()`, `clip` / `clip(invert: true)` stencil masks, and shot transitions (`crossfade`, `dip`, `wipe`, `slide`).
- **Post-Processing & Custom GLSL:** Built-in `bloom`, `vignette`, `grain`, `contrast`, `zoom_blur`, `glitch`, `grade`, `halftone_post`, persistent feedback `trail`, Voronoi glass-shard / barrel `refract`, and custom GLSL 330 fragment shaders via `post { shader("fx.frag", ...) }`. Effects apply to the whole shot, or to one layer when `post {}` is inside that `layer {}`.
- **Drawing Shaders:** `shader_rect(x, y, w, h, "bg.frag", ...)` draws a GLSL fragment shader as a shape, with up to 4 image assets, 16 numbers and 8 colours. It follows transforms, layers and `clip {}`.
- **Embeddable C API:** Clean `include/masl.h` header for integrating the VM and OpenGL renderer into custom hosts or DAWs.

---

## Quick Example

```masl
canvas 1920x1080 @ 60fps
bpm 178

shot "opener" (4bars) {
    let k = sin(song_beat * 3.14159) * 0.5 + 0.5
    clear(#111010)

    clip(invert: true) {
        text("MASL", 960, 540, size: 220, align: center, valign: middle, color: #FFFFFF)
    } {
        rect(240, 260, 1440, 560, fill: #F3EFE6)
    }

    arc(960, 540, 380 + k * 24, -90, 210, stroke: #FF3E7F, stroke_width: 6, dash: 18, gap: 10)

    post {
        vignette(strength: 0.35, exponent: 2.0)
        grain(amount: 0.03, seed: floor(time * 24))
    }
}
```

---

## What's New in 1.1.0

- **Particles.** `emitter()` makes bursts and streams with lifetime, gravity, drag, a floor to bounce on, and color and size over time. Patterns (`emitter name(...)`) can be used again with `like:`.
- **Particle packs.** A `.msprt` file holds patterns and their pictures in one file, to `import` and to share. `masl_export --pack` makes one.
- **Physics.** `physics { }` has balls, boxes, floors, walls, springs and kicks. The result is the same whether you play, jump around or export.
- **All of that in 3D, too.** `.msscene` has `emitter`, `physics`, `spring`, `kick`, and a `post { }` with the effects of the picture plus `dof` and `depth_glow`.
- **Fast editing.** A 3,000-line script compiles in about 6 ms instead of 120, and with `masl_set_live_values()` a 3D scene takes new numbers without building its shader again.
- Times can be written with a space: `1 beat`, `4 bars`.
- Scripts from before look the same.

```masl
canvas 1920x1080 @ 60fps
bpm 120
import "sparks.msprt"

shot "drop" (4 bars) {
    physics(gravity: 1400, floor: 1000, left: 0, right: width) {
        let crate = box(960, 200, 160, 160, angle: 20)
        kick(crate, at: 1 bar, every: 1 bar, vy: -900, spin: 200)
    }
    group {
        translate(body_x(crate), body_y(crate))
        rotate(body_rot(crate))
        rect(-80, -80, 160, 160, fill: #F2B84B)
    }
    emitter(body_x(crate), body_y(crate), like: embers)
    emitter(960, 1000, burst: 60, every: 1 beat, life: (0.4, 1), speed: (200, 800), spread: 70, gravity: 900,
            shape: confetti, size: (6, 12), color: hsl(particle * 47, 0.85, 0.6))
}
```

`examples/particles_physics.masl` shows all of it.

## What's New in 0.7.0

- **Text `size:` is now the font's em size**, as in CSS, Pillow and design tools. It used to be the ascender-to-descender height, which drew Noto Sans JP at about 69% of the requested size.
- **`post {}` works on a single layer**, so you can warp or grade the picture and leave the lyrics on top untouched.
- **`shader_rect()`** draws custom GLSL backgrounds and textures inside a scene.
- The limit of 16 custom shader calls per script is gone, and shader files are watched for live reload.

### Upgrading from 0.6.x

- **Text gets larger by a factor that depends on the font:** about 1.45x for Noto Sans JP and 1.12x for Arial. To keep the old look, divide each `size:` by that factor. Spacing based on `size` (line height and the vertical character step) then shrinks by the same factor, so check multi-line and vertical text.
- **`post {}` inside a `layer {}` used to affect the whole shot.** Move it out of the layer to keep that behaviour.
- **`trail()` inside a layer is now an error.** Use it in the shot's `post {}`.
- **Golden hashes for text need re-recording** on your machine: `python3 tests/run_golden_tests.py --exporter build/masl_export --update-golden`.

```masl
shot "verse" (4bars) {
    layer scene {
        shader_rect(0, 0, width, height, "shaders/vortex.frag",
                    tex0: atlas, p0: 210, p1: global_time, c0: #6236B2, c1: #C0E854)
        post { shader("shaders/melt.frag", p0: 0.6, p1: global_time) }
    }
    layer lyrics {
        text("今日も無駄に溶かした", 960, 200, size: 120, align: center, color: #FFFFFF)
    }
}
```

---

## Building

### Requirements
- C++17 compiler (GCC, Clang, or MSVC)
- CMake 3.16+
- OpenGL 3.3+
- `ffmpeg` on `PATH` (optional, for MP4 video/audio export in `masl_export`)

Dependencies (`stb`, `miniaudio`, and `glfw` if not installed on the system) are fetched automatically via CMake `FetchContent`.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

### CMake Options
| Option | Default | Description |
| :--- | :---: | :--- |
| `MASL_BUILD_PLAYER` | `ON` | Build the GLFW live-reload player (`masl_player`) |
| `MASL_BUILD_TOOLS` | `ON` | Build the headless CLI exporter (`masl_export`) |
| `MASL_BUILD_TESTS` | `ON` | Build VM unit tests and golden-frame tests |

---

## CLI Usage

### Live-Reload Player (`masl_player`)
```bash
./build/masl_player examples/tokyo_kinetic.masl
```
Controls: `Space` (play/pause), `Left`/`Right` (scrub), `R` (reload), `H` (toggle HUD).

### Headless Exporter & Validator (`masl_export`)
```bash
# Export to 60fps MP4 (auto-muxes declared audio track)
./build/masl_export scene.masl --mp4 output.mp4 --fps 60

# Validate compilation and check safe margins across the timeline
./build/masl_export --check --safe-margin 45 scene.masl

# Render a visual contact sheet
./build/masl_export --contact-sheet preview.png scene.masl

# Make a particle pack, with its pictures inside, out of a script that holds only patterns
./build/masl_export my_sparks.masl --pack my_sparks.msprt

# Override top-level `var` declarations
./build/masl_export scene.masl --var title="Episode 01" --mp4 ep01.mp4
```

---

## Embedding via C API

Link against the `melovio` static library and include `include/masl.h`:

```cpp
#include "masl.h"

masl_engine_t* eng = masl_create();
masl_compile_file(eng, "scene.masl");

masl_gl_t* gl = masl_gl_create(1920, 1080);
masl_gl_sync_assets(gl, eng);

const void* pkt = masl_eval_frame(eng, time_sec);
masl_gl_render(gl, pkt);
masl_gl_blit_to_screen(gl, win_w, win_h);

masl_gl_destroy(gl);
masl_destroy(eng);
```

---

## Project Layout

```text
├── include/masl.h          # Public C API
├── src/
│   ├── compiler/           # Lexer, parser & bytecode compiler
│   ├── vm/                 # Stack VM, opcodes & CPU layer cache
│   ├── sim/                # Particles, physics & the moving parts of 3D scenes
│   ├── ir/                 # FramePacket, DrawCmd & PostPass IR
│   ├── backends/gl/        # OpenGL 3.3 SDF & post-processing renderer
│   ├── font/               # 4x-supersampled EDT SDF font atlas builder
│   └── audio/              # miniaudio + Vorbis envelope analyzer
├── examples/               # masl_player, host_demo & sample .masl scripts
├── tools/                  # masl_export headless CLI renderer
└── tests/                  # VM regression tests & golden-frame suite
```

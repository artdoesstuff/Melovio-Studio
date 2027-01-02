# MASL: drawing
group: Animation
about: Shapes, text, colors, gradients, patterns, particles and paths.
file: .masl

## Shapes
The numbers come first, in this order. What has a name can go in any order and can be left out.

| Shape | |
| --- | --- |
| `rect(x, y, w, h)` | Rectangle |
| `rounded_rect(x, y, w, h, r)` | With round corners |
| `circle(x, y, r)` | Circle around (x, y) |
| `line(x0, y0, x1, y1)` | From one point to another |
| `arc(x, y, r, from, to)` | Part of a circle, in degrees |
| `star(x, y, outer, inner, points: 5)` | Star, with how far its tips and its notches are from the middle |
| `poly(x, y, r, sides: 6)` | Even shape, such as a hexagon |
| `polygon((x, y), (x, y), (x, y))` | Any shape, by its corners |
| `bezier((x0, y0), (cx, cy), (x1, y1))` | A curve |

```masl shot
rect(80, 80, 200, 140, fill: #4D96FF)
rounded_rect(320, 80, 200, 140, 24, fill: #1A1C22, stroke: #38D9C8, width: 4)
circle(660, 150, 70, fill: #FF6B6B)
star(860, 150, 80, 36, points: 5, fill: #FFD93D)
poly(1060, 150, 75, sides: 6, fill: #6BCB77)
polygon((1200, 220), (1280, 80), (1360, 220), fill: #C77DFF)
line(80, 300, 500, 300, width: 6, color: #FFFFFF)
bezier((560, 320), (700, 240), (840, 320), width: 6, color: #FFB347)
arc(980, 300, 50, 0, 270, stroke: #38D9C8, stroke_width: 8)
```

## Style of a shape
A shape needs a `fill:` or a `stroke:`. Without one there is nothing to see.

| Setting | What it does |
| --- | --- |
| `fill:` | Color inside |
| `stroke:`, `width:` | Outline and how thick it is |
| `feather:` | Soft edge, in pixels |
| `shadow: (dx, dy, blur, color)` | Shadow |
| `dash: (18, 10)`, `dash_offset:` | Dashed line: how long, and the gap |
| `cap: round` | Ends of lines: `round` `butt` `square` |
| `trim: (0, 0.5)` | Draws only a part of the line. Good for lines that draw themselves |
| `rot:` | For `star` and `poly` |
| `falloff:` | For `circle`: fades to the edge |

```masl shot
rounded_rect(200, 200, 400, 220, 30, fill: #1A1C22, shadow: (0, 12, 40, rgba(0, 0, 0, 160)))
rect(700, 200, 300, 220, stroke: #FFD93D, width: 5, dash: (24, 12), dash_offset: time * 40)
circle(1200, 310, 110, stroke: #38D9C8, width: 8, cap: round, trim: (0, clamp(time / 2, 0, 1)))
arc(1500, 310, 90, 0, 360, stroke: #FF6B6B, stroke_width: 6, dash: 18, gap: 10)
```

Only `arc` takes the dash and the gap as two settings.

## Turn, grow and fade
Everything that is drawn can take these three, also text, pictures and patterns. They work around the middle of the element.

| Setting | What it does |
| --- | --- |
| `rotate:` | Turns it, in degrees |
| `scale:` | 1 is its own size, 2 is twice as large |
| `opacity:` | 0 is invisible, 1 is solid |

```masl shot
rect(200, 200, 300, 200, fill: #4D96FF, rotate: time * 90)
text("Hello", width / 2, 500, size: 120, color: #FFFFFF, align: center, scale: 1 + 0.1 * sin(time * 4), opacity: clamp(time, 0, 1))
```

`shader_rect` and `scene3d` don't take them, and `mist` doesn't take `scale:`. To change several things together, use a [layer or a group](42-masl-motion.md).

## Colors
| You write | |
| --- | --- |
| `#38D9C8`, `#38D9C880` | The last two are how solid it is |
| `rgb(56, 217, 200)`, `rgba(56, 217, 200, 128)` | 0 to 255 |
| `hsl(170, 0.7, 0.54)`, `hsla(...)` | Hue from 0 to 360, then how strong and how light it is, from 0 to 1 |
| `with_alpha(c, 0.5)` | The same color, half as solid |
| `mix_color(a, b, 0.3)` | Between two colors |
| `transparent` | Nothing |

Give your colors names in `palette { ... }` at the top. Then you can change them in one place.

## Gradients
```masl shot
gradient_rect(0, 0, width, height, top: #0F1226, bottom: #3B1C4A)
gradient_rect(200, 200, 500, 300, stops: (#FF6B6B @ 0, #FFD93D @ 0.5, #6BCB77 @ 1), angle: 45, r: 24)
radial_gradient(1300, 400, 300, inner: #FFE9A8, outer: transparent)
```

`stops` takes up to 16 colors, each with its place from 0 to 1.

## Text
```masl shot
text("Neon Sketch", width / 2, 300, size: 120, color: #FFFFFF, align: center, tracking: 6)
text("Gold", width / 2, 480, size: 140, fill: #FFE9A8, fill_end: #D98E04, align: center,
     shadow: (0, 6, 16, rgba(0, 0, 0, 180)))
text("Outline", 200, 700, size: 90, color: transparent, stroke: #38D9C8, stroke_width: 3)
text("A longer text breaks into lines by itself.", 900, 650, size: 40, color: #C8CFDD, max_width: 420)
```

| Setting | What it does |
| --- | --- |
| `size:`, `color:` | Height of the letters in pixels, and their color |
| `align:` | `left` `center` `right` |
| `valign:` | `middle` centers it up and down |
| `tracking:` | Space between letters |
| `line_height:` | Space between lines, 1.25 at first |
| `max_width:` | Breaks the lines at this width |
| `font:` | A font that you named with `font` |
| `stroke:`, `stroke_width:` | Outline |
| `outer_stroke:`, `outer_stroke_width:` | A second outline around that |
| `fill_end:` | The color at the bottom, for a gradient |
| `shadow: (dx, dy, blur, color)` | A shadow, moved by dx and dy |
| `extrude: (dx, dy, color)` | Thick letters |
| `vertical: true` | From top to bottom |

Values go into the text with braces, and after the colon you say how they look:

```masl shot
text("{time:.1f} seconds", 200, 200, size: 50, color: #FFFFFF)
text("No. {frame:04d}", 200, 300, size: 50, color: #FFFFFF)
```

`measure_text("Hello", 60)` is how wide a text is. `glyph_count` and `glyph_at` take it apart, to move each letter by itself.

## Subtitles
`caption` shows a line at the bottom from one second to another.

```masl shot
caption "The city sleeps" (0.5 .. 2.0)
caption "but the lights stay on" (2.0 .. 3.5)
```

## Paths
For shapes that nothing else can draw. Move to a point, draw from there, and close it.

```masl shot
path(fill: #FF6B9D, stroke: #FFFFFF, width: 3) {
    move_to(400, 500)
    cubic_to(250, 380, 300, 250, 400, 330)
    cubic_to(500, 250, 550, 380, 400, 500)
    close()
}
```

There are also `line_to(x, y)` and `quad_to(cx, cy, x, y)`. `fill_rule: evenodd` leaves holes where the shape crosses itself.

## Pictures
```text
assets { logo: "logo.png" }
blit(logo, 100, 100, 400, 200, tint: #FFFFFF, r: 20)
```

`asset_width(logo)` and `asset_height(logo)` are its size. `uv: (u0, v0, u1, v1)` shows only a part, from 0 to 1.

## Patterns
A pattern fills a rectangle. The first four numbers are its place and size: `0, 0, width, height` is the whole picture.

```masl shot
sunburst(0, 0, width, height, cx: 960, cy: 540, rays: 16, rot: time * 10, color_a: #FFD93D, color_b: #FF9F45)
```

| Pattern | Settings, after the four numbers |
| --- | --- |
| `sunburst` | `cx` `cy` `rays: 16` `rot` `soft` `color_a` `color_b` |
| `stripes` | `period: 40` `angle: 45` `duty: 0.5` `phase` `color_a` `color_b` |
| `halftone` | `cell: 16` `radius: 0.28` `angle: 30` `color` `bg` |
| `grid_pattern` | `cell: 60` `line_w: 1` `major_every: 4` `color` `major_color` |
| `scanlines` | `spacing: 6` `thickness: 2` `phase` `color` |
| `rings_pattern` | `cx` `cy` `spacing: 80` `line_w: 2` `phase` `color` |

```masl shot
background(#10131F)
grid_pattern(0, 0, width, height, cell: 80, color: rgba(255, 255, 255, 20), major_color: rgba(255, 255, 255, 50))
rings_pattern(0, 0, width, height, cx: 960, cy: 540, spacing: 90, phase: time * 60, color: #38D9C8)
```

## Particles and mist
```masl shot
particles(120, seed: 4, x: 0, y: 0, w: width, h: height, vy: -60, size: 5, t: time, color: #FFD9A0, shape: circle)
mist(0, 600, width, 480, scale: 48, offset: time * 20, color: rgba(200, 210, 255, 90))
```

The `shape` can be `circle`, `diamond`, `confetti` or `petal`. `vx` and `vy` are the speed, in pixels per second. The same `seed` always looks the same.

## Shaders and 3D
```text
shader_rect(0, 0, width, height, "waves.mssl", speed: 0.5)
scene3d(0, 0, width, height, "scene.msscene")
```

The settings after the name are the ones that the shader calls `param` or `color`. See [MSSL](44-mssl.md) and [3D scenes](46-msscene.md).

# MSSL: shaders
group: Animation
about: Coloring every pixel by yourself, in a .mssl file.
file: .mssl

## What a shader is
A shader is a small program that runs for every pixel and answers one question: what color is it? That makes it fast, and good for waves, clouds, glows and everything without clear edges.

```mssl
shader "waves" (draw) {
    param speed  = 0.5    // 0..3
    param amount = 0.15   // 0..0.5
    color dark  = #10131F
    color shine = #38D9C8

    pixel {
        let wave = sin(uv.x * 8 + time * speed) * amount
        let edge = smoothstep(0.0, 0.3, uv.y - 0.5 + wave)
        out mix(dark, shine, edge)
    }
}
```

`out` is the answer. `uv` goes from 0 to 1 across the picture.

There are two kinds: `(draw)` makes a picture, and `(post)` changes the picture that is already there.

## Sliders
Every `param` and `color` becomes a slider in the **Inspector**, and can be set from the script by its name. Write the range behind it as a comment: `// 0..3`. A `draw` shader can have 16 params, 8 colors and 4 pictures (`tex`), and a `post` shader 4 params. The value must be a plain number.

```text
shader_rect(0, 0, width, height, "waves.mssl", speed: 1.2, shine: #FF6B9D)
post { shader("warp.mssl", amount: 0.3) }
```

## What you can use
| Name | What it is |
| --- | --- |
| `uv` | Place in the picture, 0 to 1. `uv.x` and `uv.y` |
| `pos` | Place in pixels |
| `resolution` | Size in pixels |
| `time`, `frame` | Seconds, and the same counted in 60 steps a second |
| `audio_level`, `bass`, `mid`, `high`, `beat` | The music, 0 to 1 |
| `pi` | 3.14159, half a turn |

These names are taken, so a `param` or `color` can't be called `high` or `time`.

Inside an `fn` of your own only its inputs can be used, so hand over what it needs.

## Functions
| Function | What it does |
| --- | --- |
| `mix(a, b, t)` | Between two values or colors |
| `smoothstep(a, b, x)` | A soft edge from a to b |
| `step(a, x)` | A hard edge |
| `length(p)`, `distance(a, b)` | How far p is from the middle, and how far a is from b |
| `normalize(p)`, `dot(a, b)` | Only the direction of p, and how much two directions agree |
| `sin` `cos` `abs` `fract` `floor` `mod` `pow` `min` `max` `clamp` | As in MASL |
| `noise(p)`, `fbm(p)` | Smooth randomness, and a finer, cloudy one |
| `voronoi(p)` | Cells |
| `hash(p)` | Plain randomness |
| `rgb(r, g, b)`, `rgba(...)`, `hsv(h, s, v)` | Colors. Here they go from 0 to 1 |
| `with_alpha(c, a)` | The same color, see-through. 0 is invisible |
| `sdf_circle(p, r)`, `sdf_box(p, size)` | How far it is to a shape. Below 0 is inside |
| `sdf_ring(p, r, width)`, `sdf_line(p, a, b, width)` | The same for a ring, and for a line from a to b |
| `sample(uv)` | The color of the picture there, in `post` shaders |
| `sample(tex, uv)` | The same for a picture of your own |

GLSL functions work, too. For functions, the order of the values counts, not their names.

## Shapes with a clean edge
Move `uv` so that 0 is in the middle, and make the two directions equally long. Then ask for the distance to a shape.

```mssl
shader "ring" (draw) {
    param size = 0.3    // 0.05..0.5
    color tint = #FFD93D
    pixel {
        let p = (uv - 0.5) * vec2(resolution.x / resolution.y, 1.0)
        let d = sdf_ring(p, size + 0.05 * beat, 0.02)
        let line = 1.0 - smoothstep(0.0, 0.005, d)
        let glow = 0.012 / max(abs(d), 0.012)
        out with_alpha(tint, clamp(line + glow * 0.6, 0.0, 1.0))
    }
}
```

## Clouds
```mssl
shader "clouds" (draw) {
    param speed = 0.08   // 0..0.5
    param scale = 3.0    // 1..10
    color sky   = #1B2447
    color cloud = #FFE9D6
    pixel {
        let p = uv * scale + vec2(time * speed, 0.0)
        let n = fbm(p + fbm(p * 2.0))
        out mix(sky, cloud, smoothstep(0.35, 0.8, n))
    }
}
```

## Changing the picture
```mssl
shader "warp" (post) {
    param amount = 0.02   // 0..0.1
    pixel {
        let shift = vec2(sin(uv.y * 20 + time * 2), cos(uv.x * 20 + time * 2)) * amount
        let c = sample(uv + shift)
        out c
    }
}
```

## Functions, conditions and loops
```mssl
shader "dots" (draw) {
    color a = #10131F
    color b = #FF6B9D
    fn dotmask(p: vec2, r: float) -> float {
        return 1.0 - smoothstep(r - 0.02, r, length(fract(p) - 0.5))
    }
    pixel {
        let m = 0.0
        for (int i = 1; i <= 3; i++) {
            m = max(m, dotmask(uv * float(i) * 8.0 + time * 0.2, 0.2))
        }
        if uv.y > 0.5 {
            m = m * 0.5
        }
        out mix(a, b, m)
    }
}
```

Loops are written the GLSL way, as shown. Write `1.0` rather than `1` when a number belongs to a calculation with decimals.

## Without writing
The node graph makes the same kind of shader by connecting boxes. **Make .mssl** shows what it wrote. See [All nodes](47-nodes.md).

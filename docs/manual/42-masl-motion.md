# MASL: movement, layers and effects
group: Animation
about: Keyframes, eases, the camera, layers, masks and effects on the picture.
file: .masl

## From one value to another
```masl shot
let x = 200 -> 900 over 0s..1.5s ease cubic_out
circle(x, 400, 60, fill: #38D9C8)
```

Before the first time it has the first value, and after the last time the last one.

## Keyframes
With more than two values, use `keyframes`. Each has its time, and the ease that leads to it.

```masl shot
let y = keyframes(0s: 900, 0.8s: 400 ease back_out, 2s: 400, 2.5s: -200 ease cubic_in)
text("Jump", width / 2, y, size: 140, color: #FFFFFF, align: center)
```

These are the same keyframes that the timeline shows. You can write them here and move them there.

Keyframes can also stand right in the setting that they change. The stage writes them this way:

```masl shot
star(960, 400, 90, 40, fill: #FFD93D, rotate: keyframes(0s: 0, 2s: 180 ease cubic_out))
```

## Eases
| Ease | How it moves |
| --- | --- |
| `linear` | Evenly |
| `sine_` `quad_` `cubic_` `quint_` | Gently to strongly |
| `back_out`, `back_inout` | A little too far, then back |
| `elastic_out` | Like a spring |
| `bounce_out` | Like a ball |
| `bezier(0.2, 0.9, 0.3, 1)` | A curve of your own |

The four in the second row end in `_in` (slow start), `_out` (slow end) or `_inout` (both), such as `cubic_out`. Most things look best with `_out`.

## Functions for movement
| Function | What it does |
| --- | --- |
| `sin(x)`, `cos(x)` | Swings between -1 and 1 |
| `pingpong(x, length)` | Up and down between 0 and the length |
| `spring(t, freq, damping)` | Goes to 1 and swings a bit |
| `pulse(t, times, decay)` | 1 at each time in a list, then falls |
| `since_last(t, times)` | Seconds since the last time in a list |
| `ease(x, cubic_out)` | An ease for a value from 0 to 1 |
| `smoothstep(a, b, x)` | 0 before a, 1 after b, smooth between |
| `clamp(x, low, high)` | Keeps x between the two |
| `lerp(a, b, t)` | Between a and b |
| `noise(x, y)` | Random, but smooth. Good for drifting |
| `rand(x)`, `hash(x, y)` | Random, but always the same for the same number |
| `floor` `ceil` `fract` `mod` `abs` `sign` | Rounding and rests |
| `min` `max` | The smaller and the larger of two |
| `pow` `sqrt` `exp` `tan` `atan` `atan2` | The usual mathematics |
| `deg` `rad` | Radians to degrees, and degrees to radians |

```masl
canvas 1280x720 @ 60fps
let hits = [0.0, 0.5, 1.0, 1.25, 1.5]
shot "hits" (2s) {
    let p = pulse(time, hits, 6)
    circle(640 + noise(time * 2, 1) * 40, 360, 80 + 60 * p, fill: #FF6B6B)
}
```

## Moving the page
These change everything that is drawn after them, in the same block.

| | |
| --- | --- |
| `translate(x, y)` | Moves the corner (0, 0) |
| `rotate(degrees)` | Turns around that corner |
| `scale(s)` or `scale(x, y)` | Makes larger, or smaller below 1 |
| `skew(x, y)` | Slants, in degrees |

Put them in a `group`, so that they end with it. To turn something around its middle, move there first and draw around (0, 0).

```masl shot
group {
    translate(960, 540)
    rotate(time * 45)
    rect(-100, -100, 200, 200, fill: #4D96FF)
}
```

## Camera
```masl shot
camera {
    zoom: 1.0 -> 1.2 over 0s..3s ease sine_inout
    pan: (0, 0) -> (80, 0) over 0s..3s ease sine_inout
    shake: 12 * beat
}
circle(960, 540, 200, fill: #6BCB77)
```

`rotate` turns the camera. `shake` is how far in pixels. Text and pictures with `screen: true` stay where they are.

## Layers
A layer is drawn by itself and then put onto the picture, so that it can fade, blur or blend as one.

```masl shot
background(#1B1E2B)
layer glow(blend: add, opacity: 0.6, blur: 30) {
    circle(960, 540, 200, fill: #38D9C8)
}
circle(960, 540, 120, fill: #FFFFFF)
```

| Option | What it does |
| --- | --- |
| `blend:` | `normal` `add` `multiply` `screen` `overlay` `mask` `cutout` |
| `opacity:` | 0 to 1 |
| `blur:` | In pixels |
| `dissolve:` | Crumbles, 0 to 1 |
| `persp_x:`, `persp_y:` | Tilts it into the picture |
| `sway:`, `flutter:` | Moves like cloth or leaves |
| `cache: true` | Draws it once and keeps it. Makes things that don't move faster |

## Masks
The first braces of `clip` say where, the second say what.

```masl shot
clip {
    circle(960, 540, 300, fill: #FFFFFF)
} {
    gradient_rect(0, 0, width, height, top: #FF6B6B, bottom: #4D96FF)
    text("inside", 960, 540, size: 120, color: #FFFFFF, align: center, valign: middle)
}
```

`clip(invert: true)` shows what is outside. Text works as a mask, too.

## Effects on the picture
`post` changes everything that has been drawn so far. In a layer it changes only the layer.

```masl shot
background(#10131F)
circle(960, 540, 160, fill: #38D9C8)
post {
    bloom(threshold: 0.6, intensity: 0.8, radius: 12)
    chromatic_shift(x: 4 * beat, y: 0)
    vignette(strength: 0.5, exponent: 2.2)
    grain(amount: 0.05, seed: frame)
}
```

| Effect | Settings |
| --- | --- |
| `bloom` | `threshold` `intensity` `radius`. Bright things glow |
| `blur` | `radius` |
| `vignette` | `strength` `exponent`. Dark corners |
| `grain` | `amount` `seed`. With `seed: frame` it moves |
| `chromatic_shift` | `x` `y`. Colored edges |
| `glitch` | `amount` `seed` `slices` |
| `zoom_blur` | `strength` up to 0.5, `cx` `cy` from 0 to 1 |
| `trail` | `decay` `zoom` `dx` `dy`. The last pictures stay for a while. Not in layers |
| `grade` | `sat` `hue` `contrast` `lift`. 1 leaves `sat` and `contrast` as they are |
| `contrast` | `amount`, 0 to 1 |
| `posterize` | `levels`. Fewer colors |
| `threshold` | `cutoff` `softness`. Black and white |
| `halftone_post` | `cell` `strength`. Printed dots |
| `refract` | `strength` `scale` `seed` `mode`. 0 is broken glass, 1 an old screen |
| `letterbox` | `aspect` `color`. Black bars, such as `aspect: 2.39` |
| `shader` | An `.mssl` effect of your own: `shader("warp.mssl", amount: 0.3)` |

## Particles and physics
Sparks, snow and confetti, and things that fall and bounce, have [a page of their own](48-particles.md).

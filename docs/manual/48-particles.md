# Particles and physics
group: Animation
about: Sparks, snow and confetti, things that fall and bounce, and particle packs to share.
file: .msprt

Both are a part of MASL, in the script of an animation (`.masl`) and in a 3D scene (`.msscene`). This page is about the picture, and [3D scenes](46-msscene.md) has the same for 3D. You find ready ones under **Presets** and in the **Add** menu, as **Particles** and **Physics**.

## Particles
An emitter is a place where particles come from. This one is a fountain:

```masl shot
emitter(960, 900, rate: 120, life: (0.9, 1.5), speed: (700, 1000), spread: 9, gravity: 1100,
        size: (4, 9), color: #7FE7FF, color_end: #3D7BFF)
```

Two numbers in brackets, such as `life: (0.9, 1.5)`, mean that each particle gets one of its own between them.

With `burst` they come all at once, and `every` does it again:

```masl shot
emitter(960, 540, burst: 48, every: 1 beat, life: (0.4, 0.9), speed: (300, 1000), spread: 180, drag: 3,
        size: (4, 9), shape: spark, color: #FFF1B8, color_end: #FF6B9D)
```

## When and how many
| Option | What it does |
| --- | --- |
| `rate:` | How many per second |
| `burst:` | How many at once |
| `every:` | The time between two bursts, such as `1 beat`, `1 bar` or `0.5s` |
| `at:`, `until:` | When it begins and ends, in the time of the shot. With `at: -8s` the air is already full at the start |
| `life:` | How many seconds each one lives |
| `seed:` | Another number gives other random values |

An emitter shows up to 4096 particles at a time. If there are more, the oldest ones are left out.

## How they fly
| Option | What it does |
| --- | --- |
| `w:`, `h:` | They start anywhere in an area of this size, and not in one point |
| `angle:` | The direction in degrees. -90 is up, 0 is to the right, 90 is down |
| `spread:` | How far they may differ from it. 180 is all around |
| `speed:` | In pixels per second |
| `gravity:`, `wind:` | Pull down and to the right. Below 0 up and to the left |
| `drag:` | The air slows them down. 1 is a little, 5 a lot |
| `floor:`, `bounce:` | A height that they don't fall through, and how much they bounce on it, 0 to 1 |
| `sway:` | They drift from side to side, in pixels |

## How they look
| Option | What it does |
| --- | --- |
| `shape:` | `circle` `square` `confetti` `spark` `glow` |
| `image:` | A picture from `assets { }` in place of a shape |
| `size:`, `size_end:` | At the start and at the end of their life. Without `size_end` they shrink to nothing, but confetti and pictures keep their size |
| `color:`, `color_end:` | The same for the color. Without `color_end` they fade away |
| `spin:` | Degrees per second, for confetti, squares and pictures |
| `opacity:`, `rotate:`, `scale:` | For all of it together |

`particle` is the number of each particle, from 0. With it they can all differ:

```masl shot
emitter(960, 700, burst: 90, every: 1 bar, life: (2.2, 3.4), speed: (700, 1250), spread: 16, gravity: 900, drag: 0.8,
        spin: (-360, 360), size: (7, 13), shape: confetti, color: hsl(particle * 47, 0.85, 0.62))
```

## Emitters that move
Each particle keeps what was true when it was born. So an emitter that moves leaves a trail:

```masl shot
emitter(960 + cos(time * 3) * 400, 540 + sin(time * 3) * 250, rate: 200, life: 0.8, speed: (0, 40), spread: 180,
        size: (6, 16), shape: glow, color: #38D9C8)
```

Write the movement into the emitter itself, as here. A `let` above it has one value for the whole picture, so all particles would move along with it.

## One look, used often
An `emitter` outside of a shot is a pattern. `like:` uses it, and what stands next to it is changed:

```masl
canvas 1920x1080 @ 60fps
emitter dust(rate: 60, life: (1, 2), speed: (10, 60), spread: 180, size: (2, 6), shape: glow, color: #FFD37A)
shot "dust" (6s) {
    background(#10131F)
    emitter(500, 540, like: dust)
    emitter(1400, 540, like: dust, color: #7FE7FF, rate: 120)
}
```

## Particle packs
Put patterns into a `.msprt` file, and every script can use them:

```msprt
palette { warm: #FFB347, hot: #FF4D2E }
emitter embers(rate: 40, life: (0.8, 1.6), speed: (60, 160), spread: 25, gravity: -40,
               size: (3, 8), sway: 18, shape: glow, color: warm, color_end: hot)
emitter pop(burst: 60, every: 1 beat, life: (0.4, 0.9), speed: (200, 480), spread: 180, drag: 3,
            size: (4, 10), shape: circle, color: #FFF1B8, color_end: warm)
```

```masl
canvas 1920x1080 @ 60fps
bpm 120
import "embers.msprt"
shot "fire" (4s) {
    emitter(960, 800, like: embers)
    emitter(960, 400, like: pop)
}
```

In Studio:

- **New > Particle pack (.msprt)** starts one. The **Stage** shows all of its emitters next to each other.
- **Use it in the script** under the pack writes the `import` for you.
- A right-click on the tab of an imported script has **Save as a particle pack (.msprt)...**, if you already have your patterns in a `.masl` file of their own.

Pictures that a pack uses are put into the file when Studio saves it. So one file is all you have to give to someone. A pack can hold patterns, `rig`s, functions, colors and pictures, and nothing else. The only files that it may read are pictures in its own folder, so you can open a pack from someone else without worry.

## Things that fall
What stands in `physics { }` falls, bounces and pushes. It isn't drawn by itself: `body_x`, `body_y` and `body_rot` say where it is, and you draw there what you like.

```masl shot
physics(gravity: 1400, floor: 1000, left: 0, right: width) {
    let crate = box(960, 200, 160, 160, angle: 20)
    let coin = ball(1000, -200, 50, bounce: 0.7)
}
group {
    translate(body_x(crate), body_y(crate))
    rotate(body_rot(crate))
    rounded_rect(-80, -80, 160, 160, r: 10, fill: #F2B84B)
}
circle(body_x(coin), body_y(coin), r: 50, fill: #38D9C8)
rect(0, 1000, width, 80, fill: #3A4050)
```

| `physics(...)` | What it does |
| --- | --- |
| `gravity:`, `gravity_x:` | The pull down and to the right, in pixels per second, each second. 980 if you don't say |
| `floor:` `ceiling:` | Heights that nothing gets through |
| `left:` `right:` | The same for walls |
| `bounce:` `friction:` | For everything in it that has none of its own. 0.3 and 0.5 |

| In it | What it is |
| --- | --- |
| `ball(x, y, r)` | A ball |
| `box(x, y, w, h)` | A box. `x` and `y` are its middle, and `angle:` turns it |

Both also take `vx:` `vy:` (their speed at the start), `spin:` (degrees per second), `mass:`, `bounce:`, `friction:`, `drag:` and `fixed: 1`, which makes something that never moves, such as a ramp.

What you write here says how things are at the start. So `time` and the sound of the song can't be used in it. Everything comes out the same each time, whether you play the song, jump around in it or export it.

## Many at once
The bodies are numbered in the order in which they were made, and `body_count()` is how many there are so far.

```masl shot
physics(gravity: 1400, floor: height, left: 0, right: width, bounce: 0.6) {
    for i in 0..14 { ball(300 + 1300 * rand(i), -60 - i * 110, 34) }
}
for i in 0..body_count() {
    circle(body_x(i), body_y(i), r: 34, fill: hsl(i * 26, 0.75, 0.62))
}
```

One `physics { }` can hold 256 bodies. Those in different ones don't touch each other.

## Springs and kicks
A `spring` holds a body at a point, or two bodies together. A `kick` pushes a body at a moment, for example with the music.

```masl shot
physics(gravity: 900) {
    let bob = ball(1050, 540, 36)
    spring(bob, x: 960, y: 300, length: 220, freq: 1.4, damping: 0.08)
    kick(bob, at: 1 bar, every: 1 bar, vx: 700)
}
line(960, 300, body_x(bob), body_y(bob), width: 3, color: #ECEFF5)
circle(body_x(bob), body_y(bob), r: 36, fill: #9678FF)
```

| | Options |
| --- | --- |
| `spring(a, b)` or `spring(a, x:, y:)` | `length:`, or as far apart as they are at the start. `freq:` is how often it swings in a second: more is stiffer, and 0 is a rod. `damping:` is how soon it stops, 0 to 1 |
| `kick(a)` | `at:`, `every:`, and what is added to its speed: `vx:` `vy:` `spin:` |

## Both together
An emitter can hang on something that falls:

```masl shot
physics(gravity: 1200, floor: 950, left: 0, right: width) {
    let rocket = ball(200, 900, 20, vx: 500, vy: -900, bounce: 0.8)
}
emitter(body_x(rocket), body_y(rocket), rate: 150, life: (0.4, 0.9), speed: (10, 80), spread: 180,
        size: (4, 14), shape: glow, color: #FFD37A, color_end: #FF3B1F)
circle(body_x(rocket), body_y(rocket), r: 20, fill: #FFFFFF)
```

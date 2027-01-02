# 3D scenes
group: Animation
about: Objects, lights, sky and camera in a .msscene file.
file: .msscene

You don't have to write a scene yourself: the [3D view](09-animate.md) builds one with the mouse. This page explains the text behind it.

## A whole scene
```msscene
object pillar {
    material stone { color: #8A92A6, roughness: 0.8 }
    union {
        cylinder(r: 0.3, h: 2, mat: stone)
        translate(0, 1.1, 0) { box(size: (0.9, 0.2, 0.9), mat: stone) }
    }
}

scene {
    material floor { color: #5A6074, roughness: 0.9 }
    material lamp  { color: #FFB347, style: emissive, glow: 0.8 }

    sky { top: #10131F, bottom: #3B2A4A, tonemap: aces }
    fog { color: #2A2238, density: 0.04 }
    camera3d main { pos: (3.5, 2.0, 5.0), target: (0, 0.6, 0), fov: 45 }
    light sun { kind: directional, dir: (-0.4, -1, -0.3), color: #FFE3C0, intensity: 1.2 }
    light glow { kind: point, pos: (0, 1, 0), color: #FFB347, intensity: 2 }

    plane(y: -1, mat: floor)
    place pillar { pos: (-1.5, 0, 0) }
    place pillar { pos: (1.5, 0, 0), rot: (0, 45, 0) }
    sphere(r: 0.35, mat: lamp)
}
```

Objects are described first, and the scene puts them somewhere. `import "lantern.msobj"` uses an object from another file.

## What goes into a scene
| Block | Settings |
| --- | --- |
| `sky` | `top` `bottom`, and `tonemap`: `none` or `aces` (softer highlights) |
| `fog` | `color` `density`. 0.02 is a haze, 0.2 is thick |
| `camera3d name` | `pos` `target` `fov`. A small `fov` (15 to 120) looks like a telephoto lens |
| `light name` | `kind` `pos` or `dir`, `color` `intensity`. Up to 8 |
| `place object` | `pos` `rot` `scale` `color` |
| `group` | `pos` `rot` `scale`, with more `place` and `group` inside |
| `emitter name` | Particles |
| `physics`, `spring`, `kick` | Things that fall |
| `post` | Effects on the picture |

A `directional` light is like the sun and has a `dir`. A `point` light is like a lamp and has a `pos`. Lights can't move, so their values have to be plain numbers.

Shapes can also stand in the scene without an object, like the `plane` and the `sphere` above.

## Groups
```msscene
object cube { rounded_box(size: (0.6, 0.6, 0.6), color: #38D9C8) }
scene {
    camera3d main { pos: (4, 3, 6), target: (0, 0, 0), fov: 40 }
    light sun { kind: directional, dir: (-0.5, -1, -0.4), intensity: 1.3 }
    group {
        rot: (0, time * 30, 0)
        place cube { pos: (-1, 0, 0) }
        place cube { pos: (1, 0, 0), scale: 1 + 0.3 * beat }
    }
}
```

## A camera that moves
```msscene
object ball { sphere(r: 0.8, color: #FF6B9D) }
scene {
    sky { top: #4D96FF, bottom: #DDEBFF }
    camera3d main { pos: (sin(time * 0.3) * 6, 2, cos(time * 0.3) * 6), target: (0, 0, 0), fov: 45 }
    light sun { kind: directional, dir: (-0.5, -1, -0.4), intensity: 1.2 }
    place ball { pos: (0, 0.3 * sin(time * 2), 0) }
}
```

In the 3D view you can also turn to where it looks good, and choose **Camera > Put the scene's camera here**.

## Particles
```msscene
object log { capsule(h: 1, r: 0.12, color: #7A5236) }
scene {
    sky { top: #0B0E18, bottom: #1B2338 }
    camera3d main { pos: (0, 1.2, 4), target: (0, 0.7, 0), fov: 45 }
    light fire { kind: point, pos: (0, 0.6, 0.4), color: #FF9A4D, intensity: 2 }
    place log { rot: (0, 0, 90) }
    emitter flames { pos: (0, 0.1, 0), rate: 90, life: (0.5, 1.1), speed: (0.6, 1.4), spread: 14, gravity: -0.8,
                     area: (0.5, 0, 0.2), size: (0.12, 0.25), size_end: 0, color: #FFC46B, color_end: #FF3B1F }
    emitter sparks { pos: (0, 0.3, 0), burst: 25, every: 1 beat, life: (0.5, 1.2), speed: (1.5, 3.5), spread: 35,
                     gravity: 6, floor: 0, bounce: 0.4, size: (0.01, 0.03), glow: 3, color: #FFD37A }
}
```

These work as in the [picture](48-particles.md), with the sizes of the scene: `rate` `burst` `at` `every` `until` `life` `speed` `spread` `gravity` `drag` `floor` `bounce` `size` `size_end` `color` `color_end` `seed`. Here they are different:

| Setting | What it is |
| --- | --- |
| `pos` | Where they start. `area` makes it a box of that size |
| `dir` | The direction. Up if you don't say |
| `wind` | A pull with a direction, such as `(1, 0, 0)` |
| `shape` | `glow` is soft, `disc` is a ball with a sharp edge |
| `blend` | `add` shines, and `normal` covers what is behind it, as smoke does |
| `glow` | How bright it is. 1 is the color as it is |
| `on` | The `id` of something that falls. The particles then come from it, and `pos` is counted from its middle |
| `like` | The name of an emitter that stands above the scene, as a pattern |

Particles go behind things and into the fog. A scene shows up to 32 emitters.

## Things that fall
Give a `place` a `body`, and it falls. In Studio, **Falls** in the Inspector does this.

```msscene
object crate { box(size: (0.6, 0.6, 0.6), round: 0.03, color: #F2B84B) }
object ball { sphere(r: 0.4, color: #FF6B9D) }
scene {
    sky { top: #1B2338, bottom: #59647E }
    camera3d main { pos: (4, 2.5, 6), target: (0, 0.8, 0), fov: 45 }
    light sun { kind: directional, dir: (-0.5, 0.8, 0.4), intensity: 1.2 }
    physics { gravity: 9.8, floor: 0, bounce: 0.3, friction: 0.5 }
    plane(y: 0, color: #3A4050)
    place crate { pos: (0, 0.3, 0), body: box, size: (0.6, 0.6, 0.6) }
    place crate { pos: (0, 0.9, 0), body: box, size: (0.6, 0.6, 0.6) }
    place crate { pos: (0, 1.5, 0), body: box, size: (0.6, 0.6, 0.6), id: top }
    place ball { pos: (-4, 0.8, 0), body: ball, r: 0.4, vel: (7, 2, 0), mass: 2 }
    kick top { at: 2 bars, every: 1 bar, vel: (0, 4, 0) }
}
```

`physics` has to stand above everything that falls. It takes `gravity`, `floor`, `ceiling`, `walls: (x, z)` (half the size of the room), `bounce` and `friction`.

| In a `place` | What it is |
| --- | --- |
| `body` | `ball` or `box`. That is what it bumps with, whatever it looks like |
| `r`, or `size` | How large the ball or the box is |
| `id` | A name, for springs, kicks and emitters |
| `vel` `spin` | Its speed at the start. `spin` is in degrees per second |
| `mass` `bounce` `friction` `drag` | How heavy it is, and how it bounces, rubs and slows down |
| `fixed: 1` | Others bump into it, but it never moves |

Its `pos` and `rot` are where it starts, so they have to be plain numbers, and it can't stand in a `group`.

```msscene
object ball { sphere(r: 0.3, color: #9678FF) }
scene {
    camera3d main { pos: (0, 2, 6), target: (0, 1.5, 0), fov: 45 }
    light sun { kind: directional, dir: (-0.5, 0.8, 0.4), intensity: 1.2 }
    physics { floor: 0 }
    place ball { pos: (1, 2, 0), body: ball, r: 0.3, id: one }
    place ball { pos: (2, 2, 0), body: ball, r: 0.3, id: two }
    spring one { to: (0, 3, 0), length: 1.2, freq: 1.5, damping: 0.05 }
    spring one two { length: 0.8 }
    emitter trail { on: two, rate: 60, life: 0.8, speed: 0.1, spread: 180, size: 0.06, color: #7FE7FF }
}
```

## Effects
```msscene
object ball { sphere(r: 0.5, color: #38D9C8) }
scene {
    sky { top: #10131F, bottom: #3B2A4A }
    camera3d main { pos: (0, 1, 4), target: (0, 0, -2), fov: 45 }
    light sun { kind: directional, dir: (-0.5, 0.8, 0.4), intensity: 1.2 }
    place ball { pos: (-1, 0, 0) }
    place ball { pos: (1, 0, -5) }
    post {
        dof(focus: 4, range: 0.5, blur: 8)
        depth_glow(strength: 0.5, near: 4, far: 14, color: #9678FF)
        bloom(threshold: 0.7, intensity: 0.6 + 0.4 * beat, radius: 12)
        vignette(strength: 0.4)
    }
}
```

All the [effects of the picture](42-masl-motion.md) work here, except `trail` and `shader`. Two are only for 3D, because they know how far away everything is:

| Effect | Settings |
| --- | --- |
| `dof` | Depth of field: `focus` is the distance from the camera that is sharp, or leave it out for the camera's `target`. `range` is how much around it stays sharp, and `blur` how soft the rest gets |
| `depth_glow` | Light in the distance: `strength` `color`, from `near` to `far` |

They are applied from top to bottom.

## In the animation
```masl shot
scene3d(0, 0, width, height, "scene.msscene")
text("3D", 120, 160, size: 90, color: #FFFFFF)
```

`scene3d` also takes an `.msobj` and shows it with a simple light.

## Light that looks good
- Use one strong light from the side and above, and a second, weak one from the other side.
- Give them different colors, such as a warm one and a cold one.
- Use a dark sky for things that shine, and a bright one for everything else.
- A little fog makes a scene look big.

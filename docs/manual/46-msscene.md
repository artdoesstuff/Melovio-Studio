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

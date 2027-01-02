# 3D objects
group: Animation
about: Building shapes from simple ones in a .msobj file.
file: .msobj

Common shapes and some ready-made things are in the **Add** menu of the [3D view](09-animate.md). This page is for building your own.

## How it works
An object is made of simple shapes that are combined, cut and bent. There are no points or faces to take care of, and everything stays smooth.

```msobj
object lantern {
    material mint { color: #38D9C8, roughness: 0.4 }
    material gold { color: #F2B84B, style: metal, roughness: 0.25 }

    smooth_union(k: 0.1) {
        sphere(r: 0.5, mat: mint)
        translate(0, 0.55, 0) { cylinder(r: 0.15, h: 0.3, mat: mint) }
    }
    translate(0, 0.75, 0) { torus(major: 0.18, minor: 0.03, mat: gold) }
}
```

The middle is `(0, 0, 0)`. `x` goes right, `y` goes up, `z` comes towards you. A size of 1 is about as big as the grid squares in the 3D view.

## Shapes
What you leave out has the value shown here.

| Shape | Settings |
| --- | --- |
| `sphere` | `r: 0.5` |
| `box` | `size: (0.8, 0.8, 0.8)`, `round: 0` |
| `rounded_box` | The same, `round: 0.08` |
| `cylinder` | `r: 0.4`, `h: 1` |
| `capsule` | `h: 1`, `r: 0.25` |
| `cone` | `r: 0.5`, `h: 1` |
| `capped_cone`, `round_cone` | `r1: 0.5`, `r2: 0.25`, `h: 1` |
| `torus` | `major: 0.9`, `minor: 0.22` |
| `link` | `length: 0.5`, `major: 0.35`, `minor: 0.1` |
| `ellipsoid` | `size: (0.6, 1, 0.5)` |
| `octahedron` | `r: 0.6` |
| `hex_prism`, `tri_prism` | `r: 0.5`, `h: 0.6` |
| `plane` | `y: 0`. An endless floor |

## From flat to solid
`extrude` gives a flat shape a depth, and `revolve` turns it around the middle, like a vase on a wheel.

```msobj
object things {
    material red { color: #F25F82 }
    extrude(h: 0.3) { star(r: 0.5, points: 5, inner: 0.45, mat: red) }
    translate(1.4, 0, 0) {
        revolve(offset: 0.5) { circle(r: 0.15, mat: red) }
    }
}
```

The flat shapes are `circle(r)`, `rect(w, h, round)`, `polygon(r, sides)` and `star(r, points, inner)`.

## Putting shapes together
| | What it does |
| --- | --- |
| `union { }` | All of them |
| `smooth_union(k: 0.18) { }` | All of them, melted together. `k` is how much |
| `subtract { }` | The first, minus all the others |
| `smooth_subtract(k) { }` | With soft edges |
| `intersect { }` | Only where they overlap |
| `smooth_intersect(k) { }` | The same, with soft edges |

```msobj
object cheese {
    subtract {
        box(size: (1, 0.6, 1), color: #FFD93D)
        translate(0.3, 0.3, 0.4) { sphere(r: 0.2) }
        translate(-0.3, 0.1, 0.5) { sphere(r: 0.15) }
    }
}
```

## Moving and changing
| | What it does |
| --- | --- |
| `translate(x, y, z) { }` | Moves |
| `rotate(x, y, z) { }` | Turns, in degrees |
| `scale(s) { }` | Makes it larger, or smaller below 1 |
| `repeat(period: (2, 0, 2)) { }` | Again and again, without end. 0 means not in this direction |
| `mirror(axis: x) { }` | The same on the other side |
| `twist(k: 0.5) { }` | Wrings it like a towel. A larger `k` turns it more |
| `bend(k: 0.3) { }` | Curves it like a banana |
| `displace(amp: 0.08, freq: 6) { }` | Waves on the surface |
| `noise(amp: 0.1, freq: 4) { }` | A rough surface, like stone |

## Materials
Give a shape a material with `mat:`, or only a color with `color:`. Materials belong to the object that they are written in, and stand before the shapes that use them.

| Setting | |
| --- | --- |
| `color` | The color of the surface |
| `style` | `pbr` (real) `toon` `emissive` (shines) `glass` `matte` `metal` |
| `glow` | How much it shines by itself |
| `roughness` | 0 is a mirror, 1 is chalk |
| `metallic` | 0 or 1, mostly |

## Movement
Any number can use `time` and the music: `beat`, `bass`, `mid`, `high`, `audio`.

```msobj
object heart {
    material hot { color: #FF6B6B, style: emissive, glow: 0.6 }
    rotate(0, time * 40, 0) {
        smooth_union(k: 0.25) {
            sphere(r: 0.45 + 0.1 * beat, mat: hot)
            translate(0.5 * sin(time), 0.3, 0) { sphere(r: 0.25, mat: hot) }
        }
    }
}
```

Allowed functions: `sin` `cos` `tan` `abs` `sqrt` `pow` `exp` `min` `max` `clamp` `mix` `smoothstep` `fract` `floor` `ceil` `mod` `sign` `hash` `noise`.

Inside `repeat`, `id.x`, `id.y` and `id.z` are the number of the copy, so that each can be different.

## Without writing
Make a node graph with **New > 3D object** in the Nodes window. **Make .msobj** writes the same kind of file.

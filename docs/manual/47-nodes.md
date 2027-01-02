# All nodes
group: Animation
about: Every box of the node graph, with its inputs, outputs and settings.
file: .msvsm

## How a graph works
Nodes give values to each other, from left to right, until they reach an output node. An input without a wire uses the value that is written on the node.

| Wire | What goes through |
| --- | --- |
| float | One number, often between 0 and 1 |
| vec2 | Two numbers, mostly a place in the picture |
| color | |
| 3D shape, material | Only in graphs for 3D objects |

Only ends of the same kind fit together. **Split Vec2** and **Split Color** take numbers out of the others, and **Make Vec2**, **Mix Color** and **Color Ramp** turn numbers into them.

## First steps
1. **New > Shader that draws**.
2. Add **UV Coords** and **2D SDF Shape**, and connect `centered` to `p`.
3. Add **Mix Color**, and connect `mask` to `t`. Choose two colors and connect them to `a` and `b`.
4. Connect `col` to the **Draw Output**.
5. Add **Beat Pulse**, and connect it to the `radius`. Now the shape moves with the song.

<!-- list:nodes -->
## Input
| Node | What it does | In and out |
| --- | --- | --- |
| **UV Coords** | The place of the pixel. `uv` goes from 0 to 1, `centered` has 0 in the middle | Out: `uv` `centered`. |
| **Time** | Seconds, and a slow swing between 0 and 1 | Out: `time` `sin_t`. |
| **Audio Envelopes** | How loud the song is, as a whole and in parts | Out: `level` `bass` `mid` `high` `beat`. |
| **Float / Param** | A number. With a name and a range it becomes a slider of the shader | Out: `val`. |
| **Color** | A color. With a name it becomes a color setting of the shader | Out: `col`. |
| **Post Input** | The picture that the effect changes. Only in effects | In: `uv`. Out: `col` `alpha`. |

## Math
| Node | What it does | In and out |
| --- | --- | --- |
| **Math Op** | Calculates with two numbers | In: `a` `b`. Out: `out`. op: `add` `sub` `mul` `div` `pow` `min` `max` `mod`. |
| **Wave / Trig** | Turns a number into a wave. `sin01` stays between 0 and 1 | In: `x` `freq` `phase`. Out: `out`. op: `sin01` `sin` `cos` `fract` `abs`. |
| **Smoothstep** | 0 below the first edge, 1 above the second, soft between | In: `edge0` `edge1` `x`. Out: `out`. |
| **Split Vec2** | Takes x, y and the length out of a place | In: `v`. Out: `x` `y` `len`. |
| **Make Vec2** | Makes a place from x and y | In: `x` `y`. Out: `v`. |
| **Remap Range** | Moves a number from one range to another | In: `x` `from_low` `from_high` `to_low` `to_high`. Out: `out`. |
| **Mix Value** | From one number to another | In: `a` `b` `t`. Out: `out`. |

## Pattern / SDF
| Node | What it does | In and out |
| --- | --- | --- |
| **Noise / FBM** | Clouds, smooth spots or cells | In: `p` `scale`. Out: `val`. mode: `fbm` `noise` `voronoi`. |
| **2D SDF Shape** | A ring, circle or box. `mask` is 1 inside, `dist` is how far away it is | In: `p` `radius` `width`. Out: `dist` `mask`. shape: `ring` `circle` `box`. |
| **Stripes** | Lines next to each other | In: `uv` `count` `shift`. Out: `val`. |
| **Checkerboard** | Squares in turn | In: `uv` `count`. Out: `val`. |
| **Glow** | Light around a shape. Connect `dist` of a shape | In: `dist` `size` `strength`. Out: `val`. |

## Color
| Node | What it does | In and out |
| --- | --- | --- |
| **Mix Color** | From one color to another | In: `a` `b` `t`. Out: `col`. |
| **HSV Color** | A color from hue, saturation and brightness, each 0 to 1 | In: `h` `s` `v`. Out: `col`. |
| **Color Ramp** | Three colors, from low to high. Turns any number into color | In: `t`. Out: `col`. |
| **Blend Colors** | Puts one color on another, as layers do | In: `base` `top` `amount`. Out: `col`. mode: `screen` `add` `multiply` `overlay` `lighten` `normal`. |
| **Adjust Color** | Brightness, contrast and saturation | In: `col` `brightness` `contrast` `saturation`. Out: `col`. |
| **Posterize** | Only a few steps of color | In: `col` `steps`. Out: `col`. |
| **Tone Map** | Softens colors that are too bright | In: `col` `exposure`. Out: `col`. mode: `aces` `reinhard`. |
| **Split Color** | Takes red, green, blue and brightness out of a color | In: `col`. Out: `r` `g` `b` `light`. |

## Music
| Node | What it does | In and out |
| --- | --- | --- |
| **Audio Band** | One part of the song, with a floor that hides quiet noise | Out: `val`. band: `level` `bass` `mid` `high` `beat`. |
| **Beat Pulse** | Jumps up on every beat and falls back. Connect `scale` to a size | In: `strength` `decay`. Out: `pulse` `scale`. |
| **BPM Clock** | Counts beats and bars at a tempo of your own | In: `bpm`. Out: `beats` `phase` `pulse` `bar`. |

## Coordinates
| Node | What it does | In and out |
| --- | --- | --- |
| **Polar Coords** | Angle and distance instead of x and y. For rays and spirals | In: `p`. Out: `polar` `angle` `radius`. |
| **Tile** | Repeats what comes after it, and gives each tile a random number | In: `uv` `x` `y`. Out: `uv` `cell` `random`. |
| **Rotate** | Turns what comes after it | In: `uv` `degrees`. Out: `uv`. |
| **Zoom** | Makes it bigger or smaller | In: `uv` `zoom`. Out: `uv`. |
| **Warp** | Bends it like water | In: `uv` `amount` `scale` `time`. Out: `uv`. |
| **Kaleidoscope** | Mirrors it around the middle | In: `p` `sides` `turn`. Out: `p`. |
| **Pixelate** | Big, square pixels | In: `uv` `cells`. Out: `uv`. |

## Picture (post)
| Node | What it does | In and out |
| --- | --- | --- |
| **Blur** | The picture out of focus. Only in effects | In: `uv` `pixels`. Out: `col`. |
| **Edges** | Finds outlines. Only in effects | In: `uv` `strength`. Out: `edge`. |
| **Chromatic Shift** | Colored edges, like a cheap lens. Only in effects | In: `uv` `amount`. Out: `col`. |
| **Vignette** | Darkens the corners | In: `col` `amount`. Out: `col`. |
| **Film Grain** | Fine, moving noise | In: `col` `amount`. Out: `col`. |

## 3D
| Node | What it does | In and out |
| --- | --- | --- |
| **3D Shape** | A ball, box, cylinder and so on | In: `size` `height` `detail` `material`. Out: `shape`. shape: `sphere` `box` `cylinder` `cone` `capsule` `torus` `octahedron` `hex_prism` `link`. |
| **Extruded Shape** | A star, circle or other flat shape with a depth | In: `size` `corners` `depth` `material`. Out: `shape`. shape: `star` `polygon` `circle` `rect`. |
| **3D Material** | Color and surface of a shape | Out: `material`. style: `pbr` `toon` `emissive` `glass` `matte` `metal`. |
| **Combine Shapes** | Joins two or three shapes, or cuts one out of another | In: `a` `b` `c` `smooth`. Out: `shape`. how: `smooth_union` `union` `subtract` `smooth_subtract` `intersect` `smooth_intersect`. |
| **Move, Turn, Scale** | Puts a shape somewhere else | In: `shape` `x` `y` `z` `turn_x` `turn_y` `turn_z` `scale`. Out: `shape`. |
| **Deform Shape** | Roughens, waves, twists or bends it | In: `shape` `amount` `detail`. Out: `shape`. how: `noise` `displace` `twist` `bend`. |
| **Repeat Shape** | Again and again, without end. 0 means not in this direction | In: `shape` `every_x` `every_y` `every_z`. Out: `shape`. |

## Output
| Node | What it does | In and out |
| --- | --- | --- |
| **3D Output** | The end of a graph for a 3D object | In: `shape`. |
| **Draw Output** | The end of a graph that draws | In: `color` `alpha`. |
| **Post Output** | The end of a graph for an effect | In: `color` `alpha`. |

<!-- /list -->

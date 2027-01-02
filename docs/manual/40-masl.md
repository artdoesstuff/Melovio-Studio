# MASL: the basics
group: Animation
about: Canvas, shots, time, variables and conditions in a .masl file.
file: .masl

## The shape of a script
```masl
canvas 1920x1080 @ 60fps
bpm 120

palette {
    night: #10131F,
    mint:  #38D9C8
}

shot "intro" (4bars) {
    background(night)
    let size = 180 + 40 * bass
    circle(width / 2, height / 2, size, fill: mint)
    text("Hello", width / 2, height / 2, size: 96, color: #FFFFFF, align: center, valign: middle)
}
```

- `canvas` is the size of the picture and how many pictures a second it has.
- `bpm` lets you count in beats and bars. Both go before everything else.
- A `shot` is a scene. It is drawn again for every picture, from top to bottom, so what comes later lies on top.
- `(0, 0)` is the upper left corner. `x` goes right, `y` goes down.

`//` starts a comment, and `/* ... */` can go over several lines.

## Time
Each picture is drawn at a moment in time. Movement comes from using the time in a number.

| Name | What it is |
| --- | --- |
| `time` | Seconds since the shot began |
| `global_time` | Seconds since the animation began |
| `duration` | Length of the shot |
| `frame` | Number of the picture |
| `beat` | 1 on each beat, then it falls to 0 |
| `song_beat`, `song_bar` | Number of beats and bars so far |
| `bpm` | The tempo |

```masl shot
circle(200 + time * 100, 300, 40, fill: #FF6B6B)
circle(600, 300 + sin(time * 3) * 80, 40, fill: #FFD93D)
circle(1000, 300, 40 + 30 * beat, fill: #6BCB77)
```

Lengths can be written in several units: `2s`, `500ms`, `4b` or `4beats`, `2bars`. A bar is always four beats.

## The music
These follow what is playing, from 0 (silent) to 1.

| Name | What it follows |
| --- | --- |
| `audio_level` | The whole song |
| `bass` | Kick and bass |
| `audio_mid` | Voices and most instruments |
| `audio_high` | Hi-hats and hiss |

```masl shot
for i in 0..3 {
    let level = i == 0 ? bass : i == 1 ? audio_mid : audio_high
    rect(700 + i * 200, 800 - level * 500, 120, level * 500, fill: #38D9C8)
}
```

On the stage they follow the song of the project. For a video, name the audio file with `audio "song.wav"`, or let the export use the song.

## Shots
Shots play one after the other. `at` starts one at a fixed time instead, so that it can lie over the shot before.

```masl
canvas 1280x720 @ 60fps
bpm 128
shot "one" (4bars) {
    background(#1B1E2B)
    text("one", 640, 360, size: 90, color: #FFFFFF, align: center)
}
shot "two" (4bars) transition crossfade(1b) {
    background(#2D1B2E)
    text("two", 640, 360, size: 90, color: #FFFFFF, align: center)
}
shot "three" at 16b (2bars) transition wipe(0.5s, angle: 25, feather: 0.04, ease: cubic_out) {
    background(#1B2E2B)
    text("three", 640, 360, size: 90, color: #FFFFFF, align: center)
}
```

The transition goes between the length and the `{`. It is the way from that shot into the next one, so the last shot needs none. The next shot begins that much earlier. With `pad: true` the shot gets longer instead, and the next one begins where it would without a transition.

| Transition | What it does |
| --- | --- |
| `crossfade(1s)` | One picture becomes the other |
| `dip(1s, color: #000000)` | Through a color |
| `wipe(1s, angle: 0, feather: 0.05)` | An edge moves across |
| `slide(1s, angle: 0)` | The new picture pushes the old one out |

All of them take `ease:`. See [MASL: movement](42-masl-motion.md) for its names.

## Variables
`let` makes a name for a value inside a shot. Without `let` you change one that is there already.

```masl shot
let r = 100
let c = mix_color(#FF6B6B, #4D96FF, 0.5)
if beat > 0.5 { r = 140 }
circle(400, 400, r, fill: c)
```

Outside of shots, `let` makes a constant: a number, a string, or a list of them. `var` makes a value that other programs can change while the animation runs.

```masl top
let title = "Night Fair"
let hits = [0.0, 0.5, 1.25, 2.0]
var artist = "You"
```

## Lists
Read a value with `[0]`, which is the first one. `len(hits)` is how many there are.

```masl
canvas 1280x720 @ 60fps
let words = ["one", "two", "three"]
shot "list" (3s) {
    let i = min(floor(time), len(words) - 1)
    text(words[i], 640, 360, size: 90, color: #FFFFFF, align: center)
}
```

## Conditions and loops
```masl shot
if time < 1 {
    text("soon", 400, 300, size: 60, color: #FFFFFF)
} else if time < 2 {
    text("now", 400, 300, size: 60, color: #FFFFFF)
} else {
    text("over", 400, 300, size: 60, color: #FFFFFF)
}
for i in 0..8 {
    if i == 3 { continue }
    circle(200 + i * 100, 500, 30, fill: hsl(i * 40, 0.8, 0.6))
}
```

`0..8` counts from 0 to 7. `while` repeats as long as something is true. `break` leaves a loop, and `continue` goes on with the next round. `a ? b : c` chooses between two values.

Compare with `==` `!=` `<` `>` `<=` `>=`, and combine with `&&` (and), `||` (or) and `!` (not).

## Your own functions
`fn` computes a value. `rig` draws something, and is the way to use the same drawing many times.

```masl
canvas 1280x720 @ 60fps
fn wave(x, speed) {
    return sin(x * 0.01 + time * speed) * 40
}
rig lantern(x, y, c) {
    line(x, 0, x, y, width: 2, color: #555555)
    circle(x, y, 30, fill: c)
    circle(x, y, 90, fill: with_alpha(c, 0.15))
}
shot "street" (4s) {
    background(#10131F)
    for i in 0..6 {
        lantern(150 + i * 200, 200 + wave(i * 200, 2), #FFB347)
    }
}
```

A rig needs exactly as many values as it has names. Drawing is not allowed in an `fn`.

## Other files
```text
import "parts.masl"                         // rigs, functions and colors from another file
assets { logo: "logo.png" }                 // pictures, drawn with blit
font "Inter.ttf"                            // the font for all text
font serif "Lora.ttf"                       // another one, used with font: serif
audio "song.wav" offset: 0.5                // the sound of the animation
let days  = load_csv("data.csv", col: "day", type: string)
let words = load_srt("lyrics.srt", col: "text")
let from  = load_srt("lyrics.srt", col: "start")
```

`load_srt` reads subtitles: `"text"` the lines, `"start"` and `"end"` their times in seconds. This makes a lyric video with little work. See [MASL: recipes](43-masl-recipes.md).

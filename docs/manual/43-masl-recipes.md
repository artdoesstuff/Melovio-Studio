# MASL: recipes
group: Animation
about: Ready pieces to copy: a spectrum, a lyric video, a title, a countdown and more.
file: .masl

## Bars that follow the song
```masl shot
background(#10131F)
for i in 0..24 {
    let place = i / 23
    let level = place < 0.33 ? bass : place < 0.66 ? audio_mid : audio_high
    let h = 40 + 420 * level * (0.5 + 0.5 * hash(i, floor(song_beat * 2)))
    rounded_rect(240 + i * 60, 800 - h, 40, h, 12, fill: hsl(170 + place * 110, 0.7, 0.6))
}
```

## A ring that jumps with the beat
```masl shot
background(#10131F)
let r = 220 + 60 * beat
circle(width / 2, height / 2, r, stroke: #38D9C8, width: 6 + 10 * beat)
circle(width / 2, height / 2, r + 60 * (1 - beat), stroke: with_alpha(#38D9C8, beat), width: 3)
```

## A lyric video
Write the words and when they start, in seconds. Or load them from an `.srt` file with `load_srt`.

```masl
canvas 1920x1080 @ 60fps
bpm 96
let lines = ["The city sleeps", "but the lights stay on", "and so do we"]
let from  = [0.5, 3.0, 5.5]

shot "lyrics" (8s) {
    gradient_rect(0, 0, width, height, top: #0F1226, bottom: #3B1C4A)
    for i in 0..3 {
        let t = time - from[i]
        if t > 0 && t < 2.4 {
            let show = smoothstep(0, 0.3, t) * (1 - smoothstep(2.0, 2.4, t))
            text(lines[i], width / 2, 560 - 30 * show, size: 90, color: with_alpha(#FFFFFF, show), align: center)
        }
    }
}
```

## Letters that arrive one by one
```masl
canvas 1920x1080 @ 60fps
let word = ["M", "E", "L", "O", "V", "I", "O"]
shot "title" (3s) {
    background(#10131F)
    for i in 0..7 {
        let t = clamp((time - i * 0.08) / 0.5, 0, 1)
        text(word[i], 540 + i * 140, 600 - 120 * ease(t, back_out), size: 160, color: with_alpha(#FFFFFF, t), align: center)
    }
}
```

## Countdown
```masl shot
background(#1B1E2B)
let left = 3 - floor(time)
let part = fract(time)
if left > 0 {
    text("{left:.0f}", width / 2, height / 2, size: 260 - 80 * part, color: #FFFFFF, align: center, valign: middle)
    arc(width / 2, height / 2, 220, -90, -90 + 360 * part, stroke: #FFD93D, stroke_width: 14)
}
```

## Falling petals over a picture
```masl shot
gradient_rect(0, 0, width, height, top: #FFD6E8, bottom: #C8E7FF)
particles(90, seed: 7, x: 0, y: 0, w: width, h: height, vx: 40, vy: 70, size: 12, t: time, color: #FF9EC4, color_b: #FFFFFF, shape: petal)
```

## Old television
```masl shot
background(#123)
text("PLAY", 160, 180, size: 80, color: #FFFFFF)
scanlines(0, 0, width, height, spacing: 5, thickness: 2, color: rgba(0, 0, 0, 90))
post {
    chromatic_shift(x: 3, y: 0)
    glitch(amount: 20 * beat, seed: floor(time * 12), slices: 20)
    refract(strength: 12, mode: 1)
    vignette(strength: 0.6)
}
```

## A progress bar for the whole song
```masl shot
let total = 180
rect(0, height - 8, width, 8, fill: rgba(255, 255, 255, 40))
rect(0, height - 8, width * clamp(global_time / total, 0, 1), 8, fill: #38D9C8)
```

Write the length of your song in seconds instead of 180.

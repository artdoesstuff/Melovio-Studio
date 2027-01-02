# Score: sound and feel
group: Music
about: Effects, curves, grooves, strumming, sound effects and backgrounds in a score.
file: .wscore

## Effects
Write `fx=` and the effects, one after the other. They work from left to right.

```wscore
track pad : WarmPad gain=0.6 fx=eq(hp=150,high=2) chorus(rate=0.5,mix=0.3) reverb(decay=3,mix=0.35) {
    Am9/1 | Fmaj9/1
}
```

| Effect | Settings, with what they are if you leave them out |
| --- | --- |
| `reverb` | `decay=1.8` seconds, `mix=0.25`, `size=1`, `damp=6000`, `predelay=10` |
| `room` | A simpler reverb. `size=0.5`, `mix=0.2`, `damp=0.5` |
| `shimmer` | A reverb that rises. `amount=0.5`, `mix=0.35`, `decay=5`, `octaves=1` |
| `delay` | `ms=250`, `fb=0.35`, `mix=0.25`, `pingpong=1` |
| `syncdelay` | In beats: `left=0.75`, `right=0.5`, `fb=0.38`, `mix=0.28` |
| `eq` | `low` `mid` `high` in dB, `hp` and `lp` in Hz, `low_hz=120`, `mid_hz=1000`, `high_hz=7500`, `q=1` |
| `comp` | `th=-18`, `ratio=4`, `attack=10`, `release=120`, `makeup=0`, `mix=1` |
| `limiter` | `ceiling=-1`, `gain=0`, `release=80` |
| `softlimit` | `ceiling=0.92` |
| `gate` | `th=-40`, `range=-60` |
| `transient` | `attack=6`, `sustain=0`, `speed=20` |
| `sat` | `drive=6`, `mix=0.6` |
| `crush` | `bits=8`, `down=2`, `mix=1` |
| `chorus` | `rate=0.6`, `depth=2`, `mix=0.35` |
| `trem` | `rate=5`, `depth=0.5` |
| `autopan` | `rate=1`, `depth=0.6` |
| `width` | `width=1.25`, `mono_below=120` |
| `duck` | Pumps with the beat. `depth=14` dB, `div=1` beat, `rel=180` |
| `autofilt` `syncgate` `synctrem` `syncpan` | Movement with the beat. `div=0.5`, `depth=0.7`, `mix=1` |
| `tape` | `wow=7`, `flutter=2.5`, `drive=8`, `tone=11000`, `hiss=-62`, `dropouts=0` |
| `vinyl` | `crackle=0.4`, `pops=0.3`, `warp=4`, `tone=9000`, `noise=-54` |
| `deess` | `amount=8`, `freq=5000`, `th=-12` |
| `utility` | `db=0`, `pan=0` |

`master_fx` at the top of the score puts effects on the whole song.

## Sidechain
`sidechain=kit` turns a track down whenever the track named `kit` plays. `sc_th`, `sc_ratio`, `sc_attack` and `sc_release` set how.

```wscore
drums kit : Kit808 {
    kick x... x... x... x...
}
track bass : SynthBass sidechain=kit sc_ratio=6 {
    A1/1
}
```

## Curves over time
`automate` changes something during the track: `gain`, `pan`, `cutoff` (a low pass) or `highpass`. The points are beats and values.

```wscore part
automate cutoff 0b:400 -> 12b:5200 -> 16b:1400 smooth
automate gain 0b:0.2 -> 4b:1
Am7/1 | Fmaj7/1 | Cmaj7/1 | Gdom7/1
```

The curve between the points is `linear`, `smooth` or `step`. Inside a section, the beats count from its start.

## Slower and faster
`rit 88 over 8b` slows down to 88, and `accel 140 over 4b` speeds up. They work inside tracks and sections, and count for the whole song.

## Groove
`groove` moves the notes off the grid, the way a player would. The number is how much of it.

| Name | Feel |
| --- | --- |
| `human` | On the beat, with the small differences of a hand |
| `laidback` | The snare and the instruments lean back |
| `push` | Everything but the kick is a little early |
| `shuffle` | Swung eighths |
| `funk` | Lightly swung 16ths with accents |
| `lofi` | Swung 16ths and a late snare, nothing quite on the grid |
| `mpc50` to `mpc75` | 16th swing of a drum machine. 66 is a triplet |

Or make your own, in percent and milliseconds:

```wscore
groove pocket : swing=56 snare=14 hat=-4 loose=4 level=1,0.75,0.9,0.75
groove pocket 0.8
drums kit : StudioKit {
    kick  x... .... x... ....
    snare .... x... .... x...
    hat   xxxx xxxx xxxx xxxx
}
```

## Loudness and timing of each note
Below a line of notes you can write a row of values, one for every note or chord.

```wscore part
@mf E4/4 G4 A4 B4
expr    0.8 1.1 0.9 1.2
timing  0   12  -8  5
```

`expr` is how strong the note is, where 1 is normal. `timing` is how many milliseconds late it comes, and a minus is early. If you add a note, add its value, too.

## Strumming
Write the chords as long as they last, and say above them how the hand plays.

```wscore
track guitar : TineGuitar {
    voicing guitar
    strum D.DU.UDU 8 30ms
    G/1 | D/1 | Em7/1 | Cadd9/1
    strum off
    arp updown 16
    G/1 | D/1
}
```

| Line | What it does |
| --- | --- |
| `strum 40ms` | One stroke per chord, from low to high. `strum up 60ms` goes the other way |
| `strum D.DU.UDU 8 30ms` | A rhythm of eighths. `D` down, `U` up, `d` `u` softer, `x` muted, `.` lets it ring |
| `arp up 16` | One note after the other: `up` `down` `updown` `downup` `random` |
| `arp 1323 16 ring` | By number, 1 being the lowest. With `ring` they sound on |
| `voicing guitar` | Uses the shapes a guitarist would. `voicing close` goes back |
| `strum off`, `arp off` | Back to plain chords |

## Letting the score write parts
Inside a track, `compose` fills in notes by itself.

```wscore
tempo 120
key A minor
track chords : WarmPad {
    compose progression "i-VI-III-VII" bars=4 oct=3
}
track bass : SynthBass {
    compose bass "i-VI-III-VII" bars=4 oct=2 pattern=eighth
}
track lead : SynthLead {
    compose melody bars=4 seed=42
}
```

## Sound effects
Put a sound anywhere, by its name, as a file, or as an emoji. `at=` is in beats, or in seconds with an `s`.

```wscore
track keys : AcousticGrandPiano {
    C4/1 | C4/1
}
sfx boom : "cinematic_impact" at=0 dur=1.5 gain=0.5
sfx door : "🚪" at=2.5s gain=0.8
```

An emoji in a track plays its sound right there. In a word it plays before or after that word, and it is never sung.

```wscore
vocal lead : yune {
    C5:とっ/4 D5:と/8 E5:い/8 D5:た/4 C5:よ📸/2
    🌧️/1
}
drums kit : Kit808 {
    kick x...x...
    🫰   ..x...x.
}
```

`emoji 🔔 gain=0.6` at the top makes one quieter, and `emoji 🎉 off` turns it off. The page [All sounds](24-sounds.md) lists every emoji.

## A place behind the music
```wscore
scene "rainy street at night"
scene "forest in the morning" at=16 fade=4
scene off at=32
track keys : ElectricPiano {
    [Cmaj7/1 | Am7/1]*4
}
```

The page [Scene files](30-scene-files.md) lists the words. `:2` after the text takes the second version, if the place has one. `gain=`, `dur=`, `fade=` and `seed=` work, too.

## Other sources of sound
| Instead of an instrument | |
| --- | --- |
| `"my_pad.winst"` | An instrument file |
| `sf2:"bank.sf2" bank=0 program=48` | A SoundFont |
| `sampler:"loop.wav" slice=8` | A recording in 8 equal slices. `slice=onsets` cuts at every hit, `reverse` plays backwards |

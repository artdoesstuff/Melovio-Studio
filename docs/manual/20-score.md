# Score: the basics
group: Music
about: Notes, chords, drums, patterns and sections in a .wscore file.
file: .wscore

## The shape of a score
A score has lines at the top for the whole song, and then one block for each track. Everything after `#` is a comment.

```wscore
title "Night train"
author "Me"
tempo 112
meter 4/4
key A minor
swing 0.1
master warm lufs=-14

track keys : ElectricPiano gain=0.7 pan=-0.2 {
    Am7/1 | Fmaj7/1 | Cmaj7/1 | Gdom7/1
}
track bass : SynthBass gain=0.8 {
    A1/4 A1 E2 A1 | F1 F1 C2 F1 | C2 C2 G2 C2 | G1 G1 D2 G1
}
drums kit : Kit808 gain=0.85 {
    kick  x... x... x... x...
    hat   ..x. ..x. ..x. ..x.
}
```

The `{` stays on the line of the track, and the notes start on the next one. Tracks play at the same time. Inside a track, things play one after the other.

## Lines at the top
| Line | What it does |
| --- | --- |
| `title "..."`, `author "..."` | Name of the song, and yours |
| `tempo 120` | Beats per minute. `bpm` works, too |
| `meter 3/4` | Time signature. It sets how long a bar is |
| `key C minor` | The key, for chords written as Roman numerals |
| `swing 0.2` | 0 is straight, 1 is a full shuffle |
| `genre "city pop" strength=0.5` | Plays all instruments in this style |
| `groove laidback 0.7` | Where the notes sit around the beat |
| `master warm lufs=-14` | `clean`, `warm`, `club`, `loud`, `gentle` or `lofi`, and how loud |
| `smart_duck on` | The other tracks make room for the voices |

Three of them can change during the song:

```wscore top
tempo 100
tempo 140 at 16b over 8b      # gets faster from beat 16 to beat 24
meter 3/4 at 32b
key D minor at 32b
```

## Notes
| You write | You hear |
| --- | --- |
| `C4/4` | C in octave 4, a quarter long |
| `F#4/8` `Bb3/8` | Sharp and flat |
| `m60/4` | MIDI note 60, which is C4 |
| `r/4` | A rest |
| `-/2` | The note before goes on for a half |
| `C4~E4/2` | Glides from C to E |
| `(C4 E4 G4)/2` | Several notes at once |

The length comes after the slash, and stays until you write another one:

| Length | Name | Beats |
| --- | --- | --- |
| `/1` | Whole | 4 |
| `/2` | Half | 2 |
| `/4` | Quarter | 1 |
| `/8` | Eighth | 0.5 |
| `/16` | Sixteenth | 0.25 |
| `/4.` | With a dot: half as long again | 1.5 |
| `/8t` | Triplet | 0.333 |
| `/3b` | As many beats as you say | 3 |

```wscore part
C4/4 D4 E4/8 F4 G4/4 | A4/2. r/4 | G4/4. F4/8 E4/4 D4 | C4/1
```

The bar lines `|` are only there to help you read.

## Chords
Write the name of a chord and how long it lasts. `oct 3` above the chords puts them into octave 3.

```wscore part
oct 3
Cmaj7/1 | Am9/1 | Dm7/2 Gdom7/2 | C/G/1
```

`C/G/1` is a C chord with G in the bass, one bar long.

| Name | Chord |
| --- | --- |
| `C` `Cm` | Major, minor |
| `Cdom7` `Cmaj7` `Cm7` `CmMaj7` | Sevenths |
| `Cdom9` `Cmaj9` `Cm9` `Cadd9` `Cmadd9` | Ninths |
| `C7b9` `C7#9` `C7sus4` | Tense sevenths |
| `Csus2` `Csus4` | Neither major nor minor |
| `Cm6` | Minor with a sixth |
| `Cdim` `Cdim7` `Cm7b5` `Caug` | Diminished and augmented |
| `Cpow` | Power chord |

**A letter with only a number is a note.** `G7` is a very high G, `C5` is the C in octave 5, and `C6` is a note as well. For the chords, write `Gdom7`, `Cpow`, and `(C4 E4 G4 A4)` for a sixth.

## How notes are played
| You write | What it does |
| --- | --- |
| `@ppp` `@pp` `@p` `@mp` `@mf` `@f` `@ff` `@fff` | How loud |
| `!stac` `!legato` `!accent` `!marc` `!soft` `!hard` | How it is played |
| `!pizz` `!spicc` `!trem` `!sulpont` `!collegno` | For strings |
| `!pm` `!harm` `!mute` | For guitars: palm mute, harmonic, muted |
| `!fall` `!doit` `!flutter` `!stab` | For brass and winds |
| `!norm` | Back to normal |

Alone, they count for everything that follows. Written on a note, they count for that note only.

```wscore part
@mp C4/4 E4 G4@ff C5!stac | !legato @f B4 A4 G4/2
```

`expr=0.6` and `pan=-0.5` after a note change its strength and its side.

## Repeats
`[ ... ]*2` plays something twice, up to 256 times. It can be used inside itself.

```wscore part
[C4/8 E4 G4 E4]*3 [D4/8 F4]*2 | C4/1
```

## Tuplets
`[ ... ]3:2` plays three notes in the time of two. Any numbers work. Write the lengths as they would be without the tuplet.

```wscore part
[G4/8 A4 B4]3:2 D5/4 [E5/16 D5 B4 A4 G4]5:4 r/4
```

## Drums
Each line is one drum, and each character is a 16th.

| Character | |
| --- | --- |
| `X` | Loud |
| `x` | Normal |
| `o` | Soft |
| `g` | Very soft |
| `.` | Nothing |

```wscore drums
levels snare=0.9 hat=0.5
kick   X... ..x. X... ....
snare  .... X..g .g.. X...
hat    x.x. x.x. x.x. x.xx
---
kick   X... ..x. X..x ..x.
snare  .... X... .... X.xx
ohat   ..x. ..x. ..x. ..x.
```

Lines below each other play at the same time. An empty line or `---` goes on to the next bar. Spaces are only there to help you read.

| Drums | Names |
| --- | --- |
| Drum set | `kick` `snare` `rim` `clap` `hat` `ohat` `pedal` `ltom` `mtom` `htom` `ftom` `crash` `ride` `china` `splash` `bell` |
| Percussion | `tamb` `cowbell` `bongo` `lbongo` `conga` `lconga` `timbale` `agogo` `cabasa` `shaker` `clave` `woodblock` `triangle` |
| Any other | Its MIDI number, such as `n56` |

`E(5,16)` spreads 5 hits evenly over 16 steps. A third number turns the pattern around. This makes many well-known rhythms:

```wscore drums
kick   E(4,16)
clave  E(5,16,2)
hat    E(11,16) @p
```

## Patterns
A pattern is a piece that you use more than once.

```wscore
tempo 120
pattern beat {
    kick  x... x... x... x...
    clap  .... x... .... x...
}
pattern riff {
    A3/8 C4 E4 C4 A3 C4 E4 G4
}
drums kit : Kit808 {
    use beat*4
}
track lead : SynthLead {
    use riff*2
    use riff*2 transpose=5
}
```

## Sections
Sections are the parts of a song. `arrange` says in which order they play. Without that line they play once, one after the other.

```wscore
tempo 96
section verse bars=2 {
    track keys : RhodesMarkI {
        Am7/1 | Fmaj7/1
    }
}
section chorus bars=2 {
    track keys : RhodesMarkI {
        Cmaj7/1 | Gdom7/1
    }
    track lead : Flute {
        E5/2 G5 | B4/1
    }
}
arrange verse*2 chorus verse chorus*2
```

Tracks with the same name in different sections are the same track.

## Options of a track
These go behind the instrument.

| Option | What it does |
| --- | --- |
| `gain=0.8` | Volume, 1 is normal |
| `pan=-0.3` | -1 is left, 1 is right |
| `oct=3` | Octave for chords |
| `transpose=-12` | Moves everything by semitones |
| `gate=0.6` | Plays only this much of every note |
| `swing=0.3` | Swing for this track alone |
| `groove=funk` | Groove for this track alone |
| `genre=off` | Keeps the genre of the song away from this track |
| `mute`, `solo` | Silences this track, or all tracks without `solo` |
| `fx=reverb(mix=0.3)` | Effects, see [Score: sound and feel](21-score-sound.md) |

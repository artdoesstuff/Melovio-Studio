# Score: singing
group: Music
about: Words, vibrato, harmonies and spoken lines for Yune in a score.
file: .wscore

## Words on notes
A vocal track is like any other, with a colon and a word on each note.

```wscore
title "Yozora"
tempo 96
track piano : AcousticGrandPiano gain=0.7 {
    oct 3
    Dmaj7/1 | Bm7/1
}
vocal lead : yune gain=0.95 chain=pop {
    @mf F#4:よ/4 A4:ぞ/4 B4:ら/4 A4:に/4
    @mp F#4:ひ/4 E4:か/4 D4:る/2
}
```

Words can be kana, romaji, or kanji with their reading. Single sounds go into braces.

```wscore voice
C4:sa/4 D4:ku/4 E4:ra/2 | G4:夜《よる》/2 E4:{k a}/2
```

`-/2` or a note with `ー` holds the vowel. `C4~E4:あ/2` slides between two notes.

## The singers
| Name | Voice |
| --- | --- |
| `yune` | Bright and clear |
| `akari` | Warm and luminous |
| `itsuki` | Deep and smooth, a male voice |
| `koharu` | Warm, punchy, slightly husky |

A path to a `.wvc` file works, too. Which voices there are depends on what is installed. The list on the **Voice** tab shows yours.

## Shaping one note
Write these behind a note, with a space between them.

| You write | What it does |
| --- | --- |
| `vib=0.6,5.5,0.3` | Vibrato: depth, speed, and after how many seconds it starts |
| `novib` | No vibrato |
| `porta=0.1` | Glides in for this many seconds |
| `orn=shakuri` | An ornament: `shakuri` `scoop_in` `kobushi` `turn` `trill` `mordent` `fall` `doit` |
| `expr=0.8` | How strong |

```wscore voice
C5:あ/2 vib=0.6,5.5,0.3 B4:い/4 novib A4:う/4 orn=shakuri
```

The same articulations as for instruments work, such as `!legato`, and for voices `!whisper`, `!breath` and `!hum`.

## Lines for the whole track
| Line | What it does |
| --- | --- |
| `persona soft 0.7` | Another mood of the voice, and how much of it |
| `phrasing ballad 0.8` | Shapes whole lines, the way a singer would: `jpop`, `ballad`, `fast_rock`, `intimate` |
| `natural 0.5` | How much the voice moves by itself |
| `double 2` | Sings the line again twice, for a fuller sound |
| `harmony 4 -0.3 0.5` | A second voice: semitones, side, volume |
| `chain pop` | Ready-made effects for the voice: `natural`, `pop`, `intimate`, `hall` |
| `style breathiness 0.3` | One setting of the style |
| `seed 3` | Another take |

```wscore voice
persona soft 0.6
double 1
harmony 4 -0.4 0.5
C5:そ/4 D5:ら/4 E5:へ^/2
```

## Talking
`say` speaks a line, in so many seconds. `event` makes a sound that is no word: what, how high as a MIDI note, and how long in seconds. There are `laugh` `giggle` `sob` `hum` `hmm` `shout` and `kyaa`.

```wscore voice
say "おはよう" 1.2
event giggle 72 0.8
C5:ら/2 D5:ら/2
```

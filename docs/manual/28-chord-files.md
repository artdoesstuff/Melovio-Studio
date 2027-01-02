# Chord files
group: Music
about: Chord sequences and motifs for the composer, in a .wcp file.
file: .wcp

## Example
```wcp
name My Pack
author me
key A minor
bpm 118
meter 4/4

progression "Verse"
  tags minor, driving
  minor true
  chords | i:4 | bVI:4 | bIII:4 | bVII:4 |
end

motif "Hook"
  tags hook, bright
  notes 0:0.75 2:0.75 c2:0.5 4:1.0@f 3:0.5 2:0.5
end
```

Open it on the Write tab, in the **Composer**, with **Open chords and motifs (.wcp)...**. Then choose the sequence and the motif.

## At the top
| Line | |
| --- | --- |
| `name`, `author` | What the list in the composer shows |
| `key A minor` | Scales: `major` `minor` `harmonic_minor` `melodic_minor` `dorian` `phrygian` `lydian` `mixolydian` `pentatonic_major` `pentatonic_minor` `blues` `whole_tone` |
| `bpm 118` | 10 to 400 |
| `meter 3/4` | Beats in a bar |

## Progressions
Chords are Roman numerals, so they work in every key. Large letters are major, small ones are minor, and `b` or `#` in front moves the root. The number after the colon is the length in beats. Without it a chord lasts one bar.

```wcp
name Endings
progression "Jazz ending"
  chords ii7:2 V7:2 | Imaj7:4
end
```

## Motifs
A motif is a short tune of scale steps. 0 is the root of the key.

| You write | What it is |
| --- | --- |
| `2:0.5` | Step 2, half a beat long |
| `c2:1` | The third note of the chord. `c0` is its root |
| `r:0.5` | A rest |
| `4:1@f` | Loud |

The same can be written as three lists:

```wcp
name Lists
motif "Answer"
  steps 4 3 2 r 0
  dur   0.5 0.5 1.0 0.5 1.5
  dyn   mf mf mp mf p
end
```

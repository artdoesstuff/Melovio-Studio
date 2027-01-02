# Sound effect files
group: Music
about: Changing a built-in sound or building one from layers, in a .wsfx file.
file: .wsfx

## Changing a sound
Start with a sound that exists and write only what is different.

```wsfx
name "Soft boom"
id soft_boom
extends cinematic_impact
duration 3
brightness 0.3
sub 0.9
```

The settings are the sliders of the sound designer, written with `_` instead of spaces. Tick **Edit the recipe as text** there to see them for any sound.

## Building a sound
A sound of your own is made of layers. Each has a source and lines that change it.

```wsfx
name "Deep boom"
id deep_boom
category impacts
behavior one-shot
tags impact, boom
duration 2.2
tail 1.4
seed 42

layer sub {
    source osc wave=sine pitch=pitch_hz(95,28,exp)
    env exp(1.0,0.002)
    drive 2.0 tanh
    gain 0.9
}
layer wash {
    source noise color=pink
    lp exp(4800,220) q=1.0 poles=4
    env ar(0.01,1.0,0.002)
    reverb t60=2.2 damp=0.5 mix=0.7
    place pan=0 width=1.0
    gain 0.42
}
```

This is how most sounds are made: a deep layer for the weight, noise for the air, and something short at the start for the hit.

## Values that move
Where a number can stand, a movement can stand as well. It runs over the length of the layer.

| You write | What it does |
| --- | --- |
| `lin(a,b)` | Evenly from a to b |
| `exp(a,b)` | Fast at first. Good for pitch, filters and fading out |
| `smooth(a,b)` | Slow at both ends |
| `ar(attack,peak,floor)` | Up during the first part, then down |
| `decay(floor)` | From 1 down to the floor |
| `pitch_hz(95,28,exp)` | For pitch, in Hz. Plain numbers are MIDI notes |
| `keys(0:60, 0.2:72:smooth, 1:60)` | As many points as you like. 0 is the start, 1 the end |

## Sources
| Source | What it is | Settings |
| --- | --- | --- |
| `osc` | A tone | `wave=sine/triangle/saw/square/pulse` `pitch=` |
| `noise` | Hiss and rumble | `color=white/pink/brown/blue/violet/dust` |
| `additive` | A tone made of many | `pitch=` `harmonics=` `rolloff=` |
| `modal` | Something that rings when struck | `modes=bell/glass/metal/gong/wood` `hits=0,0.2` |
| `formant` | A vowel | `vowel=` `pitch=` `breath=` |
| `grain` | Many tiny pieces | `density=` `size=` `pitch=` |
| `pluck` | A string | `pitch=` `damping=` |
| `chaos` | Unstable electronics | `rate=` `pitch=` |
| `crackle` `bubbles` `pings` | Fire and rain, water, glass and coins | `density=` `lo=` `hi=` |
| `voice` | An animal | `pitch=` `tract=` |
| `motor` | An engine | `rate=` `cylinders=` |
| `hit` | A real object being struck | `body=` `hits=` |

## Lines in a layer
| Line | What it does |
| --- | --- |
| `env` | How loud it is over time |
| `gain` | How loud the layer is |
| `at 0.2`, `len 1` | When it starts, and how long it is, in seconds |
| `lp` `hp` `bp` `notch` | Filters, with a frequency and `q=` |
| `lfo sine 5 0.5` | Moves the filter above it: shape, speed, octaves |
| `drive 3 tanh` | Distortion |
| `crush` `comb` `ringmod` `fold` | Rougher sounds |
| `stack 1 1.5 2` | More tones at these ratios |
| `wander 0.3 4` | Random movement of pitch: semitones, speed |
| `trem` `flutter` `gate` `stutter` | Movement of loudness |
| `echo` `reverb` | Space for this layer |
| `place pan=0 width=1` | Where it is |
| `reverse` | Backwards |

`layer b : a { at 0.2 }` starts as a copy of layer `a`.

## Lines for the whole sound
| Line | What it does |
| --- | --- |
| `room size=6 t60=0.5 mix=0.25` | A room around everything |
| `pass speed=20 distance=8 at=1.2` | The sound moves past you |
| `punch 2` | Rounds off the highest peaks, so that clicks sound fuller |
| `emoji 🥑` | Plays for this emoji in scores |
| `reverse_all on` | Plays the finished sound backwards |

Studio lists what it doesn't understand below the text, and plays the rest.

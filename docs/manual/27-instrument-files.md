# Instrument files
group: Music
about: Making an instrument of your own in a .winst file.
file: .winst

## Starting from an instrument
The easiest way is to change one that exists.

```winst
name "Dusty Rhodes"
id dusty_rhodes
extends RhodesMarkI
gain 0.9
filter_cutoff 1800
pitch_instability 0.15
```

Load it under **Sound & Note** on the Notes tab, with **Preset file (.winst)**. In a score, write its path instead of an instrument: `track keys : "dusty.winst"`.

A setting can also be changed from what it was: `*=` multiplies it, and `+=` adds to it. So the new instrument keeps the character of the old one.

```winst
name "Slow Strings"
id slow_strings
family strings
tags bowed, soft, slow
extends ChamberStrings
bowed.attack_ms *= 2.5
bowed.release_ms *= 1.5
bowed.bow_noise_db += -4
```

`tags` are words to find it by. All [variants](23-instruments.md) among Wauvio's instruments are made this way.

## Starting from nothing
`model` says what kind of instrument it is: `subtractive` (a synthesizer), `plucked`, `bowed`, `single_reed`, `double_reed`, `lip_reed`, `air_jet`, `organ`, `vocal` or `sample`.

```winst
name "Midnight Pad"
id midnight_pad
family synthesized
gain 0.88
model subtractive
osc1_shape bl_sawtooth
osc2_shape triangle
osc_mix 0.45
detune_cents 9
envelope 0.0 0.25 0.0 0.4 0.78 0.55
filter_cutoff 2400
filter_q 1.1
filter_env true
filter_env_amount 1400
vibrato_rate_hz 4.5
vibrato_depth_cents 8
stereo_width 0.55
```

## Settings of a synthesizer
| Line | What it does |
| --- | --- |
| `osc1_shape`, `osc2_shape` | `sine` `triangle` `saw` `square` `pulse` `pink_noise`, or cleaner ones: `bl_sawtooth` `bl_square` `bl_triangle` `bl_pulse` |
| `osc_mix` | 0 is only the first, 1 only the second |
| `osc2_ratio` | Pitch of the second, 2 is an octave higher |
| `detune_cents` | How far apart they are. 5 to 15 sounds warm |
| `noise_mix`, `noise_attack_burst` | Noise all the time, or only at the start |
| `use_fm`, `fm_ratio`, `fm_index` | The second changes the first, for bells and metal |
| `envelope` | Delay, attack, hold, decay, sustain, release. All in seconds, but sustain is 0 to 1 |
| `filter_cutoff`, `filter_q` | How dark, and how much it rings |
| `filter_env`, `filter_env_amount` | Opens the filter with every note, by this many Hz |
| `vibrato_rate_hz`, `vibrato_depth_cents`, `vibrato_delay_sec` | Vibrato |
| `pitch_attack_cents`, `pitch_attack_time` | Starts off pitch and slides in |
| `pitch_instability` | Small, slow changes of pitch |
| `stereo_width`, `pan`, `gain` | How wide it sounds, where it stands from -1 (left) to 1 (right), and how loud |

## Settings of the other models
Their names start with the model, such as `plucked.pluck_pos` or `bowed.attack_ms`.

| Model | Settings |
| --- | --- |
| `plucked.` | `tau_s` (how long it rings) `hf_damp` `pluck_pos` `struck` `inharm_b` `drive` `cutoff_hz` `attack_ms` `pickup_pos` `pickup_bark` |
| `bowed.` | `bow_pos` `bow_noise_db` `attack_ms` `release_ms` `cutoff_hz` `tilt_soft` `tilt_loud` `ensemble_voices` `ensemble_cents` `vib_rate_hz` `vib_depth_cents` |
| `wind.` | `kind` `breath_db` `attack_ms` `release_ms` `cutoff_hz` `scoop_cents` `bell_hz` `ensemble_voices` `vib_rate_hz` `vib_depth_cents` |
| `organ.` | `attack_ms` `release_ms` `cutoff_hz` `leslie_rate_hz` `leslie_cents` |
| `vocal.` | `breath_db` `formant_scale` `ensemble_voices` `vib_depth_cents` |

## From a recording
```text
name "My loop"
id my_loop
sample.path "loop.wav"
sample.root_midi 60
sample.slice_mode equal
sample.slices 8
sample.slice_base_midi 36
```

`slice_mode` is `none`, `equal` or `onsets`. `sample.reverse`, `sample.loop_start` and `sample.loop_end` work, too.

# All genres, and genre files
group: Music
about: Every genre that instruments can take on, and how to write your own in a .wgp file.
file: .wgp

## What a genre does
A genre changes how an instrument plays and sounds: swing, accents, how tight the timing is, reverb, distortion. It doesn't change the notes.

Choose one under **Sound & Note** on the Notes tab, or write it into a score:

```wscore top
genre "city pop" strength=0.6
```

## Writing your own
A `.wgp` file holds general settings and up to three parts: `[default]` for everything, `[bass]` and `[percussion]`.

```wgp
name "Neon City Pop"
description "Swung 16ths, sparkling keys, a tight bass"
family "Japanese Pop & Game"
aliases neon citypop, late night pop
bpm 105 128

[default]
swing_amount 0.22
swing_subdivision 4
timing_humanize_sec 0.005
accent_pattern 0.95 0.80 1.00 0.85
filter_cutoff_mult 1.12
chorus 0.65 1.8 0.28
reverb 0.45 0.20 0.45

[bass]
velocity_compress 0.35
gate_ratio 0.88
chorus off
reverb off

[percussion]
reverb 0.35 0.14 0.5
```

`extends "Lo-fi Hip-Hop"` at the top starts from a genre that exists, so that you only write what is different.

## Settings
| Line | What it does |
| --- | --- |
| `velocity_scale`, `velocity_floor` | How hard notes are played, and how soft they may get |
| `velocity_variance`, `velocity_compress` | How different they are, and how much they are evened out |
| `accent_pattern` | How strong each beat is |
| `groove_velocity`, `groove_timing` | Strength and delay for each 16th |
| `swing_amount`, `swing_subdivision` | Swing. 2 swings the eighths, 4 the 16ths |
| `timing_humanize_sec`, `timing_offset_sec` | Random timing, and how late everything is |
| `quantize_grid_fraction` | Pulls notes onto the grid |
| `gate_ratio` | Below 1, notes are shorter |
| `thin_probability` | Leaves out some of the soft notes |
| `register_shift_semitones` | Higher or lower |
| `filter_cutoff_mult` | Brighter above 1, darker below |
| `detune_cents_delta`, `noise_mix_delta`, `wobble_amount` | Wear and wobble |
| `stereo_width_override` | How wide it is |
| `reverb ROOM WET DAMPING` | Or `reverb off` |
| `chorus RATE DEPTH WET` | Or `chorus off` |
| `delay TIME FEEDBACK WET` | Or `delay off` |
| `distortion DRIVE`, `distortion_family guitar` | Distortion, and for which instruments |

## All genres
They are sorted into families. The tempo is what is usual, not a rule.

<!-- list:genres -->
### Orchestral
| Genre | Usual tempo | |
| --- | --- | --- |
| Classical | 50 to 160 | Expressive human timing, legato phrasing, hall reverb. |
| Baroque | 70 to 140 | Terraced dynamics, crisp articulation and a church acoustic. |
| Romantic | 50 to 120 | Rubato, wide dynamic swells and a warm hall. |
| Film Score | 60 to 130 | Cinematic and wide: long phrases, big reverb and soft attacks. |
| Epic Orchestral | 80 to 140 | Trailer-style power: marcato strings, huge percussion and brass. |
| Medieval | 70 to 130 | Modal, drone-based and plain: lutes, flutes and hand drums. |
| March | 100 to 130 | Steady, accented two-beat for brass and snare. |
| Waltz | 80 to 180 | Gentle three-beat sway: a strong first beat then two light ones. |
| Lullaby | 50 to 90 | Soft, slow and rocking, with music-box tones. |

### Jazz & Blues
| Genre | Usual tempo | |
| --- | --- | --- |
| Jazz | 80 to 200 | Swung eighths, backbeat accents, loose human timing. |
| Blues | 60 to 120 | Loose 12-bar-style shuffle feel, warm light overdrive, relaxed tempo. |
| Swing | 120 to 200 | Big-band swing: a strong two-and-four and a walking bass. |
| Bebop | 180 to 300 | Fast, angular and heavily swung with loose small-combo timing. |
| Latin Jazz | 110 to 220 | Afro-Cuban straight eighths with jazz harmony and syncopation. |
| Smooth Jazz | 70 to 115 | Glossy, relaxed and polished, with warm electric keys. |

### Pop & Rock
| Genre | Usual tempo | |
| --- | --- | --- |
| Rock | 90 to 160 | Straight rhythm, punchy backbeat accents, driven guitars. |
| Pop | 95 to 130 | Clean, quantized, compressed and bright with a polished hall. |
| Punk | 160 to 200 | Fast, raw and tight: downstroke energy and little polish. |
| Pop Punk | 150 to 190 | Fast and bright with big choruses: driven but clean enough to sing over. |
| Hard Rock | 100 to 150 | Heavy riffs, big backbeat, a roomy amp sound. |
| Progressive Rock | 80 to 140 | Long-form, expressive and spacious, with rich keyboards and strings. |
| Grunge | 90 to 130 | Sludgy, loose and loud-quiet: fuzzy guitars and a slightly dragging beat. |
| Indie Rock | 100 to 150 | Jangly, a bit loose and lo-fi, with chorus and a roomy sound. |
| Shoegaze | 80 to 130 | Walls of reverb and chorus, washed-out and wide. |
| Post-Rock | 70 to 130 | Slow builds, delay-soaked clean guitars and wide dynamics. |
| Emo | 120 to 180 | Earnest, driving and slightly raw, with chorus-tinged guitars. |
| New Wave | 110 to 160 | Angular, dry and synthetic, with chorus and a tight pulse. |
| Surf Rock | 130 to 170 | Drenched spring reverb, tremolo-bright guitars and a galloping beat. |
| Psychedelic Rock | 90 to 140 | Swirling chorus, long delays and a loose, dreamy pulse. |
| Ballad | 55 to 90 | Slow, tender and sustained, with a lot of room. |

### Metal
| Genre | Usual tempo | |
| --- | --- | --- |
| Metal | 110 to 220 | Tight/mechanical timing, heavy distortion, tightened low end. |
| Power Metal | 150 to 200 | Fast, melodic and bright: galloping rhythm and soaring leads. |
| Thrash Metal | 170 to 230 | Very fast palm-muted chugging, aggressive and precise. |
| Death Metal | 160 to 240 | Brutal low tunings, blast-beat precision and heavy distortion. |
| Black Metal | 140 to 220 | Thin, icy tremolo guitars in a wash of cold reverb. |
| Doom Metal | 40 to 80 | Slow, massive and dragging: detuned weight and long decays. |
| Metalcore | 100 to 190 | Chugging breakdowns and melodic leads, tightly quantized. |

### Electronic
| Genre | Usual tempo | |
| --- | --- | --- |
| House | 118 to 130 | Quantized four-on-the-floor groove, bright low end, light shuffle. |
| Techno | 125 to 150 | Perfectly quantized, mechanical groove, driving and dark. |
| Drum & Bass | 160 to 180 | Fast tempo, sub-register bass, shuffled breakbeat feel. |
| Ambient | 50 to 90 | Sparse, slow, wide, and reverberant. |
| Trance | 128 to 145 | Uplifting, quantized, bright and wide, with slow filter movement. |
| Dubstep | 138 to 142 | Heavy sub-bass wobble, sparse/spacious percussion, slower half-time feel. |
| Hardcore | 160 to 200 | Very fast, perfectly mechanical, distorted electronic aggression. |
| Speedcore | 220 to 300 | Extreme tempo, hyper-mechanical quantization, maximal distortion. |
| UK Garage | 128 to 140 | Skippy shuffled two-step with a bouncy bass. |
| Breakbeat | 120 to 140 | Chopped, swung breaks with a lively, human-sounding kit. |
| Jungle | 160 to 180 | Frantic chopped breaks over a deep, rolling sub. |
| Electro | 110 to 135 | Robotic 808 grooves with vocoder-era synth stabs. |
| Synthwave | 80 to 118 | Neon retro: gated reverb, chorus-drenched pads and a pulsing bass. |
| Vaporwave | 60 to 90 | Slowed, washed-out and hazy, like a tape left in the sun. |
| Synthpop | 105 to 130 | Catchy, clean synth lines and a crisp drum machine. |
| Italo Disco | 115 to 130 | Arpeggiating bass, bright synths and a drum-machine four-on-the-floor. |
| Eurobeat | 150 to 170 | Relentless, bright and fast: octave-bouncing bass and screaming synth leads. |
| Future Bass | 140 to 160 | Wide, bright supersaw chords with swung, sidechain-like bounce. |
| Big Room EDM | 126 to 132 | Festival EDM: huge drops, compressed and very wide. |
| Psytrance | 140 to 150 | Driving rolling bass and twisting, hypnotic leads. |
| Happy Hardcore | 160 to 190 | Frantic, euphoric and bright: piano stabs over a pounding kick. |
| Industrial | 90 to 140 | Cold, mechanical and abrasive: distortion and metallic noise. |
| Downtempo | 60 to 100 | Slow, hazy and deep, for chilling out. |
| IDM / Glitch | 90 to 160 | Fractured, intricate rhythms with stuttering delays. |

### Japanese Pop & Game
| Genre | Usual tempo | |
| --- | --- | --- |
| Chiptune | 100 to 180 | Bright, quantized, dry 8-bit-style character. |
| Touhou | 140 to 200 | Bright, fast, driving fusion feel (melodic+rock elements). |
| J-Pop | 120 to 180 | Bright, tightly produced pop with busy melodic lines. |
| City Pop | 100 to 125 | Glossy 80s groove: slap bass, e-piano and chorus-soaked guitars. |
| Anime Rock | 150 to 200 | Fast, bright anime-opening rock: tight drums and soaring leads. |
| Vocaloid Pop | 140 to 190 | Fast, machine-tight electropop built around a synthetic voice. |
| 16-Bit | 100 to 180 | Console-era soundtrack: sampled-synth timbres with an echo-heavy mix. |

### Soul, Funk & R&B
| Genre | Usual tempo | |
| --- | --- | --- |
| Funk | 90 to 120 | Syncopated, dry, ghost-note-heavy groove that hits hard on beat one. |
| Soul | 70 to 120 | Deep pocket, warm organ and rhythm-section feel. |
| Motown | 100 to 130 | Tambourine-driven four-on-the-snare with a melodic bass. |
| Disco | 110 to 130 | Four on the floor, octave bass, strings and a shimmering hi-hat. |
| R&B | 60 to 100 | Smooth, laid-back and polished, with a late snare and a deep bass. |

### Latin & Caribbean
| Genre | Usual tempo | |
| --- | --- | --- |
| Reggae | 60 to 90 | Off-beat skank emphasis and a bass that drags behind the beat. |
| Bossa Nova | 100 to 150 | Gentle syncopation, soft dynamics, nylon-guitar-and-hand-percussion feel. |
| Salsa | 160 to 220 | Driving clave-based syncopation with brass and congas. |
| Samba | 90 to 110 | Busy sixteenth-note percussion with a lilting swing. |
| Tango | 100 to 140 | Sharp, dramatic accents and sudden pauses. |
| Flamenco | 90 to 200 | Fiery rasgueado and a tight compás with handclap accents. |
| Cumbia | 80 to 100 | A gentle, lopsided shuffle with güira-like percussion. |
| Bachata | 110 to 140 | Romantic, syncopated guitar with a bongo-and-güira bounce. |
| Dancehall | 85 to 105 | Sparse, bass-heavy digital riddims. |
| Reggaeton | 88 to 100 | The dembow beat: a kick on every beat and a syncopated snare. |

### Roots & Folk
| Genre | Usual tempo | |
| --- | --- | --- |
| Country | 90 to 140 | Easy train-beat rhythm, bright twang and a dry-ish room. |
| Bluegrass | 120 to 190 | Fast acoustic picking with offbeat mandolin chops. |
| Folk | 70 to 120 | Loose, warm and human: acoustic instruments in a small room. |
| Celtic | 90 to 170 | Lilting dance rhythms with fiddle, whistle and pipes. |
| Gospel | 70 to 130 | Swung, soulful backbeat with organ and a big room. |
| Ska | 150 to 200 | Upbeat skank with a walking bass and punchy horns. |
| Rockabilly | 120 to 200 | Shuffling slapback groove with an upright bass. |
| Polka | 110 to 150 | Bouncy oom-pah two-beat with accordion. |

### Hip-Hop
| Genre | Usual tempo | |
| --- | --- | --- |
| Hip-Hop | 80 to 100 | Boom-bap: swung sixteenths, a heavy kick and a slightly lazy snare. |
| Trap | 130 to 170 | Half-time feel, rolling hi-hats and a booming 808 bass. |
| Lo-fi Hip-Hop | 70 to 90 | Dusty, dull and wobbly: swung, loose and warm. |

### World
| Genre | Usual tempo | |
| --- | --- | --- |
| Bollywood | 90 to 150 | Lush strings and sitar over lively dholak rhythm. |
| Afrobeat | 100 to 130 | Interlocking polyrhythms, a repeating bass vamp and horn riffs. |

<!-- /list -->

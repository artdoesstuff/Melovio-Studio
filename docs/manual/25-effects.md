# All effects
group: Music
about: Every effect of the mixer, with all its knobs.

## How to read this
The number in brackets is where the knob stands at first, and after it come the lowest and the highest value. Add effects on the **Mix** tab.

"Tempo (0 = song)" follows the tempo of the song as long as it is 0.

<!-- list:effects -->
## Level
| Effect | What it is good for | Knobs |
| --- | --- | --- |
| **Utility** | Changes volume and side, makes a track mono, and fixes a wave that is upside down | Gain dB (0, -24 to 24), Pan (0, -1 to 1), Mono (off), Invert left (off), Invert right (off), Remove DC (off) |
| **Compressor** | Makes loud moments quieter, so that a track stays even | Threshold dB (-18, -60 to 0), Ratio (4, 1 to 20), Attack ms (10, 0.5 to 200), Release ms (100, 10 to 2000), Makeup dB (0, -6 to 24), Mix (1, 0 to 1) |
| **Limiter** | Lets nothing get louder than the ceiling. For the end of the master | Ceiling dB (-1, -12 to 0), Drive dB (0, 0 to 18), Release ms (80, 10 to 500) |
| **Gate** | Closes when it gets quiet, to hide noise between the notes | Threshold dB (-45, -80 to 0), Range dB (-60, -96 to 0), Attack ms (2, 0.5 to 100), Release ms (120, 10 to 2000) |
| **Multiband Comp** | Three compressors, for deep, middle and high sounds. Good on a whole mix | Low split Hz (120, 40 to 600), High split Hz (2500, 800 to 10000), Low threshold (-20, -60 to 0), Mid threshold (-20, -60 to 0), High threshold (-20, -60 to 0), Mix (1, 0 to 1) |
| **Transient Shaper** | More or less of the hit at the start of a sound. Good for drums | Attack dB (6, -18 to 18), Sustain dB (0, -18 to 18), Speed ms (20, 2 to 100), Mix (1, 0 to 1), Output dB (0, -18 to 12) |
| **Soft Limiter** | Rounds off peaks gently | Ceiling (0.92, 0.05 to 1) |

## Tone
| Effect | What it is good for | Knobs |
| --- | --- | --- |
| **Parametric EQ** | Takes away or adds deep, middle and high sounds. Start here when two tracks fight | High pass Hz (20 = off) (40, 20 to 1000), Low dB (0, -18 to 18), Mid Hz (1000, 60 to 12000), Mid dB (0, -18 to 18), Mid Q (1, 0.2 to 12), High dB (0, -18 to 18), Low shelf Hz (120, 40 to 500), High shelf Hz (8000, 2000 to 14000), Low pass Hz (20000 = off) (20000, 200 to 20000) |
| **Saturator** | Adds overtones, from warm to broken | Mode: Soft / Tube / Tape / Hard / Fold / Asym, Drive dB (8, 0 to 36), Bias (0, -1 to 1), Mix (0.7, 0 to 1), Output dB (0, -24 to 12) |
| **Bitcrusher** | Sounds like an old game console or a bad line | Bits (8, 2 to 16), Downsample (2, 1 to 32), Mix (0.8, 0 to 1) |
| **De-Esser** | Softens sharp s sounds of a voice | Amount dB (8, 0 to 24), Frequency Hz (5000, 2000 to 12000), Threshold dB (-12, -48 to 0), Attack ms (1, 0.1 to 20), Release ms (40, 5 to 300), Listen (off) |

## Tempo
| Effect | What it is good for | Knobs |
| --- | --- | --- |
| **Pump** | Ducks with every beat, without another track. Typical of house and EDM | Tempo (0 = song) (0, 0 to 300), Depth (0.7, 0 to 1), Release ms (220, 20 to 1000), Shape (1.6, 0.3 to 4) |
| **Tempo Duck** | Ducks in time with the song, with exact steps | Tempo (0 = song) (0, 0 to 300), Every (beats) (1, 0.0625 to 4), Offset (beats) (0, 0 to 4), Depth dB (14, 0 to 48), Attack ms (4, 0.5 to 100), Hold ms (15, 0 to 300), Release ms (180, 5 to 1000), Curve (1.5, 0.25 to 4), Mix (1, 0 to 1) |
| **Tempo Mod** | Filter, volume or side that move in time with the song | Mode: Tremolo / Auto pan / Filter (low pass) / Filter (band pass) / Gate, Wave: Sine / Triangle / Saw up / Saw down / Square, Tempo (0 = song) (0, 0 to 300), Every (beats) (0.5, 0.0625 to 8), Depth (0.65, 0 to 1), Phase (0, 0 to 1), Stereo spread (0, 0 to 0.5), Cutoff Hz (600, 40 to 12000), Sweep Hz (2400, 50 to 12000), Resonance (2, 0.3 to 12), Gate length (0.5, 0.05 to 0.95), Mix (1, 0 to 1) |
| **Tempo Delay** | Echoes that fit the beat. Lengths are in beats | Tempo (0 = song) (0, 0 to 300), Left (beats) (0.75, 0.0625 to 4), Right (beats) (0.5, 0.0625 to 4), Feedback (0.38, 0 to 0.92), Damping Hz (5500, 500 to 18000), Ping pong (on), Mix (0.28, 0 to 1) |

## Movement
| Effect | What it is good for | Knobs |
| --- | --- | --- |
| **Tremolo** | Moves the volume up and down | Rate Hz (5, 0.1 to 20), Depth (0.5, 0 to 1), Stereo phase (90, 0 to 360) |
| **Auto Pan** | Moves the sound from side to side | Rate Hz (0.5, 0.05 to 10), Depth (0.8, 0 to 1) |
| **Stereo Chorus** | Sounds like several instruments at once. Makes pads and guitars wide | Rate Hz (0.6, 0.05 to 6), Depth ms (2.5, 0.1 to 10), Delay ms (14, 2 to 40), Spread (1, 0 to 1), Mix (0.45, 0 to 1) |

## Space
| Effect | What it is good for | Knobs |
| --- | --- | --- |
| **Stereo Delay** | Echoes, in milliseconds | Time ms (320, 10 to 2000), Feedback (0.38, 0 to 0.92), Ping pong (on), High cut Hz (6000, 500 to 18000), Mix (0.3, 0 to 1) |
| **Stereo Imager** | Wider or narrower, with the bass kept in the middle | Width (1, 0 to 2), Mid dB (0, -24 to 24), Side dB (0, -24 to 24), Mono below Hz (120, 0 to 500), Balance (0, -1 to 1) |
| **Reverb** | The smooth reverb for nearly everything | Decay s (2.2, 0.1 to 15), Predelay ms (15, 0 to 150), Size (1, 0.4 to 2.5), Damping Hz (6000, 500 to 18000), Low cut Hz (80, 0 to 500), Mix (0.28, 0 to 1) |
| **Convolution Reverb** | The echo of a real room. You can load a recorded one of your own | Room: Room / Chamber / Hall / Cathedral / Plate, Predelay ms (10, 0 to 150), Mix (0.3, 0 to 1) |
| **Shimmer Reverb** | A reverb that rises by an octave. For dreamy pads | Shimmer (0.5, 0 to 1), Octaves (1, -1 to 2), Decay s (5, 0.3 to 20), Size (1.5, 0.4 to 2.5), Predelay ms (25, 0 to 150), Damping Hz (7000, 500 to 18000), Tone Hz (6500, 500 to 18000), Low cut Hz (150, 0 to 500), Width (1, 0 to 1), Mix (0.35, 0 to 1) |
| **Room** | A small, simple room. The one that composed songs use | Size (0.5, 0 to 0.98), Mix (0.2, 0 to 1), Damping (0.5, 0 to 1) |

## Character
| Effect | What it is good for | Knobs |
| --- | --- | --- |
| **Tape** | Wobble, hiss and warmth of a tape recorder | Wow cents (7, 0 to 60), Flutter cents (2.5, 0 to 30), Drive dB (8, 0 to 24), Bump dB (1.5, 0 to 6), Tone Hz (11000, 1500 to 20000), Hiss dB (-62, -90 to -30), Dropouts (0, 0 to 1), Mix (1, 0 to 1), Output dB (0, -18 to 12) |
| **Vinyl** | Crackle and wobble of a record | Crackle (0.4, 0 to 1), Pops (0.3, 0 to 1), Scratch (0, 0 to 1), Noise dB (-54, -90 to -30), Rumble dB (-60, -90 to -30), Warp cents (4, 0 to 40), Drive dB (4, 0 to 18), Low cut Hz (40, 10 to 400), Tone Hz (9000, 1500 to 20000), Width (0.7, 0 to 1), RPM: 33 / 45 / 78, Mix (1, 0 to 1), Output dB (0, -18 to 12) |

<!-- /list -->

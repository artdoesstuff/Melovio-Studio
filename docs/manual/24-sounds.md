# All sounds
group: Music
about: Every sound effect by name, and every emoji that makes a sound.

## Names
Use these names in a score, as in `sfx boom : "cinematic_impact" at=4`, or after `extends` in a sound effect file. Listen to them on the **Sound** tab.

<!-- list:sounds -->
## Risers & Sweeps
| Name | What it is |
| --- | --- |
| `noise_riser` | White noise through a low-pass whose cutoff sweeps up exponentially while the level swells; the classic build-up. |
| `tonal_riser` | A supersaw-style stack plus its fifth glides upward through an opening low-pass; a pitched build. |
| `pitch_riser` | A single triangle voice with a growing FM shimmer (a sine modulator) whose pitch rises exponentially across a wide range. |
| `reverse_riser` | A noise burst with a long reverb tail, reversed: the tail swells into a sudden stop. |
| `filter_sweep` | A detuned saw stack through a resonant low-pass that opens and then closes again. |
| `resonance_sweep` | Noise through a very narrow band-pass that sweeps upward; a whistling, vocal resonance. |
| `pitch_dive` | A sine and saw voice that falls exponentially from a high note to a low one with a little drive. |
| `downlifter` | Noise and a saw voice fall together: both the cutoff and the pitch sink while the level fades. |
| `noise_fall` | A short fall of pink noise: the cutoff drops quickly through the spectrum. |
| `transition_sweep` | A band-passed noise sweep and a rising sine glide meet in a reverberant tail: a whoosh for scene changes. |
| `harmonic_riser` | A fixed-pitch harmonic series whose upper partials fade in over time: the spectrum brightens without the pitch moving. |
| `detuned_riser` | Seven saws that start in tune and spread apart by tens of cents as the pitch climbs: a thickening, unstable rise. |
| `formant_sweep` | A voiced formant source rises in pitch while its vowel travels from 'a' towards 'u' and the formants lift. |
| `bandpass_sweep` | A low saw drone through a medium-Q band-pass sweeping up: the harmonics pass through the band one by one. |
| `staircase_riser` | A saw that climbs in equal pitch steps under an opening filter, each step re-gated for a stepped feel. |
| `tension_swell` | A dissonant cluster of additive partials with slow beating swells to a peak and drops away. |

## Impacts & Transitions
| Name | What it is |
| --- | --- |
| `cinematic_impact` | A deep slam with real weight: the ground giving way, a hard contact, and air and dust rolling off into a big space. The standard trailer hit. |
| `sub_drop` | A pure sine falling from a low note to sub-bass with a gentle saturation; weight without any noise. |
| `reverse_impact` | A full cinematic hit rendered forwards and then reversed: the tail swells and the hit lands at the very end. |
| `reverse_swell` | A chord pad and bright noise built from a decaying reverb tail reversed; slow and tonal rather than a hit. |
| `transition_hit` | A short mid-focused whoosh-and-thump: band-passed noise and a falling saw, tuned for scene cuts. |
| `noise_burst` | A very short burst of high-passed white noise with an instant attack: a hit with no body. |
| `bass_impact` | A punchy kick-like hit: a fast sine dive with a saturated saw layer and a tight noise click. |
| `tail_out` | A tiny click that excites a long, darkening reverb tail: mostly tail, for ending a section. |
| `transition_decay` | A filtered saw-chord stab whose cutoff closes while echoes repeat and fade: a decaying hand-off between sections. |
| `layered_impact` | Separate layers (contact, body, metal, ground and the air afterwards) so each part of the hit can be balanced on its own. |
| `metallic_impact` | A big sheet of metal struck hard: a dense, uneven clang over a low thud, with a long gong-like ring. |
| `orchestral_style_synthetic_hit` | A full orchestra stab: brass on the chosen chord, strings on top, timpani and bass drum below, and a cymbal ringing over it. |
| `granular_impact` | Something heavy bursting apart: a dense spray of fragments that thins out to a few last pieces, over a low thump. |
| `dissonant_impact` | A tritone-and-semitone stack of saws with FM noise, driven hard, then a reverb decay: an unsettling hit. |
| `low_boom` | A very low, slowly decaying sine with a slight pitch drop and soft clipping, band-limited to the bottom octaves. |
| `upsweep_impact` | Air and a deep resonance rushing up to the exact moment a heavy hit lands: the build and the impact in one effect. |

## Glitch & Digital
| Name | What it is |
| --- | --- |
| `bitcrushed_burst` | A noise-and-saw burst quantised to a few bits with sample-and-hold decimation, decaying quickly. |
| `digital_stutter` | A held saw tone whose buffer keeps jumping back and repeating in short slices (about 70 ms by default; the rate parameter sets the slice length). |
| `buffer_repeat` | A bright pluck arpeggio whose buffer is grabbed on beat-length slices and repeated, in time with the tempo. |
| `granular_glitch` | Tiny 5-20 ms grains of a tone, scattered in pitch and position at high density: a shattered sound. |
| `digital_dropout` | A steady tone riddled with random holes of 5-60 ms, like a failing digital stream. |
| `aliased_sweep` | A square wave sweeping upward while sample-and-hold decimation grows, so the sweep folds back on itself with metallic aliasing. |
| `glitch_fill` | Short random-pitched square blips at scattered times: a fast digital fill for gaps. |
| `rhythmic_glitch` | A crushed tone and noise gated by a tempo-locked 16-step pattern chosen from the seed. |
| `micro_stutter` | A gliding saw repeated in 4-10 ms slices: the repetition turns into a buzzing pitched tone. |
| `glitch_tail` | A short blip followed by a feedback echo that is crushed and stuttered as it decays. |
| `digital_fragmentation` | A saw chord whose spectrum is progressively deleted bin by bin until only fragments remain. |
| `sample_rate_degradation` | A clean chord whose sample-rate falls steadily from full to a coarse 1/40: the sound turns into aliasing. |
| `randomized_retrigger` | A pitched tone retriggered at jittered intervals with a different random pitch on each repeat. |
| `buffer_freeze` | A bright arpeggio that suddenly sticks: the last 70 ms are looped for the rest of the effect. |
| `spectral_glitch` | A noisy tone whose phases are scrambled in pulses: the sound smears into noise and snaps back. |
| `broken_signal_burst` | Harsh: rectified, crushed noise and a square with dropouts, as if a transmission were failing. |

## Textures & Atmospheres
| Name | What it is |
| --- | --- |
| `noise_bed` | Pink noise through a low-pass that drifts slowly; a plain, steady bed of sound. |
| `air_texture` | High-passed white noise with a faint breathing movement: just the top of the spectrum. |
| `metallic_drone` | A stack of band-limited squares at inharmonic ratios, slowly sweeping filter: a bell-metal hum. |
| `dissonant_drone` | Semitone and tritone partials with a slow tremolo: a sustained unease. |
| `harmonic_shimmer` | High partials of a fifth-and-octave chord with a gentle tremolo and echo: glassy and bright. |
| `swirling_texture` | Noise through a moving band-pass and a drifting comb filter, rendered with decorrelated channels: a slow phasing swirl. |
| `granular_cloud` | A dense cloud of 80-200 ms bell grains scattered in pitch and position. |
| `frozen_texture` | A chord that is spectrally frozen early on: the same spectrum is held with randomised phase for the whole effect. |
| `spectral_wash` | A rich chord whose phases are re-randomised in every analysis frame: the pitches survive but turn into a smeared, ghostly wash. |
| `inharmonic_texture` | Struck inharmonic modes retriggered every second or so with random velocities: ringing metal, constantly renewed. |
| `evolving_noise` | Noise whose band-pass centre wanders on a smooth random modulator while a slow tremolo moves its level: it never settles. |
| `detuned_atmosphere` | Two groups of detuned saws a fifth apart through a dark low-pass: a wide, warm pad. |
| `resonant_ambience` | Noise rings through parallel comb resonators tuned to a chord, then a long reverb: the hum of a resonant room. |
| `pulsating_drone` | A low saw-and-sine drone amplitude-pulsed in time with the tempo (quarter notes by default). |
| `static_wash` | Dense crackle (dust) layered over blue-noise hiss: a radio-static carpet. |
| `harmonic_haze` | Low, many-partialled additive tones softened by a dark filter and echo: warm haze with no sharp edges. |

## Bass FX
| Name | What it is |
| --- | --- |
| `wobble_bass_stab` | A saw-and-sub stab through a high-Q low-pass modulated by a tempo-synced LFO: the dubstep wobble in one hit. |
| `fm_bass_stab` | A sine carrier phase-modulated by a sine at its own frequency, with a modulation index that decays from bright to pure: a hard, glassy stab. |
| `reese_style_sweep` | Two detuned saws drifting against each other through a slowly sweeping low-pass: the beating, phasing bass of drum and bass. |
| `bass_drop` | A falling sine with a growling saw layer whose filter closes behind it, then driven: the drop after a build. |
| `distorted_bass_burst` | A static-pitch saw hard-clipped and high-passed slightly: a short, aggressive, fuzzy blast. |
| `formant_bass_sweep` | A low voiced formant source whose vowel slowly sweeps a to u: the bass seems to open and close its mouth. |
| `resonant_bass_stab` | A saw through a resonant low-pass with a fast-decaying filter envelope: the squelchy, acid-style stab. |
| `rhythmic_bass_pulse` | A saw-and-sub bass pulsing in time: each beat division gets a short filter-and-level envelope. |
| `pitch_sliding_bass` | An 808-style bass: a saturated sine that holds, glides up an interval and rings out. |
| `sub_bass_swell` | A sine and a quiet second harmonic that swell in and out slowly; nothing above the bass. |
| `talking_bass_burst` | A low voiced formant source that jumps between vowels in quick steps, driven: a bass that seems to speak. |
| `metallic_bass_hit` | Low-pitched inharmonic metal modes with a sub sine under them: a clanging bass hit. |
| `growl_sweep` | A saw phase-modulated by a sine an octave below it, wavefolded, then swept: a moving, vocal growl. |
| `bass_stutter` | A sustained bass note chopped by a tempo-locked gate and repeating slices. |
| `inharmonic_bass_hit` | A sine carrier modulated at a non-integer ratio (1.414) with a decaying index and a sub under it: dense, inharmonic and low. |
| `bass_tail` | A decaying bass note with a darkening feedback echo and a small reverb tail: a bass note that fades into the room. |

## Ear Candy & Ornaments
| Name | What it is |
| --- | --- |
| `sparkle` | A scatter of very high, short glass-mode pings at random times and velocities. |
| `shimmer_burst` | A short bloom of high additive partials with fast tremolo and a reverb tail: a brief wash of glitter. |
| `bell_cascade` | A fast, dense run of struck bells that alternates left and right while stepping down the chosen scale; the notes pile into one long shared ring. |
| `pitch_bent_chime` | A chime built from sine partials at bell ratios whose pitch bends down after the strike. |
| `reverse_sparkle` | Glass pings with a long reverb tail, reversed: the glitter builds up and cuts off. |
| `metallic_ping` | A single high, bright strike of inharmonic metal modes with a very short decay. |
| `glissando_flourish` | A fast harp-like run of plucked strings sweeping up the chosen scale. |
| `microtonal_twinkle` | Quarter-tone-spaced glass pings in random order: the pitches sit between the keys. |
| `digital_chime` | Two-operator FM bell (modulator at ratio 3.5, index falling towards zero) with an echo: a clean, electric chime. |
| `glass_shimmer` | A slowly swelling stack of slightly stretched (inharmonic) high partials with tremolo and reverb: a glassy bloom. |
| `arpeggiated_flourish` | A quick arpeggio of the chosen chord over several octaves, plucked and slightly detuned. |
| `falling_chimes` | Glass-like chimes stepping down the scale with widening gaps and a soft echo: a slow, sparse fall. |
| `rising_chimes` | Bell hits climbing the scale with shrinking gaps: the mirror image of Falling Chimes. |
| `randomized_pluck_cloud` | Many plucked strings at random times and random notes of the chosen scale, panned across the field. |
| `harmonic_droplets` | Short, round plinks whose pitches follow the harmonic series, like water drops of different sizes. |
| `tiny_impact_cluster` | A burst of micro-hits: small bits of wood, stone and plastic rattling down in a short accelerating cluster. |

## Vocal Production FX
| Name | What it is |
| --- | --- |
| `synthetic_breath` | One short breath out of a mouth that is nearly closed: air over the lips and teeth, uneven the way real breath is. |
| `breathy_noise_swell` | A whispered vowel that opens from 'u' to 'a' while its level swells, then cuts: a breath that builds. |
| `vocal_like_riser` | A voiced formant tone rising two octaves with the vowel opening from 'u' to 'a' and a growing breath component. |
| `formant_transition` | A steady voiced tone whose vowel glides a -> i -> u: movement without any change of pitch. |
| `whispery_texture` | A long whispered texture whose formants wander between vowels at random: breath without words. |
| `vocal_chop_burst` | Short voiced vowel bursts in a rhythmic pattern, each with a different vowel: a synthetic chopped-vocal figure. |
| `stuttered_vocal_like_texture` | A sustained vowel tone whose buffer is repeated in 50-90 ms slices: a stuck, stammering voice. |
| `synthetic_inhale` | A breath drawn in: air rushing past the teeth, rising as the lungs fill, and cut off by a small catch in the throat. |
| `synthetic_exhale` | A breath let go: a quick start, then a long, uneven stream of air that sinks as the lungs empty. |
| `formant_glitch` | A voiced formant tone with random vowel jumps, bit reduction and dropouts: a broken speech-synthesis fragment. |
| `vowel_sweep` | A voiced tone that glides up through all five vowels and back, with a slight pitch lift in the middle. |
| `vocal_like_impact` | A low 'oh' that drops in pitch with a noise breath on the attack and a reverb tail: a hit with a human-ish body. |
| `breath_rhythm` | Someone breathing on every beat division, in and out in turn, each breath a little different: a rhythmic panting texture. |
| `pitch_granulated_vocal_like_texture` | Tiny grains of a sung vowel tone scattered across pitch and position: a shimmering, choir-like granular cloud. |
| `synthetic_gasp` | A sharp intake of breath: air rushing in through an open mouth, with a trace of voice in it and a catch at the end. |
| `vocal_texture_tail` | A short voiced 'ah' that dissolves into a long whispered, reverberant tail. |

## Rhythmic FX
| Name | What it is |
| --- | --- |
| `gated_noise` | White noise chopped by a tempo-locked 16-step pattern chosen from the seed. |
| `rhythmic_sweep` | A band-passed noise sweep rising across the effect and gated on every step: a build that ticks in time. |
| `stutter_fill` | Snare-like noise-and-tone hits at accelerating intervals with rising pitch: a fill into the next bar. |
| `syncopated_glitch` | A crushed pulse tone gated in a 3+3+2 syncopation with swing: the pattern is fixed, only the sound is random. |
| `rhythmic_noise_roll` | A noise roll whose rate rises exponentially from 4 to 40 hits per second while the filter opens. |
| `pulse_burst` | Square blips at the chosen step length, each with a fast decay and the pitch stepping up every other pulse. |
| `rhythmic_filter_chop` | A saw chord whose low-pass is switched between two cutoffs by a square LFO locked to the tempo: a hard, stepped filter figure. |
| `retriggered_impact` | A low tonal hit retriggered at shrinking intervals while its pitch falls: the impact stutters into silence. |
| `accelerating_pulses` | Sine blips whose rate rises from 3 to 24 per second: the pulse train speeds up until it becomes a tone-like roll. |
| `decelerating_pulses` | Sine blips slowing from 24 to 3 per second while the level fades: a pulse train winding down. |
| `rhythmic_static` | Crackle and hiss gated by a tempo-locked pattern: static that grooves. |
| `beat_synced_tremolo_burst` | A bright saw chord chopped by a full-depth tremolo locked to the tempo, with a swell-and-cut envelope. |
| `polyrhythmic_texture` | Three pings looping over the same bar in 3, 4 and 5 steps: the pulses drift against each other. |
| `rhythmic_riser` | A noise-and-tone riser gated by an accelerating pulse train: a build whose chop rate rises from 4 to 36 per second. |
| `rhythmic_downlifter` | The riser's mirror: chops slow from 36 to 4 per second while the filter and pitch fall. |
| `broken_beat_texture` | Noise ticks and dusty clicks on a hashed, swung pattern with irregular gaps: a loop that never quite repeats. |

## Synthetic Percussion & Cymbals
| Name | What it is |
| --- | --- |
| `synthetic_crash` | Six inharmonic square oscillators plus high-passed noise with a fast burst and a long exponential decay: an analogue-style crash. |
| `noise_cymbal` | Only high-passed and band-limited noise with an exponential decay: a wideband, un-pitched cymbal. |
| `reverse_cymbal` | A cymbal wash with a long decay rendered backwards: it swells and cuts off right on the beat. |
| `metallic_wash` | Dozens of inharmonic metal-mode strikes scattered over a few seconds: a shimmering, bell-metal wash. |
| `synthetic_snare_fill` | Eight snare-like hits (band-passed noise over a pitched triangle tone) at accelerating gaps with rising pitch: a fill. |
| `noise_snare_roll` | High-passed noise rolling at 10 to 50 hits per second with a steadily rising level: a classic snare-roll build. |
| `electronic_tom_flourish` | Four sine toms stepping down in pitch, each with its own pitch dive: a quick electronic tom run. |
| `synthetic_kick_impact` | A sine that dives from 160 Hz towards a low note set by the pitch parameter in the first tens of milliseconds, with a click and light saturation. |
| `clap_burst` | Four closely spaced band-passed noise bursts followed by a short room tail: a synthetic hand-clap. |
| `metallic_percussion_hit` | A short inharmonic strike (high metal modes plus a noise click): a bell-metal tick with no sustain. |
| `percussive_click_cluster` | A dense, jittered cloud of very short high-passed noise clicks: a crackling percussive texture. |
| `synthetic_shaker_roll` | High noise pulsed at 8 to 24 per second with short decays; the level rises then drops away: a shaker roll. |
| `percussion_reverse_swell` | A metallic strike and a noise burst with a reverb tail, reversed: percussion that builds up into the beat. |
| `resonant_percussion_tail` | A woody knock that excites a comb resonator and a feedback echo: the ring is longer than the strike. |

## Experimental & Extreme
| Name | What it is |
| --- | --- |
| `chaotic_fm_burst` | A carrier whose pitch is driven by a Lorenz attractor running at audio-ish speed: a burst of unpredictable, bounded FM. |
| `unstable_oscillator_texture` | A saw whose pitch is steered by a logistic map in its chaotic regime and smoothed: a wandering, never-repeating drone. |
| `inharmonic_cluster` | A dense cluster of strongly stretched partials (inharmonicity 0.05) on closely spaced notes: bell-like but unpitched. |
| `nonlinear_pitch_sweep` | A sine-FM voice whose pitch follows an irregular multi-segment curve: slow, a lurch upward, then a fast final climb. |
| `fractal_like_noise_texture` | Six octave-spaced noise bands. Each band's centre wanders on smooth random movement and its level swells sinusoidally, both at rates that double per octave: self-similar, 1/f-ish motion. |
| `chaotic_modulation_swell` | A saw swells while a Lorenz attractor bends its pitch and level more and more strongly. |
| `frequency_folded_burst` | A sine swept upward and wavefolded with an increasing fold amount: the harmonics fold back on themselves into a harsh, bright burst. |
| `spectral_disintegration` | A rich saw chord whose spectrum is erased bin by bin while high frequencies fade first: the sound crumbles to nothing. |
| `unstable_resonator` | Noise driving a feedback comb (gain 0.80 to 0.94, set by intensity) whose tuning wanders on random steps: a ringing resonance that keeps re-tuning itself. |
| `attractor_like_modulation_texture` | The output of a Henon map, smoothed, is the sound itself: a rough, quasi-periodic texture that sits between noise and tone. |
| `glissando_cluster` | Eight sine voices glide in different directions from a tight cluster to a wide spread: a sheet of crossing glissandi. |
| `deterministic_noise_sculpture` | Noise cut by a 64-step hashed gate and rectified, then filtered through stepped band-pass frequencies: a hard-edged, repeatable noise object. |
| `extreme_formant_distortion` | A voiced formant source with its formants shifted by up to an octave, jumping between vowels and wavefolded: a mangled, speech-like scream. |
| `tonal_fragmentation` | A chord broken into pieces by random dropouts, short repeated slices and light bit reduction: a tonal sound in shards. |
| `microtonal_cluster` | Five sines a quarter-tone apart beat against each other slowly; the cluster shimmers without resolving to a pitch. |
| `feedback_like_synthetic_swell` | Noise through a high-feedback comb whose tuning rises while a drive stage keeps the level bounded: a howl that swells without ever running away. |

## Musical Motion & Tonal FX
| Name | What it is |
| --- | --- |
| `chord_swell` | The chosen chord on additive saw-like partials swells in under an opening low-pass and fades into a short tail. |
| `chord_fall` | The chosen chord drops an octave in pitch while the filter closes and the level decays. |
| `harmonic_transition` | One chord cross-fades into a second chord built on another degree of the chosen scale. |
| `tonal_riser_cluster` | One glissando voice per chord tone, each starting a different distance below its target: the cluster converges onto the chord as it rises. |
| `arpeggio_rise` | Plucked notes climbing the chosen scale, evenly spaced across the effect and ringing into each other. |
| `arpeggio_fall` | Plucked notes stepping down the chosen scale: the mirror image of Arpeggio Rise. |
| `pitch_staircase` | A soft triangle tone that climbs the chosen scale one degree at a time, each step re-gated with a short envelope. |
| `octave_sweep` | A saw glides up two octaves while a second saw an octave above fades in: the sweep seems to double. |
| `harmonic_glissando` | An additive voice sliding up a fifth-and-octave interval while its upper partials grow stronger. |
| `dissonance_to_consonance_sweep` | Chord tones start crowded within a few semitones of each other and glide apart onto the chosen chord: tension resolving. |
| `tonal_reverse_swell` | A chord stab with a long reverb, reversed: the chord appears to be sucked in and lands on its attack. |
| `tension_cluster` | A static semitone cluster of saws with slow beating and a gentle tremolo: sustained tension that never moves. |
| `resolved_shimmer` | High shimmering partials begin as a dissonant cluster and cross-fade into the chosen chord, then ring out: shimmer that resolves. |
| `detuned_chord_bloom` | Detuned saw voices on every chord tone: the detune starts wide and settles while the filter opens, so the chord blooms into focus. |
| `pitch_spiral` | A sine voice swirling up and down around a centre pitch with a growing swing and a rising centre: a spiralling motion. |
| `harmonic_drop` | A chord's pitch collapses two octaves while its upper partials die away first, leaving a low thud: a harmonic drop-off. |

## Reverses, Tails & Transitions
| Name | What it is |
| --- | --- |
| `reverse_pluck` | A plucked string note with a reverb tail, reversed: the string seems to grow out of silence into the pick. |
| `reverse_bell` | A struck bell and its reverb, reversed: the ring swells up to the strike. |
| `reverse_noise_burst` | A short band-passed noise burst with a long reverb tail, reversed: a hiss that swells and stops dead. |
| `reverse_chord` | A plucked chord and its tail reversed: a tonal swell that ends on the chord's attack. |
| `reverse_bass_swell` | A decaying bass note, reversed: a low swell that builds into a sudden stop. |
| `reverse_percussion_flourish` | A quick tom-and-snare run with its tail, reversed: the hits arrive in reverse order and swell. |
| `reverb_like_synthetic_tail` | A tiny noise click feeding a damped synthetic reverb with a long decay and a slow echo: the tail on its own. |
| `infinite_rise_illusion` | A Shepard-style stack: five saw layers an octave apart each glide up an octave under a bell-shaped level window over the whole 5-octave span, so the pitch seems to rise forever. |
| `tail_swell` | A short chord pluck flooded with reverb whose tail then swells in level: the wash comes up after the note has gone. |
| `tail_suction` | A falling, darkening noise-and-sine pull whose level rises towards the end and then vanishes: a sound drawn into a drain. |
| `transition_vacuum` | A dull low-passed hiss collapses to near-silence while a muffled thud lands at the end: the room empties before the next section. |
| `spectral_fade` | A bright, dense chord whose highs are removed progressively by a spectral tilt while a long tail rings: the colour drains out of the sound. |
| `pitch_reversed_illusion` | A note whose pitch falls as it decays, reversed: it swells upward in pitch and level and ends on the attack. |
| `decaying_shimmer` | A bright shimmer whose partials fade from the top down while repeats echo and darken: glitter dying out. |
| `reverse_glitch_cascade` | A chord run through bit reduction, dropouts and repeated slices, reversed: the fragments climb in on themselves. |
| `transition_sweep_down` | A falling band-pass noise sweep and a falling sine, trailed by a darkening echo: the outgoing counterpart to a riser. |

## Nature & Weather
| Name | What it is |
| --- | --- |
| `light_rain` | Soft, sparse drops over a faint hiss of fine rain: steady and calm. |
| `heavy_rain` | Dense downpour: thousands of drops, a body of pink noise and a low rumble beneath. |
| `rain_on_roof` | Rain heard from inside: the drops turn into small hollow taps over a dull wash. |
| `distant_thunder` | A long, low roll of thunder far away: no crack, just a swelling rumble and a big room. |
| `thunderclap` | A close strike: a sharp crack, a heavy body of rumble and the long rolling decay behind it. |
| `gentle_wind` | A slow breath of wind: filtered noise whose pitch drifts up and down by itself. |
| `howling_wind` | A thin, wailing wind: narrow resonances sliding up and down over a rushing bed. |
| `wind_gust` | A single gust rising out of calm and dying away: the filter opens and closes with the level. |
| `ocean_waves` | Slow surf: two out-of-step swells of filtered noise, with foam hissing on each crest. |
| `stream` | A shallow brook: a stream of tiny bubbling resonances over a smooth, bright flow. |
| `waterfall` | A broad, constant roar of falling water with a heavy low end and a bright mist on top. |
| `fire_crackle` | A campfire: irregular pops and snaps over a soft, low roar of flame. |
| `bird_chirps` | A handful of small birds: quick rising and falling chirps scattered through time at different pitches. |
| `dawn_chorus` | A thick morning chorus: many birds at once, near and far, in a light outdoor reverb. |
| `crickets` | Night crickets: short trains of very high-pitched pulses, repeating at slightly different speeds. |
| `frogs` | A small pond at night: a few frogs croaking in short, throaty trains at different pitches. |
| `rustling_leaves` | A canopy moving in the breeze: soft bursts of dry, high noise that come and go. |

## Sci-Fi & Tech
| Name | What it is |
| --- | --- |
| `laser_shot` | A classic blaster: a bright saw that dives down in pitch, with a sharp click at the start. |
| `laser_burst` | Rapid-fire blasts: a quick run of short laser shots at slightly different pitches. |
| `plasma_blast` | A heavy energy bolt: a buzzing, ring-modulated saw falls into a thick sub boom with a crackling tail. |
| `force_field` | A shield humming around you: layered detuned tones with a slow pulse and a faint electric shimmer. |
| `teleport` | A rising chirp-and-sparkle that cuts out, followed by a short whoosh as you arrive. |
| `warp_drive` | Spooling up to light speed: a climbing whine, a widening noise roar and a comb-filtered rush. |
| `reactor_hum` | A power core at idle: a deep, throbbing drone with slowly shifting overtones. |
| `hologram_flicker` | An unstable projection: a glassy tone that stutters in and out with digital dropouts and static. |
| `sci_fi_door` | A pressurised door: a hiss of air, a short rising servo whine and a solid latch clunk. |
| `alarm_klaxon` | A harsh emergency alarm: a falling two-tone blare repeated, with a hard edge to the sound. |
| `radar_ping` | A sonar-style ping: a pure tone with a sharp attack that rings out and repeats in a long echo. |
| `data_stream` | Information streaming past: dozens of tiny high beeps at random pitches in a fast, jittery run. |
| `scanner_sweep` | A scanning beam passing over a surface: a tone that sweeps up then back down with an echoing trail. |
| `tractor_beam` | A pulling energy beam: a throbbing low tone wrapped in a ring-modulated, wavering shimmer. |
| `power_down` | A machine losing power: pitch and brightness sag together while the hum dies away. |
| `power_up` | A machine coming alive: a whine climbing in pitch and brightness to a steady, bright tone. |
| `emp_pulse` | An electromagnetic burst: a sharp electrical crack, a dropping thump and a fizzing, dying tail. |
| `hyperspace_jump` | A leap through space: a fast rising rush that snaps into a hard, boomy impact with a stretching tail. |
| `computer_beeps` | An old computer thinking: short beeps at random pitches, a little irregular and a little too busy. |
| `transmission_static` | A bad radio link: crackling static that fades in and out, with bursts of garbled tones. |

## Game & UI Sounds
| Name | What it is |
| --- | --- |
| `coin` | The classic pickup: two bright square notes, a fifth apart, the second one ringing a little longer. |
| `arcade_power_up` | A rising run of notes that climbs a scale and lands on the top note: reward and energy. |
| `jump` | A springy hop: a square wave that bends quickly upward and fades, like a character leaving the ground. |
| `hurt` | Taking damage: a harsh falling buzz with a burst of noise on the front. |
| `8_bit_explosion` | A crunchy retro blast: low-bit noise sweeping from bright to dull with a dropping thud. |
| `pickup` | A small item grab: a quick, cheerful two-note blip with a light, rounded tone. |
| `menu_click` | A tiny, tight UI tick: a very short blip with a hard edge, for moving a cursor. |
| `menu_select` | Choosing an option: a short two-note rise with a clean, slightly hollow tone. |
| `confirm` | Yes, accepted: a bright rising third with a short sparkle, clearly positive. |
| `cancel` | No, back out: a short falling pair of notes, softer and lower than the confirm. |
| `error_buzz` | Not allowed: two short, low, buzzy square pulses in a row. |
| `notification` | A soft, friendly alert: two rounded bell-like tones with a gentle ring. |
| `level_up` | A short triumphant fanfare: a quick run up a major arpeggio ending on a held, shimmering top note. |
| `game_over` | Defeat: a slow, falling run of notes that droops and finally lands low and flat. |
| `countdown_beep` | A single timer beep: a clean sine tone of fixed length; use a higher pitch for the final one. |
| `combo` | A rising count of hits: each step goes up a scale note, so a longer combo climbs higher. |
| `health_restore` | A soft, warm heal: gentle sine arpeggio rising with a little shimmer on top. |
| `door_unlock` | A lock opening: a small click, a mechanical clunk and a bright confirming chime. |
| `retro_laser` | A chip-style zap: a pulse wave swooping down very quickly, as heard in a 1980s arcade. |
| `shop_bell` | A counter bell: a bright metallic ding with a short, clear ring. |
| `achievement` | A trophy sound: a rising shimmer followed by a rich, ringing chord that sustains briefly. |
| `one_up` | An extra life: a bouncing run of seven fast notes up a major scale, short and joyful. |
| `fall` | A long drop: a tone sliding down and down, wobbling slightly, with the volume fading out. |
| `bounce` | A ball bouncing: a few quick, soft thuds that get closer together and quieter. |

## Foley & Everyday Objects
| Name | What it is |
| --- | --- |
| `footstep_wood` | A single step on a wooden floor: a dull thud with a short, hollow knock on top. |
| `footsteps_walking` | A short walk: steady steps alternating left and right on a hard floor, slightly uneven. |
| `footstep_gravel` | One step on loose stones: a crunch of many tiny grains that settles quickly. |
| `door_knock` | Three knocks on a wooden door: solid, slightly uneven raps with a hollow ring. |
| `door_creak` | An old hinge: a slow, groaning sweep with a nasal, rasping edge. |
| `glass_clink` | Two glasses touching: a bright, short, high ring that fades quickly. |
| `glass_break` | A pane shattering: a sharp crash of noise followed by a scatter of small falling glass tinkles. |
| `metal_clang` | A heavy metal object struck once: a loud inharmonic clang with a long, slowly beating ring. |
| `wood_hit` | A single strike on wood: a short, hollow, dry knock with very little ring. |
| `paper_rustle` | Paper being crumpled or turned: a soft, dry burst of irregular crinkling noise. |
| `clap` | One hand-clap: a few tight bursts of noise a fraction of a second apart, with a short room. |
| `finger_snap` | A crisp snap of the fingers: a very short, bright pop with a tiny hollow resonance. |
| `camera_shutter` | An SLR shutter: two quick, dry mechanical clicks close together. |
| `typing_keys` | A keyboard being typed on: many short, hard clicks at an uneven rhythm with the odd bigger key. |
| `clock_tick` | A wall clock: a steady tick-tock, with a short dry click and a slightly lower second tick. |
| `water_drop` | A single drop landing in water: a quick rising bloop with a small ripple of ring behind it. |
| `bubble_pop` | A bubble bursting: a short rising blip that ends with a tiny snap. |
| `cork_pop` | A bottle being opened: a hollow, low 'pop' with a quick resonance and a small hiss. |
| `switch_click` | A light switch or button: a small, crisp mechanical click with a hint of body. |
| `match_strike` | A match being struck: a short scratchy rasp that bursts into a soft flare and settles to a flicker. |
| `coin_drop` | A coin dropped on a hard surface: a ringing clink that bounces and rattles to a stop. |
| `keys_jingle` | A bunch of keys shaken: many small metallic clinks at once, bright and busy. |
| `zipper` | A zip pulled quickly: a rising, ratcheting buzz of tiny teeth that speeds up to the end. |
| `applause` | A crowd clapping: a dense, rolling roar of overlapping claps with the odd louder one on top. |

## Cinematic & Horror
| Name | What it is |
| --- | --- |
| `braam` | The big trailer horn blast: a wall of low brass that swells in, tears at the edges and rings out in a huge hall. |
| `horror_stinger` | A sudden shock chord: harsh, screeching strings in a dissonant cluster that cuts off into silence. |
| `heartbeat` | A heart thumping in the chest: a soft, deep double beat repeating at a steady pulse. |
| `dark_drone` | A low, oppressive drone: layers of detuned saws and a sub, slowly breathing as the filter moves. |
| `creepy_whisper` | Barely audible whispering voices: breathy vowel sounds that drift in and out of focus. |
| `ticking_tension` | A nervous, steady tick with a low pad building underneath: a countdown feeling. |
| `deep_rumble` | A sub-bass rumble felt more than heard: low-passed brown noise with a slow, uneven wobble. |
| `metal_scrape` | Metal dragged over metal: a long, shuddering screech with harsh overtones. |
| `distant_explosion` | A far-off blast: a muffled thump, a low rolling rumble and a long, thin echo in the sky. |
| `choir_swell` | A wordless choir building from nothing: layered, breathy 'ah' voices rising to a big, ringing chord. |
| `brass_blast` | A single huge, low brass note with a slow, rising swell and a violent edge, in the style of epic trailers. |
| `creepy_music_box` | A music box playing a slow, detuned minor tune that winds down and slows to a stop. |
| `ghost_wail` | A thin, mournful voice-like wail that glides up and falls away with a wide, cold echo. |
| `sub_hit` | A pure, heavy low hit: a sub-bass thump with a very short click and no tail, for punctuating a cut. |
| `string_screech` | A violent high string stab: a harsh, slightly out-of-tune swoop with a rasping bow noise. |
| `tension_strings` | A cluster of high strings rising slowly with a trembling bow: unease building without a release. |
| `impact_whoosh_hit` | A short cinematic accent: a sweeping whoosh that lands on a tight, deep impact. |

## Weapons & Action
| Name | What it is |
| --- | --- |
| `pistol_shot` | A handgun: a sharp crack, a light thump and a short bark of room reflections. |
| `rifle_shot` | A rifle: a harder crack, a deeper punch and a long echo rolling off into the distance. |
| `shotgun_blast` | A big, wide boom: a thick burst of noise and a heavy low thump with a blooming tail. |
| `explosion` | A solid blast: a bright crack, a huge low thump, a rolling roar and debris pattering down. |
| `big_explosion` | A massive detonation: a long, deep, shuddering blast that shakes the whole sound field. |
| `sword_swing` | A blade cutting the air: a fast, narrow whoosh that sweeps up and away. |
| `sword_clash` | Two blades meeting: a bright, ringing strike of metal on metal with a quick scraping slide. |
| `punch` | A fist landing: a dull, meaty thud with a short body slap on top. |
| `kick_hit` | A heavy kick or body blow: a deeper thud with a harder slap and a hint of grunt-like weight. |
| `arrow_whoosh` | An arrow passing by: a thin, quick whistle of air that sweeps past from one side to the other. |
| `bow_twang` | A bowstring released: a low, springy twang that rings briefly and fades. |
| `whip_crack` | A whip: an extremely sharp, bright crack with a tiny falling tone from the loop breaking the sound barrier. |
| `cannon_fire` | A big gun going off: a flat, enormous thump, a roaring blast and a long boom rolling away. |
| `bullet_whiz` | A bullet flying past your head: a very fast, high-pitched zip that drops in pitch as it passes. |
| `ricochet` | A bullet glancing off metal: a sharp strike followed by a high, whining falling whine. |
| `shield_block` | Taking a hit on a shield: a heavy clang with a dull, woody thud underneath. |
| `slash` | A fast slashing cut: a quick, bright swipe with a wet-sounding impact at the end. |

## Machines & Vehicles
| Name | What it is |
| --- | --- |
| `engine_idle` | A petrol engine ticking over: a low, lumpy idle built from firing pulses and an exhaust rumble. |
| `engine_rev` | An engine being revved: the firing rate and pitch climb quickly, hold at the top and fall back. |
| `car_pass_by` | A car driving past: the engine note falls in pitch as it goes by, with the level and tyre noise swelling and fading. |
| `jet_flyby` | A jet passing overhead: a rising scream of noise and a heavy rumble, dropping away behind you. |
| `helicopter` | A helicopter hovering: a fast, thudding rotor beat over a turbine whine and rushing air. |
| `police_siren` | A rising and falling wail: a siren sweeping smoothly between two pitches, with a slightly harsh edge. |
| `ambulance_siren` | A two-tone emergency horn: two alternating, hard-edged notes that never glide. |
| `train_pass` | A train going by: a rolling rumble with a steady clickety-clack that swells and fades, and a distant horn. |
| `factory_hum` | An industrial hall: a steady low hum of machinery, a regular thump and distant clatter. |
| `electric_fan` | A desk fan: a smooth airy whoosh with a gentle, regular flutter from the blades. |
| `servo_motor` | A small electric motor: a quick whine that rises, holds a moment and settles, with a faint gear chatter. |
| `gear_grind` | A gearbox protesting: a harsh, juddering grind of clashing metal teeth and a falling, strained groan. |
| `steam_hiss` | A release of steam: a long, hissing burst that starts hard and thins out with a low rushing body. |
| `elevator_ding` | An elevator arriving: a clean, soft two-tone bell with a rounded attack. |
| `phone_ring` | An old landline: a dual-tone electric bell ringing in two bursts followed by a pause. |
| `alarm_clock` | A bedside alarm: rapid, harsh electronic beeps in fast groups of four with a short gap between. |
| `doorbell` | A two-note chime: a rising pair of bell tones, the second ringing out into the room. |
| `ship_horn` | A large vessel's horn: a huge, low, slowly swelling blast that rings across open water. |

## Magic & Fantasy
| Name | What it is |
| --- | --- |
| `spell_cast` | A spell leaving the hands: a bright rising sweep that bursts into a shimmering chord. |
| `magic_sparkle` | A glitter of tiny, high bells: a rapid scatter of bright pings that thins out. |
| `magic_chime` | A single magical chime: a pure bell strike with a soft, glassy shimmer in the ring. |
| `healing_spell` | A warm restoring wash: a soft, rising swell of sustained notes with a golden shimmer on top. |
| `fireball` | A flaming projectile: a rising roar that streaks past and bursts into a crackling blast. |
| `ice_crystal` | Ice forming: a sharp glassy crackle that rises into a cold, ringing crystalline chord. |
| `dark_curse` | A sinister hex: a low, groaning cluster with a rasping whisper and a descending, dissonant slide. |
| `summoning` | A ritual reaching its peak: a rising choir-like swell, a rumbling drone and a final deep impact. |
| `portal` | A dimensional gateway: a low resonance that turns and climbs inside a swirling rush of wind and crackling energy. |
| `fairy_dust` | A drifting glitter: soft, high, bell-like grains scattered randomly across the stereo field. |
| `enchant` | An item being imbued: a quick upward arpeggio of glassy plucks ending in a held, glowing note. |
| `lightning_bolt` | A magical lightning strike: a hard electric crack with crackling arcs and a thunderous low boom. |
| `wand_flick` | A quick flourish with a wand: a thin whoosh with a bright little ping at the end. |
| `holy_swell` | A radiant, angelic rise: a choir-like chord building slowly with a high, glowing shimmer. |
| `treasure_chest` | A chest being opened: a creaking lid, a burst of jingling coins and a bright, rewarding sparkle. |
| `level_shimmer` | A short, bright upward glissando of tiny harps and bells with a satisfying shimmer at the top. |

## Cartoon & Comedy
| Name | What it is |
| --- | --- |
| `boing` | A springy bounce: a note that bobs up and down in pitch with shrinking swings. |
| `slide_whistle_up` | A rising slide whistle: a pure, slightly breathy tone that swoops upward. |
| `slide_whistle_down` | A falling slide whistle: the same pure tone swooping downward, as if something fell. |
| `bonk` | A hit on the head: a hollow wooden knock with a quick, downward-bending boom. |
| `splat` | A wet impact: a squelchy burst of low noise and a dropping blob of tone. |
| `pop` | A cartoon pop: a sharp little burst with a quick upward chirp, light and cheeky. |
| `squeak` | A rubber squeak: a short, high pitch that bends up then down with a plasticky edge. |
| `spring` | A coiled spring let go: a metallic, buzzing wobble that shakes itself out. |
| `wobble` | A woozy, wobbling tone: a pitch that sways slowly, like a dizzy character. |
| `zip` | A fast zip across the screen: a quick, rising whoosh with a pitched sweep inside it. |
| `scurry` | Scampering feet: a very fast run of soft, light taps that rises in pitch as it goes. |
| `sad_trombone` | The failure sting: four falling, wah-wah trombone notes, the last one sagging in pitch. |
| `duck_quack` | A single quack: a nasal, buzzing burst that bends downward as it fades. |
| `cuckoo` | A cuckoo clock call: two soft, hollow whistled notes, the second lower. |

## Ambience & Rooms
| Name | What it is |
| --- | --- |
| `room_tone` | The sound of a quiet room: a faint wash of air and a barely-there low hum. |
| `office_hum` | Fluorescent lights and ventilation: a mains hum with its harmonics, over a steady air-conditioning wash. |
| `cafe_chatter` | A busy cafe: a crowd of overlapping, whispered voices, with the odd clink of crockery. |
| `city_traffic` | Distant city traffic: a low, rolling wash of engines with the occasional pass-by rising and falling. |
| `space_station` | The interior of a spacecraft: a deep machine drone, slow breathing air and distant electrical ticks. |
| `cave_drips` | Water dripping in a large cave: single drops, each ringing out in a long, dark echo. |
| `underwater` | Submerged: a muffled, pressurised hush with soft bubbles drifting upward. |
| `refrigerator_hum` | A kitchen appliance: a steady low hum with a slight flutter and a faint rattle in its housing. |
| `vinyl_crackle` | A record's surface noise: random clicks and pops over a faint, steady hiss, ready to lay under music. |
| `tape_hiss` | The noise floor of an analogue tape: a smooth high hiss with a slow, uneven wobble. |
| `haunted_house` | An empty, creaking old house: a deep drone, settling groans and a distant, formless whisper. |
| `night_forest` | A forest after dark: a soft breeze, slow crickets and the odd far-off creak of wood. |

<!-- /list -->

## Emoji
An emoji in a score plays its sound. Several emojis can share one.

<!-- list:emoji -->
| Sound | Emoji |
| --- | --- |
| Air Horn | 📢 📣 📯 |
| Alarm Clock Ring | ⏰ |
| Ambulance | 🚑 🚒 |
| Applause | 👏 🙌 |
| Arcade | 🎮 🕹 👾 |
| Bouncing Ball | 🏀 ⚽ 🏐 ⛹ |
| Balloon Pop | 🎈 |
| Explosion | 💥 🤯 |
| Bat | ⚾ 🏏 🏑 🎾 |
| Buzz | 🐝 🪰 🦟 |
| Bicycle Bell | 🚲 🚴 🛴 |
| Birdsong | 🐦 🐤 🐥 🐣 🕊 🦜 |
| Bomb | 💣 🧨 |
| Rattling Bones | 💀 ☠ 🦴 🩻 |
| Bow and Arrow | 🏹 |
| Strike | 🎳 |
| Breeze | 🌬 🎏 🪁 |
| Bright Idea | 💡 |
| Bubbles | 🐟 🐠 🐡 🐙 🤿 |
| Camera Click | 📸 📷 🤳 |
| Fire | 🔥 🏕 🪵 |
| Opening a Can | 🍺 🥤 🥫 🧃 |
| Car Horn | 🚗 🚙 🚕 🚌 🚚 |
| Cash Register | 💸 🤑 🛒 🧾 💳 |
| Meow | 🐱 🐈 😺 😸 😻 😿 🐈‍⬛ |
| Cheers | 🥂 🍻 🍷 🍸 🍹 |
| Cluck | 🐔 🐓 |
| Axe | 🪓 |
| Helicopter | 🚁 |
| Church Bell | ⛪ 💒 |
| Clapperboard | 🎬 🎥 |
| Clock Ticking | 🕰 ⏱ ⏲ ⌚ ⏳ ⌛ |
| Coin | 🪙 💰 💵 💴 |
| Cork | 🍾 |
| Correct | ✅ ✔ 🆗 ⭕ |
| Moo | 🐮 🐄 🐂 🐃 |
| Crickets | 🦗 🌃 |
| Crunchy Bite | 🍎 🍏 🍪 🥕 🍟 🥨 🍘 🥒 |
| Dash | 💨 🏃‍➡ 🛹 🛼 |
| Dice | 🎲 |
| Bark | 🐶 🐕 🦮 🐩 🐕‍🦺 |
| Door Knock | 🚪 |
| Water Drop | 💧 🩸 |
| Elephant | 🐘 |
| Race Car | 🏎 🏍 🏁 |
| Fanfare | 🎺 👑 🎖 |
| Fireworks | 🎆 🎇 |
| Flush | 🚽 🧻 |
| Footsteps | 🚶 👣 👞 👟 🥾 |
| Frogs | 🐸 |
| Frost | ❄ 🧊 ⛄ ☃ 🥶 |
| Gallop | 🐎 🏇 |
| Gasp | 😮 😲 😯 🫢 |
| Ghost | 👻 🎃 |
| Unwrapping | 🎁 📦 |
| Glint | 💎 💍 🔪 |
| Hammer | 🔨 ⚒ 🛠 ⛏ |
| Hand Bell | 🔔 |
| Heartbeat | ❤ 💓 💗 💖 💕 💞 💘 🧡 💛 💚 💙 💜 🩷 🩵 🖤 🤍 🤎 🥰 😍 🫀 |
| Heartbreak | 💔 |
| High Heels | 👠 |
| Clown Horn | 🤡 |
| Horse | 🐴 🦄 |
| Plane | ✈ 🛫 🛬 🛩 |
| Keys | 🔑 🗝 |
| Typing | ⌨ 💻 🧑‍💻 👩‍💻 👨‍💻 |
| Kiss | 💋 😘 😚 😽 |
| Leaves | 🍃 🍂 🍁 🌿 |
| Lightning | ⚡ |
| Roar | 🦁 🐯 🐅 🐻 🐉 🐲 🦖 |
| Lock | 🔒 🔓 🔐 |
| Magic Wand | 🪄 🧙 🧚 🔮 |
| Message Pop | 💬 🗨 💭 🫧 |
| Mouse Click | 🖱 👆 👇 |
| Squeak | 🐭 🐁 🐹 🐀 |
| New Mail | ✉ 📧 📨 📩 💌 |
| Hoot | 🦉 |
| Page Turn | 📖 📄 📃 📜 📰 📚 |
| Party Popper | 🎉 🎊 🥳 |
| Pencil | ✏ 📝 🖊 🖋 ✍ 🖍 |
| Phone Buzz | 📱 📳 |
| Pig | 🐷 🐖 🐽 🐗 |
| Pouring a Drink | ☕ 🍵 🫖 🍶 🥛 |
| Punch | 👊 🤜 🤛 🥊 |
| Quack | 🦆 🪿 |
| Rain | 🌧 ☔ ☂ 🌦 |
| Ratchet | 🔧 🔩 ⚙ |
| Ba Dum Tss | 🥁 |
| Robot | 🤖 |
| Rocket | 🚀 |
| Running | 🏃 |
| Sad Trombone | 📉 😞 |
| Scissors | ✂ 💇 |
| Horror Sting | 😱 🧟 🧛 |
| Wave | 🌊 🏖 🏄 |
| Service Bell | 🛎 |
| Baa | 🐑 🐏 🐐 |
| Shield | 🛡 |
| Ship Horn | 🚢 ⛴ 🛳 ⚓ |
| Shooting Star | 🌠 ☄ |
| Shower | 🚿 🛁 🧼 |
| Shh | 🤫 |
| Police Siren | 🚨 🚓 🚔 👮 |
| Sizzling Pan | 🍳 🥓 🥩 🍖 🥘 |
| Slide Whistle Up | 📈 🎢 |
| Slurp | 🍜 🍝 🍲 😋 |
| Hiss | 🐍 |
| Finger Snap | 🫰 |
| Snoring | 😴 💤 🥱 🛌 |
| Sparkle | ✨ 💫 🌸 |
| Splash | 💦 🏊 🤽 |
| Water Pistol | 🔫 |
| Star | ⭐ 🌟 🤩 |
| Static | 📺 📻 📡 |
| Steam Train | 🚂 |
| Tornado | 🌪 |
| Sweeping | 🧹 |
| Drawing a Blade | 🗡 🥷 |
| Sword Clash | ⚔ 🤺 |
| Telephone | ☎ 📞 |
| Thunder | ⛈ 🌩 |
| Train | 🚃 🚄 🚅 🚆 🚇 🚊 |
| Trophy | 🏆 🥇 🏅 |
| UFO | 🛸 👽 |
| Warning | ⚠ ☢ ☣ |
| Furin Wind Chime | 🎐 |
| Howl | 🐺 |
| Wrong | ❌ ✖ 🚫 ⛔ 🙅 |
| Zip | 🤐 |
<!-- /list -->

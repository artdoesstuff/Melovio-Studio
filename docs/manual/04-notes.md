# Notes: piano roll and instruments
group: Guide
about: Writing notes, choosing a sound, and making an instrument from a recording.

## Writing notes
| To do this | Do that |
| --- | --- |
| Add a note | Click an empty place, and keep the button down to make it longer |
| Change its length | Drag its right edge |
| Move it | Drag it, or press the arrow keys. `Shift` and up or down moves it by an octave |
| Select several | Drag a box with `Shift` held, or `Shift`+click them. `Ctrl+A` selects all |
| Copy and paste | `Ctrl+C`, then `Ctrl+V` at the playing position. `Ctrl+D` puts a copy right behind |
| Delete | Right-click a note, or press `Delete` for all that are selected |
| Zoom in time | `Ctrl` and the mouse wheel, or **-** and **+**. **Fit** shows all notes. The bar below goes left and right |
| Go left and right | `Shift` and the mouse wheel, or drag with the middle button |
| Go to higher or lower notes | The mouse wheel |

**Snap** sets the grid. Choose a finer one for quick runs, or a triplet one.

With **Hear notes** on, a note sounds when you add it, click it or move it up or down. The keys at the left play, too. Nothing extra sounds while the song plays.

**Import .mid** reads a MIDI file into the track, and **Export .mid** writes one.

## What plays the notes
The **Sound & Note** window chooses the sound under **Plays with**:

| Choice | What it is |
| --- | --- |
| Wauvio instrument | One of the built-in instruments. They are modeled, so nothing has to be downloaded |
| SoundFont (.sf2) | A file full of sampled instruments. Choose the preset after opening it |
| Preset file (.winst) | An instrument described as text. See [Instrument files](27-instrument-files.md) |
| Sampler | A recording of your own |
| General MIDI | The 128 standard sounds, for MIDI files from elsewhere |

**Genre** gives the instrument the sound of a style, and **Strength** says how much of it. Tick **This is the bass** for a bass track, since many genres treat the bass differently.

## The sampler
The sampler plays any recording across the keyboard.

- **The whole recording**: set **Recorded note** to the key that was played in the recording. All other keys are tuned from there.
- **Equal slices** or **Slices at every hit**: cuts a drum loop into pieces and puts each on its own key, starting at **First key**.
- **Loop** repeats a part of the recording for as long as a note is held. **Loop fade** hides the seam.
- **Attack**, **Decay**, **Sustain** and **Release** shape every note, and **Low pass** makes it darker.

## Single notes
Click a note to change how it is played. With several selected, the change goes to all of them:

| Setting | What it does |
| --- | --- |
| Played | The way of playing, such as staccato, legato or pizzicato. Each instrument has its own list |
| Velocity | How hard it is played |
| Expression | The same, on top of the velocity |
| Volume | Louder or quieter, without changing how it is played |
| Bend | Raises or lowers the whole note |
| Slide in from | Starts on another pitch and glides to the note |

**Use these for all notes** gives every note of the track the same settings.

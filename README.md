# Melovio Studio

C++20 Digital Audio Workstation built with **Wauvio-CPP**, **SDL3**, **Dear ImGui (docking)**, **Cask**, and **MASL** animation scripting.

## The eight tabs
| Tab | What it is for |
| --- | --- |
| **Arrange** | Timeline, mixer, and a browser with 945 instruments and 498 sounds to drag onto tracks |
| **Write** | A `.wscore` editor that checks the score as you type; a composer that writes whole songs by key, mood and genre; and Hum, which turns a hummed tune into a song or lets Yune sing it. Everything arrives as tracks that can be edited |
| **Notes** | Piano roll for MIDI tracks: Wauvio instruments, SoundFonts, `.winst` presets, General MIDI, or a recording played as a sampler. Every note has its own articulation, bend, slide, level and pan |
| **Voice** | Yune V1 to V4 with 15 expression lanes, personas, phrasing, takes, doubles, harmonies and settings for single notes. The Voice Creator makes `.mvc` voices |
| **Sound** | Sound designer with editable `.wsfx` recipes, the emoji sounds, and scenes made from a sentence ("rainy street at night") |
| **Mix** | Effects with undo for every knob, sidechain, vocoder, and smart ducking that makes room for the voice |
| **Master** | Audio editor, spectrogram, live meters, mastering, analysis (loudness, tempo, key, chords), and the check for Wauvio's watermark |
| **Animate** | MASL animation in time with the music: scripts, shaders, 3D scenes and node graphs, with a keyframe timeline and video export. Pictures and 3D scenes can be put together with the mouse |

Ctrl+1 to Ctrl+8 change the tab, Ctrl+K finds any command by name, F1 lists the shortcuts, and Shift+F1 opens the documentation. Its pages are also in [docs/manual](docs/manual/01-start.md). Exports go through the same mixer as playback.

## Files
| File | |
| --- | --- |
| `.mvp` | Projects. Studio also opens those of older versions and of Wauvio, and leaves such files as they are: saving asks for a new name. File > Export for Wauvio writes a `.mvp` for Wauvio and lists what does not fit into it |
| `.wscore`, `.mid` | Open, or export the project as one |
| `.wav`, `.flac`, `.mp3`, `.ogg` | Export, with stems and mastering. Everything but WAV needs FFmpeg |
| `.masl`, `.mssl`, `.msobj`, `.msscene`, `.msvsm` | Animations, shaders, 3D objects, 3D scenes and node graphs. Video export (`.mp4`, `.webm`) needs FFmpeg |
| `.mstyle`, `.mtheme` | Themes as text, and packed with their fonts and images |
| `.wsfx`, `.wscene`, `.winst`, `.wcp`, `.wgp`, `.sf2` | Wauvio's sound, scene, instrument, chord and genre files, and SoundFonts |

Most of them can also be dropped onto the window.

## Themes
A theme is a text file, `.mstyle`. View > Theme makes one and opens an editor for it, and while it is chosen, saving the file changes the window at once.

```
theme "Night Fair" { author = "You" }
palette { lamp = #FF9A5A }
colors {
  background = #160C22
  text = #FFF0E4
  accent = lamp
  violet = turn(lamp, -90)
}
shape { rounding = 12  window_opacity = 80% }
fonts { ui = "Rounded.ttf", 16 }
images { background = "fair.png", fit: cover, opacity: 60% }
```

Colors that are left out follow from those that are there. A shader (`.mssl`) can be the background, too. To give a theme to others, the editor packs it with its fonts and images into one `.mtheme` file, which opens by being dropped onto the window. The page [Themes](docs/manual/50-themes.md) of the documentation explains the rest.

```bash
melovio_studio --check-theme my.mstyle             # shows mistakes with their line
melovio_studio --pack-theme my.mstyle my.mtheme
melovio_studio --safe-theme                        # starts with the built-in theme
```

Ctrl+Shift+F12 goes back to the built-in theme if one cannot be read.

## Discord
Edit > Preferences has a switch that shows in your Discord status which tab you work in and for how long. It is off at first, needs Discord's desktop app, and leaves out the name of the project unless you turn that on, too.

## Repository layout
- `src/engine`, `src/dsp`: audio engine, mixer, renderers, export
- `src/state`: project, undo, `.mvp` format (`ProjectFormat.hpp`)
- `src/app`, `src/ui`: window and screens
- `src/voice`: `.mvc` voices, and where voices are looked for
- `docs/manual`: the documentation, which is built into the app. `tests/manual_test.cpp` tries every example in it; with `MELOVIO_UPDATE_MANUAL=1` it also writes the lists of instruments, sounds, effects, genres and nodes anew
- `tests/`: tests that need no window
- `third_party/`: Wauvio 2.24.0, Cask and MASL 1.1 (vendored). SDL3, Dear ImGui, `stb` and `miniaudio` are fetched by CMake

## Building

### Linux
```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/melovio_studio
```

### Windows (MSVC)
```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
.\build\Release\melovio_studio.exe
```

## Yune's voices
The releases contain the voices of Yune V2 and V3 (`.wvc`). They are not in this repository, so a build of your own gets them with

```bash
cmake -P cmake/fetch_voices.cmake
```

Without them a plain voice sings. Yune V4 voices (`.wvb`) are distributed separately, and V4 is no longer updated: put them into `voicebanks/` next to the program, set `MELOVIO_VOICEBANKS_DIR`, or open one on the Voice tab.

**Voicebank Licensing:** All official Wauvio / Yune voicebanks across all formats and generations (`.wvb`, `.wvc`, `.mvc`, Yune V2/V3/V4) are proprietary assets governed exclusively by [`VOICEBANK_EULA.md`](VOICEBANK_EULA.md) (not GPL-3.0). Scratch-built `.mvc` voices created from scratch without official voicebank data are not governed by the EULA.

## Releases
Tagging a commit with `v*` (e.g. `git tag v1.0.0 && git push origin v1.0.0`) automatically builds, tests, and publishes Linux (`tar.gz`) and Windows (`zip`) packages via GitHub Actions.

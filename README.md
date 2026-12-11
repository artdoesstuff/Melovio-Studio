# Melovio Studio

C++20 Digital Audio Workstation built with **Wauvio-CPP**, **SDL3**, **Dear ImGui (docking)**, **Cask**, and **MASL** animation scripting.

## Features
- **Real-Time Audio Engine:** Lock-free SPSC command/telemetry bridge, 15 RT-safe insert FX, aux reverb/delay sends, sample-accurate loop wrapping, and BS.1770 LUFS / FFT / oscilloscope live metering.
- **Vocal Synth (Yune V1 / V2 / V3 / V4) & Voice Creator:** Multi-generation Japanese/English vocal synthesis including Yune V4 Spectral HNM (`.wvb`), bulk Kana/Mora lyric assigner, UTF-8 & Shift-JIS `.mid` lyric import/export, scratch-built clean `.mvc` creation, and direct `.wvc` <-> `.mvc` conversion.
- **MIDI Piano Roll & Sound Design:** 442 modeled instruments, cached `.sf2` SoundFont support, 369 SFX presets, and procedural composer.
- **MASL Animation Tab:** Live OpenGL 3.3 Core animation viewport synced to the DAW audio playhead with `.masl` path persistence in `.mvp` v3.
- **Lean `.mvp` v3 Project Format:** Disk-backed audio clips store path references (zero PCM bloat); generated/edited clips use compact 16-bit PCM.

## Repository Layout
- `include/melovio/format/` — `.mvp` v3 & `.mvc` Cask schemas
- `src/` — C++20 engine, DSP, state/undo, and Dear ImGui UI
- `tests/` — Headless C++20 engine, timeline, and full integration test suites
- `third_party/wauvio/` — Wauvio-CPP 2.11-release-r7 (vendored)
- `VOICEBANK_EULA.md` — Official Wauvio / Melovio Voicebank End-User License Agreement
- `third_party/cask/` — Cask single-header binary serializer (vendored)
- `third_party/masl/` — MASL v0.3 animation engine (vendored)
- *SDL3, Dear ImGui (`docking`), `stb`, and `miniaudio` are fetched automatically via CMake `FetchContent`.*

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

## Yune V4 Voicebanks (`.wvb`) & Licensing

Official Yune V4 `.wvb` voicebanks (`yune.wvb`, `akari.wvb`, `itsuki.wvb`, `koharu.wvb`, `mio.wvb`, `reiha.wvb`) are distributed separately from source code. Place them in `./voicebanks/` (next to the binary or repo root), set `MELOVIO_VOICEBANKS_DIR`, or load any `.wvb` directly inside the Vocal Synth inspector.

**Voicebank Licensing:** All official Wauvio / Yune voicebanks across all formats and generations (`.wvb`, `.wvc`, `.mvc`, Yune V2/V3/V4) are proprietary assets governed exclusively by [`VOICEBANK_EULA.md`](VOICEBANK_EULA.md) (not GPL-3.0). Scratch-built `.mvc` voices created from scratch without official voicebank data are not governed by the EULA.

## Releases
Tagging a commit with `v*` (e.g. `git tag v1.0.0 && git push origin v1.0.0`) automatically builds, tests, and publishes Linux (`tar.gz`) and Windows (`zip`) packages via GitHub Actions.

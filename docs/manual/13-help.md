# When something goes wrong
group: Guide
about: No sound, missing voices, crackling, export errors, black pictures and other trouble.

## There is no sound
1. Look at the meter in the bar at the top. If it moves, Studio plays, and the wrong device is chosen. Open Audio > Audio devices and press **Play a test tone**.
2. If it doesn't move, look for a **Solo** that is on, a **Mute**, or a fader that is all the way down.
3. A track with notes needs a moment after each change, because its sound is made anew. The track says so.

## The sound crackles
Choose a bigger buffer under Audio > Audio devices. The percentage at the top shows how busy the sound engine is. If it is near 100%, turn off effects that you don't need.

## Yune sounds plain
If a message says that Yune's voices are not installed, a simple voice sings instead. The releases contain the voices. If you built Studio yourself, run this in its folder:

```text
cmake -P cmake/fetch_voices.cmake
```

## Yune is silent or skips a word
- The note may have no word, or one she can't read. English words are read as romaji, so write them the way they sound: `merodi`.
- A kanji that isn't in the dictionary is left out. Write its reading: `鼓動《こどう》`.
- The note may be too high or too low. Turn on **Move the melody into the voice's range** under Retune.

## MP3, FLAC, OGG or video can't be exported
These need FFmpeg. Install it so that the command `ffmpeg` works in a terminal, then start Studio again. On Linux it is in the package manager. On Windows, `winget install ffmpeg` works. WAV always works.

## The score plays the wrong note
`G7` is the note G in octave 7, not a chord. The chord is `Gdom7`. In the same way, a power chord is `Cpow`, because `C5` is a note.

## The stage is black
- Look at the message above the script. If there is an error, **Go to the error** jumps to it.
- The playing position may be after the end of the animation. Press `Home`.
- A `.msvsm` or `.mssl` file draws nothing by itself. Use it in a `.masl`, or open it and turn on **Show this shader**.
- A 3D scene is dark without a light. Add one, or a sky.

## The Animate tab is slow
Choose **Half size** in the 3D view. Blurs, `bloom` and big shaders cost the most. A layer that doesn't change can be drawn once and kept: `layer back(cache: true) { ... }`. Videos are not affected, since they take as long as they need.

## A theme made Studio unreadable
Press `Ctrl+Shift+F12`. Or start Studio with `--safe-theme`.

## Windows are in odd places
**View > Reset the layout of this tab** puts them back.

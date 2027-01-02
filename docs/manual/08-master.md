# Master: finishing a song
group: Guide
about: The audio editor, mastering, measuring a song, and the watermark.

## Audio editor
Choose a clip at the top, or select one on the Arrange tab, to see it as a spectrogram and as a wave. Drag to select a part, then use the buttons:

| Button | What it does |
| --- | --- |
| Normalize | As loud as it goes without clipping |
| Fade in, Fade out | Over the selection |
| Silence, Trim | Removes the selection, or everything else |
| Reverse, Invert | Backwards, or upside down |
| Remove DC | Centers a wave that sits above or below zero |
| Apply gain | Louder or quieter by that many dB |

**Snap to zero** moves the ends of the selection to where the wave crosses zero, so that cuts don't click.

`Ctrl` and the wheel zooms, the wheel alone goes left and right, and `Ctrl+Shift` and the wheel zooms the frequencies.

Audio that comes from notes changes when the notes change. Press **Make an audio copy to edit** first.

## Mastering
Mastering makes the finished song loud and even. Tick **Master the export** to use it when you export. Playback stays the plain mix.

1. Choose a **Preset**: Clean, Warm, Club, Loud, Gentle or Lo-fi.
2. Set the **Loudness**. Streaming services play songs at about -14 LUFS, so much more than that only costs punch.
3. Leave the **Ceiling** at -1 dB.
4. Press **Listen to the master**.

| Slider | |
| --- | --- |
| Glue | How much the compressor holds the mix together |
| Saturation | Warmth |
| Width | Below 1 narrower, above 1 wider |
| Tilt | Right is brighter, left is darker |
| Keep the bass in the middle | Good for speakers and for vinyl |

If Studio says that the limiter works hard, lower the loudness, or lower the loudest peaks in the mix.

## Analysis
**Analysis** measures the song, a clip or a file, and finds its tempo, key and chords. Half or double of the tempo can be right, too.

| Number | What it says |
| --- | --- |
| Loudness (LUFS) | The average over the whole length |
| Loudness range | How far the quiet and the loud parts are apart |
| True peak | Above 0 it distorts on some players |
| Crest | Small numbers sound dense, large ones punchy |
| Phase | +1 is mono. Below 0, parts vanish on a mono speaker |

## Watermark
Audio made with Wauvio carries a hidden mark that says how it was made. **Check a file...** looks for it. The file stays on your computer. If a song was sped up or pitched, choose **Also other speeds and pitches**.

## Export
`Ctrl+E` exports the song as WAV, FLAC, MP3 or OGG. Everything but WAV needs FFmpeg. You can also write every track as a file of its own, and fill in the title, artist and other credits.

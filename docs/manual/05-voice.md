# Voice: Yune sings
group: Guide
about: Lyrics, expression, personas, Retune, doubles, and making voices.

## Notes and words
The grid works like the [piano roll](04-notes.md): click to add a note, drag to move it, drag its right edge to change its length, right-click to delete it. Selecting several notes, copying, pasting and the arrow keys work the same way, too. With **Hear notes** on, Yune sings each note that you touch. Double-click a note to write its word.

**Lyrics...** fills in many notes at once. Write or paste the text, or open a `.txt` or `.lrc` file, and choose what each note gets:

- **syllable** puts one on each note: `さくら` or `sakura` fills three notes.
- **word** puts one word on each note.

You can begin with the words. Words that find no note get new ones, all on one pitch, and a new line makes a short rest. Then drag the notes up and down to make the melody.

**From MIDI** copies the notes of a MIDI track, and **Import .mid...** reads a melody from a file.

## How to write words
| You write | You get |
| --- | --- |
| `さ` `サ` `sa` | Hiragana, katakana and romaji all work |
| `ー` or `-` | The vowel before goes on |
| `っ` | A short stop |
| `ん` or `n'` | A hummed n |
| `は^` `へ^` | The particles, said "wa" and "e" |
| `漢字《かんじ》` | Kanji with the reading you want |
| `{k a}` | Single sounds, when nothing else fits |
| `さ[0.7]ん[0.3]` | How the time of the note is shared |
| `<laugh>` | A laugh |

Common kanji are read from a small dictionary. Write the reading behind them if one comes out wrong.

## Drawing pitch and expression
**Pitch Pencil** draws the pitch by hand, and **Pitch Eraser** goes back to the automatic one.

Below the notes are the expression lanes. Choose a channel, such as Volume, Breath, Tension or Growl, and drag to draw a curve. The middle line means "as it would be anyway". **Clear Lane** removes the curve.

## The voice
- **Engine**: V3 is the newest and sounds best. V1 and V2 are there for older projects. V4 is no longer updated.
- **Voice** chooses the singer. **Open voice file...** loads a `.wvc` or `.mvc`.
- **Persona** is a mood of the same voice, such as soft. You can blend two.
- **Automatic expression** lets the voice move by itself.
- **Humanize** adds the small irregularities of a person, and **Take** is another try at them.

## Phrasing and realism
**Phrasing** sings whole lines the way a singer would, with a style such as J-pop or Ballad. **Realism** adds breath and small irregularities, so that it sounds closer to a recording. **Fine controls** opens the single settings. **Yune's values** puts them back.

## Retune
**Fit the singing to the melody** looks at the speed, the range and the phrases, and sets the voice to suit them. Your notes stay as they are. **Move the melody into the voice's range** sings in another octave if the tune is too high or too low. What it did is listed under **Remarks**.

## Doubles, harmonies and effects
- **Doubles** adds the same line sung again, slightly differently, for a fuller sound.
- **Add harmony** adds a second voice some semitones higher or lower. 3 or 4 is a third, 7 is a fifth, 12 an octave.
- **Effects** chooses a ready chain for the voice. **Close to the mic**, **Mic air**, **De-esser** and **Mouth noise** set how it was "recorded".

## One note at a time
Click a note to give it its own articulation, vibrato, glide, ornament or phrasing. Ornaments are the small turns that singers add, such as `shakuri` (slides up into the note), `kobushi` (a quick wobble) or `fall`.

In a score, words are written right on the notes. See [Score: singing](22-score-voice.md).

## Making a voice
The **Voice Creator** makes `.mvc` voices.

1. Press **New Clean .mvc** to start from nothing, or **Derive From** to start from another voice.
2. Under **Retune**, pick a **Kind** and a **Seed** and press **Make the voice**. Or press **Surprise me**.
3. Move the sliders under **Character**: register, size, age, weight, brightness, breath and so on.
4. Listen with **Audition Voice**. It sings the **Test Phrase**.
5. Press **Calibrate** to make the five vowels equally loud.
6. Press **Use on the vocal track**, and save with **Save .mvc...**.

**Blend with** mixes two voices, **Make a sibling** makes a similar one, and **From a recording...** makes a voice with the range and vowels of someone who sings in a recording. Only use people who agree to it.

Voices that are derived from Yune's keep the rules of the voicebank license. Voices that you made from nothing are yours.

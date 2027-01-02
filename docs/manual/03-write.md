# Write: score, composer and hum
group: Guide
about: Three ways to make a song without placing every note.

## Score
A score is a page of text that describes a whole song. It is the fastest way to write down chords and beats, and it can be copied, shared and kept in Git.

- **Listen** plays the score as it is.
- **Add as tracks** turns it into MIDI and voice tracks that you can go on editing.
- **Replace project** does the same, but takes the present tracks away first. Undo brings them back.
- **Add as audio** makes every part a finished recording.
- **Write from project** goes the other way: it writes the tracks of the project as a score, and says what a score can't hold.

Studio checks the page while you write. A mistake is marked with its line, and smaller problems are listed below the page. `Ctrl+Space` suggests words.

```wscore
title "First steps"
tempo 100
key C major

track keys : ElectricPiano gain=0.7 {
    Cmaj7/1 | Am7/1 | Fmaj7/1 | Gdom7/1
}
drums kit : Kit808 {
    kick  x... .... x... ....
    snare .... x... .... x...
    hat   x.x. x.x. x.x. x.x. @p
}
```

The page [Score: the basics](20-score.md) explains the language, and the two after it cover sound and singing.

## Composer
The composer writes a song from a few choices.

| Choice | What it means |
| --- | --- |
| Key, scale, mood | What the song feels like |
| Genre and its strength | How it is played. Strength 0 leaves the genre out |
| Chords play, Bass plays, Drums play | How each part moves, such as an arpeggio or a walking bass |
| Instruments | What plays the lead, the chords, the bass and a second voice |
| Seed | The same seed writes the same song again. Press **Another** for a new one |

**Chords and melody** can be written for the song, taken from a list of known sequences, or come from you. Write your own chords like this, with the length in beats after a colon:

```text
C | Am | F:2 G:2 | C
```

Roman numerals such as `IV` or `V7` work, too. They follow the key. You can also open a `.wcp` file with chords and motifs. See [Chord files](28-chord-files.md).

Turn on **Choose the sections myself** to say how many bars the intro, verse, chorus and so on have, and how much energy.

## Hum
Hum or sing a tune, and Studio finds its notes.

1. Choose the microphone under Audio > Audio devices.
2. Press **Record**, hum "la la la" one note at a time, and press **Stop recording**. Or open a recording, or use the clip that is selected on the timeline.
3. **Hear it** plays the notes that were found.
4. Choose what it becomes: **Song as tracks** builds a band around your tune, and **Only the voice** lets Yune sing it on a track of its own.

**In tune** says how far the notes are pulled to the right pitch: 1 puts them exactly in tune, 0 keeps them as you hummed them. Write words for Yune under **Lyrics**; an empty line starts the next verse.

A quiet room helps. So does leaving tiny gaps between the notes.

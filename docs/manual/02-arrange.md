# Arrange: the timeline
group: Guide
about: Tracks, clips, the browser, looping and the metronome.

## Tracks
Make a track with **+ Audio**, **+ Vocal** or **+ MIDI**. Each track has its own row with these controls on the left:

- **Mute** and **Solo**. Solo plays only this track and other solo tracks.
- **Open**, or a double-click on the track, its lane or one of its clips, opens its notes: on the Notes tab for MIDI, on the Voice tab for a voice.
- **...**, or a right-click, changes the name and the color, makes a copy of the track, moves it up or down, or deletes it.

Drag a track by its row to another place in the list.

## Clips
A clip is a piece of audio on the timeline. On MIDI and voice tracks it also carries its notes: when you move, copy or delete the clip, the notes go with it.

| To do this | Do that |
| --- | --- |
| Move a clip | Drag it, also up or down to another track of the same kind |
| Select several | Drag a box from an empty place, or `Shift`+click or `Ctrl`+click them. `Ctrl+A` selects all |
| Cut off its start or end | Drag its edge |
| Fade in or out | Drag the handle in its upper corner |
| Cut it in two | Put the playing position there and press `S` |
| Copy and paste | `Ctrl+C`, then `Ctrl+V` at the playing position. `Ctrl+X` cuts |
| Put a copy behind it | `Ctrl+D`. After notes, the copy starts at a whole bar |
| Move it with the keys | Arrow keys |
| Delete it | `Delete` |

A right-click on a clip or an empty place shows all of this as a menu.

**Snap** makes clips jump to bars, beats or shorter steps, triplets too. Turn it off to place them freely.

To change the audio inside a clip, double-click it. That opens the **Audio Editor** on the **Master** tab.

## Moving around
| To do this | Do that |
| --- | --- |
| Zoom | `Ctrl` and the mouse wheel, or the **-** and **+** buttons. **Fit** shows the whole song |
| Go left and right | The bar below, `Shift` and the mouse wheel, or drag with the middle button |
| Go up and down | The mouse wheel |
| Move the playing position | Click or drag in the ruler at the top |

`F` keeps the playing position in view while the song plays. The track that you choose here is also the one that the **Notes** and **Voice** tabs show.

## Looping a part
Drag along the very top of the ruler, in the blue strip that appears there. Or right-click a clip and choose **Loop this**. `L` turns looping on and off. A double-click on the strip goes back to looping the whole song. The rulers on the Notes and Voice tabs work the same way, and the loop is saved with the project.

## The browser
The **Browser** window holds all instruments and sound effects. Search by name, listen, and drag one onto the timeline. An instrument makes a new MIDI track, and a sound effect becomes a clip where you drop it. To change the sound of a track that is there already, drop the instrument onto the piano roll on the **Notes** tab.

## Playing
The bar at the top plays the song and shows the tempo and the time signature. Double-click the tempo to type a new one, or drag it. Notes and clips stay at their bar and beat, and recordings keep their speed. `Ctrl+Z` takes it back.

| Key | |
| --- | --- |
| `Space` | Play or pause |
| `Home` | Back to the start |
| `L` | Loop the song, or the part that you chose |
| `C` | Metronome. Right-click its button to set how loud it is. Studio remembers both |
| `F` | Keep the playing position in view |

On the right you see how busy the sound engine is, and how loud the song is. A red mark means that it was too loud and was clipped. Lower the master fader, then click the mark to clear it.

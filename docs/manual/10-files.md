# Files
group: Guide
about: Every kind of file that Studio reads and writes, and how to share a project.

## Projects
| File | What it is |
| --- | --- |
| `.mvp` | A project of Melovio Studio. It holds the tracks, the notes, the mix, the score and the recordings |

Studio saves projects that have a file by itself every 30 seconds. You can turn that off in the preferences.

Work that has no file yet is kept aside just as often. If Studio or the computer stops before you saved, Studio offers to bring it back when you start it again.

Projects of older versions open, too, and so do the `.mvp` files of Wauvio. Studio never writes over such a file: saving asks for a new name. **File > Export for Wauvio** writes one that Wauvio can read, and lists what does not fit into it.

The scripts and the node graph of the Animate tab are files of their own, and the project opens them again. Saving the project saves them too. New ones get a file beside the main script, or in a folder next to the project that is named after it. To give a project to somebody else, send those along with the `.mvp`, in the same folders.

## Music
| File | What it is | Read | Write |
| --- | --- | --- | --- |
| `.wscore` | A song as text | yes | yes |
| `.mid` | MIDI notes | yes | yes |
| `.wcp` | Chord sequences and motifs for the composer | yes | |
| `.wav` `.flac` `.mp3` `.ogg` | Audio | yes | yes |
| `.m4a` `.aiff` `.opus` | Audio | yes | |
| `.txt` `.lrc` | Lyrics | yes | |

Everything but WAV needs FFmpeg for export.

## Sounds
| File | What it is | Where |
| --- | --- | --- |
| `.winst` | An instrument as text | Notes > Sound & Note, or in a score |
| `.sf2` | A SoundFont with sampled instruments | Notes > Sound & Note, or in a score |
| `.wgp` | A genre as text | Notes > Sound & Note, or in a score |
| `.wsfx` | A sound effect as text | Sound > Sound Designer, or in a score |
| `.wscene` | A place for scenes | Sound > Scenes, or in a score |
| `.wvc` `.mvc` | A voice | Voice |
| `.wvb` | A voice bank for Yune V4, which is no longer updated | Voice |

## Animation
| File | What it is |
| --- | --- |
| `.masl` | An animation |
| `.mssl` | A shader |
| `.msvsm` | A node graph |
| `.msobj` | A 3D object |
| `.msscene` | A 3D scene |
| `.msprt` | A particle pack, with its pictures inside, to share |
| `.mp4` `.webm` | Videos that you export. They need FFmpeg |

## Looks
| File | What it is |
| --- | --- |
| `.mstyle` | A theme as text |
| `.mtheme` | A theme packed with its fonts and pictures, to share |

## Dropping files
Most of these can be dropped onto the window, or opened with **File > Open**. Audio becomes a clip, MIDI becomes tracks, a score opens on the Write tab, and a theme is put on at once.

## Paths in text files
When a text file names another file, the path starts at the folder of the file it is written in. Use `/` between folders, on Windows, too. Keep everything that belongs together in one folder, so that it still works on another computer.

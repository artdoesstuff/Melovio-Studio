# Preferences, audio and Discord
group: Guide
about: Size of the interface, saving, the sound card, and your Discord status.

## Preferences
`Ctrl+,` opens the preferences.

| Setting | |
| --- | --- |
| Theme | Studio's own look, or one of your [themes](50-themes.md) |
| Size of the interface | Bigger text and buttons |
| Show the welcome window when Studio starts | |
| Save projects that have a file by themselves | Every 30 seconds, if something has changed. Work without a file is kept aside for after a crash |

## Windows
Every window can be moved by its title and docked anywhere. Studio remembers the layout of each tab. **View > Reset the layout of this tab** puts it back.

## Audio devices
**Audio > Audio devices** chooses the speakers, the microphone, the sample rate and the buffer size.

- If the sound crackles, choose a bigger buffer, such as 512 or 1024 frames.
- If playing feels late, choose a smaller one.
- **Play a test tone** shows whether anything comes out at all.
- 48000 Hz suits nearly everything.

## Discord
Studio can show in your Discord status which tab you are working in and for how long. It is off until you turn it on in the preferences, and it needs the Discord app on the same computer. The name of the project is only shown if you tick that as well.

## Starting Studio from a terminal
```text
melovio_studio song.mvp                            opens a project, music, a script or a theme
melovio_studio --safe-theme                        starts with Studio's own look
melovio_studio --check-theme my.mstyle             says what is wrong with a theme
melovio_studio --pack-theme my.mstyle my.mtheme    makes one file of a theme
melovio_studio --version
```

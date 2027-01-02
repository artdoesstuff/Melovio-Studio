# Animate: pictures in time with the music
group: Guide
about: The stage, the timeline, the node graph, the 3D view, and making a video.

## How it fits together
An animation is made of small text files that work together. You don't have to write them by hand: the stage, the timeline and the node graph all change the text for you, and you can switch between them at any time.

| File | What it is | Where you make it |
| --- | --- | --- |
| `.masl` | The animation itself: shots, shapes, text, movement | The stage, the timeline, or the script |
| `.mssl` | A shader, which colors every pixel | The script, or the node graph |
| `.msvsm` | A node graph, which writes a shader or a 3D object | The node graph |
| `.msobj` | One 3D object | The node graph or the script. Scenes can also hold their own |
| `.msscene` | A 3D scene with objects, lights and a camera | The 3D view |
| `.msprt` | A particle pack: sparks, snow and the like, to use again and to share | The script |

One `.masl` file is the **main script**. It is what the stage shows and what becomes the video. It can use all the others.

Each has its own page: [MASL](40-masl.md), [shaders](44-mssl.md), [3D objects](45-msobj.md), [3D scenes](46-msscene.md), and [particles and physics](48-particles.md). To copy something ready, look at the [recipes](43-masl-recipes.md).

## Layouts
The **Layout** button puts the windows that you need in front: **Stage**, **Code**, **Nodes** or **3D**. View > Animate Layout does the same.

## The stage
The stage shows the picture at the playing position.

| To do this | Do that |
| --- | --- |
| Select something | Click it. Click an empty place or press Escape to select nothing |
| Move it | Drag it, or use the arrow keys. With `Shift` they go 10 pixels at a time |
| Change its size | Drag one of its handles |
| Select several | `Shift`+click, or drag a frame around them. `Ctrl+A` selects everything |
| Group them | `Ctrl+G`. `Ctrl+Shift+G` takes the group apart |
| Change one element of a group | Double-click it |
| Duplicate | `Ctrl+D` |
| Move in steps of 10 pixels | Hold `Shift` while dragging, or tick **Snap** |
| Delete it | `Delete` |

What you select can be changed in the **Inspector**: position, size, colors and other settings.

**Elements** lists everything that is in the picture right now. What is further up is in front. Drag a row up or down to change that, or right-click it for **To the front**, **To the back** and **Show it in the script**. The list also helps when something is hidden behind something else.

With several elements selected, the Inspector can line them up, spread them out evenly, and change a color of all of them at once. A group moves, turns and grows as one thing: drag it, its corners, or the round handle above it.

Something in a loop or in a function is drawn by one line of the script, so a change there counts for every copy.

A value that is computed, such as `sin(time) * 40`, keeps its formula when you drag the element: the drag is added to it. **Bake** turns it into a plain number, as it is at that moment.

**Add** above the stage holds everything you can put there:

- Shapes, text, backgrounds and other ready-made things.
- **Picture...** for a `.png`, `.jpg`, `.bmp` or `.tga` file. You can also drop the file on the window.
- **Words of the song** shows what a voice track sings, line by line, while it is sung. Do it again after you change the words.
- **Effects** for the whole picture.
- **Particles** such as snow or a burst on the beat, and **Physics** such as falling balls.

**Presets** in the **Files & Presets** window can be clicked, or dragged to where you want them. **Shader Layer** and **3D Scene** use the file of that kind that is open, or start a new one.

With **Follow the song** on, the stage shows the moment that is playing. If the animation ends before the song, the stage says so, and **Make it fit the song** makes the last shot longer. Turn it off to play the animation by itself with the **Time** slider.

## Make something move
You don't need the script for this.

1. Select an element on the stage.
2. Go to the moment where the movement begins, by clicking in the timeline.
3. In the Inspector, press the small diamond beside a value, such as **X**, **Rotation**, **Scale** or **Opacity**. This keeps its value at that moment as a keyframe.
4. Go to another moment and change the value, or drag the element. That makes the next keyframe.

The diamond is filled when there is a keyframe at this moment. Press it again to take that keyframe away. A value that follows a formula has no diamond to press until you **Bake** it.

## Effects on the picture
Press **Add an effect** in the Inspector. There are glow, blur, dark corners, color, film grain, colored edges, glitch, zoom blur, trails, broken glass, few colors, printed dots and cinema bars. Each has sliders, and **Remove** takes it away. An effect belongs to the shot that is playing.

## The timeline
The top row holds the **shots**, which are the scenes of the animation. They play one after the other.

- **+ Shot** adds one. Right-click a shot to move, copy, delete or export it, or to choose how it changes into the next one: a cut, a crossfade, through a color, a wipe or a slide. The yellow cross shows where both are seen.
- **+ Keyframes** lists the values of the selected element. Choose one to animate it from the playhead on. The plus in its row adds another keyframe at the playhead.
- **Fit to song** makes the last shot last until the song ends.
- Drag a keyframe to move it. `Shift`+click selects several, and so does dragging a box around them. `Delete` removes them.
- **Ease** says how the value gets to the next keyframe: slowly at first, with a bounce, and so on. **bezier** is a curve of your own. Drag its two handles in the **Curves** view.
- **Snap to beats** makes everything jump to the beats of the song.
- `Ctrl` and the wheel zooms, `Shift` and the wheel scrolls, and **Show all** shows everything.

Each row is named after what it moves, such as **star Rotation**. Keyframes that have a name of their own in the script, as in `let y = keyframes(...)`, show that name.

## The script
**New** starts a file, **Save All** saves every open one, and **Use as main script** makes the open `.masl` the one that the stage shows. With **Auto** on, the picture follows while you type. If there is a mistake, the last good picture stays, and **Go to the error** jumps to the line.

| Key | |
| --- | --- |
| `Ctrl+Space` | Suggestions |
| `F12` | Go to where a name was made |
| `Ctrl+Z`, `Ctrl+Y` | Undo and redo in this file |
| `Tab`, `Shift+Tab` | Indent and go back |

## The node graph
A node graph makes a shader or a 3D object by connecting boxes. **New** asks which:

- **Shader that draws** makes a picture of its own.
- **Effect on the whole picture** changes what is already there.
- **3D object** builds a shape.

| To do this | Do that |
| --- | --- |
| Add a node | Space, or a double-click on an empty place |
| Connect | Drag from an output to an input. Let go on an empty place to get a list of nodes that fit |
| Select several | Drag a box around them, or `Shift`+click |
| Copy, paste, cut, duplicate | `Ctrl+C`, `Ctrl+V`, `Ctrl+X`, `Ctrl+D` |
| Delete | `Delete` |
| Zoom, move around | The wheel, and the middle button (or `Alt` and the left one) |
| See everything | `F` |

The result must reach an output node, or there is nothing to see. The page [All nodes](47-nodes.md) lists every node.

Give a **Float / Param** node a name and a range, and the finished shader gets a slider with that name.

## The 3D view
Press **Add** and choose something: shapes such as a cube, a ball or a ring, ready-made things such as a tree or a mushroom, a floor, or a light. The first one starts a new scene. The same building blocks are in the **Files & Presets** window, from where you can drag them into the view.

| To do this | Do that |
| --- | --- |
| Select an object or a lamp | Click it. Click an empty place to select nothing |
| Move it over the ground | Drag it. With `Alt` it goes up and down |
| Move it in one direction | Drag one of its arrows |
| Turn it, change its size | Choose **Turn** or **Size** (`R`, `S`), and drag a ring or a handle. `G` goes back to **Move** |
| Move in even steps | Tick **Snap**, or hold `Ctrl` |
| Duplicate, delete | `Ctrl+D`, `Delete` |
| Look around | Drag an empty place. The right button moves the view, and the wheel goes closer |
| Look at the selected object | `F`, or a double-click on it |

The **Inspector** lists what is in the scene. Select something there to change its colors, style and measures. **Spin**, **Float** and **Bass** let an object turn, float, or grow with the bass of the music, and **Stop** keeps it as it is at that moment.

**Falls** makes an object fall, bounce and push others that fall. Where it stands is where it starts. Then there are more buttons: **On a spring** hangs it from a point above it, **Jumps** gives it a push with every bar, and **Stands still** takes the physics away again. Press Play to see it.

**Add > Particles** puts fire, smoke, snow and more into the scene, and you can drag them like a lamp. **Add > Effects** has glow, depth of field and others for the whole picture.

An object from a file of its own comes with **Add > Object from a file (.msobj)...**. Shapes that stand in the scene without an object can only be changed in the script.

**Put on stage** shows the scene in the animation. What is seen there, and in the video, is what the scene's camera sees: turn the view to where it looks good, and choose **Camera > Put the scene's camera here**.

If the view is slow, choose **View > Half size**. Videos are always made in full quality.

In the script, this line shows a scene:

```masl shot
scene3d(0, 0, width, height, "scene.msscene")
```

The stage shows open shaders and 3D files as they are in their tabs, saved or not. Save them before you close Studio.

## Making a video
**Export video...** in the Timeline window makes an `.mp4` or `.webm`. Choose the size, the quality, which shots, and which sound. It needs FFmpeg.

If the script names an audio file, its sound is used. If not, the video gets the song of the project.

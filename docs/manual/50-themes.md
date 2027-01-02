# Themes
group: Look
about: Changing colors, shapes, fonts and the background of Studio.
file: .mstyle

## Making one
1. Choose **View > Theme > New theme...**, or **Edit a copy...** to start from the theme in use.
2. Write on the left. The window changes while you type, and the file is saved by itself.
3. **Show the folder** opens the folder of the theme. Put fonts and pictures there.
4. **Export .mtheme...** makes one file to share. Others drop it onto their window.

If you can't read anything any more, press `Ctrl+Shift+F12`.

```mstyle
theme "Night Fair" { author = "You" }

palette {
    lamp = #FF9A5A
    sky  = #160C22
}
colors {
    background = sky
    text   = #FFF0E4
    accent = lamp
    violet = turn(lamp, -90)
}
shape { rounding = 12  window_opacity = 90% }
```

You only need to write what you want to change. Colors that you leave out are made from the ones that are there. Start with `background`, `text` and `accent`.

## Colors by calculation
| You write | What you get |
| --- | --- |
| `#FF9A5A`, `#FF9A5A80` | With the last two, how solid it is |
| `rgb(255, 154, 90)`, `hsl(23, 100, 68)` | Red, green and blue from 0 to 255, or hue in degrees with strength and lightness in percent |
| `mix(a, b, 30%)` | Between two colors |
| `lighten(c, 10%)`, `darken(c, 10%)` | Closer to white, or closer to black |
| `saturate(c, 20%)`, `desaturate(c, 20%)` | Stronger or grayer |
| `turn(c, 90)` | Another hue, by degrees |
| `alpha(c, 50%)` | Half see-through |
| `contrast(c)` | Black or white, whichever can be read on it |

## Shape
| Setting | Up to |
| --- | --- |
| `rounding` | 24, corners of windows |
| `field_rounding`, `tab_rounding` | 16 |
| `border`, `field_border` | 3 |
| `scrollbar` | 6 to 24, how wide |
| `window_opacity` | 30% to 100% |
| `padding`, `spacing` | One number, or two for left-right and up-down |

## Fonts and pictures
```text
fonts {
    ui   = "Rounded.ttf", 16
    code = "Mono.ttf", 15
    fallback = "NotoSansJP.ttf"
}
images {
    background = "fair.png", fit: cover, opacity: 60%
    logo = "logo.png"
}
```

`fallback` is used for letters that the others don't have, such as Japanese. `fit` is `cover`, `contain`, `stretch`, `tile` or `center`. The logo is shown in the Welcome window.

To let the picture shine through, set `window_opacity` below 100%.

`shader = "waves.mssl"` in `images` draws a moving background instead.

## All colors
<!-- list:theme_colors -->
| Color | Where it is |
| --- | --- |
| `background` | Behind all windows |
| `canvas` | Drawing areas: timeline, piano roll, graphs |
| `window` | Windows |
| `panel` | Boxes inside windows |
| `popup` | Menus and tooltips |
| `field` | Text fields, sliders, checkboxes |
| `field_hover` | A field under the mouse |
| `field_active` | A field in use |
| `button` | Buttons |
| `button_hover` | A button under the mouse |
| `button_active` | A pressed button |
| `header` | Section headers and chosen rows |
| `header_hover` | A header under the mouse |
| `header_active` | A pressed header |
| `title` | Title bars |
| `title_active` | The title bar of the window in use |
| `menu` | The menu bar |
| `tab` | Tabs of windows |
| `tab_hover` | A tab under the mouse |
| `tab_active` | The tab in front |
| `scrollbar` | Scroll bars |
| `scrollbar_hover` | A scroll bar under the mouse |
| `border` | Lines around and between things |
| `text` | Text |
| `text_dim` | Less important text |
| `accent` | Checkmarks, sliders, the playhead, what is chosen |
| `accent_bright` | A slider in use |
| `primary` | The main button of a dialog |
| `primary_hover` | The main button under the mouse |
| `violet` | The Animate tab and second accents |
| `amber` | Keyframes and bars |
| `rose` | Voices and errors in code |
| `blue` | Audio and links |
| `good` | Messages when something went well |
| `warn` | Warnings |
| `bad` | Errors, clipping, delete buttons |
| `selection` | Selected text |
| `code_background` | The code editors |
| `code_text` | Code |
| `code_comment` | Comments |
| `code_string` | Strings |
| `code_number` | Numbers |
| `code_color` | #colors |
| `code_keyword` | Keywords |
| `code_control` | if, for, return |
| `code_builtin` | Built-in names |
| `code_function` | Functions |
| `code_note` | Notes and chords |
| `code_drum` | Drum hits |
| `code_param` | Parameters |
| `code_operator` | Operators |
<!-- /list -->

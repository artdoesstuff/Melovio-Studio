# Scene files
group: Music
about: The words of scenes, and describing a place of your own in a .wscene file.
file: .wscene

## Words
A scene is a text with some of these words, in any order.

<!-- list:scenes -->
| | Words that mean the same |
| --- | --- |
| Places | `beach` `sea` `seaside` `ocean` `shore` `coast` `waves` |
| Places | `forest` `woods` `woodland` `trees` `jungle` |
| Places | `home` `house` `room` `bedroom` `cabin` `cottage` `indoors` `inside` `window` |
| Places | `street` `city` `town` `road` `downtown` |
| Weather | `rain` `rainy` `raining` `rainfall` |
| Weather | `storm` `stormy` `thunderstorm` `thunder` |
| Weather | `wind` `windy` `breeze` `breezy` |
| Time | `day` `daytime` `noon` `afternoon` `sunny` |
| Time | `evening` `dusk` `sunset` |
| Time | `morning` `dawn` `sunrise` |
| Time | `night` `midnight` `nighttime` |
| Things | `fire` `fireplace` `campfire` `bonfire` `hearth` |
| How much | `busy` `lively` `crowded` |
| How much | `drizzle` `drizzling` |
| How much | `heavy` `pouring` `downpour` |
| How much | `light` `gentle` `soft` |
| How much | `quiet` `calm` `still` `peaceful` `lonely` `empty` |
<!-- /list -->

Without a time it is day. Without `light` or `heavy` it is in between.

## A place of your own
The Sound tab makes one with buttons and sliders: **Scenes > Make a part (.wscene)**. The file is short, so you can also write it, there with **As text** or in any text editor. Save it as `harbour.wscene`, and add it with **Use in my scene** or **Add my own part (.wscene)...**. The name of the file can't have spaces.

```wscene
# harbour.wscene
words harbour port
kind place
space size=80 t60=1.2
bed water : surf level=-36 swell=5 slow=11
event horn : ship level=-28 rate=0.6 dist=200..600
event gulls : gull|bird_rise level=-31 rate=4 voices=3 count=2..6 gap=0.4..0.6 dist=20..80 not=night
```

Then use it with other words: `harbour.wscene at night`. In a score, write `scene "harbour.wscene at night"`.

## Lines
| Line | What it does |
| --- | --- |
| `words` | The words that stand for this part |
| `kind` | `place` `weather` `time` `thing` or `amount` |
| `space size=80 t60=1.2 damp=0.6` | The room: how big in metres, how long it echoes in seconds |
| `indoors` | Other sounds come through the walls |
| `bed name : sound ...` | Something that is always there, such as water or wind |
| `event name : sound ...` | Something that comes and goes, such as a bird or a car |
| `rate 0.5` | Makes the events of the whole scene rarer, or more frequent |

A sound is a name from [All sounds](24-sounds.md), an emoji sound, one of the scene sounds below, or a `.wsfx` file next to the scene. With `a|b` one of them is picked each time.

## Options for beds
| Option | What it does |
| --- | --- |
| `level=-36` | How loud, in LUFS. -24 is clearly heard, -45 is faint |
| `swell=5 slow=11` | Rises and falls by 5 dB, over about 11 seconds |
| `gust=4` | Moves with the wind, by 4 dB |

## Options for events
| Option | What it does |
| --- | --- |
| `level=-28` | How loud at its loudest |
| `rate=4` | How often in a minute |
| `voices=3` | How many different ones, each in its own place |
| `count=2..6 gap=0.4..0.6` | How many sounds in a row, and the seconds between them |
| `loose=0.3` | 0 is an even pace like steps, 1 has no pace, like fire |
| `dist=20..80` | How many metres away |
| `pan=-0.5..0.5` | Where it may be, from left to right |
| `dur=6..11` | How long each one is |
| `pitch=3` | How many semitones higher or lower each may be |
| `walk=1.4` | Walks past at this many metres per second |
| `moves` | The sound moves by itself |

## When something is heard
`if=rain` plays only if the scene has rain, and `not=night,rain` only if it has neither. That is how the parts know each other.

## Two versions
Write an option twice, the second time with `:2`, to give your place a second version: `level=-36 level:2=-42`.

## Sounds of the built-in scenes
<!-- list:scene_sounds -->
`bird_chirp` `bird_rise` `bird_trill` `bird_twitter` `bird_whistle` `car_dry` `car_wet` `city_hum` `creak` `cricket_chirp` `cuckoo` `dog_bark` `drip` `fire_snap` `fire_tick` `gull` `hearth` `house_hush` `leaves_rustle` `owl_hoot` `rain_heavy` `rain_patter` `rain_roof` `rain_soft` `rain_steady` `rain_window` `step` `step_wet` `surf` `thunder` `wave` `wind_howl` `wind_soft` `woodpecker`
<!-- /list -->

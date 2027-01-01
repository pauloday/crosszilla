# Directions

A `.route` file has the way to a place, turn by turn. It is a text file, so it can come from a program, or be written by hand. Crossguide does not look for a way itself yet.

## Onto the reader

Put the file in the `/directions` folder of the card, or anywhere it lands in the top folder: sent over Bluetooth or Wi-Fi, or copied with a computer. Opening Directions in the map menu moves `.route` files from the top folder to `/directions`. Two files of the same name are both kept.

Android may not offer Bluetooth for a kind of file it does not know. Name the file `.route.txt` then; the `.txt` goes when it is moved.

Which steps are crossed off is not in the file but in `/.crosspoint/directions.json`. A file with other contents starts with none.

## Format

UTF-8, one `key = value` on each line, in parts that begin with a name in brackets. Lines that begin with `#` are comments. What the reader does not know it skips.

```ini
# Crossguide directions
[trip]
name = Memorial Union to Olbrich Gardens
from = 43.07630,-89.39970 Memorial Union
to = 43.09280,-89.33550 Olbrich Gardens
leave = 2026-06-02 14:22 -05:00

[leg]
mode = walk

[step]
turn = left
road = North Park Street
text = Turn left onto North Park Street
distance = 554
time = 393
line = 43.07702,-89.40073 43.07692,-89.40062 43.07675,-89.40059

[leg]
mode = bus
route = C
toward = Sprecher
leave = 2026-06-02 14:33
arrive = 2026-06-02 14:57

[step]
turn = board
place = W Johnson at East Campus
stops = 23
line = 43.07194,-89.39803 43.07199,-89.39769

[step]
turn = get-off
place = Atwood at Lakeland
```

The smallest file is a list of steps with only a `text` each. It is then a list to check off, without a map:

```ini
[step]
text = Turn left at the big oak tree
[step]
text = The door is green
```

### `[trip]`

Once, at the top. All of it can be left out.

| Key | Value |
| --- | --- |
| `name` | In the list of saved directions. Without it, the name of the file |
| `from`, `to` | Latitude, longitude and a name, or only a name. The name of `to` is the title |
| `leave` | For a trip by bus or train: the date and time it begins |

### `[leg]`

Before the steps of each part with its own way to travel. Without one, all steps are on foot.

| Key | Value |
| --- | --- |
| `mode` | `walk`, `bike`, `drive`, `bus`, `tram`, `train` or `ferry` |
| `distance`, `time` | Meters and seconds. For a ride, where its steps do not say |
| `route`, `toward` | The line to get on, and where it goes |
| `leave`, `arrive` | When the ride begins and ends |

### `[step]`

One for each thing to do, in order. `line` goes from this step to the next one.

| Key | Value |
| --- | --- |
| `turn` | `start`, `straight`, `left`, `right`, `slight-left`, `slight-right`, `sharp-left`, `sharp-right`, `keep-left`, `keep-right`, `u-turn`, `merge`, `exit-left`, `exit-right`, `roundabout`, `stairs`, `elevator`, `escalator`, `board`, `ferry`, `get-off` or `arrive` |
| `road` | The street after the turn |
| `text` | The whole instruction, shown where there is no `road` |
| `distance`, `time` | Meters and seconds to the next step |
| `line` | The way to the next step: `latitude,longitude` pairs with blanks between them. It can be given more than once, to keep lines short |
| `place` | The stop, for `board` and `get-off` |
| `at` | When: a date and time. Without it, that of the leg |
| `stops` | How many stops the ride has |

Dates and times are `2026-06-02 14:33`, as the clocks there show them. A time zone behind them is skipped.

Limits: 1 MB, 2,000 steps and 60,000 points a file, 200 files.

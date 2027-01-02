# The look of a device

What the owner of this project has asked for, again and again:

- **The thing itself stands on the desk**, and not a panel with its picture on it. The Tesla coil is a coil, the spring box is a cigar box, the drill lies there with its wood.
- **Hands need large targets.** Parts that are played stand close together without gaps, and large: at least 9 pixels wide, better 20. Hitting between two parts always hits one of them.
- **It has to look like pixel art**: clear blocks of colour and dark edges, and no thin grey lines.
- **Home-made and used**: tape, screws, scratches, a wire that is too long. Not too many.
- **No hands in the picture**, no cross hairs, no advertising. No names of people on the front, and no name of a maker except `PUREBLOOD`. The source of an idea belongs in the article.
- Something moves when it sounds, and it is the part that makes the sound. Not only a lamp.

## How it is drawn

`still_key` draws once, and its picture is kept. Knobs come on top by themselves, labels don't. `moving_key` draws in every frame: only what changes, and the ground below it first, as `draw_parts` in `springs.blood` does. Coordinates count from the corner of the box. What stays at 0 is a hole: the desk shows there and takes the clicks. Such a box needs its own shape in `draw_shadow`.

| Call | What it draws |
|---|---|
| `p.box(x, y, w, h, color)` | A rectangle |
| `p.soft(x, y, w, h, color)` | One with round corners. First `INK`, then one pixel smaller in colour |
| `p.disc(x, y, r, color)`, `p.stroke(x0, y0, x1, y1, color)` | A disc, a line in `f64` |
| `p.dither_even(x, y, w, h, color, 0.5)` | Every second pixel: shadows |
| `p.dither(x, y, w, h, color, { u, v => 0.5 })` | The same with a gradient |
| `p.centered("TONE", x, y, CREAM)` | A label in capitals. `p.words` has small letters |
| `jack(mut p, x, y)` | A jack, at the same place as in `make_node` |
| `grit(x, y)` | A number from 0 to 1 that is always the same there: wood, rust, cloth |

Colours: `skin(kind)` has five shades of the device, dark to light. Besides those take `INK`, `WHITE`, `CREAM`, `RED`, `GOLD`, `COPPER` and `STEEL0` to `STEEL3`. Light comes from the upper left: a bright line on top, a dark one below, and a shadow of `INK` as `dither_even` to the lower right.

## Room

- A pedal is 62 by 94. Large devices are about 210 by 150. The desk is 640 by 400 with the tray, so nothing is higher than 200.
- Knobs are 33 pixels apart if they have names of six letters, and 24 if short. The label stands 12 below the middle. Jacks are 14 from the edge, in one row with the knobs.
- The places of parts are functions, such as `part_x` and `part_at`, and both the picture and the mouse use them. Then they can't drift apart.

## The icon

In the tool tray, 36 by 28 around its middle: the one part that nobody mixes up with another device, large. No text.

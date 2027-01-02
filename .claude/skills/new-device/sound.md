# The sound of a device

## Who makes it

| Way | When | What it costs |
|---|---|---|
| A Pure Data patch in `patch.blood` | Oscillators, filters, noise, delays, resonators, envelopes | One function. The page "Inside" comes for free |
| `Sampler` of the soundbank | It plays recordings | Slot numbers in `Node.lanes`, and the action `Pick`. See `stepper.blood` |
| Blood in the sound block | A chip, a simulation, grains, pitch by single samples | Its own struct, a place in `Sound` in `host.blood`, a channel, `Patch.native` for the page, and one block of delay each way |

The third way has more traps than the other two together. Pure Data without its own objects already did springs, a drill, a Benjolin and a Tesla coil.

## Writing the patch

`p.stage(TITLE, column, row, sentence)` begins a step, and everything after it belongs there. There is room for columns 0 to 5 and rows 0 to 2. At least four steps, each one connected, and each knob in one of them.

| Helper | What it makes |
|---|---|
| `p.obj("vcf~ 50", [a, b], [hz, q])` | An object, and the cords to it. Everything in the first list goes to the first inlet and is added up. In the second list each one has an inlet of its own: `hz` the second, `q` the third |
| `p.glide("name")` | What `send_knob` puts under that name, as a signal that glides in 40 ms |
| `p.scale([x], "name")` | The same, multiplied |
| `p.soften([x])` | Bends loud peaks, and never gets louder than 1 |
| `p.input()` | The IN jack, without clicks when a cable changes. `p.input(1, true)` has the stereo difference in `p.side` |
| `p.output(x, [side])` | The OUT jack and its meter. Each device ends with it. It sends both signals of the cable |
| `p.piezo([x])` | A cheap contact microphone |
| `p.copy = true` | The same step again, for eight strings or six voices: pass the number as the last argument of `stage`, and only the first one is drawn |

Names of delay lines and receivers have `${p.id}` in them, or two boxes of a kind share them. Write `\\$$1` for the `$1` of a message.

## What keeps it safe

- **Every loop is limited.** `clip~` or `soften` inside anything that feeds back, and a gain below 1. Loops through `delwrite~` and `delread4~` are at least one block long, 1.45 ms, so nothing above 690 Hz can be tuned that way. Use `vcf~`, `bp~` or `rpole~` for higher ones.
- **`hip~` in every loop**, or a constant voltage piles up.
- **Filters that ring** need a push and not a step: 3 ms long, as in `springs`. `vcf~` gets loud with a high Q, so turn its output down as Q goes up.
- **The output is soft at the end**: `soften`, or a level that can't pass 1 with all knobs full.
- **Off is silent and cheap.** A switched-off device sends 0 as its level. If it must be cheaper, stop it: see `Sound.take`.
- **Chance**: `noise~` differs from box to box and from test to test. Test loudness, and not samples.

Knob curves are in `send_knob`: `curve(low, high, v)` for Hz and seconds, `std.f64.pow(2.0, v / 12.0)` for keys, and `std.f64.exp(-1.0 / (44100.0 * seconds))` for what is left after one sample in `rpole~`. Put the calculation there and not in the patch. A function that `show_knob` needs too stands in the device's own file.

## Hands and sound

`a.send("n${serial}-t$which", force)` sends a hit to `r ${p.id}-t$which`. Force goes from 0.3 to 1 by the place that was hit, so that a player can be loud and soft. Back from the sound come `n.level` for the lamp and, with a `print` of its own, other numbers: `j-` of JENTIK is an example.

## If Blood makes it

`where JENTIK` and `where NEO` show all places. In `host.blood` the kind is in the list of those that get a channel, its settings are messages such as `~r7`, and the box is taken away again when it closes. Never ask for memory in `tick`. Arithmetic is checked: wrap on purpose, with `@overflow(wrap)`. No NaN goes into anything that remembers. Time the slowest block too: `look` prints it, and the whole desk has 1.45 ms.

---
name: new-guest
description: Make a guest device for PureBlood, a `.pbd` file (one WebAssembly module, written in Blood, C or another language) that a player drops on the desk in the browser or on the Mac. Use it whenever someone wants a device as a file, a plugin, a wasm or SDK device, something to share without building the app, or wants to port a small effect or synth into a `.pbd`, and when a `.pbd` is refused, silent, too slow or looks wrong.
---

# A new guest device

A guest lives in one file and needs no change in PureBlood. A device that should be part of the app itself is made with the skill `new-device` instead. If it isn't clear which one is meant: a guest is for sharing and for trying things out, a built-in device for everybody who opens the app.

The interface and all limits are in `docs/guest-devices.md`. The templates hide most of it. Run the tool in `manticore/guests/`:

```sh
./pbd.mjs new springs --title "SPRING BOX"        # in Blood. --c makes it in C, --in DIR puts it somewhere else
./pbd.mjs look springs click:31,76 wait:1 knob:RATE,12
./pbd.mjs check springs
```

## 1. Decide before you write

Look up how the real thing works and what it looks like. Then settle in a few lines: what the hand does, whether sound comes in, the knobs, and whether it sounds by itself.

What a guest **can't** do: read files or recordings, use the microphone by itself, know the time or the tempo of another box, draw outside its case, or have more than one IN and one OUT. If the idea needs one of these, say so now. A short recording can be put into the file as numbers, if its owner allows that.

Somebody else's code: read its licence first, and put its notice into the folder and the name of its author into `about`. The chapter "How to port something" in `CLAUDE.md` is for larger ports.

**Blood or C?** Blood is the language of this project and checks its arithmetic. C makes smaller files, and much free sound code is in C already. Any other language works that makes WebAssembly without imports; then `docs/guest-devices.md` is the only guide, and `look` and `check` take the finished `.pbd`.

## 2. The files

| File | What it is |
|---|---|
| `device.blood` or `device.c` | The device. All of it is yours to change |
| `pbd.blood` or `pureblood.h` | What the host calls, and the tools. It stays as it is |

`new` copies a device that works, so there is something to hear and see at once. Replace it part by part, and delete what is left of WOBBLE or PLATES.

`SAYS` is what the device tells the host: size, knobs, pads, jacks, words. The host draws the knobs, the jacks and the words, and turns the knobs. The device draws everything else. Knobs and pads are numbered in the order of their lines.

**Two copies run for each box.** One makes the sound, the other one draws and takes the hands. Knobs and hands reach both. Only the 8 `lamps` go from the sound to the picture. So a picture that should follow the sound has to read `lamps`, and nothing else from the sound.

## 3. Sound first

After each step run `look`. Without `--sound`, a device with an IN jack gets three notes; `--sound drum`, `noise`, `none` or a WAV file gives it something else. `--sound burst` is one second of notes, which begins with the first action, and then silence: what you hear after it comes from the device. Use it for everything that echoes, records or loops. For each action you get the peak, the loudness, the pitch, how bright it is, and how much left and right differ. You can't hear it, so say that to the user, and give them `sound.wav`.

- A block is 64 frames. Work that is done once for a block is cheap, and the sine, the power and the exponential in every sample are not. Aim below 20 microseconds for a block, and 50 at most: a desk has 1451 for all its boxes.
- Make all memory at the start, for the highest sample rate that you allow. `check` fails if memory grows later.
- Knobs glide, or they click: `Glide` or `pb_glide`. So does everything that a hand switches.
- Feedback needs a limit and a way back: a soft ceiling inside the loop, and a number that is NaN is set to 0. `check` sends NaN in and listens whether the device recovers.
- Times and pitches go by the sample rate that the device gets at its start.
- Random numbers come from a seed, so that both copies and every host give the same.
- A level of about -20 to -12 dB when played fits the other boxes.

## 4. The picture

Open `box.png`, which has the start and the middle of every action side by side, and then `zoom.png`, which is the real program with knobs, words and cables from close by. `desk.png` has the whole desk, to compare its size and colours with the AMP.

- It should look like the thing itself standing on the desk, and not like a picture of it on a panel. `.claude/skills/new-device/looks.md` has the rules for pixels, light and shade; its functions have the same names in `Canvas`.
- Leave pixels at 0 and the desk shows there. The program makes the shadow from that shape, so draw none around it. Keep the holes where they are while it sounds: when they change, the whole desk is drawn again.
- Something has to move or light up when it sounds.
- Draw only when something has changed, and answer false otherwise. Steps of 10 to 15 in a second are enough for a movement.
- A pad is at least 12 pixels wide, and has a hint that says what the player does and hears.
- A cable leaves over the edge of the case that is nearest to its jack: IN to the left, top or bottom, OUT to the right, top or bottom. Put the jacks where that way crosses nothing.
- Words stay clear of knobs: a word stands 11 pixels below the middle of its knob.

## 5. Before you finish

1. `check` has 0 faults. Read each `look` line: it is right for this device, or a mistake. A drone sounds by itself, and an effect doesn't.
2. Each pad, and each knob at both ends, once in `look`. `knob:` takes the label, or a number that begins at 1, while the code counts from 0. Switch it off and on while it sounds.
3. State: what a hand has switched comes back after saving. `save` writes at most 256 bytes, and `load` takes any bytes at all.
4. Drop it on the desk: `open -n build/PureBlood.app` in `manticore/`, press PLAY, and pull the file from `build/guests/` onto the desk. In the browser, serve `build/web/PureBlood` after `./web/build.sh`. Cable it, save the desk, and load it again.
5. Tell the user where the `.pbd` is, how to play it, what you only measured, and that the same file works in the browser and on the Mac. The host for Linux has never been built.

A desk file knows a guest by the SHA-256 of its file. So every new build is another device for old desks: they show an empty case until the old file is dropped. Keep each version that you have given to somebody.

Commit the folder with the source, not the `.pbd`, and only when asked.

## If something is wrong

| What you see | Cause |
|---|---|
| IT ASKS FOR THINGS OUTSIDE ITS CASE | The module has imports. In C, a library function was used: take the ones in `pureblood.h` |
| IT DOESN'T ANSWER IN TIME | A loop without an end, or far too slow |
| IT HAS BROKEN DOWN | A trap. In Blood: an index too far, or a number that overflows. Use `@overflow(wrap)` where wrapping is meant |
| `undefined symbol: memcpy` or `memset` | The compiler made a call from a loop or a copied struct. Large structs go by pointer |
| The picture doesn't follow the sound | It reads a field that only the sound copy has set. Use `lamps` |
| Mac and browser differ | In C, another flag than those in `build.sh`; or a NaN, whose bits aren't the same everywhere |
| A box stops after a while | The bar says why. Play it longer: `look NAME wait:60` |

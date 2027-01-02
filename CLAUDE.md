# Porting C and C++ audio code to Blood

| Folder | What it is |
|---|---|
| `pd-blood/` | Pure Data's engine in Blood. `engine/` is the port, `clib/` its C interface, `parity/` compares it with libpd |
| `manticore/` | The macOS app, which is called PureBlood. Only folders, the namespace, desk files and the folder in Music keep its first name. `app/` is all Blood, `mac/host.m` only opens the window, files and audio devices. `linux/host.c` does the same on Linux, and `web/host.js` with `web/sound.js` in a browser |
| `blood/`, `libpd/` | Upstream checkouts, for reading. Don't change them |
| `amulet/`, `pd-blood-spike/` | Early attempts. Nothing uses them |

`workspace.blood` joins the packages. Git has `pd-blood/`, `manticore/` and the files beside them. `.gitignore` leaves out the other folders, the toolchain and everything that is built.

## Commands

```sh
R=$(git rev-parse --show-toplevel)
export PATH=$R/.toolchain/bin:$PATH BLOOD_CC=$R/.toolchain/clang/bin/clang
```

| Where | After a change, run |
|---|---|
| `manticore/` | `blood test .`, `blood lint .` and `./build.sh`, at the same time |
| `manticore/`, sound or drawing | also `build/PureBlood.app/Contents/MacOS/PureBlood --bench`, and `--run 12` for real audio |
| `pd-blood/` | `blood test .`, `blood lint .`, then `sh parity/run.sh` and `REOPEN=1 sh parity/run.sh` |
| FAMIKLON's own cartridge | `python3 cartridge/build.py`, which writes `app/cart.blood` |
| FAMIKLON's chips | `sh manticore/parity/console.sh <checkout of christopherpow/nes-test-roms>`. The number that passes must not fall |
| FOG's reference numbers | `sh manticore/parity/grains.sh <checkout of pichenettes/eurorack with stmlib>` |

`--shot` and `--sheet` in `mac/host.m` save a picture without opening a window. Look at one after every drawing change.

## How to port something

1. **Check the licence.** Keep the original's notice beside ours (`LICENSE-CLOUDS.txt`), and have `build.sh` copy it into the app.
2. **Read all of the original first**: the caller, the block size, the buffer sizes, what is reset and when. Most mistakes were in that frame, not in the formulas.
3. **Make the original run alone.** Write a small program like `parity/grains.cc`: fixed random seed, made-up input, all knobs redrawn now and then, every mode and quality, zeroed memory. Print a checksum every 500 blocks, and the loudest sample to see that it isn't silent.
4. **Port in the original's order of operations**, one file for each processor. Don't simplify floating-point formulas yet.
5. **Compare checksums in a Blood test.** All must be equal, not close. If one differs, print samples on both sides and find the first one that differs; it names the stage that is wrong.
6. **Only then connect it**: sample rate, knobs, panel, schematic, hints, tests through the real app.
7. **Say exactly what was compared.** "The core gives the same samples" is not "it sounds the same as the module". Name the modes, channels and qualities that are missing, and what differs around the core (rate conversion, limiter, knob curves, mono or stereo).

## Traps in the original code

- **Compile it with `-ffp-contract=off`** and without `-ffast-math`. Otherwise clang joins multiply and add, and the last bits differ from Blood.
- **Upstream can be broken.** In eurorack, `clouds/dsp/window.h` lost `done_ = false` in 2023, and the stretch mode is silent since then. Silence or nonsense from the reference: read the file's history. Mend a copy, never the checkout, and write down why.
- **Undefined behaviour**: a 32-bit shift by 32, signed overflow, memory that is never set, reads past the end of an array. Find out what the original hardware does, and do that on purpose.
- **Integer conversions**: float to int cuts toward zero, and a wide value put in `int16_t` or `uint16_t` drops bits without a word. Write each one out.
- **Shared random numbers**: the order of the calls is part of the result, also between left and right.
- **Precision**: a C literal without `f` makes the whole expression `double`. Use `f64` there, and turn back to `f32` where C does.
- **Tables**: look for the formula in the original's Python scripts, and check every entry. Some tables are rounded to ten digits before they become `f32`, and single entries can be odd.
- **Fast paths** may scale a little differently from the slow ones (32767 against 32768). Port both.

## Traps in Blood

- Keywords can't be names: `match` and `loop` needed other field names.
- Top-level names are shared by the whole namespace, `priv` or not: two files can't both have `priv const SEAM`. A test's name counts too: `test "free"` clashes with `fn free`.
- A plain `priv fn` is visible in sibling files of the package. A `priv fn Type.method` is not, and neither are the methods of a `priv struct`: for use in another file, both the type and the method must be `pub`. The error is "no method" or "no trait impl providing `new`".
- Arithmetic is checked. Code that relies on wrapping needs `@overflow(wrap)`, and so do the small `@inline` helpers that it calls.
- Ranges count in `u64`. Use `ZERO..n` for `i64`. Negative offsets need `i64` until the moment of indexing.
- An element of a `Vec` that is a struct is copied out: change the copy and put it back, or change `v[i].field` directly.
- `let` is mutable. There are no named arguments. `$$` writes `$`.
- `std.num` has `min`, `max` and `clamp` for integers, `std.f32` and `std.f64` for floats. The logarithm is `ln`. Counting bits is `x.popcount()`.
- Lists of floats need a type on the first number, or on the variable.
- Errors come in layers: names first, then types. Fix all of one layer before running again.
- Look a name up in `blood/std` or with `blood show --docs` before guessing. `blood/skills/blood/SKILL.md` is the language guide.

## Rules for sound

- A block is 64 frames, 1.45 ms. Measure the slowest block as well as the average: a transform does all its work in one block out of many.
- Make memory when a box is added or its mode changes, not in every block.
- Never let NaN or infinity into a memory that feeds back.
- Knobs glide to their value, or they click.
- Every cable carries two signals, `out-N` and `side-N`. A new box must send both, or the log fills up with "no matching send".

## A new box in PureBlood touches

Use the skill `new-device` for it. Its `device.py` puts the frame of a device into all these files, and shows and measures a box without the app. For a sticker and the research for its article, use `new-sticker`.

`rig.blood` (kind, knobs, buttons, messages, `show_knob`), `art.blood` (still and moving picture, tray icon, label), `patch.blood` (patch and schematic steps), `articles.blood` (its article, simple pictures and knobs in plain words), `schematic.blood` (explanations of new Pd objects), `app.blood` (buttons and hints), `host.blood` (only if Blood makes the sound), `save.blood` (its name in files, and any state besides knobs and switches), and tests for each.

Boxes stand on tables (`tables.blood`). The play mode puts the tables in a row, one against the other, with a line where they meet; `stage.blood` has the prepare screen and the view from the side, where `box_height` says how high a box is.

The pages about a box (key `I`) are an encyclopedia of experimental instruments: About, How it works, Inside. An article is about the whole family of instruments, in everyday words, and not about our box. Check every name and year against a source, and leave out what you can't find. Try what "Try this" says. `wiki.blood` draws them, and its tests fail if a text doesn't fit or a knob isn't explained. A new picture for a card is a formula in `window_at`.

The tool tray scrolls: its arrows and the wheel change `App.shelf`, so more kinds need no other change there.

Undo (`history.blood`) compares the whole desk, in the words of `save.blood`, after each action of the player. A new setting can be undone as soon as `save.blood` writes and reads it, and nothing else is needed. A new way for the player to change the desk must call `App.begin`. Many small actions that should be one step need their own `Grip`. A box whose sound can't be made again belongs in `holds_sound`.

A cable is a `Rope` (`rope.blood`): loose and swinging, or `laid` along a route, which is saved and goes along when its boxes move. Whoever changes a box's place by other means than the mouse needs `App.follow_plugs` before the desk is compared or saved.

The desk of the first start is the text in `starter.blood`, in the words of `save.blood`; `App.opening` makes it. `App.new` has the desk for tests, whose numbers many tests use. `build.sh` copies the recordings that `starter.blood` names into the app, where the host looks if the library doesn't have them.

There are three hosts. A new `mtc_*` function or a change in `mac/host.m` is needed in `linux/host.c` and `web/` too. In the browser the page and the audio thread share no memory: each has its own copy of the program, and `web/sound.js` gets messages, loops and the sound of the cutter.

In tests, `click` uses places on the desk as if it hadn't moved. A box at the far right between y 150 and 190 lies under the tab at the window's edge, which takes the click. Move the box to a free place first.

A device should look like the thing itself, standing on the desk, not like a picture of it on a panel. A box may have any shape: leave pixels at 0 and the desk shows there and takes the clicks. Such a box needs its own shape in `draw_shadow`.

Sound that leaves Pure Data for Blood and comes back is one block late each way. What a player adds to a loop has to be written where the loop was when it was heard (`LATE` in `looper.blood`).

The soundbank (`bank.blood`) is for every box that plays samples. Such a box keeps only slot numbers, in `Node.lanes` if it has rows, so that the bank's screen counts and sets them. Its button for a sound has the action `Pick`, which opens the bank and takes dropped files. On the audio thread it calls `Sampler.strike(serial, row, slot, ...)` and `Sampler.play(serial, line)`, and `Sampler.leave` when it goes; `stepper.blood` is the example. `Sampler.strike` with 0 as the owner is the player trying a sound out.

A slot says where its sound comes from: `kit 3`, `wav NAME.wav` in our folder in Music, or `lib FOLDER/PATH` in the library there. Desk files and undo only have that and the cut. The host reads a file again when `Bank.wants` names it.

The gongs (`talempong.blood`) use the same `Sampler`, in places after the sixteen slots, so the bank's screen and desk files don't know them. The box asks for its recordings in the library when it is on the desk, and makes gongs from waves if they aren't there.

The console (`nes.blood`, `nes_sound.blood`) runs in the sound block, in `bent.blood`, because the cable bends it at every sample. Its pictures go from the audio thread to the window through a small queue in `mac/host.m`. Cartridge files go the other way with the loops for tapes, one byte in each number. `console.blood` has the cartridges and the game pad of the desk. An instruction can take longer than a sample, so the processor runs ahead and the sound follows: without that, each picture makes a click. Never commit a cartridge of somebody else.

The library (`library.blood`) lies over the bank's screen. `read_library` in `mac/host.m` makes one text of all folders, from their `library.txt` or from the names of the files. The sound that is tried out sits in the cutter, so that cutting needs nothing more. `photo.blood` turns photos into pixel art when the host has read them. `library/SonicLab` is the work of Living Sonic Lab, without a stated licence; it is in Git because the owner of this project asked for it. Don't add other people's recordings, photos or texts without asking, and always give a `credit`.

A guest device (`guest.blood`, kind GUEST) is a box whose sound, picture and hands are in a `.pbd` file that the player drops on the desk. The program never runs such a file: the host does, and `docs/guest-devices.md` is the interface, with version 1. Nothing that a file or a desk file says about a guest is trusted: keep every limit there when you change a host. The skill `new-guest` and `guests/pbd.mjs` are for making one. Others get them from the repository `pureblood-sdk`, which `sdk/make.py` writes: change nothing there by hand, and run `make publish-sdk` when the owner wants it out. MEGAPHONE and GEIGER live in the repository `pureblood-devices`, with their source and their `.pbd` files. `guests/warm` is the example, `guests/hostile.py` writes files that behave badly, and no host may lose its sound or its window over one of them. `native/guest.c` runs the files for the Mac and for Linux with Wasmtime, which `native/wasmtime.sh` fetches into `.runtime/` with a pinned version and SHA-256; `web/guest.js` does it in a browser. After a change in either, `PureBlood --guest-check FILE` and `node parity/guest.mjs FILE` must print the same lines, and all files of `hostile.py` must leave the sound running. Nothing on the audio thread may compile, lock or ask for memory.

Freeing much memory on the audio thread is as slow as asking for it. The host keeps loopers of removed boxes for the next ones.

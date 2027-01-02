# Guest devices

A guest device is a box for the desk of PureBlood that lives in one file. The player drops the file on the desk, and the box is there: it makes sound, it is drawn, and it takes cables like every other box. The file ends in `.pbd`. It is one WebAssembly module, and it gets nothing from outside: no files, no network, no clock and no memory but its own.

This page is the interface between such a file and the program that runs it, which is called the host here. The interface has the version 1.

- `manticore/guests/warm` is the WARM pedal again, as a guest, written in Blood.
- `manticore/guests/template` is a small device in Blood to start a new one from, and `manticore/guests/template-c` one in C.
- `manticore/guests/pbd.mjs` is the tool for making devices: see the next part.
- `manticore/guests/build.sh NAME` builds the folder `NAME` to `manticore/build/guests/NAME.pbd`.
- `manticore/guests/hostile.py` writes devices that behave badly, for testing a host.

A device can be written in any language that makes WebAssembly without imports. Nothing in the interface is about Blood.

## Making one

In `manticore/guests`, with Node 22 or later:

```sh
./pbd.mjs new springs --title "SPRING BOX"      # a copy of the template. --c for C
./pbd.mjs look springs click:31,76 wait:1       # builds it, plays it, and writes pictures, a WAV and measured sound
./pbd.mjs check springs                         # looks for everything that a host or a player would trip over
```

A device is `device.blood` or `device.c`. The file beside it, `pbd.blood` or `pureblood.h`, has all functions that the host calls and a set of tools: gliding numbers, a filter, random numbers, and a canvas with boxes, discs, lines and dots. Nobody has to use them: the interface below is all that a host knows. `pureblood.h` needs no C library, because a device can't have one.

`check` runs the trial of the browser, reads the words as strictly as the program, turns all knobs to both ends, sends broken sound in, and compares two copies, other sample rates, what is kept, memory, time and silence. If the app for the Mac is built, it also compares the samples and the pictures of both hosts. It can't say whether a device sounds good.

## What the file has to have

The module has no imports at all. A host refuses a file with one, whatever it asks for. It exports its memory as `memory`, and these functions. A list is two numbers: where it is in the memory, and how many elements it has.

| Function | What it does |
|---|---|
| `pbd_version() -> i32` | The version of this interface that the file is written for. It is 1. A host refuses every other number, and says both numbers. |
| `pbd_alloc(size: i32, align: i32) -> i32` | Room in the memory of the file, which the host fills and reads. The host asks for all its room when the device starts, and never gives it back. A module in Blood has this function as `blood_alloc`, and a host takes that name too. |
| `pbd_describe(text, room) -> i32` | Writes what the device says about itself into `text`, and answers how many bytes. See the next part. |
| `pbd_new(rate: f32) -> i64` | Makes the device, for so many samples in a second. Answers a number that is not 0, and that all other functions get as `device`. |
| `pbd_sound(device: i64, knobs, count, sound, 128, out, 128, lamps, 8)` | Computes one block. `sound` has 64 frames of `f32`, left and right in turn, and `out` gets as many. `knobs` has one `f32` for each knob. `lamps` are 8 numbers that the device may set for its own picture. |
| `pbd_draw(device: i64, knobs, count, lamps, 8, time: f64, pixels, w*h) -> i32` | Draws the case into `pixels`, one `u32` for each pixel as `0xAARRGGBB`, and 0 where the case has a hole. `time` is in seconds. Answers 0 if the picture is the same as the last one. |
| `pbd_hand(device: i64, part: i32, x: i32, y: i32, phase: i32)` | A hand on the part number `part`: phase 0 is down, 1 is moved and 2 is up. The place is counted from the corner of the case, and it can be outside the case. |
| `pbd_save(device: i64, memory, 256) -> i32` | Writes what the device has to keep besides its knobs, and answers how many bytes, 256 at most. |
| `pbd_load(device: i64, memory, count)` | Takes back what was kept. No bytes at all is the device as it leaves the factory. The bytes can come from an older file or be broken. |

If the module has a function `_initialize` or `__wasm_call_ctors`, the host calls it once before everything else. A start function of the module runs too.

A block is 64 frames. The sample rate is 44100 in all hosts today, and a device has to work from 8000 to 192000.

## What the file says about itself

`pbd_describe` writes plain text: letters from the space to `~`, lines that end with a line feed, 8192 bytes and 96 lines at most, and 300 bytes in a line. Words are divided by one space.

```
name WARM GUEST
size 62 94
knob HEAT 13 18 0.35 0 1
pad 20 66 22 20 Step on it to switch it on or off
in 4 50
out 57 50
text 14 29 fff7e6 HEAT
about Distortion, as a guest: the WARM pedal again, in a file of its own.
```

| Line | Meaning | Limits |
|---|---|---|
| `name WORDS` | The name of the box. | 24 letters |
| `size W H` | The case in pixels of the desk. It comes before every line with a place. Without it the case is 62 by 94. | 40 to 300 wide, 40 to 200 high |
| `knob LABEL X Y START MIN MAX` | A knob with its middle at X, Y. The host draws it and turns it, and hands its value to `pbd_sound` and `pbd_draw`. | 16 knobs, 9 letters, 8 pixels from every edge, numbers within a million |
| `pad X Y W H HINT` | A part for the hand: a key, a switch, a plate. The device draws it. `pbd_hand` gets its number, counted from 0, and the hint is shown in the bar at the bottom. | 16 pads, inside the case, 4 pixels or more each way, 80 letters |
| `in X Y` | The IN jack. Its cable leaves over the nearest edge: left, top or bottom. | one, 4 pixels from every edge |
| `out X Y` | The OUT jack. Its cable leaves over the nearest edge: right, top or bottom. | one, 4 pixels from every edge |
| `text X Y RRGGBB WORDS` | Words in the small font of the desk, with their middle at X. A file has no font, so the host writes them. | 24 lines, 40 letters |
| `about WORDS` | What the device is, for its page (key `I`). | one line, 240 letters |

One line that makes no sense and the whole file is refused. The notice names the line.

## What a host does, and what it never trusts

A file may be anything. These are the limits, and every host keeps all of them.

| Limit | Value |
|---|---|
| Size of the file | 1 MiB |
| Memory of one device | 16 MiB. The browser checks after every call and stops the device; Wasmtime refuses the growth itself, and the device goes on |
| What it says about itself | 8192 bytes |
| What it keeps | 256 bytes |
| Knobs, pads, labels | 16, 16, 24 |
| Kinds of guests in one run of the program | 64 |

- The host refuses a file that is not WebAssembly, that has an import, that lacks a function or has one with the wrong number of arguments, or that has no memory. The hosts for the Mac and for Linux also look at the type of every argument and answer, which a browser can't see: write the types exactly as above.
- Every place that `pbd_alloc` answers is checked: not 0, a multiple of 4, and inside the memory with its whole size. The host reads and writes only the room that it asked for, and it looks at the size of the memory again after every call, because a device can make its memory grow.
- Every size that a function answers is checked against the room that it had.
- The text of `pbd_describe` is read by the program as carefully as a desk file. Numbers that are not numbers, places outside the case and lines that are too long are refused.
- Samples that come back are made safe in the program (`tame` in `host.blood`): nothing is louder than 4, and what is not a number becomes silence. So NaN and infinity never reach Pure Data or a memory that feeds back. A device can still be loud.
- The lamps are made safe on their way to the picture: a number beyond a million is 0.
- A picture is taken only if it has exactly the size of the case. The program sets every pixel that is not 0 to opaque, and draws knobs, jacks and labels over it. The shadow of a guest has the shape of its picture. Where the holes are should change only when a hand does something: each change makes the program draw the whole desk again.
- If a function traps, or breaks one of these rules later, that box is dead: its case stays on the desk, sound passes it unchanged, and the bar says why. Nobody knows what state such a device is in, so it is not called again.

## The time that a file may take

A host in a browser can't stop a function that never comes back. So it tries every file out first, in a worker, which it can end (`web/trial.js`). There every function is called: the start, the description, 64 blocks with each of the knobs at their start, at their lowest and at their highest, with random, silent, loud and broken sound, every pad pressed, moved and let go, the picture at several times, and keeping and taking back, also of 256 bytes of nonsense. The worker has 10 seconds to start and the file 2 seconds for all of it. A file that takes longer is refused.

This catches a file that hangs or is far too slow always. It does not catch a file that hangs later: after some thousand blocks, at a certain sound, or at a certain place of the hand. What happens then in the browser:

- In `pbd_sound`: the audio thread stands still, and no program can end it. The page notices that the sound has said nothing for about three seconds. It leaves that thread alone, starts a new one and sends it the desk again. All guests of that moment lose their files until the page is loaded anew, because nobody knows which one it was. Recordings on tapes and loopers are lost, and the old thread keeps a processor busy until the tab is closed. This was tried in Chrome only.
- In a function on the page (`pbd_draw`, `pbd_hand`, `pbd_save`, `pbd_load`): the page hangs, and the browser offers to close it. Nothing is lost that was saved.
- A block that takes 20 ms or longer, three times, stops that device. A block of the whole desk has 1.45 ms.

On the Mac and on Linux the host can stop a function that runs (`native/guest.c`). A file is tried out in the same way, on a thread of its own, with 2 seconds for all of it. After that:

- One call of `pbd_sound` may use 3 ms of the processor. A clock thread looks every millisecond, so the call is ended 3 to 5 ms after it began; 4.7 ms was the slowest block that was measured with a device that hangs. A block of the whole desk has 1.45 ms and the audio device asks for about 8 blocks at a time, so this costs one late buffer at most. Then that box is silent inside, sound passes it, the bar says `IT TOOK TOO LONG`, and all other boxes play on.
- A call on the window's thread (`pbd_draw`, `pbd_hand`, `pbd_save`, `pbd_load`) may use 100 ms. Then the same happens, and the window lives.
- A block that takes 3 ms or longer, three times, stops that device.
- The time of the processor is counted, not the time on the wall, so a call that the system held up is not taken for one that hangs.
- The audio thread compiles nothing, waits for no lock and asks for no memory. A file is read, checked, compiled and started on other threads, and the audio thread gets the finished copy through a queue. Only when a device is stopped there, Wasmtime asks for memory once, for what it says about the fault (6 to 14 times `malloc`, measured).

## Two copies of one device

In a browser the page and the audio thread share no memory. So each box runs its file twice: one copy on the page, which draws and takes the hands, and one on the audio thread, which makes the sound. A device must not expect that one copy sees what the other one did. This is how their state stays the same:

- **Knobs**: the program sends every change to both copies, and each call of `pbd_sound` and `pbd_draw` gets all values.
- **Hands**: every `pbd_hand` goes to both copies, in the same order. So a switch that the hand turns is on in both.
- **From the sound to the picture**: the 8 numbers in `lamps`. The sound copy sets them in `pbd_sound`, the host carries them over about 60 times a second, and the drawing copy gets them in `pbd_draw`. They are for lamps, meters and the like.
- **What is kept**: after each hand, the host asks the copy on the page with `pbd_save`. The program writes those bytes into desk files and uses them for undo. When a desk is loaded, a step is undone or a missing file comes back, both copies get the bytes with `pbd_load`.

So what a device keeps must follow from its knobs, its hands and the last `pbd_load` alone. What only the sound knows, such as a recording, is not kept and not seen by the picture, except through the lamps. The hosts for the Mac and for Linux keep to the same rules, so that a device is the same everywhere.

`time` in `pbd_draw` is the only clock, and the sound copy has none but the count of its blocks.

## The way of the sound

The box is a small Pure Data patch around the file, as for FOG. The cable brings the middle and the side of the sound, and the device gets left and right: middle plus side, and middle minus side. Its answer goes back the same way.

Sound that leaves Pure Data for the host and comes back is one block late: 64 samples, 1.45 ms. Nothing more is added. While a box has no file, the patch hands its input on to its output, so that the desk stays in one piece.

## Desk files

A desk file names a guest by the SHA-256 of its file, and repeats its parts, so that the case, the cables, the knobs and what was kept survive without the file:

```
box guest 300 100
module 1c9937de40be76291ca2bcad6ae3be96a2eef90b400238eba3c3adf0e6bb66ff
part name WARM GUEST
part size 62 94
part knob HEAT 13 18 0.35 0.0 1.0
...
knobs 0.35 0.55 0.7
memory 00
```

If the host doesn't have the file, the box is an empty case in its place, with its name, its knobs and its jacks, and the words `DROP ITS FILE HERE`. Sound passes it. When the file is dropped anywhere on the desk, every box that waits for it comes alive, with its knobs and with what was kept. If the file then describes other parts than the desk file did, the file is right: the box gets the parts of the file, and cables without a jack are taken away.

The `part` lines of a desk file are read with the same care as the text of a file. The browser keeps dropped files in its own store (IndexedDB, as `pbd` and the hash), beside the sounds and cartridges, so a desk opens again without a new drop. The Mac and Linux keep them as `HASH.pbd` in the folder `Guests` beside the cartridges, in `Manticore` in the Music folder, or in the folder that `PUREBLOOD_GUESTS` names, which the tests use. A desk file that was written in a browser opens on the Mac, and the other way.

## Between the program and a host

The program never runs a file. It tells the host what it needs, and the host answers. A host has to have all of this; `web/host.js` with `web/guest.js` and `web/sound.js` is the example in a browser, and `native/guest.c` the one for `mac/host.m` and `linux/host.c`.

| Function in `host.blood` | Meaning |
|---|---|
| `mtc_guest_module(app, hash, text) -> bool` | A file was checked: here is its SHA-256 as 64 small hex digits and what it says about itself. False if the program refuses it; the bar says why. |
| `mtc_guest_drop(app, hash, x, y) -> bool` | That file was dropped at this pixel. Boxes that wait for it come alive, or a new box comes. |
| `mtc_guest_next(app, out) -> size` | The next errand for the host, as text, or nothing. `open SERIAL HASH`: start the file for this box. `close SERIAL`: the box is gone, free everything. `hand SERIAL PART X Y PHASE`: call `pbd_hand` in both copies, then `pbd_save`. `load SERIAL HEX`: call `pbd_load` in both copies. |
| `mtc_guest_ready(app, serial, alive)` | The file of this box runs now, or has stopped. |
| `mtc_guest_state(app, serial, bytes)` | What the device keeps, after a hand. |
| `mtc_guest_picture(app, serial, pixels)` | A new picture. |
| `mtc_sound_guest_send(sound, serial, out[128]) -> bool` | On the audio thread: what the patch of this box sent in the last block, left and right. False if there is no such box yet. |
| `mtc_sound_guest_take(sound, serial, samples[128]) -> bool` | On the audio thread: the answer of the device, for the next block. |

A knob of a guest comes through the queue of messages, as the name `%` with a letter and the serial: `%c7` is the third knob of box 7. The sound engine ignores these names, and the host gives the value to both copies.

## What was measured

In the browser, with `warm.pbd` (30 KB) on a Mac with Apple silicon, in Chrome:

- The guest WARM and the built-in WARM give the same samples, bit for bit, 64 samples apart: a drone into the pedal into the plain input of the amp, 1500 blocks compared from block 600 on, knobs at their start. Not compared: turning knobs, where the built-in pedal glides with Pure Data's `line~` and the guest with its own count of blocks, and the switch.
- One call of `pbd_sound` takes 0.4 microseconds. A block of a desk with 1, 4 and 8 guests in a row takes 0.025, 0.031 and 0.039 ms, against 0.024, 0.030 and 0.037 ms with built-in pedals. A block may take 1.45 ms.
- Starting a copy on the audio thread takes 0.04 ms from a module that the page compiled, with 0.7 ms as the slowest of 200. The page compiles, and the audio thread only makes the instance.

## The Mac and Linux

`native/guest.c` runs the files with [Wasmtime](https://wasmtime.dev) 48.0.12, through its C interface. `native/wasmtime.sh` fetches the release for the computer from Wasmtime's page at the first build, checks its SHA-256 against the one that is written there, and keeps it in `.runtime/`, which Git ignores. Later builds need no network. Its licence (Apache 2.0 with the LLVM exception) goes into the app as `LICENSE-WASMTIME.txt`.

Why Wasmtime: the files use 128 bit vectors, because Blood makes them so, and a host has to end a call that runs. Measured with `warm.pbd` on a Mac with Apple silicon, 200000 blocks, all with the same checksum:

| Runtime | One block | Notes |
|---|---|---|
| Wasmtime 48, compiled (Cranelift) | 0.6 to 1.0 microseconds | Compiles the file in 6 to 16 ms. Ends a call by its epoch. Limits the memory. 12.6 MB more in the program |
| Wasmtime 48, its interpreter Pulley | 17 to 31 microseconds | Needs no right to make code |
| WAMR 2.4.6, fast interpreter | 15.5 microseconds | About 0.45 MB. Needs another library for the vectors, which its build fetches |
| wasm3 0.9.0 | - | Can't read the file: no vectors |
| wasm2c | - | Needs a C compiler on the player's computer |

The program grew from 3.5 MB to 16.1 MB, and the app from 12 MB to 24 MB.

Under the hardened runtime of macOS a program may not make code, unless it is signed with the entitlement `com.apple.security.cs.allow-unsigned-executable-memory`; `allow-jit` alone is not enough for Wasmtime, which was tried. `build.sh` signs without the hardened runtime, so nothing is needed today. A copy that is signed with it and without the entitlement notices that, and runs the files with Pulley: 8 guests then take 0.23 ms of a block instead of 0.05 ms. `PUREBLOOD_GUEST_INTERPRETER=1` asks for Pulley too.

Two ways to check a host without a window:

- `PureBlood --guest-check FILE [BLOCKS]` runs one device alone and prints checksums of its sound, its lamps, its picture and what it keeps. `node parity/guest.mjs FILE [BLOCKS]` prints the same lines with the code of the browser. All lines must be equal.
- `PureBlood --guest PNG SECONDS FILE [DESK [OUT]]` drops a file on the desk, or opens a desk, plays without the audio device, and prints checksums, the slowest block and the notices. With `PUREBLOOD_LISTEN=1` it plays through the audio device.

What was measured on the Mac:

- `--guest-check` and `parity/guest.mjs` print the same 25 lines over 8000 blocks for `warm.pbd`, the template and three files of `hostile.py`, also with Pulley.
- A whole desk with 1 and 8 guests gives the same samples for 12 seconds as the code of the browser in Node with the same order of calls, the same picture in every pixel, and the same desk file.
- All 41 files of `hostile.py`: none stops the sound or the program. Those that hang or trap later are stopped as said above.
- A block of a desk with 1, 4 and 8 guests takes 0.030, 0.039 and 0.053 ms, against 0.029, 0.035 and 0.044 ms with built-in pedals. Through the audio device, 12 seconds with 1, 4 and 8 guests had no late buffer.

Known differences and holes:

- A file that makes its memory grow beyond 16 MiB is refused in a browser and goes on without the growth on the Mac.
- A file that hangs in `pbd_draw` after it was let in hangs the page in a browser, and is stopped on the Mac.
- The host for Linux has the same code, but it was never built or run on Linux: only its syntax was checked on a Mac. Take it as untested.

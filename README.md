# PureBlood

A desk of pixel art noise machines, and under it Pure Data, written in the [Blood](https://github.com/anomalyco/blood) language.

![The first screen](docs/splash.png)

![The first desk: a sequencer, two tapes, a kalimba, a keyboard, a mixer and effects](docs/desk.png)

![The right side of the desk, with a second sequencer, a FOG, a mixer and a talempong](docs/desk-right.png)

## Build and run

You need a Mac with Apple Silicon, macOS 15 or newer, the Xcode Command Line Tools, and Blood. It was made with Blood 0.0.28.

```sh
curl -fsSL https://blood-lang.org/install.sh | sh
export PATH="$HOME/.blood/bin:$PATH"

git clone https://github.com/BauhouseConsorxium/PureBlood.git
cd PureBlood/manticore
./build.sh
open build/PureBlood.app
```

If Blood can't find a suitable clang, set `BLOOD_CC` to the path of one.

### Linux

On Linux, `linux/host.c` takes the place of `mac/host.m`. You need Blood, a C compiler and SDL2 (`libsdl2-dev`) to build it, and `ffmpeg` and `zenity` to run it. It was tried on Linux Mint 22.3 with X11, on x86-64.

```sh
cd PureBlood/manticore
./linux/build.sh
build/linux/PureBlood/PureBlood
```

Use `Ctrl` where this page says `Cmd`. `F11` fills the screen, and the wheel with `Shift` moves the desk. To have the whole library, link it: `mkdir -p ~/Music/Manticore/Library && ln -s "$(cd ../library/SonicLab && pwd)" ~/Music/Manticore/Library/`.

### In a browser

```sh
cd PureBlood/manticore
./web/build.sh
python3 -m http.server -d build/web/PureBlood
```

PureBlood is online at https://pureblood.bauhouse.cc. Its owner updates it with `npx wrangler deploy -c web/wrangler.jsonc`.

`make deploy-web` in the root of the project builds it and puts it on our site.

For your own build, open http://localhost:8000. You need `wasm-ld`, a clang that can make WebAssembly (`brew install llvm lld`), and Python 3. With `ffmpeg` the recordings become FLAC, and the download is less than half as large. The folder `build/web/PureBlood` works on any web server; for the microphone it has to be `https` or `localhost`. Sounds and cartridges that you bring along stay in your browser, and SAVE downloads the desk. The page has the recordings of the first desk and the talempong; `./web/build.sh --library` adds the whole library, which is much larger. Those recordings belong to Living Sonic Lab, so ask there before you put the page on the internet.

A finger works as the mouse, and a finger that rests is the right button. It was tried in Chrome and Firefox on a Mac.

## Prepare the tables

After the first screen you set up the floor of your gig: up to four tables, small or long, moved and turned into a row, an L or a U, with school wood, clean wood, black cloth or a flight case on top. School wood comes with the scratches and the correction fluid of whoever sat there before. The TABLES button brings you back at any time, and the sound goes on.

While you play, the tables stand in a row from left to right. The photo in the corner shows how they really stand, and a yellow line marks the part that you see. Click a table in it to go there.

## Play

The first desk plays by itself: a quiet beat with a gandang and a kolintang, a sape at half the tempo, and two tapes that record a slow phrase and repeat it. It is all in C major, and the white keys and the kalimba fit in. The second table has a talempong, springs, mosquito larvae and a looper to try. Seven recordings by Living Sonic Lab for this desk are inside the program, so it needs no library.

- Drag a cable from an OUT jack to an IN jack. An input takes one cable, an output several. A new cable hangs freely.
- Hold a cable with the mouse and run along it, as you smooth a thread between two fingers: the slower or the more often, the straighter it gets. Pull to a side to lay it somewhere else: where you let go, or rest for a moment, it stays, whatever you do with the rest of the cable. TIDY and LOOSE give these places up. Right click it for a small menu: TIDY evens out its bends, a bit more each time, LOOSE lets it hang, and UNPLUG takes it away.
- Click a tool in the tray to put it on the desk, or drag it there. Drag a box back to the tray to put it away.
- Drag knobs up and down, or turn the mouse wheel over them.
- The desk goes on to the right. Drag it, or click the tab at the edge.

| Key | What it does |
|---|---|
| `A` to `L`, and `W E T Y U O P` | Play the keyboard |
| `1` `2` `3` | The looper: record, play or add a layer; stop (hold it to clear the loop); undo |
| `Space` | Start all sequencers together, or stop them |
| `B` | Open the soundbank |
| `M` | Make the photo of the setup large, hide it, or make it small |
| `I` | Show how the box under the mouse works |
| `Delete` | Put away the box under the mouse |
| `Cmd S`, `Shift Cmd S`, `Cmd O` | Save, save as, load |
| `Esc` | Back to the first screen |

Cmd Z undoes up to 200 steps, and Shift Cmd Z does them again: boxes, cables, knobs, switches, formulas, tables, and even CLEAR and LOAD. A tape or a looper that comes back still has its sound, as long as the sound engine had room to keep it. What you recorded, or a cassette that you changed, can't be undone.

The buttons at the lower right open a page about the program and the people behind it, save the desk in a `.manticore` file, load one, or clear the desk. The file has the tables, boxes, knobs, formulas, stickers and cables, but not the sounds on tapes and in loopers.

Click a cassette to load a sound file (M4A, MP3 or WAV) and choose the part that loops.

## The soundbank

![The step sequencer](docs/sequencer.png)

![The soundbank, with sixteen slots](docs/soundbank.png)

Sixteen short sounds that every box can use. Twelve are there from the start, made from waves and noise. Open the bank with BANK, `B`, or a click on a sound's name in the sequencer: then the sound that you click goes to that row. Keys `1` to `8` and `Q` to `I` play the slots.

Drop a sound file on a slot, or on a row of the sequencer, and choose the part that plays, as with a cassette. Click a slot twice to cut its sound again. A changed sound changes in every box that uses its slot.

A `.manticore` file remembers each slot and its cut. The sounds themselves are WAVs in `Music/Manticore`, so bring those along if you take a desk to another Mac.

### The library

LIBRARY at the bottom of the desk, or `L` in the soundbank, opens the library: folders full of sounds, in groups, with a text about each instrument and who recorded it. Click a sound to hear it, choose a slot, and put it there. The arrow keys work too.

Every folder in `Music/Manticore/Library` is a part of it. The folders inside become groups and instruments. To tell more about them, put a file `library.txt` in the folder:

```
name My recordings
about What these sounds are.
credit Recorded by somebody, 2026
group bamboo|Bamboo|Bali
text About the whole group.
part bamboo/rindik|Rindik
picture bamboo/rindik/photo.jpg
text About this instrument.
more Small print.
sound do-1.wav
sound re-1.wav
```

Paths begin at that folder, and every line is one paragraph. PureBlood turns the photo into pixel art by itself; one without a background looks best. Without a `library.txt`, it takes the first picture in the folder of an instrument. The credit is always in sight, also in the soundbank when a slot has one of these sounds. Desks only keep the place of a file, so the sounds have to stay in the library.

`library/SonicLab` has notes of 35 Indonesian instruments, with texts and photos, from [Living Sonic Lab](https://sonic-lab.isi.ac.id) of ISI Yogyakarta. To use them, copy that folder into `Music/Manticore/Library`. They belong to the lab, and its site states no licence: ask there before you pass them on or publish something made with them. [INDEX.md](library/SonicLab/INDEX.md) lists all files and where they come from.

## The boxes

| Box | What it is |
|---|---|
| KEYS | A small keyboard with five voices |
| LINE IN | The Mac's microphone or audio input |
| TAPE 4.0, TAPE 5.3 | Cassette players with tape loops, variable speed, wow and age |
| MIXER | Four channels with tone and level |
| WARM, ECHO, HALO | Pedals: overdrive, tape echo, reverb |
| DELAY | A digital delay with tap and hold |
| NEO 8BIT | A bytebeat synthesizer after the 8Bit Mixtape Neo. You write its formula |
| DRONE | Six square wave oscillators, as in DIY noise boxes, and a copper plate to touch |
| BENJOLIN | After Rob Hordijk's Benjolin: two oscillators, a rungler and a filter |
| FOG | After Mutable Instruments Clouds: grains, stretch, looping delay and spectral, in 16 or 8 bit |
| TESLA | A Tesla coil that plays notes with sparks, by itself or following its input |
| LOOPER | Two pedals, layers, undo, reverse and variable speed |
| KALIMBA | A thumb piano with a pickup and a preamp: pluck the tines, or drag across them |
| SEQUENCER | Four rows of eight steps that play the soundbank, with swing, and tuning and level for each row |
| FAMIKLON | A game console with an open cartridge and a small television. Clip a wire to its contacts, and a cable or a knob bends picture, music and program |
| TALEMPONG | Twelve bronze gongs in two wooden racks, as the Minangkabau of West Sumatra play them sitting. Click a gong or drag across. It plays recordings by Living Sonic Lab from the library, and makes its gongs from waves if they aren't there |
| DRILL | An electric drill with two piezo discs, as a noise generator. Hold the trigger or lock it, switch the hammer on, and drill into wood, steel, brick or tin |
| SPRINGS | A cigar box with two springs, two wires and a fork on a piezo disc. Click to pluck, drag along a part to bow it. Sound in its IN jack shakes the springs, as in a spring reverb |
| JENTIK | Mosquito larvae swim between a light and a sensor, and their shadow plays an 8-bit chip, after the Nyamuk Synthesizer by dusjagr and Hackteria (Yogyakarta, 2014). Click the water to knock, hold to cover the light. Sound in its IN jack shakes the water |
| GUEST | An empty case for a device that somebody else wrote. Drop a `.pbd` file on the desk and it becomes that device, with its own sound, picture, knobs and jacks. See [Guest devices](#guest-devices) |
| STICKER, JNB, BENGAWAN, BAUHOUSE | Merchandise, no sound: drop a sticker on a box and it moves with the box. Press `I` to read about the scene behind it |
| AMP | The speakers |

Most boxes are small Pure Data patches, made when the box is put on the desk. The NEO's chip, FOG, LOOPER, SEQUENCER, TALEMPONG, JENTIK and FAMIKLON compute their sound in Blood. Press `I` over a box to read about it. There are three pages:

- **About**: what kind of instrument it is, where it comes from, how people play it on stage, something to try, and a few words to know.
- **How it works**: the way of the sound in four pictures, and what the knobs do, in plain words.
- **Inside**: the real Pure Data patch, step by step.

![The article about the Benjolin](docs/article.png)

![How FOG works](docs/how.png)

![The patch of the Benjolin](docs/schematic.png)

## Bending a cartridge

![The FAMIKLON, bent by the drone box](docs/famiklon.png)

FAMIKLON is an emulator of the NES, written in Blood. Its cartridge has eight contacts. Click one, and a red clip connects it to the wire.

1. A cable in BEND pulls the wire up and down with its sound, thousands of times a second. GAIN says how strongly. Without a cable, BIAS pulls it: clipping a contact turns it up by itself.
2. Contacts 1 to 4 spoil the pictures, 5 swaps the map of the screen, 6 and 7 change mostly the music, and 8 reaches the program itself.
3. Contact 8 mostly crashes it. Nothing is broken: unclip it and press RESET.

The cartridge that comes with it is a small game made for this project, a ride through Yogyakarta. Its source is in `manticore/cartridge`. It plays by itself. Click the television to play: arrows, `X` to jump, `Z`, `Enter` and `C`. `Esc` gives the keys back.

Click the cartridge, or drop a file on it, to use your own `.nes` file with mapper 0, 1, 2, 3, 4 or 7. It is copied to `Music/Manticore/Cartridges`, and desk files only keep its name. This project has no games of others.

## Guest devices

A guest device is a box that lives in one file, which ends in `.pbd`. Drop the file on the desk, and the box is there. The file is a small WebAssembly program that gets nothing from outside: it can compute sound and a picture, and nothing else. PureBlood checks it, tries it out first, and stops it when it breaks a rule.

1. Build the app or the browser version, and open it.
2. Drop `warm.pbd` on the desk. `manticore/guests/build.sh warm` writes it to `manticore/build/guests`, and the browser version has it in `build/web/PureBlood`: it is the WARM pedal again, as a guest. Cable it like every other box.
3. A desk file names the device by the SHA-256 of its file. Without the file, its case stands there empty and keeps the cables and the knobs until the file is dropped.

To make your own, in Blood or in C, run `./pbd.mjs new NAME` in `manticore/guests`; `./pbd.mjs look NAME` builds and plays it, and `./pbd.mjs check NAME` looks for mistakes. The same tools without the rest of this project are in the [PureBlood SDK](https://github.com/BauhouseConsorxium/pureblood-sdk), which `make publish-sdk` fills from here. [docs/guest-devices.md](docs/guest-devices.md) has the interface, the limits, and what was measured. The browser and the Mac run guests, and the very same file. The Mac and Linux use [Wasmtime](https://wasmtime.dev) for it, which the first build fetches and checks; it needs the network once. The host for Linux is written but was never built on Linux.

## The engine

`pd-blood/` is a port of Pure Data 0.56's engine from C to Blood. It reads `.pd` files and computes blocks of 64 samples. It has no editor and no audio driver: the host program asks for the sound.

Messages, subpatches, abstractions, delay lines, filters and the usual math and signal objects work. Arrays, GUI objects, `expr`, `block~`, `declare`, multichannel signals and the `libpd_*` C interface are not there yet. `engine/create.blood` lists every object that it knows.

## Tests

```sh
cd manticore && blood test .   # also works in pd-blood
```

Two programs compare the ports with the originals:

- `pd-blood/parity/run.sh` plays test patches through this engine and through [libpd](https://github.com/libpd/libpd). Set `LIBPD` to its checkout and `LIBPD_A` to its static library, built without fused or reordered floating-point math.
- `manticore/parity/grains.sh` runs the C++ of Clouds and prints the checksums that FOG's tests expect. Give it a checkout of [eurorack](https://github.com/pichenettes/eurorack) with its `stmlib`. They match sample by sample. That covers the processor itself, not the knobs and rate conversion around it, so the box can sound different from the module.

`manticore/parity/console.sh` runs public test programs on FAMIKLON's console. Give it a checkout of [nes-test-roms](https://github.com/christopherpow/nes-test-roms). All 8991 lines of the nestest log have the same registers, and 70 of 105 programs pass. Most of the others check the picture chip, interrupts or the sound chip to a few cycles, which this console doesn't do, so some games may show small faults.

`PureBlood --guest-check FILE` and `node manticore/parity/guest.mjs FILE` run one guest device with Wasmtime and with the code of the browser. Both print the same checksums of its sound, its picture and what it keeps.

[CLAUDE.md](CLAUDE.md) says how to port more, and which traps to expect.

## Credits

- The recordings, texts and photos in `library/SonicLab` are by [Living Sonic Lab](https://sonic-lab.isi.ac.id), Etnomusikologi ISI Yogyakarta, led by Dr. Citra Aryandari. No licence of this project covers them
- Pure Data by Miller Puckette and others ([license](pd-blood/LICENSE-PD.txt))
- [Wasmtime](https://wasmtime.dev) by the Bytecode Alliance runs guest devices on the Mac and on Linux (Apache 2.0 with the LLVM exception; its text is in the app)
- Clouds by Emilie Gillet, Mutable Instruments ([license](manticore/LICENSE-CLOUDS.txt))
- The Benjolin by Rob Hordijk, and the 8Bit Mixtape Neo, were models for the boxes here. None of these makers is connected with this project.
- FAMIKLON isn't connected with Nintendo. The NES is their console

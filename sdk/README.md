# PureBlood SDK

Make your own device for [PureBlood](https://github.com/BauhouseConsorxium/PureBlood), the pixel art desk of strange instruments. A device is one small `.pbd` file. Drop it on the desk at [pureblood.bauhouse.cc](https://pureblood.bauhouse.cc) or in the app for the Mac, and it stands there with its own sound, picture, knobs and jacks.

![PLATES, the template in C: four metal plates on a wooden board](docs/plates.png)

## Start

You need [Node](https://nodejs.org) 22 or later, a clang that can make WebAssembly, and `wasm-ld`:

```sh
brew install llvm lld          # Mac
sudo apt install clang lld     # Debian, Ubuntu
```

Then make a device. It works at once, because it is a copy of the template:

```sh
git clone https://github.com/BauhouseConsorxium/pureblood-sdk
cd pureblood-sdk
./pbd.mjs new springs --c --title "SPRING BOX"
./pbd.mjs look springs
```

Open [pureblood.bauhouse.cc](https://pureblood.bauhouse.cc), click the first screen, press PLAY, and drop `build/springs.pbd` on the desk. Connect its OUT to the AMP.

Now change `devices/springs/device.c`. It has one struct with everything that the device remembers, and six functions: `start`, `sound`, `draw`, `hand`, `save` and `load`. `pureblood.h` beside it has tools for both sound and pictures, and there is no C library.

## The tool

| Command | What it does |
|---|---|
| `./pbd.mjs new NAME --c` | A new device in `devices/NAME`, in C. Without `--c` it is in Blood |
| `./pbd.mjs look NAME` | Builds it, plays it, and writes pictures, also of the device on a desk with its cables, and `sound.wav`. Prints how loud each step is, its pitch, and how long a block takes |
| `./pbd.mjs check NAME` | Looks for mistakes: NaN, endless loops, memory that grows, state that doesn't come back, wrong words |

`look` also takes what a player does, with places counted from the corner of the case:

```sh
./pbd.mjs look springs click:20,60 wait:1 knob:1,12 drag:20,60,100,60,0.5 --sound drum
```

`knob:` takes the label of a knob or its number, and the first one is 1. `--sound burst` is one second of sound and then silence, for devices that echo, record or loop.

For the picture with knobs and words, `look` and `check` fetch the program of PureBlood from pureblood.bauhouse.cc once a week. Nothing of your device is sent. Without a network they leave that picture out.

## What is here

| | |
|---|---|
| `template-c/`, `template/` | What `new` copies, in C and in Blood |
| `examples/warm/` | A distortion pedal in Blood, the same as WARM in PureBlood |
| `docs/guest-devices.md` | The interface, for every language that makes WebAssembly without imports, and all limits |
| `.claude/skills/new-guest/` | A guide to sound, pictures and mistakes. Claude Code finds it by itself, and people can read it too |
| `host/` | How a browser runs a device. The tool uses the same files as the site |

Two larger devices with their source, a megaphone that records and a Geiger counter, are in [pureblood-devices](https://github.com/BauhouseConsorxium/pureblood-devices).

Devices in [Blood](https://github.com/anomalyco/blood) need its compiler too. The templates were built with version 0.0.28.

## Good to know

- A device gets nothing from outside: no files, no network, no clock. This is why people can try a file of a stranger. It is still best to take files from people whom you trust: in a browser, a device that hangs later on can stop the page.
- A desk file knows a device by the SHA-256 of its file. A new build is another device for old desks, so keep every version that you have given to somebody.
- The interface has the version 1. PureBlood refuses a file that was made for another one, and says so.
- The browser and the Mac run the same file. The host for Linux is written and was never tried. The tool has been used on a Mac and on Ubuntu, and there only for devices in C.

## Licence

[MIT](LICENSE). Your device is yours: no need to publish its source. Keep the notice if you give away source that has parts of this. The sound of `examples/warm` follows objects of Pure Data by Miller Puckette and others, and has [their licence](examples/warm/LICENSE-PD.txt) besides.

This repository is made from [PureBlood](https://github.com/BauhouseConsorxium/PureBlood) by a script, so that both stay the same. Write issues here. A change to a file here has to be made there too.

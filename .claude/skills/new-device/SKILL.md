---
name: new-device
description: Build a new device (box) for PureBlood, such as an instrument, effect, generator or sequencer, or give an old one new parts. Use it whenever someone wants to add a device, synth, pedal, drum, toy or other sound maker to the desk, or asks which device to add. It has a program that puts the frame of a device into all files at once, and one that shows and measures a box in two seconds.
---

# A new device

Two programs do the mechanical work, so that your time goes into the sound, the picture and the hands. Run them in the root of the project:

```sh
D=.claude/skills/new-device/device.py
python3 $D new KEY --title "SPRING BOX" --label SPRINGS --word spring-box --input --size 208x150
python3 $D look KEY [ACTION ...]     # pictures and measured sound, without the app
python3 $D check KEY                 # what is missing, and which stand-ins are left
python3 $D where KEY                 # every line about an old device, to learn from
```

## 1. Decide before you write

Look up the real thing first: how it works, what a player does with it, what it looks like. Then settle these, in a few lines to the user, and go on. Ask only if two answers would lead to different devices.

- **What does the hand do?** Turn knobs, hit, pluck, bow, hold, or only plug in. This decides most of the work: knobs and buttons are nearly free, parts that are played by hand need code in `app.blood`.
- **Who makes the sound?** See the table in [sound.md](sound.md). Take Pure Data unless it can't do it.
- **Which old device is nearest?** Read that one with `where`, and nothing else.

| Like | Device to read |
|---|---|
| A pedal: one input, a switch | WARM, ECHO |
| Plucked, hit or bowed parts | SPRINGS, KALIMBA |
| Held by a button, or with a motor | DRILL |
| A synthesizer with many knobs | DRONE, BENJOLIN |
| Plays recordings | STEPPER, TALEMPONG |
| Its own chip or a simulation in Blood | JENTIK, NEO |
| Buffers and grains in Blood, mono to stereo | FOG |

If it is a port of somebody's code, the chapter "How to port something" in `CLAUDE.md` comes first, and its licence before everything else.

## 2. Make the frame

`device.py new` adds the number, the knobs, the patch, the pictures, the icon, the names, a stand-in article, a line in the README, `app/key.blood` and its tests. It changes nothing unless everything fits. At once the device compiles, can be played, and passes all tests. What is still a stand-in has `TODO KEY` in it.

- KEY is one word in capitals. Nothing else may have it: names are shared by all files.
- `--word` is its name in desk files and can never change later. `--label` has up to 9 letters.
- If `manticore/content/` is there, articles are JSON with sources. Then add `--like KEY --family NAME`: that article stands in until you write the real one.

Commit nothing with `TODO KEY` in it.

## 3. Sound first

Write the patch, and after each step run `look` with the actions of a player. Read [sound.md](sound.md) before the first object.

```sh
python3 $D look SPRINGS click:82,20 wait:0.5 drag:40,62,130,62,0.8 wait:1
python3 $D look SPRINGS --knobs "12 1 1 1" click:82,20 wait:2
```

Places are counted from the corner of the box, as in `make_node`. There are `wait:S`, `click:X,Y`, `hold:X,Y,S`, `drag:X,Y,X2,Y2,S` and `key:LETTER,S`. A device with an input gets the KEYS, so `key:A,1` sends it a note. For each action you get the peak, the loudness, the pitch, how bright it is, and how much left and right differ. Believe these numbers about level, silence and pitch, and not about beauty: you can't hear it, so say that to the user.

Check all of these: every knob at both ends, silence when nobody plays, and a level near the others (about -20 to -12 dB when played).

## 4. Then the picture

Read [looks.md](looks.md), draw, and open `/tmp/pureblood-key/box.png`. It shows the start and the middle of each action side by side, so that you see whether something moves. Go round until it looks like the thing itself. Look at `desk.png` once, to see it among others.

## 5. Then the hands

Knobs and buttons work by themselves when they are in `make_node`. A new kind of button needs a case in `App.press` and a hint. Parts that are played by hand need one case in each of these places in `app.blood`, and `where SPRINGS` shows them:

`enum Hit` · `enum Drag` · `App.find` · `App.toggle_sheet` · `App.mouse_down` · `App.mouse_move` (a fast hand skips places: go through all between two) · `App.cursor` · `App.hint` · `App.step` (what fades with time, always by `dt`).

## 6. Words

- `show_knob`: a knob in Hz, seconds, keys or BPM says so, and not a percentage.
- Hints are in capitals, and say what the player does and hears: `CLICK TO PLUCK IT. DRAG ALONG IT TO BOW IT`.
- Each step in the patch has one sentence in everyday words. An object that no other device has needs a line in `explain` in `schematic.blood`.
- The article is about the whole family of instruments and not about our box. With `content/`, use the skill `sonicpedia` for it. Without, write it in `articles.blood`, and check every name and year against a page that you have opened. Try what "Try this" says with `look`.
- `short_title` in `wiki.blood` if the title doesn't fit on a button, and `box_height` in `stage.blood` if it is higher or flatter than a pedal.

## 7. Before you finish

1. Tests in `app/key_tests.blood` for what only this device does: each part is found where it is drawn, sounds when played, and goes silent by itself. Give it input, turn all knobs to both ends, and look for `nan` in the log.
2. In `manticore/`, at the same time: `blood test .`, `blood lint .`, `./build.sh`.
3. `--bench`, and `--run 12` for real audio with 0 failed blocks. If it changed `mac/host.m`, the same is needed in `linux/` and `web/`.
4. `device.py check KEY` says 0 faults and 0 stand-ins. Read its `maybe` lines: each one is right to skip, or forgotten.
5. Look at `about.png`, `how.png` and `inside.png`.
6. Save a desk with it, load it, and undo something: `save_tests.blood` shows how. State besides knobs, `on`, `hold`, `mode` and `rough` needs its own line in `save.blood`.
7. Open the app for the user. Say what it does, how to play it, and what you could only measure and not hear. Commit only when asked.

If `device.py new` stops with "expected once", the code around it has changed. Mend the program along with your change, or the next device is slow again.

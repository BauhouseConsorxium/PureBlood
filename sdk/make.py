#!/usr/bin/env python3
"""Writes the SDK for guest devices into a folder: sdk/make.py FOLDER. An older copy there is replaced, and .git stays.

The SDK is its own repository, BauhouseConsorxium/pureblood-sdk, and all of it comes from here: the sources in manticore/guests,
the files of the browser that run a device, the page about the interface, the skill, and README.md and LICENSE beside this file.
Never change a file there by hand. `make publish-sdk` does all of it.
"""
import os
import shutil
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
FILES = {
    'README.md': 'sdk/README.md', 'LICENSE': 'sdk/LICENSE', 'docs/plates.png': 'sdk/plates.png', '.github/workflows/check.yml': 'sdk/check.yml',
    'pbd.mjs': 'manticore/guests/pbd.mjs', 'build.sh': 'manticore/guests/build.sh',
    'host/guest.js': 'manticore/web/guest.js', 'host/trial.js': 'manticore/web/trial.js',
    'examples/warm/LICENSE-PD.txt': 'pd-blood/LICENSE-PD.txt',
    'docs/guest-devices.md': 'docs/guest-devices.md', '.claude/skills/new-guest/SKILL.md': '.claude/skills/new-guest/SKILL.md',
}
FOLDERS = {'template': 'manticore/guests/template', 'template-c': 'manticore/guests/template-c', 'examples/warm': 'manticore/guests/warm'}
# What reads differently without the rest of PureBlood. Each of these has to be found, or the texts have changed.
CHANGES = {
    'docs/guest-devices.md': [
        ('This page is the interface between', 'This page comes from [PureBlood](https://github.com/BauhouseConsorxium/PureBlood). Names such as `host.blood`, `native/guest.c`, `web/host.js`, `parity/guest.mjs` and `hostile.py` are files there, in the folder `manticore`, and `PureBlood` with a `--` is its app for the Mac.\n\nThis page is the interface between'),
        ('`manticore/guests/warm`', '`examples/warm`'), ('`manticore/guests/template`', '`template`'), ('`manticore/guests/template-c`', '`template-c`'),
        ('`manticore/guests/pbd.mjs`', '`pbd.mjs`'),
        ('- `manticore/guests/build.sh NAME` builds the folder `NAME` to `manticore/build/guests/NAME.pbd`.', '- `build.sh NAME` builds the folder `devices/NAME` to `build/NAME.pbd`.'),
        ('- `manticore/guests/hostile.py` writes devices that behave badly, for testing a host.\n', ''),
        ('In `manticore/guests`, with Node 22 or later:', 'With Node 22 or later:'),
    ],
    '.claude/skills/new-guest/SKILL.md': [
        ('A device that should be part of the app itself is made with the skill `new-device` instead. If it isn\'t clear which one is meant: a guest is for sharing and for trying things out, a built-in device for everybody who opens the app.', 'A device that should be part of the app itself is made in the repository of PureBlood.'),
        ('Run the tool in `manticore/guests/`:', 'Run the tool in the root of the SDK:'),
        (' The chapter "How to port something" in `CLAUDE.md` is for larger ports.', ''),
        ('`.claude/skills/new-device/looks.md` has the rules for pixels, light and shade; its functions have the same names in `Canvas`.', 'Light comes from the upper left: a bright line above, a dark one below, and dots between two shades instead of a smooth change. Few colours, and a dark edge around the whole case.'),
        ('Drop it on the desk: `open -n build/PureBlood.app` in `manticore/`, press PLAY, and pull the file from `build/guests/` onto the desk. In the browser, serve `build/web/PureBlood` after `./web/build.sh`.', 'Drop it on the desk: open https://pureblood.bauhouse.cc, click the first screen, press PLAY, and pull the file from `build/` onto the desk.'),
    ],
}


def main():
    to = os.path.abspath(sys.argv[1])
    if os.path.exists(to) and os.listdir(to) and not os.path.exists(os.path.join(to, 'host', 'guest.js')) and os.listdir(to) != ['.git']: sys.exit(f'{to} has something else in it')
    made = {'.gitignore': b'build/\n.DS_Store\n'}
    for there, here in FILES.items():
        with open(os.path.join(ROOT, here), 'rb') as f: made[there] = f.read()
    for there, here in FOLDERS.items():
        for name in sorted(os.listdir(os.path.join(ROOT, here))):
            if name.startswith('.') or not os.path.isfile(os.path.join(ROOT, here, name)): continue
            with open(os.path.join(ROOT, here, name), 'rb') as f: made[f'{there}/{name}'] = f.read()
    for name, changes in CHANGES.items():
        text = made[name].decode()
        for old, new in changes:
            if text.count(old) != 1: sys.exit(f'{FILES[name]}: expected once, found {text.count(old)} times: {old[:80]!r}. Mend sdk/make.py')
            text = text.replace(old, new)
        if 'manticore/' in text: sys.exit(f'{FILES[name]} names a folder that the SDK has not: {text[text.index("manticore/") - 60:][:120]!r}. Mend sdk/make.py')
        made[name] = text.encode()
    os.makedirs(to, exist_ok=True)
    # Only what an earlier run has written goes away. Devices that somebody made there stay.
    for name in os.listdir(to):
        if name in ('.git', 'build', 'devices'): continue
        path = os.path.join(to, name)
        shutil.rmtree(path) if os.path.isdir(path) and not os.path.islink(path) else os.remove(path)
    for name, data in made.items():
        path = os.path.join(to, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'wb') as f: f.write(data)
        if name in ('pbd.mjs', 'build.sh'): os.chmod(path, 0o755)
    print(f'{len(made)} files in {to}')


if len(sys.argv) != 2: sys.exit(__doc__)
main()

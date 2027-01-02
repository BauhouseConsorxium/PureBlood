#!/usr/bin/env python3
"""Helps to build a new device for PureBlood. SKILL.md beside this file says when to use what.

  device.py new KEY --title "SPRING BOX" --label SPRINGS --word spring-box [--input] [--size 160x110] [--like KEY --family NAME]
  device.py check KEY
  device.py look KEY [--knobs "0.5 1"] [--state "1 0 0 0"] [--out DIR] [ACTION ...]
  device.py where KEY
"""
import argparse, array, glob, json, math, os, re, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..', '..'))
DESK = os.path.join(ROOT, 'manticore')
APP = os.path.join(DESK, 'app')
CONTENT = os.path.join(DESK, 'content')
MARK = ''  # What is left to do for one device: TODO and its key


def read(name):
    with open(os.path.join(APP, name), encoding='utf-8') as f: return f.read()


def kinds():
    """The constants of rig.blood: the devices in order, and then the stickers."""
    text = read('rig.blood')
    block = text[:text.index('pub const KINDS')]
    all_ = re.findall(r'^pub const ([A-Z_]+): u64 = (\d+)$', block, re.M)
    count = int(dict(all_)['DEVICES'])
    names = [n for n, _ in all_ if n != 'DEVICES']
    return names[:count], names[count:]


class Edit:
    """Changes to several files, which are written only if all of them fit."""
    def __init__(self): self.files = {}

    def text(self, path):
        if path not in self.files:
            with open(path, encoding='utf-8') as f: self.files[path] = f.read()
        return self.files[path]

    def swap(self, path, old, new):
        text = self.text(path)
        if text.count(old) != 1: sys.exit(f'{os.path.relpath(path, ROOT)}: expected once, found {text.count(old)} times: {old[:90]!r}. Nothing was changed: put it in by hand, and mend device.py')
        self.files[path] = text.replace(old, new)

    def before(self, path, old, new): self.swap(path, old, new + old)

    def write(self):
        for path, text in self.files.items():
            with open(path, 'w', encoding='utf-8') as f: f.write(text)


def new(a):
    key, low = a.key, a.key.lower()
    devices, stickers = kinds()
    if not re.fullmatch(r'[A-Z][A-Z]+', key): sys.exit('The key is one word in capitals, such as SPRINGS')
    if key in devices + stickers: sys.exit(f'{key} is there already')
    if os.path.exists(os.path.join(APP, f'{low}.blood')): sys.exit(f'app/{low}.blood is there already')
    clash = [os.path.basename(f) for f in glob.glob(os.path.join(APP, '*.blood')) if re.search(rf'\b(const {key}|fn (still|moving|icon|about)_{low}|fn Patch\.{low})\b', open(f, encoding='utf-8').read())]
    if clash: sys.exit(f'{key} is used in {", ".join(clash)}. Names are shared by all files: take another key')
    if not re.fullmatch(r'[a-z][a-z0-9-]*', a.word): sys.exit('The word for desk files has small letters, digits and -')
    if len(a.label) > 9: sys.exit('The label in the tool tray has room for 9 letters')
    w, h = map(int, a.size.split('x'))
    if not 60 <= w <= 300 or not 60 <= h <= 200: sys.exit('A box is 60 to 300 pixels wide and 60 to 200 high')
    model, number, count = key.capitalize(), len(devices), len(devices) + len(stickers)
    e, f = Edit(), lambda name: os.path.join(APP, name)

    # Kind and numbers. Stickers and subjects count on after the devices.
    rig = f('rig.blood')
    e.before(rig, '/// How many kinds make or change sound.', f'/// {MARK}: what it is, in one line. It is in `{low}.blood`.\npub const {key}: u64 = {number}\n')
    e.swap(rig, f'pub const DEVICES: u64 = {number}\n', f'pub const DEVICES: u64 = {number + 1}\n')
    for i, name in enumerate(stickers): e.swap(rig, f'pub const {name}: u64 = {number + i}\n', f'pub const {name}: u64 = {number + i + 1}\n')
    e.swap(rig, f'pub const KINDS: u64 = {count}\n', f'pub const KINDS: u64 = {count + 1}\n')
    e.swap(rig, ', Sticker }\n', f', {model}, Sticker }}\n')
    y = h - 24
    knobs = f'knob("TONE", {w // 2 - 17}, {y}, 0.5), knob("VOL", {w // 2 + 17}, {y}, 0.6)'
    e.before(rig, '        STEPPER => {\n            let n = node(', f'''        {key} => {{
            let n = node(kind, "{a.title}", .{model}, {w}, {h}, [{knobs}])
{f"            n.inputs.push(Spot {{ x: 14, y: {y} }}){chr(10)}" if a.input else ""}            n.output = .Some(Spot {{ x: {w - 14}, y: {y} }})
            n
        }}
''')
    first = 'put(mut out, name, "cut", curve(200.0, 12000.0, v))' if a.input else 'put(mut out, name, "pitch", curve(55.0, 880.0, v))'
    e.before(rig, '        .Sticker => {}\n', f'''        .{model} => match which {{
            0 => {first}
            _ => put(mut out, name, "level", v)
        }}
''')

    # Pictures.
    art = f('art.blood')
    e.before(art, '        HALO => [', f'        {key} => [0xff2c3330, 0xff4a5650, 0xff6f7f76, 0xff9aaba0, 0xffd6e0d8]\n')
    labels = re.search(r'let labels: \[str; (\d+)\] = \[(.*?)\]', e.text(art))
    names = re.findall(r'"([^"]*)"', labels[2])
    names.insert(number, a.label)
    e.swap(art, labels[0], f'let labels: [str; {count + 1}] = [' + ', '.join(f'"{n}"' for n in names) + ']')
    e.before(art, '    if kind == JNB {\n', f'    if kind == {key} {{\n        icon_{low}(mut p, x, y)\n        return\n    }}\n')
    e.before(art, '        .Sticker => if id == JNB', f'        .{model} => still_{low}(mut p, n)\n')
    e.before(art, '        .Sticker => {}\n        .Mixer => {\n', f'        .{model} => moving_{low}(mut p, n, step)\n')

    # Sound, as a patch that works.
    patch = f('patch.blood')
    if a.input: work = f'''    p.stage("IN", 0, 0, "{MARK}: what comes in, in plain words.")
    let guest = p.input()
    p.stage("TONE", 1, 0, "{MARK}: what this step does to the sound.")
    let heard = p.obj("vcf~ 1", [guest], [p.glide("cut")])
'''
    else: work = f'''    p.stage("TONE", 0, 0, "{MARK}: what makes the sound.")
    let tone = p.obj("osc~", [p.glide("pitch")])
    p.stage("SHAPE", 1, 0, "{MARK}: what this step does to it.")
    let heard = p.soften([tone])
'''
    e.before(patch, 'priv fn Patch.tesla(mut p: Patch) {', f'''/// {MARK}: one line.
priv fn Patch.{low}(mut p: Patch) {{
{work}    p.stage("VOLUME", 2, 0, "Sets how loud it is.")
    let out = p.scale([heard], "level")
    p.stage("OUT", 3, 0, "Where the cable starts. env~ measures how loud it is, for the lamp in the plug.")
    p.output(out)
}}

''')
    # A comment of its own may stand above that function.
    head = re.search(r'((?:///[^\n]*\n)+)(/// ' + MARK + r': one line\.\npriv fn Patch\.' + low + r'.*?\n\}\n\n)(priv fn Patch\.tesla)', e.text(patch), re.S)
    if head: e.files[patch] = e.text(patch).replace(head[0], head[2] + head[1] + head[3])
    e.before(patch, '        // A sticker has no sound, and so no steps.\n', f'        {key} => p.{low}()\n')

    # Its name in desk files.
    save = f('save.blood')
    words = re.search(r'let words: \[str; (\d+)\] = \[(.*?)\]', e.text(save))
    names = re.findall(r'"([^"]*)"', words[2])
    if a.word in names: sys.exit(f'Desk files know a {a.word} already')
    names.insert(number, a.word)
    e.swap(save, words[0], f'let words: [str; {count + 1}] = [' + ', '.join(f'"{n}"' for n in names) + ']')

    # Its article: a stand-in that passes the tests.
    if os.path.isdir(os.path.join(CONTENT, 'articles')): article_json(e, a, key, devices)
    else:
        articles = f('articles.blood')
        e.before(articles, '        STICKER => about_fest()\n', f'        {key} => about_{low}()\n')
        push = ', push_on("IN", "What you plug in here comes out changed")' if a.input else ''
        others = ', '.join(devices[-3:])
        e.before(articles, 'priv fn about_fest() -> Article {', f'''priv fn about_{low}() -> Article {{
    // {MARK}: the whole article. This is only a stand-in.
    Article {{
        short: "Not written yet."
        facts: [fact("Family", "Not written yet"), fact("Born", "Not written yet"), fact("People", "Not written yet"), fact("Hear it", "Not written yet")]
        parts: [fact("What it is", "Not written yet."), fact("Where it comes from", "Not written yet."), fact("On stage", "Not written yet."), fact("Try this", "Not written yet.")]
        words: [fact("One", "Not written yet"), fact("Two", "Not written yet"), fact("Three", "Not written yet")]
        also: [{others}]
        cards: [card("One", .Sine, "Not written yet."), card("Two", .Fade, "Not written yet."), card("Three", .Loud, "Not written yet.")]
        again: .None
        like: "Not written yet."
        controls: [dial(0, "Not written yet"), dial(1, "How loud it is"){push}]
    }}
}}

''')
        head = re.search(r'((?:///[^\n]*\n)+)(priv fn about_' + low + r'\(\).*?\n\}\n\n)(priv fn about_fest)', e.text(articles), re.S)
        if head: e.files[articles] = e.text(articles).replace(head[0], head[2] + head[1] + head[3])

    # The table of boxes in the README: after the devices.
    readme = os.path.join(ROOT, 'README.md')
    row = '| STICKER, '
    if e.text(readme).count('\n' + row) == 1: e.before(readme, '\n' + row, f'\n| {a.label} | {MARK}: what it is and how to play it |')
    else: print('No table of boxes found in README.md: add a line there by hand')

    e.write()
    for name, text in (f'{low}.blood', code(a, key, low, w, h)), (f'{low}_tests.blood', tests(a, key, low)):
        with open(f(name), 'w', encoding='utf-8') as g: g.write(text)
    print(f'{key} is kind {number}. It compiles, sounds and can be drawn, but all of it is a stand-in.')
    check(a)


def article_json(e, a, key, devices):
    if not a.like or not a.family: sys.exit('Here articles are JSON. Give --like KEY, whose article stands in until yours is written, and --family NAME from "instruments" in content/directory.json')
    where = os.path.join(CONTENT, 'directory.json')
    there = json.loads(e.text(where))
    f = next((f for f in there['families']['instruments'] if f['name'] == a.family), None)
    if not f or len(f['articles']) > 3: sys.exit('No room there. Families with room: ' + ', '.join(f['name'] for f in there['families']['instruments'] if len(f['articles']) < 4))
    old = f['articles'][-1]
    # Small changes to the text keep its layout.
    text = e.text(where).replace(f'"{devices[-1]}"', f'"{devices[-1]}", "{key}"', 1)
    i = text.index(f'"name": "{a.family}"')
    j = text.index(f'"{old}"', i) + len(old) + 2
    e.files[where] = text[:j] + f', "{key}"' + text[j:]
    with open(os.path.join(CONTENT, 'articles', f'{a.like}.json'), encoding='utf-8') as g: d = json.load(g)
    title = a.title.capitalize()
    d.update(key=key, title=title, full=title, events=[])
    d['how']['controls'] = [{'knobs': [0], 'text': 'Not written yet'}, {'knobs': [1], 'text': 'How loud it is'}]
    d['try'] = f'{MARK}: this is the article of {a.like}. Write another.'
    path = os.path.join(CONTENT, 'articles', f'{key}.json')
    e.files[path] = json.dumps(d, indent=2, ensure_ascii=False) + '\n'


def code(a, key, low, w, h):
    jacks = f'''    p.centered("OUT", {w - 13}, {h - 12}, CREAM)
    jack(mut p, {w - 14}, {h - 24})
'''
    if a.input: jacks = f'''    p.centered("IN", 15, {h - 12}, CREAM)
    jack(mut p, 14, {h - 24})
''' + jacks
    return f'''/// {MARK}: what it is, and how a player uses it. Its sound is made in Pure Data, in `patch.blood`.
namespace manticore

// ---- the picture ----

/// Everything that stands still. It is drawn once, and the knobs come on top by themselves.
priv fn still_{low}(mut p: Picture, n: Node) {{
    // {MARK}: draw the thing itself, and not a panel with its picture.
    let c = skin(n.kind)
    p.soft(0, 0, n.w, n.h, INK)
    p.soft(1, 1, n.w - 2, n.h - 2, c[2])
    p.box(3, 1, n.w - 6, 1, c[4])
    p.box(3, n.h - 2, n.w - 6, 1, c[0])
    p.centered(n.title, n.w / 2, 8, CREAM)
    for k in n.knobs {{ p.centered(k.label, k.x + 1, k.y + 12, CREAM) }}
{jacks}}}

/// What changes: it is drawn in every frame, so only as much as has to be.
priv fn moving_{low}(mut p: Picture, n: Node, step: i64) {{
    // {MARK}: something has to move or light up when it sounds.
    let _ = step
    p.disc(n.w / 2, 28, 4, INK)
    p.disc(n.w / 2, 28, 3, if n.level > 0.05 {{ RED }} else {{ STEEL0 }})
}}

/// Around its middle, for the tool tray: 36 pixels wide and 28 high.
priv fn icon_{low}(mut p: Picture, x: i64, y: i64) {{
    // {MARK}: the same thing, small.
    let c = skin({key})
    p.soft(x - 18, y - 14, 36, 29, INK)
    p.box(x - 17, y - 13, 34, 27, c[2])
    p.disc(x, y, 4, RED)
}}
'''


def tests(a, key, low):
    guest = f'''    let keys = a.add_box(KEYS, 10, 238)
    assert a.connect(keys, id, 0, 1)
    let _ = play(mut a, mut s, 100)
    let _ = a.key('A', true)
''' if a.input else ''
    return f'''namespace manticore

/// A desk with this box on an AMP, and nothing else.
priv fn {low}_desk(mut s: Sound) -> App {{
    let a = App.new()
    a.step(1.0)
    let _ = a.draw(DESK_W, DESK_H)
    a.start()
    let _ = a.key('A', true)
    let _ = a.key('A', false)
    a.act(.Clear)
    a.act(.Clear)
    let id = a.add_box({key}, 180, 60)
    let amp = a.add_box(AMP, 460, 60)
    assert a.connect(id, amp, 0, 0)
    let _ = play(mut a, mut s, 20)
    a
}}

// {MARK}: tests for what only this box does: its hands, its buttons, its silence.

test "the {a.title.lower()} can be heard, and all knobs at their ends are safe" {{
    let s = Sound.new(44100.0)
    let a = {low}_desk(mut s)
    let id = a.order[0]
{guest}    let loud = play(mut a, mut s, 700)
    assert loud > 0.01 && loud <= 1.0
    for high in [true, false] {{
        for i in 0..a.nodes[id].knobs.len() {{ a.nodes[id].knobs[i].value = if high {{ a.nodes[id].knobs[i].max }} else {{ a.nodes[id].knobs[i].min }} }}
        send_settings(mut a.out, a.nodes[id])
        assert play(mut a, mut s, 620) <= 1.0
    }}
    // With the volume at 0 it is quiet.
    assert play(mut a, mut s, 700) < 0.001
    assert !s.engine.log.contains("nan") && !s.engine.log.contains("error")
}}
'''


PLACES = [
    ('rig.blood', r'pub const {K}: u64', 'its number'), ('rig.blood', r'^        {K} => ', 'size, knobs, buttons, jacks'), ('rig.blood', r'^        \.{M} => ', 'what the knobs send'),
    ('art.blood', r'\b{K} => \[', 'colours'), ('art.blood', r'icon_{l}\(', 'icon'), ('art.blood', r'still_{l}\(', 'still picture'), ('art.blood', r'moving_{l}\(', 'moving picture'),
    ('patch.blood', r'\b{K}\b.*=> p\.', 'sound'),
]
MAYBE = [
    ('rig.blood', r'id == {K}\b', 'show_knob: a knob in Hz, seconds or keys, and not in %'), ('app.blood', r'\b{K}\b', 'parts that are played by hand, and what follows time'),
    ('stage.blood', r'\b{K}\b', 'box_height, if it is not as high as a pedal'), ('wiki.blood', r'\b{K} => "', 'short_title, if the title is longer than a button'),
    ('host.blood', r'\b{K}\b', 'sound that is made in Blood'), ('art.blood', r'n\.kind == {K}\b', 'draw_shadow, if it is not a rectangle'),
]


def check(a):
    key = a.key
    devices, stickers = kinds()
    if key not in devices: sys.exit(f'{key} is no device in rig.blood')
    fill = lambda p: p.replace('{K}', key).replace('{M}', key.capitalize()).replace('{l}', key.lower())
    wrong = 0
    for name, pattern, what in PLACES:
        if not re.search(fill(pattern), read(name), re.M): print(f'  missing  {name}: {what}'); wrong += 1
    for name, list_ in ('art.blood', 'labels'), ('save.blood', 'words'):
        m = re.search(rf'let {list_}: \[str; (\d+)\] = \[(.*?)\]', read(name))
        n = len(re.findall(r'"[^"]*"', m[2]))
        if n != len(devices) + len(stickers): print(f'  wrong    {name}: {list_} has {n} names for {len(devices) + len(stickers)} kinds'); wrong += 1
    content = os.path.isdir(os.path.join(CONTENT, 'articles'))
    if content and not os.path.exists(os.path.join(CONTENT, 'articles', f'{key}.json')): print(f'  missing  content/articles/{key}.json'); wrong += 1
    for name, pattern, what in MAYBE:
        if not re.search(fill(pattern), read(name)): print(f'  maybe    {name}: {what}')
    files = [*glob.glob(os.path.join(APP, '*.blood')), os.path.join(ROOT, 'README.md'), *glob.glob(os.path.join(CONTENT, 'articles', f'{key}.json'))]
    left = 0
    for path in sorted(files):
        with open(path, encoding='utf-8') as f:
            for i, line in enumerate(f, 1):
                if MARK in line: print(f'  to do    {os.path.relpath(path, ROOT)}:{i}  {line.strip()[:110]}'); left += 1
    print(f'{key}: {wrong} faults, {left} stand-ins left')
    if wrong: sys.exit(1)


def where(a):
    """All lines that name a device: the quickest way to see how an old one was made."""
    low, model = a.key.lower(), a.key.capitalize()
    for path in sorted(glob.glob(os.path.join(APP, '*.blood'))):
        name = os.path.basename(path)
        if name.startswith(low): print(f'app/{name}: {sum(1 for _ in open(path, encoding="utf-8"))} lines'); continue
        with open(path, encoding='utf-8') as f:
            for i, line in enumerate(f, 1):
                if re.search(rf'\b{a.key}\b|\.{model}\b|_{low}\b|Patch\.{low}\b', line): print(f'app/{name}:{i}: {line.strip()[:170]}')


def size_of(key):
    m = re.search(rf'^        {key} => .*?node\(kind, "[^"]*", \.\w+, (\w+), (\w+),', read('rig.blood'), re.M | re.S)
    if not m: return None
    def number(x):
        if x.isdigit(): return int(x)
        for path in glob.glob(os.path.join(APP, '*.blood')):
            c = re.search(rf'const {x}: i64 = (\d+)', open(path, encoding='utf-8').read())
            if c: return int(c[1])
    return number(m[1]), number(m[2])


def build():
    """Compiles look.m with the app. Answers the folder."""
    # A folder of its own, so that build.sh can run at the same time.
    made = os.path.join(DESK, 'build', 'look')
    os.makedirs(made, exist_ok=True)
    env = dict(os.environ)
    env['PATH'] = os.path.join(ROOT, '.toolchain', 'bin') + os.pathsep + env['PATH']
    env.setdefault('BLOOD_CC', os.path.join(ROOT, '.toolchain', 'clang', 'bin', 'clang'))
    def run(*what):
        r = subprocess.run(what, cwd=DESK, env=env, capture_output=True, text=True)
        if r.returncode: sys.exit((r.stdout + r.stderr)[-6000:])
        return r.stdout
    if os.path.isdir(CONTENT) and os.path.exists(os.path.join(CONTENT, 'pedia.py')): run('python3', 'content/pedia.py', 'build')
    run('blood', 'build', 'manticore', '--release', '--emit', 'staticlib', '--emit-header', f'{made}/manticore.h', '-o', f'{made}/libmanticore.a')
    frames = [x for f in ('Cocoa', 'QuartzCore', 'IOSurface', 'AudioToolbox', 'AVFoundation', 'UniformTypeIdentifiers') for x in ('-framework', f)]
    run('/usr/bin/clang', '-O2', '-w', '-fobjc-arc', '-mmacosx-version-min=15.0', f'-I{made}', f'-I{DESK}/mac', f'{HERE}/look.m', f'{made}/libmanticore.a', *frames, '-o', f'{made}/look')
    return made


def look(a):
    devices, stickers = kinds()
    if a.key not in devices: sys.exit(f'{a.key} is no device in rig.blood')
    body = re.search(rf'^        {a.key} => .*?^        \S', read('rig.blood'), re.M | re.S)
    w, h = size_of(a.key) or sys.exit('No size found in make_node: this works for boxes that have a case of their own there')
    word = re.findall(r'"([^"]*)"', re.search(r'let words: \[str; \d+\] = \[(.*?)\]', read('save.blood'))[1])[devices.index(a.key)]
    out = os.path.abspath(a.out or f'/tmp/pureblood-{a.key.lower()}')
    os.makedirs(out, exist_ok=True)
    x, y = 180, 12
    has_input = 'n.inputs.push' in body[0]
    lines = ['MANTICORE PATCH 1', 'table 640 0 80 128 0 0', f'box {word} {x} {y}']
    if a.knobs: lines.append('knobs ' + a.knobs)
    if a.state: lines.append('state ' + a.state)
    lines += ['box amp 500 40', 'knobs 0.8 0.7']
    if has_input: lines += ['box keys 8 238', 'knobs 0.6 0.5 0.8', 'cable 2 0 0 0']
    lines += ['cable 0 1 0 2']
    desk = os.path.join(out, 'look.manticore')
    with open(desk, 'w') as f: f.write('\n'.join(lines) + '\n')

    made = build()
    actions = a.actions or (['key:A,1', 'wait:1'] if has_input else ['wait:1'])
    if len(actions) > 11: sys.exit('Eleven actions at most')
    scale = 4 if len(actions) < 2 else 3 if len(actions) < 4 else 2
    try: r = subprocess.run([f'{made}/look', desk, out, str(x - 4), str(y - 4), str(w + 8), str(h + 8), str(scale), '0.5', *[shift(s) for s in actions]], capture_output=True, text=True, timeout=120)
    except subprocess.TimeoutExpired: sys.exit('It took longer than two minutes')
    if r.returncode: sys.exit(r.stderr or f'it ended with {r.returncode}')
    hear(out, r.stdout, actions)
    print(f'\npictures in {out}: box.png (the start, then one for each action), desk.png, about.png, how.png, inside.png')


def shift(action):
    """Places in the box, as in make_node, become places in the picture, which has 4 pixels around it."""
    name, _, rest = action.partition(':')
    if name not in ('click', 'hold', 'drag'): return action
    v = rest.split(',')
    for i in range(4 if name == 'drag' else 2): v[i] = str(float(v[i]) + 4)
    return f'{name}:{",".join(v)}'


def hear(out, report, actions):
    with open(os.path.join(out, 'sound.raw'), 'rb') as f: data = array.array('f', f.read())
    left, right = data[0::2], data[1::2]
    starts = [(0, 'start')] + [(int(m[1]), m[2]) for m in re.finditer(r'^action (\d+) (.*)$', report, re.M)]
    for i, (_, name) in enumerate(starts[1:]): starts[i + 1] = (starts[i + 1][0], actions[i])
    print(f'{"":26}  {"peak":>6} {"loud":>7} {"at end":>7} {"pitch":>9} {"bright":>8}  stereo')
    for i, (at, name) in enumerate(starts):
        end = starts[i + 1][0] if i + 1 < len(starts) else len(left)
        l, r = left[at:end], right[at:end]
        if not l: continue
        bad = any(x != x or abs(x) == math.inf for x in l)
        peak = max(max(abs(x) for x in l), max(abs(x) for x in r))
        loud, last = level(l), level(l[-4410:])
        mono = [(a + b) / 2 for a, b in zip(l, r)]
        side = level([(a - b) / 2 for a, b in zip(l, r)])
        # Loudest quarter of a second: what an ear goes by.
        spots = range(0, max(1, len(mono) - 11025), 2205)
        best = max(spots, key=lambda s: level(mono[s:s + 11025]))
        part = mono[best:best + 11025]
        turns = sum(1 for a, b in zip(part, part[1:]) if a * b < 0) * 44100 / 2 / max(1, len(part))
        quiet = loud < 0.0005
        print(f'{name[:26]:26}  {peak:6.3f} {db(loud):>7} {db(last):>7} {"-" if quiet else pitch(part):>9} {"-" if quiet else f"{turns:.0f} Hz":>8}  {"no" if side < loud * 0.01 else f"{side / max(loud, 1e-9):.0%}"}' + ('  NOT A NUMBER' if bad else '') + ('  AT THE LIMIT' if peak > 0.98 else ''))
    cost = re.search(r'^cost (\S+) (\S+) (\S+)', report, re.M)
    print(f'sound block {cost[1]} ms, slowest {cost[2]} ms, of 1.451 (the whole desk); drawing {cost[3]} ms, most frames unchanged')


def level(x): return math.sqrt(sum(v * v for v in x) / len(x)) if len(x) else 0.0


def db(x): return f'{20 * math.log10(x):.0f} dB' if x > 1e-5 else 'silent'


def pitch(x):
    """The first strong repeat, `noise` if there is none, or `low` if it is below 30 Hz."""
    # Half the rate is enough, and four times as fast.
    x = [(a + b) / 2 for a, b in zip(x[0:4096:2], x[1:4096:2])]
    mean = sum(x) / max(1, len(x))
    x = [v - mean for v in x]
    n = len(x) // 2
    if n < 200: return '-'
    whole = sum(v * v for v in x[:n])
    if whole < 1e-9: return '-'
    found = []
    for lag in range(8, n):
        found.append(sum(x[i] * x[i + lag] for i in range(0, n, 2)) * 2 / math.sqrt(whole * max(1e-12, sum(v * v for v in x[lag:lag + n]))))
    # Close neighbours are always alike: the search begins where the wave has turned over once.
    first = next((i for i, v in enumerate(found) if v < 0.2), None)
    if first is None: return 'low'
    top = max(found[first:])
    if top < 0.6: return 'noise'
    i = next(i for i in range(first, len(found)) if found[i] > top * 0.9 and (i + 1 == len(found) or found[i] >= found[i + 1]))
    return f'{22050 / (i + 8):.0f} Hz'


def main():
    global MARK
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    s = p.add_subparsers(required=True)
    q = s.add_parser('new'); q.set_defaults(go=new); q.add_argument('key')
    q.add_argument('--title', required=True); q.add_argument('--label', required=True); q.add_argument('--word', required=True)
    q.add_argument('--input', action='store_true', help='it has an IN jack'); q.add_argument('--size', default='160x110')
    q.add_argument('--like'); q.add_argument('--family')
    for name, go in ('check', check), ('where', where):
        q = s.add_parser(name); q.set_defaults(go=go); q.add_argument('key')
    q = s.add_parser('look'); q.set_defaults(go=look); q.add_argument('key'); q.add_argument('actions', nargs='*')
    q.add_argument('--knobs'); q.add_argument('--state'); q.add_argument('--out')
    a = p.parse_args()
    MARK = f'TODO {a.key}'
    a.go(a)


if __name__ == '__main__': main()

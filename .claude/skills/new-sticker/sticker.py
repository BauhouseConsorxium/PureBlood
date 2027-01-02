#!/usr/bin/env python3
"""Helps to make a new sticker for PureBlood. SKILL.md beside this file says when to use what.

  sticker.py trace IMAGE [IMAGE ...] --width 150 [--gap 3] [--dark] [--cut 0.5] [--grey] --out FILE
  sticker.py new KEY --title "JOGJA NOISE BOMBING" --label "JNB FEST" --word jnb --name "Jogja Noise" --rows FILE --small FILE [--round] [--edge 5]
  sticker.py logo KEY --rows FILE --small FILE
  sticker.py look KEY
  sticker.py quote ADDRESS "a sentence from that page" [...]
  sticker.py check KEY
"""
import argparse, html, os, re, struct, subprocess, sys, tempfile, unicodedata

HERE = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(HERE, '..', 'new-device'))
import device
from device import APP, CONTENT, ROOT, Edit, kinds, read

ICON = 33, 23  # The most that fits between the edges of an icon


# ---- from a picture to rows of letters ----

def load(path):
    """How bright each pixel is, from 0 to 1. What can be seen through counts as black."""
    with tempfile.TemporaryDirectory() as d:
        bmp = os.path.join(d, 'a.bmp')
        r = subprocess.run(['sips', '-s', 'format', 'bmp', path, '--out', bmp], capture_output=True, text=True)
        if r.returncode or not os.path.exists(bmp): sys.exit(f'{path}: sips can not read it. {r.stderr.strip()}')
        with open(bmp, 'rb') as f: b = f.read()
    start = struct.unpack_from('<I', b, 10)[0]
    w, h = struct.unpack_from('<ii', b, 18)
    n = struct.unpack_from('<H', b, 28)[0] // 8
    if n not in (3, 4): sys.exit(f'{path}: {n * 8} bits for a pixel. Save it as an RGB picture')
    line = (w * n + 3) // 4 * 4
    out = []
    for y in range(abs(h)):
        at = start + (abs(h) - 1 - y if h > 0 else y) * line
        out.append([(b[i] * 0.11 + b[i + 1] * 0.59 + b[i + 2] * 0.3) / 255 * (b[i + 3] / 255 if n == 4 else 1) for i in range(at, at + w * n, n)])
    return out


def traced(path, width, a):
    g = load(path)
    if a.dark: g = [[1 - v for v in row] for row in g]
    ys = [y for y, row in enumerate(g) if max(row) > 0.5]
    if not ys: sys.exit(f'{path}: nothing bright in it. Is the logo dark? Then add --dark')
    xs = [x for x in range(len(g[0])) if max(row[x] for row in g) > 0.5]
    x0, y0, w, h = xs[0], ys[0], xs[-1] + 1 - xs[0], ys[-1] + 1 - ys[0]
    height = max(1, round(width * h / w))
    if width > w: print(f'{path}: the logo is only {w} pixels wide, so {width} adds nothing')
    rows = []
    for j in range(height):
        row = ''
        for i in range(width):
            part = [g[y0 + int((j + (q + 0.5) / 6) * h / height)][x0 + int((i + (p + 0.5) / 6) * w / width)] for q in range(6) for p in range(6)]
            v = sum(part) / 36
            row += '#' if v > a.cut else '+' if a.grey and v > a.cut / 2 else ' '
        rows.append(row.rstrip())
    return rows


def trace(a):
    rows = []
    for path in a.images: rows += ([''] * a.gap if rows else []) + traced(path, a.width, a)
    with open(a.out, 'w') as f: f.write('\n'.join(rows) + '\n')
    print('\n'.join(rows))
    print(f'{a.width} wide, {len(rows)} high, in {a.out}')


def load_rows(path):
    with open(path) as f: rows = [r.rstrip() for r in f.read().split('\n')]
    while rows and not rows[-1]: rows.pop()
    while rows and not rows[0]: rows.pop(0)
    if not rows: sys.exit(f'{path} is empty')
    if set(''.join(rows)) - set('#+ '): sys.exit(f'{path}: only #, + and spaces, please')
    left = min(len(r) - len(r.lstrip()) for r in rows if r)
    rows = [r[left:] for r in rows]
    return rows, max(map(len, rows)), len(rows)


def logo_code(low, title, name, rows):
    doc = f'{title.capitalize()}, as it is on the sticker.' if name == 'rows' else 'The same in the tool tray.'
    lines = '\n'.join(f'        "{r}"' for r in rows)
    return f'\n/// {doc}\npub fn {low}_{name}() -> [str; {len(rows)}] {{\n    [\n{lines}\n    ]\n}}\n'


def small_rows(path):
    small = load_rows(path)
    if small[1] > ICON[0] or small[2] > ICON[1]: sys.exit(f'The small logo is {small[1]} x {small[2]}, and the tool tray has room for {ICON[0]} x {ICON[1]}')
    return small


# ---- into the program ----

def new(a):
    key, low = a.key, a.key.lower()
    devices, stickers = kinds()
    count = len(devices) + len(stickers)
    if os.path.isdir(os.path.join(CONTENT, 'articles')): sys.exit('Here articles are JSON in manticore/content, and this program only writes Blood. Write the article with the skill sonicpedia, and put in the rest by hand')
    if not re.fullmatch(r'[A-Z][A-Z]+', key): sys.exit('The key is one word in capitals, such as BENGAWAN')
    if key in devices + stickers: sys.exit(f'{key} is there already. For another logo: sticker.py logo')
    clash = [f for f in sorted(os.listdir(APP)) if f.endswith('.blood') and re.search(rf'\b(const {key}|fn (still|about)_{low}|fn {low}_(rows|small))\b', read(f))]
    if clash: sys.exit(f'{key} is used in {", ".join(clash)}. Names are shared by all files: take another key')
    if not re.fullmatch(r'[a-z][a-z0-9-]*', a.word): sys.exit('The word for desk files has small letters, digits and -')
    if len(a.label) > 9: sys.exit('The label in the tool tray has room for 9 letters')
    rows, wide, high = load_rows(a.rows)
    small, sw, sh = small_rows(a.small)
    w, h = wide + 2 * a.edge, high + 2 * a.edge
    if a.round:
        # A round one is as wide as its logo needs, and its middle is a pixel.
        reach = max((2 * x - wide + 1) ** 2 + (2 * y - high + 1) ** 2 for y, r in enumerate(rows) for x, c in enumerate(r) if c != ' ') ** 0.5
        w = h = (int(reach) + 2 * a.edge) // 2 * 2 + 1
    if w > 300 or h > 200: sys.exit(f'It would be {w} x {h}. More than 300 x 200 hides the desk')
    e, f = Edit(), lambda name: os.path.join(APP, name)

    rig = f('rig.blood')
    e.swap(rig, f'pub const KINDS: u64 = {count}\n', f'/// Of {a.title.title()}.\npub const {key}: u64 = {count}\npub const KINDS: u64 = {count + 1}\n')
    last = re.findall(rf'^        {stickers[-1]} => node\(.*\n', e.text(rig), re.M)
    if len(last) != 1: sys.exit(f'rig.blood: no single line for {stickers[-1]} in make_node')
    e.swap(rig, last[0], last[0] + f'        {key} => node(kind, "{a.title}", .Sticker, {w}, {h}, [])\n')

    art = f('art.blood')
    append(e, art, 'labels', a.label)
    if a.round:
        ground = f'''    p.disc({w // 2}, {w // 2}, {w // 2}, WHITE)
    p.disc({w // 2}, {w // 2}, {w // 2 - 1}, CLOTH)
'''
        back = '''        p.disc(x, y - 1, 16, INK)
        p.disc(x, y - 2, 16, WHITE)
        p.disc(x, y - 2, 15, CLOTH)
'''
        e.before(art, '    if n.kind == BENGAWAN {\n', f'    if n.kind == {key} {{\n        p.disc(n.x + {w // 2 + 1}, n.y + {w // 2 + 1}, {w // 2}, INK)\n        return\n    }}\n')
    else:
        ground = '''    p.soft(0, 0, p.w, p.h, WHITE)
    p.soft(1, 1, p.w - 2, p.h - 2, CLOTH)
    // Light falls on the upper left corner.
    p.dither(2, 2, p.w - 4, p.h - 4, 0xff2c3044, { i, j => 0.5 - (i + j) / 110.0 })
'''
        top = y_of(sh) - 3
        back = f'''        p.soft(x - 18, y - {-top}, 37, {sh + 6}, INK)
        p.soft(x - 18, y - {-top + 1}, 37, {sh + 6}, WHITE)
        p.soft(x - 17, y - {-top}, 35, {sh + 4}, CLOTH)
'''
        shade = re.findall(r'    if n\.kind == JNB(?: \|\| n\.kind == [A-Z]+)* \{\n', e.text(art))
        if len(shade) != 1: sys.exit('art.blood: no single case for JNB in draw_shadow')
        e.swap(art, shade[0], shade[0].replace(' {', f' || n.kind == {key} {{'))
    e.before(art, '    if kind == STICKER {\n        for i in', f'''    if kind == {key} {{
{back}        draw_logo(mut p, {low}_small(), x - {sw // 2}, y - {-y_of(sh) + (1 if a.round else 0)})
        return
    }}
''')
    e.swap(art, 'else { still_sticker(mut p) }', f'else if id == {key} {{ still_{low}(mut p) }} else {{ still_sticker(mut p) }}')
    e.before(art, 'priv fn draw_logo(', f'''/// {a.title.capitalize()}: {"a round one" if a.round else "black, with a white edge"}.
priv fn still_{low}(mut p: Picture) {{
{ground}    draw_logo(mut p, {low}_rows(), {(w - wide) // 2}, {(h - high) // 2})
}}

''')
    logos = f('logos.blood')
    e.files[logos] = e.text(logos).rstrip('\n') + '\n' + logo_code(low, a.title, 'rows', rows) + logo_code(low, a.title, 'small', small)

    append(e, f('save.blood'), 'words', a.word)
    patch = f('patch.blood')
    line = re.findall(r'        STICKER(?: \| [A-Z]+)* => \{\}\n', e.text(patch))
    if len(line) != 1: sys.exit('patch.blood: no single line for stickers')
    e.swap(patch, line[0], line[0].replace(' =>', f' | {key} =>'))
    e.before(f('wiki.blood'), '        _ => cased(make_node(kind).title)\n', f'        {key} => "{a.name}"\n')

    articles = f('articles.blood')
    e.before(articles, '        _ => about_amp()\n', f'        {key} => about_{low}()\n')
    older = re.search(rf'^        {stickers[-1]} => (about_\w+)\(\)$', e.text(articles), re.M)[1]
    text = e.text(articles)
    end = text.index('\n}\n', text.index(f'priv fn {older}()')) + 3
    e.files[articles] = text[:end] + f'''
priv fn about_{low}() -> Article {{
    // TODO {key}: the whole article. This is only a stand-in.
    Article {{
        short: "Not written yet."
        facts: [fact("Family", "Not written yet"), fact("Home", "Not written yet"), fact("People", "Not written yet"), fact("Hear it", "Not written yet")]
        parts: [
            fact("What it is", "Not written yet.")
            fact("Where it comes from", "Not written yet.")
            fact("On stage", "Not written yet.")
            fact("Try this", "Not written yet.")
        ]
        words: [fact("One", "Not written yet"), fact("Two", "Not written yet")]
        also: [{', '.join(stickers[-3:])}]
        cards: []
        again: .None
        like: ""
        controls: []
    }}
}}
''' + text[end:]

    readme = os.path.join(ROOT, 'README.md')
    row = re.findall(r'^\| STICKER,[^|]*\|', e.text(readme), re.M)
    if len(row) != 1: sys.exit('README.md: no single row that begins with "| STICKER,"')
    e.swap(readme, row[0], row[0][:-2] + f', {key} |')
    e.write()
    print(f'{key} is kind {count}, {w} x {h} pixels. Its picture is done, and its article is a stand-in.')


def y_of(high): return -((high + 1) // 2) - 1


def append(e, path, list_, name):
    m = re.search(rf'let {list_}: \[str; (\d+)\] = \[(.*?)\]', e.text(path))
    if f'"{name}"' in m[2]: sys.exit(f'{os.path.basename(path)} has a "{name}" already')
    e.swap(path, m[0], f'let {list_}: [str; {int(m[1]) + 1}] = [{m[2]}, "{name}"]')


def logo(a):
    """Puts other rows in place of the old ones. They must have the same size, because the sticker has it too."""
    low, path, e = a.key.lower(), os.path.join(APP, 'logos.blood'), Edit()
    for name, file in ('rows', a.rows), ('small', a.small):
        if not file: continue
        rows, w, h = small_rows(file) if name == 'small' else load_rows(file)
        m = re.search(rf'pub fn {low}_{name}\(\) -> \[str; (\d+)\] \{{\n    \[\n(.*?)\n    \]\n', e.text(path), re.S)
        if not m: sys.exit(f'No {low}_{name} in logos.blood')
        old = max(len(r.strip()[1:-1]) for r in m[2].split('\n'))
        if (old, int(m[1])) != (w, h): sys.exit(f'{low}_{name} is {old} x {m[1]}, and {file} is {w} x {h}. Keep the size, or change the numbers in rig.blood and art.blood by hand')
        lines = '\n'.join(f'        "{r}"' for r in rows)
        e.files[path] = e.text(path).replace(m[2], lines)
    e.write()


# ---- looking and checking ----

def look(a):
    devices, stickers = kinds()
    if a.key not in stickers: sys.exit(f'{a.key} is no sticker in rig.blood')
    words = re.findall(r'"([^"]*)"', re.search(r'let words: \[str; \d+\] = \[(.*?)\]', read('save.blood'))[1])
    w, h = device.size_of(a.key) or sys.exit('No size found in make_node')
    out = os.path.abspath(a.out or f'/tmp/pureblood-{a.key.lower()}')
    os.makedirs(out, exist_ok=True)
    desk, x, y = os.path.join(out, 'look.manticore'), 160, 12
    with open(desk, 'w') as f: f.write(f'MANTICORE PATCH 1\ntable 640 0 80 128 0 0\nbox {words[len(devices) + stickers.index(a.key)]} {x} {y}\nbox {words[len(devices) + 1]} 480 200\n')
    # The wheel turns the tool tray to its end, where the stickers are.
    r = subprocess.run([f'{device.build()}/look', desk, out, str(x - 4), str(y - 4), str(w + 8), str(h + 8), str(max(1, min(4, 1200 // (w + 8)))), '0.2', 'wheel:300,355,-60'], capture_output=True, text=True, timeout=120)
    if r.returncode: sys.exit(r.stderr or f'it ended with {r.returncode}')
    print(f'pictures in {out}: box.png (the sticker, large), desk.png (with the tool tray), about.png (its article)')


def plain(text):
    """Spelled the same on a page and in a command: one space, plain quotes, plain dashes."""
    text = unicodedata.normalize('NFKC', html.unescape(text))
    for a, b in ('\u2018\u2019', "'"), ('\u201c\u201d', '"'), ('\u2013\u2014', '-'):
        for c in a: text = text.replace(c, b)
    return re.sub(r'\s+', ' ', text).strip().lower()


def quote(a):
    if not re.match(r'https?://', a.address): sys.exit('An address begins with https://')
    r = subprocess.run(['curl', '-sSL', '--proto', '=http,https', '--proto-redir', '=http,https', '--max-time', '30', '--max-filesize', '20000000', '-A', 'Mozilla/5.0', '-w', '\n%{http_code}', '--', a.address], capture_output=True)
    page, _, status = r.stdout.decode('utf-8', 'replace').rpartition('\n')
    if r.returncode or status != '200': sys.exit(f'The page does not open ({status} {r.stderr.decode().strip()}). Look for another source')
    page = re.sub(r'<(script|style)\b.*?</\1>', ' ', page, flags=re.S | re.I)
    # Some marks stand inside a word and some between words: either way counts.
    forms = [plain(re.sub(r'<[^>]*>', by, page)) for by in (' ', '')]
    wrong = 0
    for q in a.quotes:
        found = any(plain(q) in p for p in forms)
        print('found    ' if found else 'NOT THERE', q)
        wrong += not found
    if wrong: sys.exit(1)


def check(a):
    key, low = a.key, a.key.lower()
    devices, stickers = kinds()
    if key not in stickers: sys.exit(f'{key} is no sticker in rig.blood')
    total, wrong = len(devices) + len(stickers), 0
    def need(ok, what):
        nonlocal wrong
        if not ok: print(f'  missing  {what}'); wrong += 1
    for name, pattern, what in (('rig.blood', rf'^        {key} => node\(kind, "[^"]+", \.Sticker', 'size'), ('art.blood', rf'\bkind == {key} \{{', 'icon'),
                                ('art.blood', rf'\bid == {key} \{{', 'picture'), ('art.blood', rf'n\.kind == {key}\b', 'shadow'), ('logos.blood', rf'fn {low}_rows', 'logo'), ('logos.blood', rf'fn {low}_small', 'small logo'),
                                ('patch.blood', rf'\| {key}\b', 'no sound'), ('wiki.blood', rf'^        {key} => "', 'name on a button'), ('articles.blood', rf'^        {key} => about_', 'article')):
        need(re.search(pattern, read(name), re.M), f'{name}: {what}')
    for name, list_ in ('art.blood', 'labels'), ('save.blood', 'words'):
        m = re.search(rf'let {list_}: \[str; \d+\] = \[(.*?)\]', read(name))
        need(len(re.findall(r'"[^"]*"', m[1])) == total, f'{name}: {list_} has not {total} names')
    with open(os.path.join(ROOT, 'README.md'), encoding='utf-8') as f: need(re.search(rf'^\| STICKER,[^|]*\b{key}\b', f.read(), re.M), 'README.md: the row of stickers')
    left = sum(read(f).count(f'TODO {key}') for f in os.listdir(APP) if f.endswith('.blood'))
    print(f'{key}: {wrong} faults, {left} stand-ins left')
    if wrong or left: sys.exit(1)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    s = p.add_subparsers(required=True)
    q = s.add_parser('trace'); q.set_defaults(go=trace); q.add_argument('images', nargs='+'); q.add_argument('--width', type=int, required=True); q.add_argument('--out', required=True)
    q.add_argument('--gap', type=int, default=3, help='empty rows between two pictures'); q.add_argument('--cut', type=float, default=0.5, help='how bright a pixel has to be')
    q.add_argument('--dark', action='store_true', help='the logo is dark on a bright ground'); q.add_argument('--grey', action='store_true', help='half bright pixels become +')
    q = s.add_parser('new'); q.set_defaults(go=new); q.add_argument('key')
    for name in '--title', '--label', '--word', '--name', '--rows', '--small': q.add_argument(name, required=True)
    q.add_argument('--round', action='store_true'); q.add_argument('--edge', type=int, default=5)
    q = s.add_parser('logo'); q.set_defaults(go=logo); q.add_argument('key'); q.add_argument('--rows'); q.add_argument('--small')
    q = s.add_parser('look'); q.set_defaults(go=look); q.add_argument('key'); q.add_argument('--out')
    q = s.add_parser('quote'); q.set_defaults(go=quote); q.add_argument('address'); q.add_argument('quotes', nargs='+')
    q = s.add_parser('check'); q.set_defaults(go=check); q.add_argument('key')
    a = p.parse_args()
    a.go(a)


if __name__ == '__main__': main()

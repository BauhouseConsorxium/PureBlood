#!/usr/bin/env python3
"""Writes guest devices that behave badly, for testing a host: guests/hostile.py [FOLDER], by default build/guests/hostile.

Each file is the smallest device there can be, with one thing wrong. `good.pbd` has nothing wrong: it hands the sound on
as it comes, and shows one colour. A host must refuse or stop every other one, and go on with its sound and its window.
docs/guest-devices.md says what a host does about each kind. Nothing here needs a compiler: the files are put together
byte by byte.
"""
import os
import struct
import sys

I32, I64, F32, F64 = 0x7F, 0x7E, 0x7D, 0x7C
TEXT_AT, HEAP_AT = 1024, 65536


def uleb(n):
    out = bytearray()
    while True:
        byte = n & 0x7F
        n >>= 7
        out.append(byte | (0x80 if n else 0))
        if not n:
            return bytes(out)


def sleb(n):
    out = bytearray()
    while True:
        byte = n & 0x7F
        n >>= 7
        done = (n == 0 and not byte & 0x40) or (n == -1 and byte & 0x40)
        out.append(byte | (0 if done else 0x80))
        if done:
            return bytes(out)


def name(text):
    return uleb(len(text)) + text.encode()


def vec(items):
    return uleb(len(items)) + b"".join(items)


def section(number, body):
    return bytes([number]) + uleb(len(body)) + body


# Instructions, as the bytes they are.
def get(i): return b"\x20" + uleb(i)
def put(i): return b"\x21" + uleb(i)
def const(n): return b"\x41" + sleb(n)
def const64(n): return b"\x42" + sleb(n)
def float32(value): return b"\x43" + struct.pack("<f", value)


BLOCK, LOOP, END, RETURN, UNREACHABLE = b"\x02\x40", b"\x03\x40", b"\x0b", b"\x0f", b"\x00"
IF = b"\x04\x40"
ADD, AND, MUL, GE_U, LT_U = b"\x6a", b"\x71", b"\x6c", b"\x4f", b"\x49"
LOAD, STORE, LOAD8, STORE8 = b"\x28\x02\x00", b"\x36\x02\x00", b"\x2d\x00\x00", b"\x3a\x00\x00"
STORE_F32 = b"\x38\x02\x00"
SELECT, GROW, DROP = b"\x1b", b"\x40\x00", b"\x1a"
GLOBAL_GET, GLOBAL_SET = b"\x23\x00", b"\x24\x00"
FOREVER = LOOP + b"\x0c\x00" + END + UNREACHABLE


def br(depth): return b"\x0c" + uleb(depth)
def br_if(depth): return b"\x0d" + uleb(depth)


def count(index, limit, body):
    """Runs `body` while the local `index` goes from 0 up to `limit`, which is code that leaves a number."""
    return (const(0) + put(index) + BLOCK + LOOP + get(index) + limit + GE_U + br_if(1) + body
            + get(index) + const(1) + ADD + put(index) + br(0) + END + END)


DESCRIPTION = """name HOSTILE
size 62 94
knob A 13 18 0.5 0 1
pad 20 66 22 20 A PAD
in 4 50
out 57 50
about A device for testing a host.
"""


def device(wrong=""):
    """The bytes of a device. `wrong` names what is wrong with it."""
    text = DESCRIPTION.encode()
    if wrong == "describe-junk":
        text = bytes(range(256)) * 4
    if wrong == "describe-wild":
        text = ("name " + "X" * 500 + "\nsize 100000 -5\n" + "knob K 1e30 nan inf -inf 5 1\n" * 40 + "pad 0 0 99999 99999 H\n" * 40
                + "in -9 900\nin 1 1\nout 1 1\nout 5 5\ntext 1 1 zzzzzz " + "W" * 300 + "\nwhat is this\n").encode()
    # What each function takes and answers, and its code. Locals after the arguments are all i32.
    version = 2 if wrong == "version" else 1
    alloc = (GLOBAL_GET + const(15) + ADD + const(-16) + AND + put(2) + get(2) + get(0) + ADD + GLOBAL_SET + get(2))
    if wrong == "pointer-far":
        alloc = const(-256)
    if wrong == "pointer-none":
        alloc = const(0)
    if wrong == "pointer-odd":
        alloc = alloc + const(1) + ADD
    describe = (get(1) + const(len(text)) + LT_U + IF + const(0) + RETURN + END
                + count(2, const(len(text)), get(0) + get(2) + ADD + const(TEXT_AT) + get(2) + ADD + LOAD8 + STORE8) + const(len(text)))
    if wrong == "describe-long":
        describe = const(100000)
    if wrong == "describe-nothing":
        describe = const(0)
    # Hands on every sample as it came.
    word = get(5) + get(9) + const(4) + MUL + ADD
    sample = get(3) + get(9) + const(4) + MUL + ADD + LOAD
    sound = count(9, get(4), word + sample + STORE)
    if wrong == "nan":
        odd = float32(float("nan")) + float32(float("inf")) + get(9) + const(1) + AND + SELECT
        sound = count(9, get(4), word + odd + STORE_F32)
    if wrong == "loud":
        sound = count(9, get(4), word + float32(1e30) + STORE_F32)
    if wrong == "trap-sound":
        sound = UNREACHABLE
    if wrong == "grow":
        sound = sound + const(1000) + GROW + DROP
    if wrong == "slow":
        # Counts to a thousand million in every block, which is about a second.
        sound = count(9, const(1000000000), b"") + sound
    # Calls itself without end. `imports` functions come before it, and three of ours.
    deeper = b"".join(get(i) for i in range(9)) + b"\x10" + uleb((1 if wrong == "import" else 0) + 4)
    if wrong == "deep":
        sound = deeper
    if wrong in ("late-loop", "late-trap", "late-deep"):
        # Goes well three thousand times. Then it never comes back, or breaks, or calls itself without end.
        bad = {"late-loop": LOOP + br(0) + END, "late-trap": UNREACHABLE, "late-deep": deeper}[wrong]
        sound = (const(TEXT_AT - 8) + const(TEXT_AT - 8) + LOAD + const(1) + ADD + STORE
                 + const(TEXT_AT - 8) + LOAD + const(3000) + GE_U + IF + bad + END + sound)
    draw = count(8, get(7), get(6) + get(8) + const(4) + MUL + ADD + const(0xFF336699 - (1 << 32)) + STORE) + const(1)
    if wrong == "draw-wild":
        # Writes far past the picture that the host asked for.
        draw = count(8, const(400000), get(6) + get(8) + const(4) + MUL + ADD + const(-1) + STORE) + const(1)
    if wrong == "late-draw":
        # The fortieth picture never comes. A browser can't end that one: its page hangs.
        draw = (const(TEXT_AT - 12) + const(TEXT_AT - 12) + LOAD + const(1) + ADD + STORE
                + const(TEXT_AT - 12) + LOAD + const(40) + GE_U + IF + LOOP + br(0) + END + END + draw)
    save = const(0)
    if wrong == "save-long":
        save = const(1000000)
    made = const64(0 if wrong == "no-device" else 1)
    functions = [
        ("pbd_alloc", [I32, I32], [I32], 1, alloc),
        ("pbd_version", [], [I32], 0, const(version)),
        ("pbd_describe", [I32, I32], [I32], 1, describe),
        ("pbd_new", [F32], [I64], 0, made),
        ("pbd_sound", [I64] + [I32] * 8, [], 1, sound),
        ("pbd_draw", [I64, I32, I32, I32, I32, F64, I32, I32], [I32], 1, draw),
        ("pbd_hand", [I64, I32, I32, I32, I32], [], 0, b""),
        ("pbd_save", [I64, I32, I32], [I32], 0, save),
        ("pbd_load", [I64, I32, I32], [], 0, b""),
        ("begin", [], [], 0, FOREVER if wrong == "loop-start" else b""),
    ]
    if wrong.startswith("loop-pbd_"):
        functions = [(n, a, r, l, FOREVER if n == wrong[5:] else code) for n, a, r, l, code in functions]
    if wrong == "no-draw":
        functions = [f for f in functions if f[0] != "pbd_draw"]
    if wrong == "short-sound":
        functions = [(n, a[:5] if n == "pbd_sound" else a, r, l, b"" if n == "pbd_sound" else code) for n, a, r, l, code in functions]

    imports = []
    if wrong == "import":
        imports = [name("env") + name("fd_write") + b"\x00" + uleb(len(functions) - 1)]
    first = len(imports)
    types = [b"\x60" + vec([bytes([t]) for t in a]) + vec([bytes([t]) for t in r]) for _, a, r, _, _ in functions]
    pages = 1000 if wrong == "huge-memory" else 2
    exports = [name(n) + b"\x00" + uleb(first + i) for i, (n, *_) in enumerate(functions) if n != "begin"]
    if wrong != "no-memory":
        exports.append(name("memory") + b"\x02\x00")
    bodies = []
    for _, _, _, more, code in functions:
        body = (vec([uleb(more) + bytes([I32])]) if more else vec([])) + code + END
        bodies.append(uleb(len(body)) + body)
    begin = [i for i, f in enumerate(functions) if f[0] == "begin"][0]
    out = b"\x00asm\x01\x00\x00\x00"
    out += section(1, vec(types))
    if imports:
        out += section(2, vec(imports))
    out += section(3, vec([uleb(i) for i in range(len(functions))]))
    out += section(5, vec([b"\x00" + uleb(pages)]))
    out += section(6, vec([bytes([I32, 1]) + const(HEAP_AT) + END]))
    out += section(7, vec(exports))
    out += section(8, uleb(first + begin))
    out += section(10, vec(bodies))
    out += section(11, vec([b"\x00" + const(TEXT_AT) + END + uleb(len(text)) + text]))
    if wrong == "large":
        # More than the megabyte that a file may have, in a part that no program reads.
        out += section(0, name("padding") + bytes(1 << 20))
    if wrong == "cut":
        out = out[: len(out) * 2 // 3]
    return out


WRONG = ["import", "version", "no-memory", "no-draw", "short-sound", "no-device", "huge-memory", "grow", "large", "cut",
         "pointer-far", "pointer-none", "pointer-odd", "describe-long", "describe-nothing", "describe-junk", "describe-wild",
         "save-long", "draw-wild", "nan", "loud", "trap-sound", "deep", "slow", "late-loop", "late-trap", "late-deep", "late-draw", "loop-start"] + [
    "loop-" + n for n in ["pbd_alloc", "pbd_version", "pbd_describe", "pbd_new", "pbd_sound", "pbd_draw", "pbd_hand", "pbd_save", "pbd_load"]]


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    folder = sys.argv[1] if len(sys.argv) > 1 else os.path.join(here, "..", "build", "guests", "hostile")
    os.makedirs(folder, exist_ok=True)
    files = {"good": device(), "not-wasm": b"This is a text, and not a device.\n", "empty": b""}
    files.update({w: device(w) for w in WRONG})
    for title, content in files.items():
        with open(os.path.join(folder, title + ".pbd"), "wb") as f:
            f.write(content)
    print(f"{len(files)} files in {os.path.normpath(folder)}")


if __name__ == "__main__":
    main()

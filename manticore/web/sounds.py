"""Puts recordings for the page into a folder: 16 bit and one channel, a third to a sixth of their size. The program mixes them to
one channel anyway. With ffmpeg they become FLAC, which is a quarter of that and loses nothing. In library.txt they keep the ending
.wav, because desk files name them so; host.js looks for the FLAC first. Usage: sounds.py FOLDER [--library]"""
import array, io, os, re, shutil, subprocess, sys, wave
from concurrent.futures import ThreadPoolExecutor

here = os.path.dirname(os.path.abspath(__file__))
library = os.path.join(here, '..', '..', 'library')
out, whole = sys.argv[1], '--library' in sys.argv[2:]
ffmpeg = shutil.which('ffmpeg')


def convert(source, target):
    with wave.open(source) as w:
        channels, width, rate, data = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.readframes(w.getnframes())
    if width not in (2, 3): sys.exit(f'{source}: {width * 8} bit')
    if width == 3:
        # The upper two bytes of each sample.
        upper = bytearray(len(data) // 3 * 2)
        upper[0::2], upper[1::2] = data[1::3], data[2::3]
        data = bytes(upper)
    samples = array.array('h', data)
    if sys.byteorder == 'big': samples.byteswap()
    if channels > 1: samples = array.array('h', [(a + b) // 2 for a, b in zip(samples[0::channels], samples[1::channels])])
    if sys.byteorder == 'big': samples.byteswap()
    os.makedirs(os.path.dirname(target), exist_ok=True)
    made = io.BytesIO()
    with wave.open(made, 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate); w.writeframes(samples.tobytes())
    if ffmpeg: subprocess.run([ffmpeg, '-v', 'error', '-y', '-i', 'pipe:0', '-map_metadata', '-1', '-c:a', 'flac', '-compression_level', '12', os.path.splitext(target)[0] + '.flac'], input=made.getvalue(), check=True)
    else:
        with open(target, 'wb') as f: f.write(made.getvalue())


with open(os.path.join(here, '..', 'app', 'starter.blood')) as f: wanted = set(re.findall(r'^ *sound [\d ]*lib SonicLab/(.+)$', f.read(), re.M))
with open(os.path.join(library, 'SonicLab', 'library.txt'), encoding='utf-8') as f: text = f.read()
# What comes before the first group tells who made all this, and stays in any case. After that, each part has its group before it.
head, *groups = re.split(r'^(?=group )', text, flags=re.M)
kept, files = [head], set()
for group in groups:
    about, *parts = re.split(r'^(?=part )', group, flags=re.M)
    chosen = []
    for part in parts:
        path = re.match(r'part ([^|\n]+)', part)[1]
        for name in re.findall(r'^sound (.+)$', part, re.M):
            file = f'{path}/{name}'
            # The gongs of the talempong are all of these two.
            if whole or file in wanted or path.startswith('IDSB_DUDUAK/CANANG_'): files.add(file)
            else: part = part.replace(f'sound {name}\n', '')
        if re.search(r'^sound ', part, re.M): chosen.append(part)
    if chosen: kept += [about, *chosen]
missing = wanted - files
if missing: sys.exit(f'not in library.txt: {missing}')
text = ''.join(kept)

shutil.rmtree(out, ignore_errors=True)
with ThreadPoolExecutor(4) as some: list(some.map(lambda file: convert(os.path.join(library, 'SonicLab', file), os.path.join(out, 'SonicLab', file)), files))
for file in re.findall(r'^picture (.+)$', text, re.M):
    os.makedirs(os.path.dirname(os.path.join(out, 'SonicLab', file)), exist_ok=True)
    shutil.copy(os.path.join(library, 'SonicLab', file), os.path.join(out, 'SonicLab', file))
with open(os.path.join(out, 'SonicLab', 'library.txt'), 'w', encoding='utf-8') as f: f.write(text)
print(f'{len(files)} recordings' + ('' if ffmpeg else ' as WAV. With ffmpeg they would be a quarter of the size'))

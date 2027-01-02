// Runs one guest device alone with the code that runs guests in a browser, web/guest.js, and prints checksums of what
// the device answers: its words, its sound every 500 blocks, its picture, and what it keeps. `guests_check` in
// native/guest.c prints the same for the Mac and Linux, as `PureBlood --guest-check FILE BLOCKS`. All lines must be equal:
//   node parity/guest.mjs build/web/PureBlood/warm.pbd 4000 > a.txt
//   build/PureBlood.app/Contents/MacOS/PureBlood --guest-check build/web/PureBlood/warm.pbd 4000 > b.txt && cmp a.txt b.txt
import fs from 'fs';
import crypto from 'crypto';
import path from 'path';
import { fileURLToPath } from 'url';

const here = path.dirname(fileURLToPath(import.meta.url));
const { Guest, guest_shape, Refused } = new Function(fs.readFileSync(path.join(here, '../web/guest.js'), 'utf8') + '\nreturn { Guest, guest_shape, Refused };')();
const bytes = fs.readFileSync(process.argv[2]), blocks = Number(process.argv[3] ?? 4000);
const f = Math.fround, hex = (n) => (n >>> 0).toString(16).padStart(8, '0');
const fnv = (h, view) => { const b = new Uint8Array(view.buffer, view.byteOffset, view.byteLength); for (const v of b) h = Math.imul(h ^ v, 16777619) >>> 0; return h; };
const START = 2166136261;

try {
  const module = new WebAssembly.Module(bytes);
  if (WebAssembly.Module.imports(module).length) throw new Refused('IT ASKS FOR THINGS OUTSIDE ITS CASE');
  const text = new Guest(new WebAssembly.Instance(module, {})).describe(), shape = guest_shape(String.fromCharCode(...text));
  console.log(`file ${crypto.createHash('sha256').update(bytes).digest('hex')}`);
  console.log(`words ${hex(fnv(START, text))}, ${shape.w} by ${shape.h}, ${shape.knobs.length} knobs, ${shape.pads} pads`);
  const guest = new Guest(new WebAssembly.Instance(module, {})).start(44100, shape);
  const knobs = new Float32Array(16), lamps = new Float32Array(8), sound = new Float32Array(128), top = new Float32Array(1);
  shape.knobs.forEach((k, i) => { knobs[i] = k[0]; });
  let seed = 12345, sum = START;
  const next = () => { seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0; return (seed >>> 8) / 16777216; };
  for (let b = 0; b < blocks; b++) {
    // Two sines and a little noise. The knobs go to other places now and then, and a hand comes by.
    for (let i = 0; i < 64; i++) {
      const t = (b * 64 + i) / 44100, n = f(f(next() - 0.5) * f(0.1));
      sound[i * 2] = f(f(0.5 * Math.sin(t * 6.283185307179586 * 220)) + n);
      sound[i * 2 + 1] = f(f(0.4 * Math.sin(t * 6.283185307179586 * 331)) - n);
    }
    if (b % 700 === 699) shape.knobs.forEach((k, i) => { knobs[i] = f(f(k[1]) + f(f(f(k[2]) - f(k[1])) * f(next()))); });
    if (b % 1900 === 1899 && shape.pads) { const part = Math.floor(b / 1900) % shape.pads; guest.hand(part, 3, 3, 0); guest.hand(part, 3, 3, 2); }
    guest.sound(knobs, sound, lamps);
    sum = fnv(sum, sound);
    for (const s of sound) if (Math.abs(s) > top[0]) top[0] = Math.abs(s);
    if (b % 500 === 499) console.log(`block ${b + 1} sound ${hex(sum)} lamps ${hex(fnv(START, lamps))} loudest ${hex(fnv(START, top))}`);
  }
  for (let i = 0; i < 6; i++) {
    const shown = new Float32Array(8);
    shown[0] = f(i * f(0.19));
    if (i === 3 && shape.pads) guest.hand(0, 2, 2, 0);
    if (i === 5 && shape.pads) guest.hand(0, 2, 2, 2);
    const pixels = guest.draw(knobs, shown, 1.25 + i * 0.41);
    console.log(`picture ${i} ${pixels ? hex(fnv(START, pixels)) : 'the same'}`);
  }
  const kept = guest.save();
  console.log(`keeps ${kept.length} bytes ${hex(fnv(START, kept))}`);
} catch (e) {
  if (!(e instanceof Refused) && !(e instanceof WebAssembly.CompileError)) throw e;
  console.log(`refused: ${e instanceof Refused ? e.message : "IT ISN'T A DEVICE FOR PUREBLOOD"}`);
  process.exit(1);
}

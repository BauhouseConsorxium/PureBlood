#!/usr/bin/env node
// The tool for making guest devices. It runs a device with the code of the browser, guest.js, so it needs Node 22 or later and no
// app. docs/guest-devices.md says what a device has to have, and the skill new-guest how to make a good one.
// The same file is in PureBlood and in its SDK, which has other folders: sdk/make.py copies it there.
const HELP = `pbd.mjs COMMAND
  new NAME [--c] [--title "MY BOX"] [--in DIR]   a new device from the template, in Blood or in C
  build NAME                                     makes NAME.pbd and says where. NAME can be a path to a folder
  look NAME [--knobs "0.5 1"] [--sound none|notes|noise|drum|burst|FILE.wav] [--out DIR] [ACTION ...]
                                                 builds it, plays it, and writes pictures, a WAV and measured sound
  check NAME                                     builds it and looks for everything that a host or a player would trip over
NAME can also be a .pbd file, for look and check. ACTION is one of these, with places counted from the corner of the case:
  wait:SECONDS  click:X,Y  hold:X,Y,SECONDS  drag:X,Y,X2,Y2,SECONDS  load:HEX
  knob:LABEL,VALUE  or knob:NUMBER,VALUE, where the first knob is number 1`;
import fs from 'fs';
import os from 'os';
import path from 'path';
import zlib from 'zlib';
import crypto from 'crypto';
import { spawnSync } from 'child_process';
import { Worker } from 'worker_threads';
import { fileURLToPath } from 'url';

const HERE = path.dirname(fileURLToPath(import.meta.url)), RATE = 44100;
// In the SDK the files of the browser lie in host/, and new devices go to devices/.
const SDK = fs.existsSync(path.join(HERE, 'host/guest.js')), WEB = path.join(HERE, SDK ? 'host' : '../web'), NEW = SDK ? path.join(HERE, 'devices') : HERE;
const SITE = 'https://pureblood.bauhouse.cc/pureblood.wasm';
const GUEST_JS = fs.readFileSync(path.join(WEB, 'guest.js'), 'utf8');
const { Guest, guest_shape, PBD } = new Function(`${GUEST_JS}\nreturn { Guest, guest_shape, PBD };`)();
const APP = path.join(HERE, '../build/PureBlood.app/Contents/MacOS/PureBlood');
const fail = (why) => { console.error(why); process.exit(1); };

// ---- making one ----

function create(name, o) {
  if (!/^[a-z][a-z0-9]{1,23}$/.test(name ?? '')) fail('The name is one word with small letters and digits, such as springs');
  const to = path.join(path.resolve(o.in ?? NEW), name), c = !!o.c;
  if (fs.existsSync(to)) fail(`${to} is there already`);
  const title = (o.title ?? name).toUpperCase();
  if (!/^[!-~]+( [!-~]+)*$/.test(title) || title.length > 24 || /["\\]/.test(title)) fail('The title has up to 24 plain letters, without quotes');
  const from = path.join(HERE, c ? 'template-c' : 'template'), old = c ? 'PLATES' : 'WOBBLE';
  fs.mkdirSync(to, { recursive: true });
  for (const file of fs.readdirSync(from)) {
    let text = fs.readFileSync(path.join(from, file), 'utf8');
    if (!c) text = text.replace(/^namespace template$/m, `namespace ${name}`).replace('name: "template"', `name: "${name}"`).replace(/build template`/, `build ${name}\``).replace('`template.pbd`', `\`${name}.pbd\``);
    if (file.startsWith('device.')) text = text.replace(new RegExp(`\\bname ${old}`), () => `name ${title}`).replace(new RegExp(`(text \\d+ \\d+ \\w+) ${old}`), (_, a) => `${a} ${title}`);
    fs.writeFileSync(path.join(to, file), text);
  }
  console.log(`${to}\nIt works already: it is the template with another name. Change device.${c ? 'c' : 'blood'}, then run look.`);
}

function build(name) {
  if (!name) fail(HELP);
  if (name.endsWith('.pbd')) return path.resolve(name);
  const given = name.includes('/') ? path.resolve(name) : name;
  const r = spawnSync('sh', [path.join(HERE, 'build.sh'), given], { encoding: 'utf8' });
  if (r.status) fail((r.stdout + r.stderr).slice(-6000));
  if (r.stderr.trim()) console.error(r.stderr.trim());
  return path.resolve(r.stdout.trim().split('\n').pop());
}

// ---- running one ----

function open(file) {
  const bytes = fs.readFileSync(file);
  if (bytes.length > PBD.FILE) fail(`The file has ${bytes.length} bytes, and may have ${PBD.FILE}`);
  let module;
  try { module = new WebAssembly.Module(bytes); } catch (e) { fail(`It is not WebAssembly: ${e.message}`); }
  const asks = WebAssembly.Module.imports(module);
  if (asks.length) fail(`It has imports, and a device gets nothing from outside: ${asks.map((i) => `${i.module}.${i.name}`).join(', ')}`);
  return { bytes, module, hash: crypto.createHash('sha256').update(bytes).digest('hex') };
}

// The same as a browser does with a dropped file before anything else runs it, in a thread that can be ended.
function trial(module) {
  const code = `const { parentPort } = require('worker_threads'); let onmessage; const postMessage = (m) => parentPort.postMessage(m);\n${GUEST_JS}\n${fs.readFileSync(path.join(WEB, 'trial.js'), 'utf8')}\nparentPort.on('message', (data) => onmessage({ data }));`;
  return new Promise((done) => {
    const worker = new Worker(code, { eval: true });
    let began = 0, timer = setTimeout(() => end({ why: 'the thread for it does not start' }), 10000);
    const end = (answer) => { clearTimeout(timer); worker.terminate(); done(answer); };
    worker.on('error', (e) => end({ why: e.message }));
    worker.on('message', (m) => {
      if (!m.started) return end({ ...m, took: performance.now() - began });
      clearTimeout(timer); began = performance.now();
      timer = setTimeout(() => end({ why: "IT DOESN'T ANSWER IN TIME (2 seconds for everything)" }), 2000);
    });
    worker.postMessage({ module });
  });
}

// What the program refuses in the words of a device, as Node.take_part in app/guest.blood. Answers the faults with their lines.
function faults(text) {
  const out = [], seen = { knob: 0, pad: 0, in: 0, out: 0, text: 0, name: 0, about: 0, size: 0 };
  let w = 62, h = 94, placed = false;
  const lines = text.replace(/\n$/, '').split('\n');
  if (lines.length > 96) out.push(`There are ${lines.length} lines, and 96 are allowed`);
  lines.forEach((line, i) => {
    const words = line.split(' '), kind = words[0], rest = (n) => words.slice(n).join(' ');
    const bad = (why) => out.push(`line ${i + 1}, "${line.slice(0, 60).replace(/[^ -~]/g, '?')}": ${why}`);
    const place = (at, low, high, what) => { const v = Number(words[at]); if (words[at] === undefined || !/^-?\d+$/.test(words[at]) || v < low || v > high) bad(`${what} has to be a whole number from ${low} to ${high}`); return v; };
    if (!/^[ -~]*$/.test(line)) bad('only the letters of a plain keyboard');
    if (line.length > 300) bad('longer than 300 letters');
    if (!(kind in seen)) return bad('no such line');
    seen[kind]++;
    if (kind === 'name') { const name = rest(1); if (!name || name.length > 24 || name.trim() !== name) bad('1 to 24 letters'); }
    if (kind === 'about' && (!rest(1) || rest(1).length > 240 || seen.about > 1)) bad('one line with 1 to 240 letters');
    if (kind === 'size') { if (placed || seen.size > 1 || words.length !== 3) bad('the size comes once, before everything with a place'); w = place(1, 40, 300, 'the width'); h = place(2, 40, 200, 'the height'); return; }
    if (kind === 'name' || kind === 'about') return;
    placed = true;
    if (kind === 'knob') {
      if (words.length !== 7) return bad('knob LABEL X Y START MIN MAX');
      if (!words[1] || words[1].length > 9) bad('the label has 1 to 9 letters');
      place(2, 8, w - 9, 'X'); place(3, 8, h - 9, 'Y');
      const [start, min, max] = words.slice(4).map(Number);
      if (![start, min, max].every((v) => Number.isFinite(v) && Math.abs(v) <= 1e6) || !(min < max) || start < min || start > max) bad('START has to lie between MIN and MAX');
      if (seen.knob > PBD.KNOBS) bad(`at most ${PBD.KNOBS} knobs`);
    }
    if (kind === 'pad') {
      if (words.length < 5) return bad('pad X Y W H HINT');
      const x = place(1, 0, w - 4, 'X'), y = place(2, 0, h - 4, 'Y');
      place(3, 4, w - x, 'the width'); place(4, 4, h - y, 'the height');
      if (rest(5).length > 80) bad('the hint has up to 80 letters');
      if (seen.pad > PBD.PADS) bad(`at most ${PBD.PADS} pads`);
    }
    if (kind === 'in' || kind === 'out') { if (words.length !== 3 || seen[kind] > 1) bad(`one ${kind} X Y`); place(1, 4, w - 5, 'X'); place(2, 4, h - 5, 'Y'); }
    if (kind === 'text') {
      if (words.length < 5) return bad('text X Y RRGGBB WORDS');
      place(1, 0, w - 1, 'X'); place(2, 0, h - 1, 'Y');
      if (!/^[0-9a-f]{6}$/i.test(words[3])) bad('the colour has six hex digits');
      if (!rest(4) || rest(4).length > 40) bad('1 to 40 letters');
      if (seen.text > 24) bad('at most 24 texts');
    }
  });
  if (!seen.name) out.push('There is no name');
  if (!seen.in && !seen.out) out.push('It has no jack');
  return out;
}

const parts_of = (text, kind) => text.split('\n').filter((l) => l.startsWith(`${kind} `)).map((l) => l.split(' '));

// Both copies of a box, as a host has them: one draws and takes the hands, and the other one makes the sound.
class Box {
  constructor(module, text, rate = RATE) {
    this.shape = guest_shape(text); this.rate = rate;
    this.pads = parts_of(text, 'pad').map((w) => w.slice(1, 5).map(Number));
    this.labels = parts_of(text, 'knob').map((w) => w[1]);
    this.view = new Guest(new WebAssembly.Instance(module, {})).start(rate, this.shape);
    this.ear = new Guest(new WebAssembly.Instance(module, {})).start(rate, this.shape, false);
    this.knobs = Float32Array.from({ length: PBD.KNOBS }, (_, i) => this.shape.knobs[i]?.[0] ?? 0);
    this.lamps = new Float32Array(PBD.LAMPS); this.blocks = 0; this.pixels = null; this.spent = []; this.drawing = []; this.drawn = 0;
  }
  play(input) {
    const s = new Float32Array(PBD.FRAMES * 2);
    if (input) for (let i = 0; i < PBD.FRAMES; i++) { const v = input(this.blocks * PBD.FRAMES + i); s[i * 2] = v[0]; s[i * 2 + 1] = v[1]; }
    const began = performance.now();
    this.ear.sound(this.knobs, s, this.lamps);
    this.spent.push(performance.now() - began);
    // The program does the same with what comes back.
    this.wild ||= s.some((v) => !Number.isFinite(v)); this.loud = Math.max(this.loud ?? 0, ...s.map((v) => (Number.isFinite(v) ? Math.abs(v) : 0)));
    for (let i = 0; i < s.length; i++) s[i] = Number.isFinite(s[i]) ? Math.max(-4, Math.min(4, s[i])) : 0;
    if (++this.blocks % 23 === 0) this.draw();
    return s;
  }
  draw() {
    const began = performance.now(), p = this.view.draw(this.knobs, this.lamps.map((v) => (Math.abs(v) <= 1e6 ? v : 0)), this.blocks * PBD.FRAMES / this.rate);
    this.drawing.push(performance.now() - began);
    if (p) { this.pixels = p.slice(); this.drawn++; }
    return p;
  }
  pad(x, y) { for (let i = this.pads.length - 1; i >= 0; i--) { const [px, py, w, h] = this.pads[i]; if (x >= px && y >= py && x < px + w && y < py + h) return i; } return -1; }
  hand(part, x, y, phase) { this.view.hand(part, x, y, phase); this.ear.hand(part, x, y, phase); }
  load(bytes) { this.view.load(bytes); this.ear.load(bytes); }
}

// ---- sounds to send in ----

function dice(seed) { return () => { seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0; return (seed >>> 8) / 8388608 - 1; }; }
function source(kind) {
  const roll = dice(7);
  const both = (f) => (n) => { const v = f(n); return [v, v]; };
  if (kind === 'none') return null;
  if (kind === 'noise') return both(() => roll() * 0.3);
  // Three notes, half a second each, with a little of everything in them.
  if (kind === 'notes') return both((n) => { const at = n % 22050, pitch = [220, 277.18, 329.63][Math.floor(n / 22050) % 3], t = at / RATE * pitch; return (2 * (t - Math.floor(t)) - 1) * 0.3 * Math.min(1, at / 200) * Math.exp(-at / 9000); });
  if (kind === 'drum') return both((n) => { const at = n % 11025, t = at / RATE; return Math.sin(2 * Math.PI * (50 * t + 4 * (1 - Math.exp(-t * 30)))) * 0.7 * Math.exp(-t * 14) + roll() * 0.15 * Math.exp(-t * 60); });
  // The notes for one second, after half a second of silence, and then nothing more: what is heard later comes from the device.
  if (kind === 'burst') { const notes = source('notes'); return (n) => (n >= RATE / 2 && n < RATE * 1.5 ? notes(n - RATE / 2) : [0, 0]); }
  const b = fs.readFileSync(kind);
  if (b.toString('latin1', 0, 4) !== 'RIFF') fail(`${kind}: no WAV file`);
  let fmt, data;
  for (let at = 12; at + 8 <= b.length;) { const size = b.readUInt32LE(at + 4), id = b.toString('latin1', at, at + 4); if (id === 'fmt ') fmt = b.subarray(at + 8, at + 8 + size); if (id === 'data') data = b.subarray(at + 8, at + 8 + size); at += 8 + size + (size & 1); }
  if (!fmt || !data || fmt.readUInt16LE(14) !== 16) fail(`${kind}: only WAV with 16 bits, please`);
  const channels = fmt.readUInt16LE(2), speed = fmt.readUInt32LE(4) / RATE, frames = Math.floor(data.length / 2 / channels);
  const get = (n, c) => data.readInt16LE((Math.floor(n * speed) % frames * channels + Math.min(c, channels - 1)) * 2) / 32768;
  return (n) => [get(n, 0), get(n, 1)];
}

// ---- measuring ----

const level = (s) => Math.sqrt(s.reduce((a, v) => a + v * v, 0) / Math.max(1, s.length));
const db = (v) => (v > 1e-5 ? `${Math.round(20 * Math.log10(v))} dB` : 'silent');
// The first strong repeat, `noise` if there is none, or `low` below 30 Hz.
function pitch(x) {
  const s = []; for (let i = 0; i + 1 < Math.min(x.length, 4096); i += 2) s.push((x[i] + x[i + 1]) / 2);
  const mean = s.reduce((a, v) => a + v, 0) / Math.max(1, s.length), y = s.map((v) => v - mean), n = y.length >> 1;
  const whole = y.slice(0, n).reduce((a, v) => a + v * v, 0);
  if (n < 200 || whole < 1e-9) return '-';
  const found = [];
  for (let lag = 8; lag < n; lag++) { let sum = 0, other = 0; for (let i = 0; i < n; i++) { sum += y[i] * y[i + lag]; other += y[i + lag] ** 2; } found.push(sum / Math.sqrt(whole * Math.max(1e-12, other))); }
  const first = found.findIndex((v) => v < 0.2);
  if (first < 0) return 'low';
  const top = Math.max(...found.slice(first));
  if (top < 0.6) return 'noise';
  for (let i = first; i < found.length; i++) if (found[i] > top * 0.9 && (i + 1 === found.length || found[i] >= found[i + 1])) return `${Math.round(RATE / 2 / (i + 8))} Hz`;
}
function report(name, s, loudest) {
  const l = s.filter((_, i) => i % 2 === 0), r = s.filter((_, i) => i % 2 === 1), mono = l.map((v, i) => (v + r[i]) / 2);
  const all = level(s), side = level(l.map((v, i) => (v - r[i]) / 2));
  let best = 0, top = -1;
  for (let i = 0; i === 0 || i + 11025 <= mono.length; i += 2205) { const v = level(mono.slice(i, i + 11025)); if (v > top) { top = v; best = i; } }
  const part = mono.slice(best, best + 11025), quiet = all < 0.0005;
  let turns = 0; for (let i = 1; i < part.length; i++) if (part[i] * part[i - 1] < 0) turns++;
  const row = [name.slice(0, 26).padEnd(26), s.reduce((a, v) => Math.max(a, Math.abs(v)), 0).toFixed(3).padStart(7), db(all).padStart(8), db(level(s.slice(-8820))).padStart(8), (quiet ? '-' : pitch(part) ?? '-').padStart(8), (quiet ? '-' : `${Math.round(turns * RATE / 2 / part.length)} Hz`).padStart(9), (quiet || side < all * 0.01 ? 'no' : `${Math.round(side / all * 100)}%`).padStart(7)];
  console.log(row.join('') + (loudest > 1.5 ? '   VERY LOUD' : ''));
}

// ---- files ----

const crcs = Uint32Array.from({ length: 256 }, (_, n) => { for (let i = 0; i < 8; i++) n = n & 1 ? 0xedb88320 ^ (n >>> 1) : n >>> 1; return n >>> 0; });
function png(file, w, h, dots, scale) {
  const raw = Buffer.alloc((w * scale * 4 + 1) * h * scale);
  for (let y = 0; y < h * scale; y++) for (let x = 0; x < w * scale; x++) { const c = dots[Math.floor(y / scale) * w + Math.floor(x / scale)]; raw.writeUInt32BE(((c & 0xffffff) << 8 | 0xff) >>> 0, y * (w * scale * 4 + 1) + 1 + x * 4); }
  const chunk = (id, data) => { const b = Buffer.concat([Buffer.from(id), data]); let c = 0xffffffff; for (const v of b) c = crcs[(c ^ v) & 255] ^ (c >>> 8); const size = Buffer.alloc(4), sum = Buffer.alloc(4); size.writeUInt32BE(data.length); sum.writeUInt32BE(~c >>> 0); return Buffer.concat([size, b, sum]); };
  const head = Buffer.alloc(13); head.writeUInt32BE(w * scale, 0); head.writeUInt32BE(h * scale, 4); head[8] = 8; head[9] = 6;
  fs.writeFileSync(file, Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', head), chunk('IDAT', zlib.deflateSync(raw)), chunk('IEND', Buffer.alloc(0))]));
}
function wav(file, s) {
  const b = Buffer.alloc(44 + s.length * 2);
  b.write('RIFF', 0); b.writeUInt32LE(36 + s.length * 2, 4); b.write('WAVEfmt ', 8); b.writeUInt32LE(16, 16); b.writeUInt16LE(1, 20); b.writeUInt16LE(2, 22); b.writeUInt32LE(RATE, 24); b.writeUInt32LE(RATE * 4, 28); b.writeUInt16LE(4, 32); b.writeUInt16LE(16, 34); b.write('data', 36); b.writeUInt32LE(s.length * 2, 40);
  s.forEach((v, i) => b.writeInt16LE(Math.round(Math.max(-1, Math.min(1, v)) * 32767), 44 + i * 2));
  fs.writeFileSync(file, b);
}

// The program itself, as the browser runs it: from this checkout, or fetched from the site once a week. Nothing of the
// device is sent.
async function program() {
  const built = process.env.PBD_DESK ?? path.join(HERE, '../build/web/PureBlood/pureblood.wasm');
  if ((!SDK || process.env.PBD_DESK) && fs.existsSync(built)) return fs.readFileSync(built);
  const kept = path.join(HERE, SDK ? 'build' : '../build', 'pureblood-desk.wasm');
  const old = fs.existsSync(kept) ? fs.readFileSync(kept) : null;
  if (old && Date.now() - fs.statSync(kept).mtimeMs < 7 * 86400000) return old;
  console.log(`fetching PureBlood from ${SITE}, for the picture with knobs and words`);
  try {
    const r = await fetch(SITE, { signal: AbortSignal.timeout(30000) });
    if (!r.ok) throw new Error(`it answers ${r.status}`);
    const bytes = Buffer.from(await r.arrayBuffer());
    if (!WebAssembly.validate(bytes)) throw new Error('that is not WebAssembly');
    fs.mkdirSync(path.dirname(kept), { recursive: true });
    fs.writeFileSync(kept, bytes);
    return bytes;
  } catch (e) { if (old) return old; console.log(`no desk.png, because PureBlood could not be fetched: ${e.cause?.message ?? e.message}`); return null; }
}

// Where the box stands on that desk.
const AT = { x: 160, y: 20 };
// Puts the box on a desk of the real program, which reads its words, and draws the knobs, the jacks and the words over its picture.
// Answers why the program refuses it, '' if it takes it, or null if there is no program.
async function on_desk(d, text, out, box) {
  const bytes = await program();
  if (!bytes) return null;
  const x = new WebAssembly.Instance(new WebAssembly.Module(bytes), {}).exports;
  if (!x.mtc_guest_module) { console.log('no desk.png: this PureBlood is older than guest devices. Run web/build.sh'); return null; }
  x.__wasm_call_ctors?.();
  const app = x.mtc_new(), enc = (s) => new TextEncoder().encode(s);
  const lend = (list, use) => use(...list.flatMap((part) => { const at = x.blood_alloc(Math.max(16, part.byteLength), 16) >>> 0; new part.constructor(x.memory.buffer, at, part.length).set(part); return [at, part.length]; }));
  const line = x.blood_alloc(2048, 16) >>> 0, pixels = x.blood_alloc(640 * 400 * 4, 16) >>> 0;
  if (!lend([enc(d.hash), enc(text)], (...a) => x.mtc_guest_module(app, ...a))) return 'the program refuses what it says about itself';
  // Past the first screen and the tables.
  for (let i = 0; i < 2; i++) { x.mtc_step(app, 0.5 + i / 4); x.mtc_draw(app, 640, 400, 640n, pixels, 640 * 400); x.mtc_key(app, 32, 1); x.mtc_key(app, 32, 0); }
  const parts = text.trim().split('\n').filter((l) => !l.startsWith('about')).map((l) => `part ${l}`), knobs = box.shape.knobs.map((_, i) => box.knobs[i]);
  const desk = ['MANTICORE PATCH 1', 'table 640 0 80 128 0 0', `box guest ${AT.x} ${AT.y}`, `module ${d.hash}`, ...parts, ...(knobs.length ? [`knobs ${knobs.join(' ')}`] : []), 'box amp 500 40'];
  // Cables as a player would lay them, from KEYS and to the AMP, because they can lie across the picture.
  if (/^in /m.test(text)) desk.push('box keys 8 238', 'cable 2 0 0 1');
  if (/^out /m.test(text)) desk.push('cable 0 1 0 0');
  if (!lend([enc('YOUR DEVICE'), enc(desk.join('\n') + '\n')], (...a) => x.mtc_load_patch(app, ...a))) return 'the program refuses a desk with it';
  let serial = 0n;
  for (let i = 0; i < 150; i++) {
    x.mtc_step(app, 1 + i / 60);
    for (let n; (n = Number(x.mtc_guest_next(app, line, 2048)));) {
      const words = Buffer.from(x.memory.buffer, line, n).toString('latin1').split(' ');
      if (words[0] === 'open') { serial = BigInt(words[1]); x.mtc_guest_ready(app, serial, 1); }
    }
    if (serial && i === 30 && box.pixels) lend([box.pixels], (at, size) => x.mtc_guest_picture(app, serial, at, size));
    x.mtc_draw(app, 640, 400, 640n, pixels, 640 * 400);
  }
  if (!serial) return 'the program never asks for its file';
  const frame = new Uint32Array(x.memory.buffer, pixels, 640 * 400).slice(), { w, h } = box.shape;
  png(path.join(out, 'desk.png'), 640, 400, frame, 2);
  // The same from close by.
  const left = AT.x - 10, top = AT.y - 10, wide = w + 24, high = h + 30, near = new Uint32Array(wide * high);
  for (let j = 0; j < high; j++) near.set(frame.subarray((top + j) * 640 + left, (top + j) * 640 + left + wide), j * wide);
  png(path.join(out, 'zoom.png'), wide, high, near, Math.max(3, Math.min(6, Math.floor(1400 / wide))));
  return '';
}

async function look(name, o, actions) {
  const file = build(name), d = open(file), text = Buffer.from(new Guest(new WebAssembly.Instance(d.module, {})).describe()).toString('latin1');
  const wrong = faults(text); if (wrong.length) fail(wrong.join('\n'));
  const box = new Box(d.module, text), { w, h } = box.shape, out = path.resolve(o.out ?? path.join(os.tmpdir(), `pureblood-${path.basename(file, '.pbd')}`));
  fs.mkdirSync(out, { recursive: true });
  if (o.knobs) o.knobs.trim().split(/\s+/).forEach((v, i) => { const k = box.shape.knobs[i]; if (!k) fail(`It has ${box.shape.knobs.length} knobs`); box.knobs[i] = Math.max(k[1], Math.min(k[2], Number(v))); });
  const sends = /^in /m.test(text), input = source(o.sound ?? (sends ? 'notes' : 'none'));
  if (!actions.length) actions = [...box.pads.slice(0, 3).map(([x, y, pw, ph]) => `click:${x + (pw >> 1)},${y + (ph >> 1)}`).flatMap((c) => [c, 'wait:0.7']), 'wait:1'];
  const sound = [], shots = [];
  const go = (seconds, each) => { const blocks = Math.max(1, Math.round(seconds * RATE / 64)); for (let b = 0; b < blocks; b++) { each?.((b + 1) / blocks); for (const v of box.play(input)) sound.push(v); } };
  const shot = () => { box.draw(); shots.push(box.pixels?.slice() ?? new Uint32Array(w * h)); };
  console.log(`${path.basename(file)}: ${d.bytes.length} bytes, ${w} x ${h}, ${box.shape.knobs.length} knobs, ${box.pads.length} pads\n`);
  console.log(`${''.padEnd(26)}   peak    loud  at end   pitch   bright stereo`);
  shot();
  for (const action of ['wait:0.5', ...actions]) {
    const at = sound.length, [kind, rest = ''] = action.split(':'), v = rest.split(',').map(Number);
    if (kind === 'knob' && !Number.isFinite(v[0])) {
      const label = rest.split(',')[0], found = box.labels.findIndex((l) => l.toUpperCase() === label.toUpperCase());
      if (found < 0) fail(`There is no knob ${label}. It has ${box.labels.join(', ')}`);
      v[0] = found + 1;
    }
    box.loud = 0;
    if (kind !== 'load' && (!rest || v.some((n) => !Number.isFinite(n)))) fail(`No such action: ${action}\n${HELP}`);
    if (kind === 'wait') { go(v[0] / 2); shot(); go(v[0] / 2); }
    else if (kind === 'knob') { const k = box.shape.knobs[v[0] - 1]; if (!k || v.length !== 2) fail(`There is no knob ${v[0]}, or no value for it. The first one is number 1: ${box.labels.join(', ')}`); box.knobs[v[0] - 1] = Math.max(k[1], Math.min(k[2], v[1])); go(0.5); shot(); }
    else if (kind === 'load') { box.load(Uint8Array.from(rest.match(/../g) ?? [], (p) => parseInt(p, 16))); go(0.1); shot(); }
    else if (['click', 'hold', 'drag'].includes(kind) && v.length === { click: 2, hold: 3, drag: 5 }[kind]) {
      const part = box.pad(v[0], v[1]); if (part < 0) fail(`There is no pad at ${v[0]},${v[1]}`);
      box.hand(part, v[0], v[1], 0);
      if (kind === 'click') { go(0.05); shot(); } else if (kind === 'hold') { go(v[2] / 2); shot(); go(v[2] / 2); }
      else { let half = false; go(v[4], (t) => { if (box.blocks % 11 === 0) box.hand(part, Math.round(v[0] + (v[2] - v[0]) * t), Math.round(v[1] + (v[3] - v[1]) * t), 1); if (t >= 0.5 && !half) { half = true; shot(); } }); }
      box.hand(part, v[2] ?? v[0], v[3] ?? v[1], 2);
      go(0.05);
    } else fail(`No such action: ${action}\n${HELP}`);
    report(kind === 'knob' ? `knob ${box.labels[v[0] - 1]} ${v[1]}` : action, sound.slice(at), box.loud);
  }
  // The pictures side by side, on the brown of a table, so that holes can be seen.
  const scale = Math.max(1, Math.min(4, Math.floor(1800 / ((w + 6) * Math.min(shots.length, 6))))), across = Math.min(shots.length, Math.max(1, Math.floor(1800 / ((w + 6) * scale)))), down = Math.ceil(shots.length / across), W = across * (w + 6), all = new Uint32Array(W * down * (h + 6)).fill(0xff4a2f2a);
  shots.forEach((p, i) => { const x0 = (i % across) * (w + 6) + 3, y0 = Math.floor(i / across) * (h + 6) + 3; for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) if (p[y * w + x]) all[(y0 + y) * W + x0 + x] = p[y * w + x]; });
  png(path.join(out, 'box.png'), W, down * (h + 6), all, scale);
  wav(path.join(out, 'sound.wav'), sound);
  const spent = [...box.spent].sort((a, b) => a - b);
  console.log(`\none block ${(spent.reduce((a, v) => a + v, 0) / spent.length * 1000).toFixed(1)} microseconds of 1451, drawn ${box.drawn} times of ${box.drawing.length}`);
  const why = await on_desk(d, text, out, box);
  if (why) console.log(why);
  console.log(`in ${out}: box.png (the start, then one for each action, without what the host draws)${why === '' ? ', desk.png (on a desk, with knobs, words and cables), zoom.png (the same from close by)' : ''}, sound.wav`);
}

async function check(name) {
  const file = build(name), d = open(file);
  let bad = 0, warned = 0;
  const say = (good, what, why = '') => { if (!good) bad++; console.log(`${good ? '  ok     ' : '  WRONG  '}${what}${good ? '' : `: ${why}`}`); return good; };
  const warn = (what) => { warned++; console.log(`  look   ${what}`); };
  const first = await trial(d.module);
  if (!say(!first.why, `the trial that every host runs${first.took ? `, ${first.took.toFixed(0)} ms of 2000` : ''}`, first.why)) process.exit(1);
  const text = Buffer.from(first.text).toString('latin1'), lines = faults(text);
  if (!say(!lines.length, 'its words', lines.join('; '))) process.exit(1);
  const { shape } = new Box(d.module, text), input = source('notes');
  const sends = /^in /m.test(text), heard = /^out /m.test(text);
  if (!/^about /m.test(text)) warn('no about line: the page of the box stays empty');
  parts_of(text, 'pad').forEach((p, i) => { if (p.length < 6) warn(`pad ${i + 1} has no hint for the bar at the bottom`); });

  // Each knob at both ends, then all of them, and then anywhere, with a hand on every pad.
  const box = new Box(d.module, text), poke = () => box.pads.forEach(([x, y, w, h], i) => { box.hand(i, x + 1, y + 1, 0); box.play(input); box.hand(i, x + w, y + h, 1); box.play(input); box.hand(i, x + w, y + h, 2); });
  const names = [];
  for (let i = -2; i < shape.knobs.length; i++) for (const end of [1, 2]) {
    box.loud = 0;
    shape.knobs.forEach((k, j) => { box.knobs[j] = i < 0 || i === j ? k[end] : k[0]; });
    poke(); for (let b = 0; b < 700; b++) box.play(input);
    if (box.loud > 1.5) names.push(`${i < 0 ? 'all knobs' : box.labels[i]} at the ${end === 1 ? 'lowest' : 'highest'}: ${box.loud.toFixed(1)}`);
  }
  const roll = dice(99);
  for (let n = 0; n < 40; n++) { shape.knobs.forEach((k, j) => { box.knobs[j] = k[1] + (k[2] - k[1]) * (roll() + 1) / 2; }); poke(); for (let b = 0; b < 60; b++) box.play(input); }
  say(!box.wild, 'all its samples are numbers, with every knob at both ends', 'there is NaN or infinity');
  for (const n of new Set(names)) warn(`very loud, ${n} (1 is the most that the speakers can do, and the program cuts at 4)`);

  // Broken and very loud sound must not stay in a memory that feeds back.
  box.knobs.set(shape.knobs.map((k) => k[0]));
  box.wild = false;
  const calm = new Box(d.module, text);
  for (const v of [NaN, Infinity, 1e30, 4]) for (let b = 0; b < 4; b++) box.play(() => [v, -v]);
  for (let b = 0; b < 2000; b++) box.play(null);
  box.wild = false; let after = [], usual = [];
  for (let b = 0; b < 700; b++) { after.push(...box.play(input)); usual.push(...calm.play(input)); }
  say(!box.wild && (level(usual) < 0.001 || level(after) > 0.0001), 'it recovers from broken sound', box.wild ? 'NaN has stayed in its memory' : 'it is silent for ever after NaN');

  // Two copies with the same knobs and hands are the same. Pictures and saved state of the two copies rely on it.
  const a = new Box(d.module, text), b = new Box(d.module, text);
  let same = true;
  for (let n = 0; n < 500; n++) { const s = a.play(input), t = b.play(input); if (s.some((v, i) => v !== t[i])) same = false; }
  say(same, 'two copies make the same sound', 'they differ, so something in it is not set at the start');

  for (const rate of [8000, 22050, 48000, 96000, 192000]) {
    let why = '';
    try { const r = new Box(d.module, text, rate); for (let n = 0; n < 300; n++) r.play(input); if (r.wild) why = 'there is NaN or infinity'; } catch (e) { why = e.message; }
    if (why || rate === 192000) say(!why, why ? `at ${rate} samples in a second` : 'it works from 8000 to 192000 samples in a second', why);
    if (why) break;
  }

  // What it keeps brings another copy to the same place.
  const kept = [], odd = [];
  for (let i = -1; i < box.pads.length; i++) {
    const one = new Box(d.module, text), two = new Box(d.module, text);
    if (i >= 0) { const [x, y] = one.pads[i]; one.hand(i, x + 1, y + 1, 0); one.hand(i, x + 1, y + 1, 2); }
    const bytes = one.view.save(); two.load(bytes); kept.push(bytes.length);
    if (Buffer.compare(Buffer.from(two.view.save()), Buffer.from(bytes))) odd.push(i < 0 ? 'the start' : `pad ${i + 1}`);
    one.load(new Uint8Array());
    if (Buffer.compare(Buffer.from(one.view.save()), Buffer.from(new Box(d.module, text).view.save()))) odd.push(`going back to the factory after pad ${i + 1}`);
  }
  say(!odd.length, `what it keeps comes back (${Math.max(...kept)} bytes at most)`, `not after ${odd.join(', ')}`);

  // Time, memory and pictures.
  const long = new Box(d.module, text), began = long.ear.x.memory.buffer.byteLength, seen = long.view.x.memory.buffer.byteLength;
  for (let n = 0; n < 20000; n++) { if (n % 3000 === 0) long.pads.forEach(([x, y], i) => { long.hand(i, x + 1, y + 1, 0); long.hand(i, x + 1, y + 1, 2); }); long.play(input); }
  const grown = long.ear.x.memory.buffer.byteLength - began, grown2 = long.view.x.memory.buffer.byteLength - seen;
  say(grown <= 65536 && grown2 <= 65536, `its memory stays the same for 29 seconds of sound (${(began >> 10)} KB)`, `it grew by ${Math.max(grown, grown2) >> 10} KB. Ask for memory at the start only`);
  const block = long.spent.slice(1000).reduce((x, v) => x + v, 0) / (long.spent.length - 1000), sorted = long.spent.slice(1000).sort((x, y) => x - y), worst = sorted[Math.floor(sorted.length * 0.999)];
  say(block < 0.3, `one block takes ${(block * 1000).toFixed(1)} microseconds, the slowest in a thousand ${(worst * 1000).toFixed(1)}`, 'a whole desk has 1451 microseconds for all its boxes');
  if (block >= 0.05 && block < 0.3) warn('more than 50 microseconds for a block is a lot for one box');
  const quiet = new Box(d.module, text); for (let n = 0; n < 8000; n++) quiet.play(null);
  quiet.view.draw(quiet.knobs, quiet.lamps, 5);
  let times = 0; for (let n = 0; n < 10; n++) if (quiet.view.draw(quiet.knobs, quiet.lamps, 5)) times++;
  if (times) warn('it draws again although nothing has changed: pbd_draw should answer 0 then');
  const dots = quiet.pixels?.filter((v) => v).length ?? 0;
  say(dots > shape.w * shape.h / 20, 'it draws a case', 'hardly any pixel is set');
  // The shape of the case, while it only sounds.
  const still = new Box(d.module, text), edge = (p) => p.reduce((a, v, i) => (v ? (Math.imul(a, 16777619) ^ i) >>> 0 : a), 2166136261);
  let shape_was = null, changes = 0;
  for (let n = 0; n < 2000; n++) {
    const before = still.pixels; still.play(input);
    if (still.pixels === before) continue;
    const now = edge(still.pixels); if (shape_was !== null && now !== shape_was) changes++; shape_was = now;
  }
  if (changes > 1) warn(`its outline changed ${changes} times in 3 seconds without a hand: each time the program draws the whole desk again. Move things inside the case, and keep the holes where they are`);
  const rest = new Float32Array(quiet.play(null));
  if (level(rest) > 0.0001) warn(`without a hand and without sound in it, it makes ${db(level(rest))}: right for a drone, wrong for an effect`);
  if (heard) {
    const e = new Box(d.module, text); let most = 0;
    for (let n = 0; n < 700; n++) most = Math.max(most, level(e.play(sends ? input : null)));
    e.pads.forEach(([x, y, w, h], i) => { e.hand(i, x + (w >> 1), y + (h >> 1), 0); for (let n = 0; n < 200; n++) most = Math.max(most, level(e.play(sends ? input : null))); e.hand(i, x + (w >> 1), y + (h >> 1), 2); });
    say(most > 0.001, `it can be heard, ${db(most)} at its loudest block`, 'neither sound in its jack nor a hand on its pads makes a sound');
  }

  const store = fs.mkdtempSync(path.join(os.tmpdir(), 'pbd-'));
  try {
    const why = await on_desk(d, text, store, new Box(d.module, text));
    if (why === null) console.log('  skipped the program'); else say(!why, 'the program takes it', why);
    // The host for the Mac has to get the same samples and pictures.
    if (!SDK && fs.existsSync(APP)) {
      const one = spawnSync(APP, ['--guest-check', file, '8000'], { encoding: 'utf8', timeout: 60000, env: { ...process.env, PUREBLOOD_GUESTS: store } }), two = spawnSync(process.execPath, [path.join(HERE, '../parity/guest.mjs'), file, '8000'], { encoding: 'utf8', timeout: 60000 });
      say(one.status === 0 && one.stdout === two.stdout, 'the Mac and the browser get the same samples and pictures', one.stdout.split('\n').find((l, i) => l !== two.stdout.split('\n')[i]) ?? (one.stderr || two.stderr));
    } else if (!SDK) console.log('  skipped the Mac: the app is not built (./build.sh)');
  } finally { fs.rmSync(store, { recursive: true, force: true }); }
  console.log(`${path.basename(file)}, ${d.bytes.length} bytes, ${d.hash.slice(0, 16)}: ${bad} faults, ${warned} things to look at`);
  process.exit(bad ? 1 : 0);
}

const words = [], o = {};
for (let args = process.argv.slice(2), i = 0; i < args.length; i++) {
  if (args[i] === '--c') o.c = true;
  else if (/^--(title|in|knobs|sound|out)$/.test(args[i])) o[args[i].slice(2)] = args[++i] ?? fail(HELP);
  else if (args[i].startsWith('--')) fail(HELP); else words.push(args[i]);
}
// A device that hangs late would hang this program too, so they run in another one that can be ended.
if (['look', 'check'].includes(words[0]) && !process.env.PBD_INSIDE) {
  const r = spawnSync(process.execPath, [fileURLToPath(import.meta.url), ...process.argv.slice(2)], { stdio: 'inherit', timeout: 45000, killSignal: 'SIGKILL', env: { ...process.env, PBD_INSIDE: '1' } });
  if (r.signal) fail('  WRONG  it has not finished after 45 seconds: the device hangs or is far too slow. This happens after the trial, so a host would let it in');
  process.exit(r.status ?? 1);
}
try {
  if (words[0] === 'new') create(words[1], o);
  else if (words[0] === 'build') console.log(build(words[1]));
  else if (words[0] === 'look') await look(words[1], o, words.slice(2));
  else if (words[0] === 'check') await check(words[1]);
  else fail(HELP);
} catch (e) { fail(e.constructor.name === 'Refused' ? `A host refuses or stops it: ${e.message}` : e.stack); }

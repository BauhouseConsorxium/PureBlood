// The sound engine on the browser's audio thread, as `run_block` and `play_clip` in mac/host.m. It has its own copy of the program,
// because the page and this thread share no memory. The page sends messages, loops and the sound of the cutter. Guest devices
// run here too, each as a copy of its own: see guest.js, which build.sh puts in front of this file.
const BLOCK = 64, PIECE = 8192, PICTURE = 256 * 240, LOG = 1024, NAME = 24;
// Loads from this number on are sounds of the bank, as in bank.blood.
const BANKED = 1000000000n;
// See SETTLE in host.blood.
const SETTLE = 40;
// A guest whose block takes this many milliseconds, so many times, is stopped. A block of the whole desk has 1.45 ms.
const SLOW = 20, STRIKES = 3;

class PureBlood extends AudioWorkletProcessor {
  constructor({ processorOptions: { wasm } }) {
    super();
    this.x = new WebAssembly.Instance(new WebAssembly.Module(wasm), {}).exports;
    this.x.__wasm_call_ctors?.();
    const room = (size) => this.x.blood_alloc(size, 16) >>> 0;
    this.line = room(BLOCK * 8); this.guests = new Map(); this.told = []; this.spent = 0; this.slowest = 0; this.square = 0;
    this.name = room(NAME); this.in = room(BLOCK * 4); this.out = room(BLOCK * 8); this.piece = room(PIECE * 4); this.picture = room(PICTURE); this.log = room(LOG);
    this.sound = this.x.mtc_sound_new(sampleRate);
    this.used = BLOCK;
    this.mic = new Float32Array(BLOCK);
    this.mix = new Float32Array(BLOCK * 2);
    this.load = null; this.settled = 0;
    this.clip = null; this.range = null; this.loud = 0; this.at = 0; this.started = -1; this.over = false;
    this.count = 0; this.failed = 0; this.peak = 0;
    this.pictures = [];
    this.dead = !this.sound;
    this.port.onmessage = ({ data }) => this.guard(() => this.take(data));
  }

  // After a trap, the program can't go on.
  guard(work) {
    if (this.dead) return;
    try { work(); } catch (e) { this.dead = true; this.port.postMessage({ dead: String(e) }); }
  }

  // A copy of a guest device for the sound. Its knobs, its hands and what it keeps come from the page, as for the copy there.
  visit({ open, module, shape, close, hand, load }) {
    if (close) return void this.guests.delete(close);
    if (open) {
      this.guests.delete(open);
      const began = Date.now();
      try {
        const guest = new Guest(new WebAssembly.Instance(module instanceof WebAssembly.Module ? module : new WebAssembly.Module(module), {})).start(sampleRate, shape, false);
        this.guests.set(open, { guest, knobs: Float32Array.from(shape.knobs, (k) => k[0]), sound: new Float32Array(BLOCK * 2), lamps: new Float32Array(PBD.LAMPS), strikes: 0 });
      } catch (e) { this.told.push({ serial: open, why: e instanceof Refused ? e.message : String(e) }); }
      this.told.push({ serial: open, took: Date.now() - began });
      return;
    }
    const v = this.guests.get(hand?.[0] ?? load?.[0]);
    if (!v) return;
    try { if (hand) v.guest.hand(...hand.slice(1)); else v.guest.load(load[1]); } catch (e) { this.dismiss(hand?.[0] ?? load[0], e); }
  }

  dismiss(serial, e) {
    this.guests.delete(serial);
    this.told.push({ serial, why: e instanceof Refused ? e.message : 'IT HAS BROKEN DOWN' });
  }

  // Each guest hears what its patch sent in the last block, and the patch hears the answer in the next one.
  play_guests() {
    for (const [serial, v] of this.guests) {
      if (!this.x.mtc_sound_guest_send(this.sound, BigInt(serial), this.line, BLOCK * 2)) continue;
      v.sound.set(new Float32Array(this.x.memory.buffer, this.line, BLOCK * 2));
      const began = Date.now();
      try { v.guest.sound(v.knobs, v.sound, v.lamps); } catch (e) { this.dismiss(serial, e); continue; }
      if (Date.now() - began >= SLOW && ++v.strikes >= STRIKES) { this.dismiss(serial, new Refused('IT IS TOO SLOW FOR THE SOUND')); continue; }
      new Float32Array(this.x.memory.buffer, this.line, BLOCK * 2).set(v.sound);
      this.x.mtc_sound_guest_take(this.sound, BigInt(serial), this.line, BLOCK * 2);
    }
  }

  take({ messages, load, clip, range, guest }) {
    if (guest) this.visit(guest);
    if (messages) for (const [name, value] of messages) {
      // A knob of a guest: `%c7` is the third one of box 7.
      if (name[0] === '%') { const v = this.guests.get(Number(name.slice(2))); if (v) v.knobs[name.charCodeAt(1) - 97] = value; continue; }
      const to = new Uint8Array(this.x.memory.buffer, this.name, name.length);
      for (let i = 0; i < name.length; i++) to[i] = name.charCodeAt(i);
      this.x.mtc_sound_set(this.sound, this.name, name.length, value);
    }
    if (load) { this.load = { ...load, at: 0 }; this.settled = 0; }
    if (clip) { this.clip = clip; this.range = null; }
    if (range !== undefined) this.range = range;
  }

  feed() {
    const l = this.load;
    if (!l) return;
    // Only a tape has to settle first. A sound of the bank can come at once.
    if (++this.settled <= SETTLE && l.serial < BANKED) return;
    const size = l.samples.length, n = Math.min(PIECE, size - l.at);
    new Float32Array(this.x.memory.buffer, this.piece, n).set(l.samples.subarray(l.at, l.at + n));
    if (this.x.mtc_sound_fill(this.sound, l.serial, BigInt(size), BigInt(l.at), this.piece, n)) l.at += n;
    // The box is gone, or never came.
    else if (l.at || this.settled > SETTLE + 2000) l.at = size;
    if (l.at >= size) { this.load = null; this.port.postMessage({ loaded: true }); }
  }

  // Mixes the sound of the cutter in, and turns the desk down meanwhile. A loop goes round, and a sound for the bank plays once.
  play_clip(out) {
    const c = this.clip, r = this.range;
    if (r && r.count !== this.started) { this.started = r.count; this.over = false; this.at = 0; }
    const on = r && c && !this.over;
    if (!on && this.loud === 0) { this.at = 0; return; }
    if (r) this.last = r;
    const { start, end, once } = this.last;
    if (!c || end > c.length || end <= start) { this.loud = 0; return; }
    if (this.loud === 0 || this.at < start || this.at >= end) this.at = start;
    for (let i = 0; i < BLOCK; i++) {
      // A sound that plays once keeps its sharp beginning.
      this.loud = Math.max(0, this.loud + (on ? (this.loud < 1 ? 1 / (once ? 16 : 256) : 0) : -1 / 256));
      let s = c[this.at];
      // The same soft seam as on the tape.
      const left = end - this.at;
      if (left <= 256) { const k = (257 - left) / 256; s = once ? s * (1 - k) : s * (1 - k) + (start >= left ? c[start - left] : 0) * k; }
      for (let k = 0; k < 2; k++) out[i * 2 + k] = out[i * 2 + k] * (1 - this.loud) + s * 0.6 * this.loud;
      if (++this.at >= end) {
        if (once) { this.over = true; this.loud = 0; break; }
        this.at = start;
      }
    }
  }

  block() {
    const began = Date.now();
    this.work();
    const took = Date.now() - began;
    this.spent += took;
    if (took > this.slowest) this.slowest = took;
  }

  work() {
    this.feed();
    this.play_guests();
    new Float32Array(this.x.memory.buffer, this.in, BLOCK).set(this.mic);
    const good = this.x.mtc_sound_tick(this.sound, this.in, BLOCK, this.out, BLOCK * 2);
    // The memory may have grown, so this view is new each time.
    const out = new Float32Array(this.x.memory.buffer, this.out, BLOCK * 2);
    if (!good) { out.fill(0); this.failed++; }
    this.play_clip(out);
    this.x.mtc_sound_finish(this.sound, this.out, BLOCK * 2);
    this.mix.set(new Float32Array(this.x.memory.buffer, this.out, BLOCK * 2));
    for (let i = 0; i < BLOCK * 2; i++) this.square += this.mix[i] * this.mix[i];

    const serial = this.x.mtc_sound_picture(this.sound, this.picture, PICTURE);
    if (serial) this.pictures.push({ serial, colors: new Uint8Array(this.x.memory.buffer, this.picture, PICTURE).slice() });
    if (++this.count % 12) return;
    const n = Number(this.x.mtc_sound_log(this.sound, this.log, LOG));
    // The page also takes its time from this, because browsers slow down its own clock when nobody sees it.
    // For the pictures of the guests, and for measuring: how loud the last twelve blocks were, and how long all blocks took.
    const lamps = [...this.guests].map(([serial, v]) => [serial, v.lamps.slice()]);
    this.port.postMessage({ log: new Uint8Array(this.x.memory.buffer, this.log, n).slice(), pictures: this.pictures, at: this.at, blocks: this.count, failed: this.failed, peak: this.peak, lamps, told: this.told, level: Math.sqrt(this.square / (BLOCK * 24)), spent: this.spent, slowest: this.slowest });
    this.pictures = []; this.told = []; this.square = 0;
  }

  process([input], [out]) {
    if (this.dead) return false;
    for (let i = 0; i < out[0].length; i++, this.used++) {
      if (this.used === BLOCK) { this.guard(() => this.block()); this.used = 0; if (this.dead) return false; }
      // The microphone fills the next block while this one plays.
      this.mic[this.used] = input[0] ? input[0][i] : 0;
      for (let c = 0; c < out.length; c++) { const s = out[c][i] = this.mix[this.used * 2 + c]; if (Math.abs(s) > this.peak) this.peak = Math.abs(s); }
    }
    return true;
  }
}
registerProcessor('pureblood', PureBlood);

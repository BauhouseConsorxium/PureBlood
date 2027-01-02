// One guest device: a file that somebody brought, running shut in. `build.sh` puts this in front of host.js, sound.js and trial.js,
// because the page, the audio thread and the worker that tries a file out each need it. docs/guest-devices.md has the interface.
// Nothing that a file answers is trusted: every place in its memory and every size is checked here, and every sample in Blood.
const PBD = {
  VERSION: 1,
  // The largest file, and the most memory that a device may have, in bytes.
  FILE: 1 << 20, MEMORY: 16 << 20,
  // The most that it says about itself and that it keeps, in bytes, and how many numbers go from its sound to its picture.
  TEXT: 8192, STATE: 256, LAMPS: 8,
  FRAMES: 64, KNOBS: 16, PADS: 16,
  // How many numbers each function takes. A list is two of them: where it is, and how long.
  TAKES: { pbd_version: 0, pbd_describe: 2, pbd_new: 1, pbd_sound: 9, pbd_draw: 8, pbd_hand: 5, pbd_save: 3, pbd_load: 3 },
};

// Why a file can't be used, in the words of the bar at the bottom.
class Refused extends Error {}

// What the host needs of the words of a device: its size, its knobs, and how many parts are played by hand. The program reads
// the same words with more care, in guest.blood.
function guest_shape(text) {
  const whole = (word, low, high) => Math.min(high, Math.max(low, Math.floor(Number(word)) || 0));
  const shape = { w: 62, h: 94, knobs: [], pads: 0 };
  for (const line of text.split('\n')) {
    const words = line.split(' ');
    if (words[0] === 'size') { shape.w = whole(words[1], 40, 300); shape.h = whole(words[2], 40, 200); }
    if (words[0] === 'knob' && shape.knobs.length < PBD.KNOBS) shape.knobs.push([4, 5, 6].map((i) => Number(words[i]) || 0));
    if (words[0] === 'pad' && shape.pads < PBD.PADS) shape.pads++;
  }
  return shape;
}

class Guest {
  // `instance` is new, of a module without imports.
  constructor(instance) {
    const x = this.x = instance.exports;
    this.dead = '';
    this.views = {};
    if (!(x.memory instanceof WebAssembly.Memory)) throw new Refused("IT ISN'T A DEVICE FOR PUREBLOOD");
    this.alloc = x.pbd_alloc ?? x.blood_alloc;
    for (const [name, takes] of Object.entries({ ...PBD.TAKES, alloc: 2 })) {
      const made = name === 'alloc' ? this.alloc : x[name];
      if (typeof made !== 'function' || made.length !== takes) throw new Refused(name === 'pbd_version' ? "IT ISN'T A DEVICE FOR PUREBLOOD" : `ITS ${name.toUpperCase()} IS MISSING OR WRONG`);
    }
    this.check();
    this.try(() => (x._initialize ?? x.__wasm_call_ctors)?.());
    const version = this.try(() => x.pbd_version());
    if (version !== PBD.VERSION) throw this.stop(`IT IS MADE FOR INTERFACE ${version | 0}, AND THIS PUREBLOOD HAS ${PBD.VERSION}`);
  }

  stop(why) { this.dead ||= why; return new Refused(this.dead); }

  check() { if (this.x.memory.buffer.byteLength > PBD.MEMORY) throw this.stop('IT TAKES TOO MUCH MEMORY'); }

  // Runs something of the file. If that fails in any way, the device is dead, because nobody knows what state it is in.
  try(work) {
    if (this.dead) throw new Refused(this.dead);
    let answer;
    try { answer = work(); } catch (e) { throw this.stop(e instanceof Refused ? e.message : 'IT HAS BROKEN DOWN'); }
    this.check();
    return answer;
  }

  // Room in its memory for so many bytes, which the host fills and reads. It is asked for once, and never given back.
  room(bytes) {
    const at = this.try(() => this.alloc(Math.max(16, bytes), 16)) >>> 0;
    if (!at || at % 4 || at + Math.max(16, bytes) > this.x.memory.buffer.byteLength) throw this.stop('IT GIVES THE HOST NO ROOM IN ITS MEMORY');
    return at;
  }

  // A window on that room. The memory can grow, and then all windows are new ones.
  view(kind, name, size) {
    if (this.views.buffer !== this.x.memory.buffer) this.views = { buffer: this.x.memory.buffer };
    return this.views[name] ??= new kind(this.views.buffer, this.at[name], size);
  }

  // What the file says about itself, as bytes.
  describe() {
    const at = this.room(PBD.TEXT);
    const size = this.try(() => this.x.pbd_describe(at, PBD.TEXT)) >>> 0;
    if (!size || size > PBD.TEXT) throw this.stop('IT SAYS NOTHING ABOUT ITSELF, OR TOO MUCH');
    return new Uint8Array(this.x.memory.buffer, at, size).slice();
  }

  // Makes the device. `pixels` is false where nobody draws.
  start(rate, shape, pixels = true) {
    this.shape = shape;
    this.at = { knobs: this.room(PBD.KNOBS * 4), sound: this.room(PBD.FRAMES * 8), out: this.room(PBD.FRAMES * 8), lamps: this.room(PBD.LAMPS * 4), state: this.room(PBD.STATE) };
    if (pixels) this.at.pixels = this.room(shape.w * shape.h * 4);
    this.device = this.try(() => this.x.pbd_new(rate));
    if (typeof this.device !== 'bigint' || !this.device) throw this.stop("IT CAN'T START");
    this.view(Float32Array, 'lamps', PBD.LAMPS).fill(0);
    return this;
  }

  knobs(values) { this.view(Float32Array, 'knobs', PBD.KNOBS).set(values); return this.shape.knobs.length; }

  // Computes 64 frames in `sound`, left and right in turn, and writes what the picture should know into `lamps`.
  sound(knobs, sound, lamps) {
    const count = this.knobs(knobs), size = PBD.FRAMES * 2;
    this.view(Float32Array, 'sound', size).set(sound);
    this.try(() => this.x.pbd_sound(this.device, this.at.knobs, count, this.at.sound, size, this.at.out, size, this.at.lamps, PBD.LAMPS));
    sound.set(this.view(Float32Array, 'out', size));
    lamps.set(this.view(Float32Array, 'lamps', PBD.LAMPS));
  }

  // The picture, or nothing if it is the same as the last one.
  draw(knobs, lamps, time) {
    const count = this.knobs(knobs), size = this.shape.w * this.shape.h;
    this.view(Float32Array, 'lamps', PBD.LAMPS).set(lamps);
    const changed = this.try(() => this.x.pbd_draw(this.device, this.at.knobs, count, this.at.lamps, PBD.LAMPS, time, this.at.pixels, size));
    return changed ? this.view(Uint32Array, 'pixels', size) : null;
  }

  hand(part, x, y, phase) { this.try(() => this.x.pbd_hand(this.device, part, x, y, phase)); }

  // What it wants to keep, as a copy.
  save() {
    const size = this.try(() => this.x.pbd_save(this.device, this.at.state, PBD.STATE)) >>> 0;
    if (size > PBD.STATE) throw this.stop('IT WANTS TO KEEP TOO MUCH');
    return this.view(Uint8Array, 'state', PBD.STATE).slice(0, size);
  }

  load(bytes) {
    const size = Math.min(bytes.length, PBD.STATE);
    this.view(Uint8Array, 'state', PBD.STATE).set(bytes.subarray(0, size));
    this.try(() => this.x.pbd_load(this.device, this.at.state, size));
  }
}

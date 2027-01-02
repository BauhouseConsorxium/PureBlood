// Tries a guest device out before the page or the audio thread runs it. A browser can't stop a program that never comes back,
// but it can end a worker: the page does that if this one takes too long. Every function is called here, with all knobs at
// their ends and with loud, silent and broken sound. That catches a file that hangs always, and not one that hangs later.
onmessage = ({ data: { module } }) => {
  postMessage({ started: true });
  try { postMessage({ text: try_out(module) }); } catch (e) { postMessage({ why: e instanceof Refused ? e.message : 'IT HAS BROKEN DOWN' }); }
};

function try_out(module) {
  const guest = new Guest(new WebAssembly.Instance(module, {}));
  const text = guest.describe();
  const shape = guest_shape(String.fromCharCode(...text));
  guest.start(44100, shape);
  const sound = new Float32Array(PBD.FRAMES * 2), lamps = new Float32Array(PBD.LAMPS), knobs = new Float32Array(PBD.KNOBS);
  const waves = [() => Math.random() * 2 - 1, () => 0, (i) => (i & 32 ? 3 : -3), () => NaN];
  const play = (blocks) => {
    for (let b = 0; b < blocks; b++) {
      for (let i = 0; i < sound.length; i++) sound[i] = waves[b % 4](i);
      guest.sound(knobs, sound, lamps);
    }
  };
  // The knobs where they start, and then all at their lowest and at their highest.
  for (let end = 0; end < 3; end++) {
    shape.knobs.forEach((k, i) => { knobs[i] = k[end]; });
    play(64);
    guest.draw(knobs, lamps, end * 0.37);
  }
  shape.knobs.forEach((k, i) => { knobs[i] = k[0]; });
  for (let part = 0; part < shape.pads; part++) {
    guest.hand(part, 1, 1, 0);
    guest.hand(part, shape.w, shape.h, 1);
    play(4);
    guest.draw(knobs, lamps, 2 + part);
    guest.hand(part, -40, -40, 2);
  }
  const kept = guest.save();
  guest.load(new Uint8Array());
  guest.load(kept);
  guest.load(new Uint8Array(PBD.STATE).fill(255));
  guest.load(new Uint8Array());
  play(64);
  guest.draw(knobs, lamps, 60);
  return text;
}

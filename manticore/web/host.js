// The page around the program, as mac/host.m has it for the Mac. Blood draws the pixels and computes the samples; sound.js runs the
// sound engine on the audio thread. What the player brings along stays in this browser: nothing is sent anywhere.
const RATE = 44100, DESK_W = 640, DESK_H = 400, LARGEST_PATCH = 1 << 20, LARGEST_CARTRIDGE = 2 << 20, LONGEST_FILE = RATE * 600;
const canvas = document.getElementById('desk'), word = document.getElementById('word'), paper = canvas.getContext('2d', { alpha: false });
const seconds = () => performance.now() / 1000;
let x, app, sound, context, dead = false;

function stop(why) { dead = true; word.textContent = `PureBlood has stopped.\n${why}\n\nReload the page to start again.`; console.error(why); }
// After a trap, the program can't go on.
const guard = (work) => (...list) => { if (dead) return; try { return work(...list); } catch (e) { stop(e); } };
window.addEventListener('unhandledrejection', (e) => console.error(e.reason));

// ---- memory of the program ----

const view = (kind, at, size) => new kind(x.memory.buffer, at, size);
// Lends bytes or samples to the program while `use` runs, as pairs of a place and a size.
function lend(list, use) {
  const all = [];
  try {
    for (const part of list) {
      const at = x.blood_alloc(Math.max(16, part.byteLength), 16) >>> 0;
      if (!at) throw new Error('there is not enough memory');
      all.push([at, part]);
      view(part.constructor, at, part.length).set(part);
    }
    return use(...all.flatMap(([at, part]) => [at, part.length]));
  } finally { for (const [at, part] of all) x.blood_free(at, Math.max(16, part.byteLength)); }
}
// Room that the program fills. `use` answers how much of it, and the answer is a copy.
function borrow(kind, size, use) {
  const bytes = size * kind.BYTES_PER_ELEMENT, at = x.blood_alloc(bytes, 16) >>> 0;
  if (!at) throw new Error('there is not enough memory');
  try { const n = Number(use(at, size)); return n > size ? null : view(kind, at, n).slice(); } finally { x.blood_free(at, bytes); }
}
// Plain letters only, because the small font has no others.
const plain = (text) => new TextEncoder().encode(text.replace(/[\u2018\u2019]/g, "'").replace(/[\u201c\u201d]/g, '"').normalize('NFD').replace(/[^\x20-\x7e\n]/g, ''));
const letters = (bytes) => String.fromCharCode(...bytes);
const refuse = (why) => lend([plain(why)], (...a) => x.mtc_refuse_file(app, ...a));

// ---- between the program and the sound ----

let name_at, value_at, loading = false, clip_at = 0, range_sent = '';
const report = { blocks: 0, failed: 0, peak: 0 };

function pump() {
  if (!sound) return;
  const messages = [];
  for (let n; (n = Number(x.mtc_next_message(app, name_at, 24, value_at, 1)));) messages.push([letters(view(Uint8Array, name_at, n)), view(Float32Array, value_at, 1)[0]]);
  if (messages.length) sound.port.postMessage({ messages });
  // Only after all messages, because the patch has to be there first.
  const size = loading ? 0 : Number(x.mtc_load_size(app));
  if (size) {
    let serial;
    const samples = borrow(Float32Array, size, (...a) => { serial = x.mtc_take_load(app, ...a); return size; });
    loading = true;
    sound.port.postMessage({ load: { serial, samples } }, [samples.buffer]);
  }
  // Another sound came into the cutter.
  const whole = Number(x.mtc_clip_size(app));
  if (whole) {
    const clip = borrow(Float32Array, whole, (...a) => { x.mtc_copy_clip(app, ...a); return whole; });
    range_sent = '';
    sound.port.postMessage({ clip }, [clip.buffer]);
  }
  let on;
  const r = borrow(BigUint64Array, 4, (...a) => { on = x.mtc_preview(app, ...a); return 4; }), key = on ? r.join() : '';
  if (on && key === range_sent) x.mtc_preview_at(app, BigInt(clip_at));
  if (key !== range_sent) {
    range_sent = key;
    if (on) clip_at = Number(r[0]);
    sound.port.postMessage({ range: on ? { start: Number(r[0]), end: Number(r[1]), once: !!r[2], count: Number(r[3]) } : null });
  }
}

const from_sound = guard(({ data }) => {
  if (data.dead) return stop(data.dead);
  if (data.loaded) { loading = false; return; }
  Object.assign(report, { blocks: data.blocks, failed: data.failed, peak: data.peak });
  clip_at = data.at;
  if (data.log.length) lend([data.log], (...a) => x.mtc_read_log(app, ...a));
  for (const p of data.pictures) lend([p.colors], (...a) => x.mtc_take_picture(app, p.serial, ...a));
  if (seconds() - stepped > 0.04) step();
});

async function start_sound(wasm) {
  context = new AudioContext({ sampleRate: RATE, latencyHint: 'interactive' });
  await context.audioWorklet.addModule('sound.js');
  sound = new AudioWorkletNode(context, 'pureblood', { numberOfInputs: 1, numberOfOutputs: 1, outputChannelCount: [2], channelCount: 1, channelCountMode: 'explicit', processorOptions: { wasm } });
  sound.port.onmessage = from_sound;
  sound.onprocessorerror = () => stop('The sound engine has failed.');
  sound.connect(context.destination);
}
// Browsers allow sound only after the player has done something.
function wake() { if (context && context.state !== 'running') context.resume(); }

async function start_mic() {
  try {
    const stream = await navigator.mediaDevices.getUserMedia({ audio: { echoCancellation: false, noiseSuppression: false, autoGainControl: false } });
    context.createMediaStreamSource(stream).connect(sound);
    return true;
  } catch (e) { console.warn(e); return false; }
}

// ---- what the player brought along ----

const wish = (request) => new Promise((good, bad) => { request.onsuccess = () => good(request.result); request.onerror = () => bad(request.error); });
let shelf;
async function files(mode) {
  shelf ??= new Promise((good, bad) => {
    const r = indexedDB.open('pureblood', 1);
    r.onupgradeneeded = () => r.result.createObjectStore('files');
    r.onsuccess = () => good(r.result); r.onerror = () => bad(r.error);
  });
  return (await shelf).transaction('files', mode).objectStore('files');
}
// Without room or permission to keep files, they last as long as the page.
const unkept = new Map();
async function look_up(key) { try { return unkept.get(key) ?? await wish((await files('readonly')).get(key)); } catch { return undefined; } }
const same = (a, b) => a.length === b.length && a.every((v, i) => v === b[i]);
// Keeps a file under a plain name. An older one of that name stays, unless it is the same. Answers the name.
async function keep(kind, title, ending, what) {
  const name = letters(plain(title)).replace(/[/:]/g, '-').replace(/^\.+/, '').slice(0, 180).trim() || 'Sound';
  for (let i = 1; ; i++) {
    const full = `${name}${i === 1 ? '' : ` ${i}`}.${ending}`, old = await look_up(`${kind} ${full}`);
    if (old && !same(old, what)) continue;
    if (!old) try { await wish((await files('readwrite')).put(what, `${kind} ${full}`)); } catch (e) { console.warn(e); unkept.set(`${kind} ${full}`, what); }
    return full;
  }
}

// ---- files ----

const title_of = (name) => name.replace(/\.[^.]*$/, '') || name;
// The sound of a file as one channel, or nothing.
async function decode(bytes) {
  const b = await new OfflineAudioContext(1, 1, RATE).decodeAudioData(bytes), size = Math.min(b.length, LONGEST_FILE), left = b.getChannelData(0).slice(0, size);
  if (b.numberOfChannels > 1) { const right = b.getChannelData(1); for (let i = 0; i < size; i++) left[i] = (left[i] + right[i]) / 2; }
  return left;
}

let reading = false;
async function load_sound(file) {
  reading = true;
  let samples, name;
  try { samples = await decode(await file.arrayBuffer()); } catch (e) { console.warn(e); }
  if (samples?.length) name = await keep('wav', title_of(file.name), 'wav', samples);
  reading = false;
  guard(() => {
    if (!name) refuse('THIS FILE HAS NO SOUND THAT THE BROWSER CAN READ');
    else lend([plain(title_of(file.name)), plain(`THIS BROWSER/${name}`), samples], (...a) => x.mtc_take_file(app, ...a));
    pump();
  })();
}

const give_cartridge = (key, bytes) => lend([plain(key), bytes], (...a) => x.mtc_take_cartridge(app, ...a));
async function choose_cartridge(file) {
  const bytes = file.size > LARGEST_CARTRIDGE ? new Uint8Array() : new Uint8Array(await file.arrayBuffer());
  if (!guard(() => lend([bytes], (...a) => x.mtc_try_cartridge(app, ...a)))()) return;
  const name = await keep('nes', title_of(file.name), 'nes', bytes);
  guard(() => { give_cartridge(`nes ${name}`, bytes); pump(); })();
}

let desk_name = '', kept = '';
const desk_text = () => letters(borrow(Uint8Array, LARGEST_PATCH, (...a) => x.mtc_patch(app, ...a)) ?? []);
function use_name(name) { desk_name = name; document.title = name ? `${name} - PureBlood` : 'PureBlood'; }
function save(other) {
  if (other || !desk_name) {
    const name = prompt('Name of this desk:', desk_name || 'My desk')?.trim();
    if (!name) return;
    use_name(name);
  }
  const text = borrow(Uint8Array, LARGEST_PATCH, (...a) => x.mtc_patch(app, ...a)), why = text?.length ? '' : 'THE PATCH IS TOO LARGE';
  if (!why) {
    const link = document.createElement('a');
    link.href = URL.createObjectURL(new Blob([text]));
    link.download = `${desk_name}.manticore`;
    link.click();
    setTimeout(() => URL.revokeObjectURL(link.href), 60000);
    kept = desk_text();
  }
  lend([plain(desk_name), plain(why)], (...a) => x.mtc_saved(app, ...a));
}
async function load_desk(file) {
  const text = file.size > LARGEST_PATCH ? new Uint8Array() : new Uint8Array(await file.arrayBuffer());
  guard(() => { if (lend([plain(title_of(file.name)), text], (...a) => x.mtc_load_patch(app, ...a))) { use_name(title_of(file.name)); kept = desk_text(); } pump(); })();
}

function choose(accept, done, none = () => {}) {
  const input = document.createElement('input');
  input.type = 'file';
  input.accept = accept;
  input.onchange = () => input.files[0] ? done(input.files[0]) : none();
  input.oncancel = guard(none);
  input.click();
}

// The program answers each of these questions with yes only once.
function ask() {
  const errand = x.mtc_wants_errand(app);
  if (errand === 4) use_name('');
  else if (errand === 3) choose('.manticore', load_desk);
  else if (errand) save(errand === 2);
  if (x.mtc_wants_cartridge(app)) choose('.nes', choose_cartridge, () => refuse(''));
  if (x.mtc_wants_file(app) && !reading) choose('audio/*,video/mp4,video/quicktime,.wav,.mp3,.m4a,.flac,.ogg,.aif,.aiff', load_sound, () => refuse(''));
  if (x.mtc_wants_mic(app)) start_mic().then(guard((ready) => { x.mtc_set_mic(app, ready); pump(); }));
}

// ---- sounds and photos of the library, which lies beside the page ----

const beside = (path) => `Library/${path.split('/').map(encodeURIComponent).join('/')}`;
async function fetch_beside(path) { const r = await fetch(beside(path)); if (!r.ok) throw new Error(`${path}: ${r.status}`); return r; }
// Desk files and library.txt speak of WAV files, but web/sounds.py makes FLAC of them if it can.
const fetch_recording = (path) => fetch_beside(path.replace(/\.wav$/i, '.flac')).catch(() => fetch_beside(path));

async function read_wav(key) {
  let samples = new Float32Array(), file;
  try {
    if (key.startsWith('lib ')) samples = await decode(await (await fetch_recording(key.slice(4))).arrayBuffer());
    else file = await look_up(key);
  } catch (e) { console.warn(String(e)); }
  guard(() => { if (key.startsWith('nes ')) give_cartridge(key, file ?? new Uint8Array()); else lend([plain(key), file ?? samples], (...a) => x.mtc_take_wav(app, ...a)); })();
}
async function read_library() {
  let text = '';
  try { text = `pack SonicLab\n${(await (await fetch_beside('SonicLab/library.txt')).text()).replace(/^pack .*\n/gm, '')}`; } catch (e) { console.warn(String(e)); }
  guard(() => lend([plain(text.replace(/\r/g, ''))], (...a) => x.mtc_take_library(app, ...a)))();
}
async function read_photo(path) {
  let w = 0, h = 0, px = new Uint32Array();
  try {
    const image = await createImageBitmap(await (await fetch_beside(path)).blob()), k = Math.min(1, 480 / Math.max(image.width, image.height));
    w = Math.max(1, Math.round(image.width * k)); h = Math.max(1, Math.round(image.height * k));
    const to = new OffscreenCanvas(w, h).getContext('2d');
    to.imageSmoothingQuality = 'high';
    to.drawImage(image, 0, 0, w, h);
    const from = to.getImageData(0, 0, w, h).data;
    px = new Uint32Array(w * h);
    for (let i = 0; i < w * h; i++) {
      const a = from[i * 4 + 3], part = (c) => Math.round(from[i * 4 + c] * a / 255);
      px[i] = (a << 24 | part(0) << 16 | part(1) << 8 | part(2)) >>> 0;
    }
  } catch (e) { console.warn(String(e)); w = h = 0; px = new Uint32Array(); }
  guard(() => lend([plain(path), px], (at, size, pixels, count) => x.mtc_take_photo(app, at, size, w, h, pixels, count)))();
}
function read_wishes() {
  for (let n; (n = borrow(Uint8Array, 512, (...a) => x.mtc_wants_wav(app, ...a))).length;) read_wav(letters(n));
  for (let n; (n = borrow(Uint8Array, 512, (...a) => x.mtc_wants_photo(app, ...a))).length;) read_photo(letters(n));
  if (x.mtc_wants_library(app)) read_library();
  if (x.mtc_wants_folder(app)) refuse('IN THE BROWSER, THE LIBRARY IS PART OF THE PAGE');
}

// ---- picture ----

let stepped = 0, scale = 1, wide = 0, high = 0, pixels = 0, image;
function step() {
  stepped = seconds();
  x.mtc_step(app, stepped);
  pump();
  read_wishes();
}
function draw() {
  const dpr = devicePixelRatio || 1, w0 = Math.round(innerWidth * dpr), h0 = Math.round(innerHeight * dpr);
  // A small screen shows the desk in less than its own pixels, so that all of it is there.
  const fit = Math.min(w0 / DESK_W, h0 / DESK_H);
  // Below twice the size, one and a half is better than a tiny desk. Fingers need all the room there is.
  scale = matchMedia('(pointer: coarse)').matches ? fit : fit >= 2 ? Math.floor(fit) : fit >= 1.5 ? 1.5 : Math.min(1, fit);
  const w = Math.max(DESK_W, Math.ceil(w0 / scale)), h = Math.max(DESK_H, Math.ceil(h0 / scale));
  if (w !== wide || h !== high) {
    if (pixels) x.blood_free(pixels, wide * high * 4);
    wide = canvas.width = w; high = canvas.height = h;
    pixels = x.blood_alloc(w * h * 4, 16) >>> 0;
    view(Uint32Array, pixels, w * h).fill(0);
    image = new ImageData(w, h);
  }
  const width = `${w * scale / dpr}px`;
  if (canvas.style.width !== width) { canvas.style.width = width; canvas.style.height = `${h * scale / dpr}px`; }
  if (!x.mtc_draw(app, w, h, BigInt(w), pixels, w * h)) return;
  // The program has 0xAARRGGBB, and the canvas wants red first.
  const from = view(Uint32Array, pixels, w * h), to = new Uint32Array(image.data.buffer);
  for (let i = 0; i < to.length; i++) { const c = from[i]; to[i] = 0xff000000 | (c & 0xff) << 16 | c & 0xff00 | c >> 16 & 0xff; }
  paper.putImageData(image, 0, 0);
}
const frame = guard(() => { requestAnimationFrame(frame); step(); draw(); });

// ---- mouse, fingers and keys ----

const CURSORS = ['default', 'grab', 'grabbing', 'pointer', 'text'];
function pixel(e) { const k = (devicePixelRatio || 1) / scale; return [Math.floor(e.clientX * k), Math.floor(e.clientY * k)]; }
function mouse(kind, e) {
  x.mtc_mouse(app, kind, ...pixel(e));
  pump();
  canvas.style.cursor = CURSORS[Math.min(x.mtc_cursor(app), 4)];
  ask();
}
const on = (target, name, work, options) => target.addEventListener(name, guard(work), options);

// The finger or button that holds something. A finger that rests for a moment is the right button.
let held = null, rest = 0, last = { time: -1e9 };
on(canvas, 'pointerdown', (e) => {
  wake();
  canvas.focus();
  if (held !== null || e.button === 1) return;
  if (e.button === 2) return mouse(5, e);
  held = e.pointerId;
  canvas.setPointerCapture(held);
  const again = e.timeStamp - last.time < 400 && Math.hypot(e.clientX - last.x, e.clientY - last.y) < 6;
  last = { time: again ? -1e9 : e.timeStamp, x: e.clientX, y: e.clientY };
  mouse(again ? 1 : 0, e);
  if (e.pointerType === 'touch') rest = setTimeout(guard(() => { rest = 0; held = null; mouse(4, e); mouse(5, e); }), 600);
});
on(canvas, 'pointermove', (e) => {
  if (held !== null && e.pointerId !== held) return;
  if (rest && Math.hypot(e.clientX - last.x, e.clientY - last.y) > 6) { clearTimeout(rest); rest = 0; }
  mouse(held !== null && e.shiftKey ? 3 : 2, e);
});
for (const name of ['pointerup', 'pointercancel']) on(canvas, name, (e) => {
  wake();
  if (e.pointerId !== held) return;
  clearTimeout(rest); rest = 0;
  held = null;
  mouse(4, e);
});
canvas.addEventListener('contextmenu', (e) => e.preventDefault());
on(canvas, 'wheel', (e) => {
  e.preventDefault();
  const lines = e.deltaMode === 1, k = (devicePixelRatio || 1) / scale;
  const side = e.shiftKey && !e.deltaX ? e.deltaY : e.deltaX, up = e.shiftKey && !e.deltaX ? 0 : e.deltaY;
  if (Math.abs(side) > Math.abs(up)) x.mtc_scroll(app, -side * (lines ? 12 : k));
  else x.mtc_wheel(app, ...pixel(e), lines ? -up : -up / 30);
  pump();
}, { passive: false });

const SPECIAL = { ArrowLeft: 1, ArrowRight: 2, ArrowUp: 3, ArrowDown: 4, Backspace: 8, Delete: 127, Enter: 13, Escape: 27 };
const code = (key) => SPECIAL[key] ?? (key.length === 1 && key >= ' ' && key <= '~' ? key.toUpperCase().charCodeAt(0) : 0);
on(window, 'keydown', (e) => {
  wake();
  if (e.metaKey || e.ctrlKey) {
    const errand = { s: e.shiftKey ? 2 : 1, o: 3, z: e.shiftKey ? 6 : 5, y: 6 }[e.key.toLowerCase()];
    if (!errand) return;
    e.preventDefault();
    if (e.repeat && errand < 5) return;
    x.mtc_act(app, errand); pump(); ask();
    return;
  }
  if (e.altKey && e.key.length > 1) return;
  // While the player writes, a sign that means nothing isn't a key for the keyboard either.
  const sign = e.key === 'Home' ? 5 : e.key === 'End' ? 6 : SPECIAL[e.key] ?? (e.key.length === 1 && e.key >= ' ' && e.key <= '~' ? e.key.charCodeAt(0) : 0);
  if (x.mtc_type(app, sign)) { e.preventDefault(); pump(); return; }
  const c = code(e.key);
  if (!c) return;
  e.preventDefault();
  if (!e.repeat) { x.mtc_key(app, c, 1); pump(); ask(); }
});
on(window, 'keyup', (e) => { const c = code(e.key); if (c) { x.mtc_key(app, c, 0); pump(); } });
on(window, 'blur', () => { x.mtc_release_all(app); pump(); });
// Closing a tab is easy to do by mistake, and the desk isn't kept.
on(window, 'beforeunload', (e) => { if (desk_text() !== kept) e.preventDefault(); });
on(window, 'paste', (e) => { const text = e.clipboardData.getData('text/plain'); if (text) { lend([plain(text)], (...a) => x.mtc_paste(app, ...a)); pump(); } });
on(window, 'copy', (e) => {
  const text = borrow(Uint8Array, 512, (...a) => x.mtc_copy(app, ...a));
  if (text?.length) { e.clipboardData.setData('text/plain', letters(text)); e.preventDefault(); }
});
on(window, 'dragover', (e) => e.preventDefault());
on(window, 'drop', (e) => {
  e.preventDefault();
  const file = e.dataTransfer.files[0], [px, py] = pixel(e);
  if (!file) return;
  if (/\.manticore$/i.test(file.name)) load_desk(file);
  else if (/\.nes$/i.test(file.name)) { if (x.mtc_drop_cartridge(app, px, py)) choose_cartridge(file); }
  else if (!reading && x.mtc_drop_file(app, px, py)) load_sound(file);
});

// ---- start ----

try {
  // Browsers run the sound engine only on a safe connection.
  if (!isSecureContext && location.protocol === 'http:') { location.protocol = 'https:'; await new Promise(() => {}); }
  const r = await fetch('pureblood.wasm');
  if (!r.ok) throw new Error(`pureblood.wasm: ${r.status}`);
  const wasm = await r.arrayBuffer();
  x = (await WebAssembly.instantiate(wasm, {})).instance.exports;
  x.__wasm_call_ctors?.();
  app = x.mtc_new();
  if (!app) throw new Error("the program doesn't start");
  name_at = x.blood_alloc(24, 16) >>> 0;
  value_at = x.blood_alloc(16, 16) >>> 0;
  kept = desk_text();
  word.textContent = '';
  requestAnimationFrame(frame);
  // For measuring from outside, as --run does on the Mac.
  window.pureblood = report;
  try { await start_sound(wasm); } catch (e) { console.error(e); word.textContent = ''; guard(refuse)('NO SOUND: THIS BROWSER CAN\'T START THE SOUND ENGINE'); }
  report.rate = context?.sampleRate;
} catch (e) { stop(e); }

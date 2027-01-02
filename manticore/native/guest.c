// Runs guest devices with Wasmtime, for mac/host.m and linux/host.c. It does what web/guest.js, web/trial.js and the parts
// about guests in web/host.js and web/sound.js do in a browser, with the same limits and the same words.
// docs/guest-devices.md has the interface.
//
// Nothing that a file answers is trusted. A file is read, compiled and tried out on a thread of its own. Each box runs its
// file twice, as in the browser: one copy on the window's thread, which draws and takes the hands, and one on the audio
// thread. The two threads share a `Box` and two queues without locks, so the audio thread waits for nothing. A clock thread
// moves Wasmtime's epoch every millisecond, and that makes a running call look at how much processor time it has used.
#include "guest.h"
#include "manticore.h"
#include <wasm.h>
#include <wasmtime.h>
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

// The limits of the interface, as in web/guest.js.
enum { VERSION = 1, LARGEST = 1 << 20, MEMORY = 16 << 20, TEXT = 8192, STATE = 256, LAMPS = 8, FRAMES = 64, KNOBS = 16, PADS = 16 };
enum { MODULES = 64, BOXES = 128, QUEUE = 1024 };
// How much time of the processor a call may use, in milliseconds. It is counted from the first tick of the clock thread
// that finds the call running, and looked at with every tick, so a call ends two milliseconds later at most. The time of
// the processor is counted and not the time on the wall, so that a call which the system held up is not taken for a hanging
// one. The sound: a block of the whole desk has 1.45 ms, and the audio device asks for about 8 blocks at a time, which are
// 11.6 ms. A device that needs more than two blocks' time for one block can never keep up, and a call that is ended after
// 3 to 5 ms costs one late buffer at most. The window can wait longer.
enum { SOUND_MS = 3, HAND_MS = 100, TRIAL_MS = 2000 };
// A block that takes this long, so many times, stops the device too. A slow block is forgotten after a thousand good ones.
#define SLOW_MS 3.0
enum { STRIKES = 3, FORGET = 1000 };

static const char *BROKEN = "IT HAS BROKEN DOWN", *LATE = "IT TOOK TOO LONG", *NO_ROOM = "IT GIVES THE HOST NO ROOM IN ITS MEMORY";
static const char *NOT_ONE = "IT ISN'T A DEVICE FOR PUREBLOOD", *TOO_MUCH = "IT TAKES TOO MUCH MEMORY";
static const char *MISSING = "THE FILE OF THIS GUEST ISN'T IN THE FOLDER GUESTS. DROP IT ON THE DESK";

// What the host needs of the words of a device, as `guest_shape` in web/guest.js. The program reads them with more care.
typedef struct { int w, h, knobs, pads; float ends[KNOBS][3]; } Shape;

// One running copy of a file.
typedef struct {
    wasmtime_store_t *store;
    wasmtime_context_t *cx;
    wasmtime_memory_t memory;
    wasmtime_func_t alloc, describe, make, sound, draw, hand, save, load;
    int64_t device;
    uint32_t knobs, in, out, lamps, state, pixels;
    Shape shape;
    // How much time each call may use, and whether it is for all calls together, as when a file is tried out.
    double limit;
    bool together;
    // Ticks that found this call running, and the time of the processor at the first one.
    int ticks;
    double since;
    bool late;
    // Why it was stopped. A copy that was stopped is never called again, because nobody knows what state it is in.
    const char *dead;
    char words[96];
} Copy;

// A box of the desk whose file runs. The window's thread makes it and frees it; the audio thread has it in between.
typedef struct {
    uint64_t serial;
    char hash[65];
    Copy *face, *voice;
    _Atomic float knobs[KNOBS], lamps[LAMPS];
    // Set by the audio thread when it has stopped the copy for the sound.
    atomic_bool fallen;
    int strikes, good;
} Box;

typedef struct { char hash[65]; wasmtime_module_t *module; Shape shape; } Module;

// What the window's thread tells the audio thread.
typedef struct { enum { OPEN, CLOSE, HAND, LOAD } kind; Box *box; int32_t hand[4]; uint32_t size; uint8_t bytes[STATE]; } Order;

static uint64_t app;
static char folder[900], said[200];
static wasm_engine_t *engine;
static Module modules[MODULES];
static int known;
static Box *boxes[BOXES];
static int count;
static double drawn;

static Order orders[QUEUE];
static atomic_uint orders_in, orders_out;
static Box *retired[QUEUE];
static atomic_uint retired_in, retired_out;
// Orders that found the queue full wait here, in their order.
static Order *waiting;
static size_t waiting_count, waiting_room;
// Only the audio thread touches these.
static Box *playing[BOXES];
static int playing_count;

// ---- small things ----

static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

static void say(const char *before, const char *why) {
    snprintf(said, sizeof said, "%s%s", before, why);
    mtc_refuse_file(app, (const uint8_t *)said, strlen(said));
}

static bool good_hash(const char *text) {
    if (strlen(text) != 64) return false;
    for (int i = 0; i < 64; i++) if (!((text[i] >= '0' && text[i] <= '9') || (text[i] >= 'a' && text[i] <= 'f'))) return false;
    return true;
}

// SHA-256, as FIPS 180-4 has it. Desk files know a device by this number of its file.
static void sha256(const uint8_t *data, size_t size, char out[65]) {
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
    uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    #define TURN(x, n) ((x) >> (n) | (x) << (32 - (n)))
    uint64_t whole = (size + 9 + 63) / 64 * 64;
    for (uint64_t at = 0; at < whole; at += 64) {
        uint8_t block[64];
        for (int i = 0; i < 64; i++) {
            uint64_t p = at + i;
            block[i] = p < size ? data[p] : p == size ? 0x80 : p >= whole - 8 ? (uint8_t)((uint64_t)size * 8 >> (whole - 1 - p) * 8) : 0;
        }
        uint32_t w[64], v[8];
        for (int i = 0; i < 16; i++) w[i] = (uint32_t)block[i * 4] << 24 | (uint32_t)block[i * 4 + 1] << 16 | (uint32_t)block[i * 4 + 2] << 8 | block[i * 4 + 3];
        for (int i = 16; i < 64; i++) w[i] = w[i - 16] + (TURN(w[i - 15], 7) ^ TURN(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (TURN(w[i - 2], 17) ^ TURN(w[i - 2], 19) ^ w[i - 2] >> 10);
        memcpy(v, h, sizeof v);
        for (int i = 0; i < 64; i++) {
            uint32_t a = v[7] + (TURN(v[4], 6) ^ TURN(v[4], 11) ^ TURN(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
            uint32_t b = (TURN(v[0], 2) ^ TURN(v[0], 13) ^ TURN(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            memmove(v + 1, v, 7 * sizeof *v);
            v[4] += a;
            v[0] = a + b;
        }
        for (int i = 0; i < 8; i++) h[i] += v[i];
    }
    #undef TURN
    for (int i = 0; i < 8; i++) snprintf(out + i * 8, 9, "%08x", h[i]);
}

// ---- one copy of a file ----

// What each function takes and answers: i is i32, l is i64, f is f32 and d is f64.
static const struct { const char *name, *takes; } NEEDS[] = {
    { "pbd_version", ":i" }, { "pbd_describe", "ii:i" }, { "pbd_new", "f:l" }, { "pbd_sound", "liiiiiiii:" },
    { "pbd_draw", "liiiidii:i" }, { "pbd_hand", "liiii:" }, { "pbd_save", "lii:i" }, { "pbd_load", "lii:" } };

static bool takes(const wasm_functype_t *type, const char *want) {
    const wasm_valtype_vec_t *lists[2] = { wasm_functype_params(type), wasm_functype_results(type) };
    const char *at = want;
    for (int l = 0; l < 2; l++) {
        for (size_t i = 0; i < lists[l]->size; i++, at++) {
            wasm_valkind_t kind = wasm_valtype_kind(lists[l]->data[i]);
            if (*at != (kind == WASM_I32 ? 'i' : kind == WASM_I64 ? 'l' : kind == WASM_F32 ? 'f' : kind == WASM_F64 ? 'd' : '?')) return false;
        }
        if (*at != (l ? 0 : ':')) return false;
        at++;
    }
    return true;
}

// Looks at a module before anything of it runs. Answers why it can't be a device, or nothing.
static const char *look_at(const wasmtime_module_t *module, char *words, size_t room) {
    wasm_importtype_vec_t imports;
    wasmtime_module_imports(module, &imports);
    size_t wants = imports.size;
    wasm_importtype_vec_delete(&imports);
    // A device gets nothing from outside: no files, no network, no clock.
    if (wants) return "IT ASKS FOR THINGS OUTSIDE ITS CASE";
    wasm_exporttype_vec_t exports;
    wasmtime_module_exports(module, &exports);
    const char *why = NULL;
    bool memory = false, alloc = false, found[sizeof NEEDS / sizeof *NEEDS] = { false };
    for (size_t i = 0; i < exports.size; i++) {
        const wasm_name_t *name = wasm_exporttype_name(exports.data[i]);
        const wasm_externtype_t *type = wasm_exporttype_type(exports.data[i]);
        #define IS(text) (name->size == strlen(text) && !memcmp(name->data, text, name->size))
        if (IS("memory")) {
            const wasm_memorytype_t *m = wasm_externtype_as_memorytype_const(type);
            if (!m || wasmtime_memorytype_is64(m) || wasmtime_memorytype_isshared(m)) continue;
            memory = true;
            if (wasmtime_memorytype_minimum(m) * wasmtime_memorytype_page_size(m) > MEMORY) why = TOO_MUCH;
        }
        const wasm_functype_t *f = wasm_externtype_as_functype_const(type);
        if (!f) continue;
        // A module in Blood has its own name for this one.
        if ((IS("pbd_alloc") || IS("blood_alloc")) && takes(f, "ii:i")) alloc = true;
        for (size_t n = 0; n < sizeof NEEDS / sizeof *NEEDS; n++) if (IS(NEEDS[n].name) && takes(f, NEEDS[n].takes)) found[n] = true;
        #undef IS
    }
    wasm_exporttype_vec_delete(&exports);
    if (!memory || !found[0]) return NOT_ONE;
    if (why) return why;
    const char *lacks = alloc ? NULL : "ALLOC";
    for (size_t n = 1; n < sizeof NEEDS / sizeof *NEEDS && !lacks; n++) if (!found[n]) lacks = NEEDS[n].name;
    if (!lacks) return NULL;
    snprintf(words, room, "ITS %s IS MISSING OR WRONG", lacks);
    for (char *c = words; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
    return words;
}

// The time that this thread has had the processor, in milliseconds.
static double used_ms(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

// Wasmtime calls this on the thread of the running call, when the clock thread has moved the epoch. It asks for no memory
// unless the call has to end.
static wasmtime_error_t *tick(wasmtime_context_t *cx, void *data, uint64_t *delta, wasmtime_update_deadline_kind_t *kind) {
    (void)cx;
    Copy *c = data;
    double now = used_ms();
    if (!c->ticks++) c->since = now;
    else if (now - c->since >= c->limit) { c->late = true; return wasmtime_error_new("too late"); }
    *delta = 1;
    *kind = WASMTIME_UPDATE_DEADLINE_CONTINUE;
    return NULL;
}

// Before each call of the file.
static void allow(Copy *c) {
    if (!c->together) c->ticks = 0;
    wasmtime_context_set_epoch_deadline(c->cx, 1);
}

static void copy_free(Copy *c) {
    if (!c) return;
    if (c->store) wasmtime_store_delete(c->store);
    free(c);
}

// Runs something of the file. If that fails in any way, the copy is dead.
static bool call(Copy *c, const wasmtime_func_t *f, const wasmtime_val_t *in, size_t takes, wasmtime_val_t *out, size_t gives) {
    if (c->dead) return false;
    allow(c);
    // The plain numbers go in and come out in one list. Wasmtime's other way to call asks for memory the first time, and
    // that would be on the audio thread. It doesn't look at the kinds, so `copy_new` has looked at them.
    wasmtime_val_raw_t raw[12];
    for (size_t i = 0; i < takes; i++) {
        if (in[i].kind == WASMTIME_I32) raw[i].i32 = in[i].of.i32;
        else if (in[i].kind == WASMTIME_I64) raw[i].i64 = in[i].of.i64;
        else if (in[i].kind == WASMTIME_F32) raw[i].f32 = in[i].of.f32;
        else raw[i].f64 = in[i].of.f64;
    }
    wasm_trap_t *trap = NULL;
    wasmtime_error_t *e = wasmtime_func_call_unchecked(c->cx, f, raw, takes > gives ? takes : gives, &trap);
    if (gives && !e && !trap) { if (out->kind == WASMTIME_I64) out->of.i64 = raw[0].i64; else out->of.i32 = raw[0].i32; }
    if (e) { c->dead = c->late ? LATE : BROKEN; wasmtime_error_delete(e); }
    if (trap) { c->dead = c->late ? LATE : BROKEN; wasm_trap_delete(trap); }
    // The store lets no memory grow beyond this. It is looked at again, as everything that a file can change.
    if (!c->dead && wasmtime_memory_data_size(c->cx, &c->memory) > MEMORY) c->dead = TOO_MUCH;
    return !c->dead;
}

static wasmtime_val_t i32(uint32_t v) { wasmtime_val_t x = { .kind = WASMTIME_I32 }; x.of.i32 = (int32_t)v; return x; }
static wasmtime_val_t i64(int64_t v) { wasmtime_val_t x = { .kind = WASMTIME_I64 }; x.of.i64 = v; return x; }

// A place in the memory of the file with so many bytes behind it, or nothing. The memory can grow and move, and never shrinks.
static uint8_t *at(Copy *c, uint32_t place, size_t bytes) {
    if ((uint64_t)place + bytes > wasmtime_memory_data_size(c->cx, &c->memory)) { c->dead = c->dead ?: NO_ROOM; return NULL; }
    return wasmtime_memory_data(c->cx, &c->memory) + place;
}

// Room in its memory for so many bytes, which the host fills and reads. It is asked for once, and never given back.
static uint32_t room(Copy *c, uint32_t bytes) {
    if (bytes < 16) bytes = 16;
    wasmtime_val_t in[2] = { i32(bytes), i32(16) }, out = i32(0);
    if (!call(c, &c->alloc, in, 2, &out, 1)) return 0;
    uint32_t place = (uint32_t)out.of.i32;
    if (!place || place % 4 || !at(c, place, bytes)) { c->dead = NO_ROOM; return 0; }
    return place;
}

// Whether something of an instance is a function that takes and answers these kinds.
static bool is_func(Copy *c, const wasmtime_extern_t *item, const char *want) {
    if (item->kind != WASMTIME_EXTERN_FUNC) return false;
    wasm_functype_t *type = wasmtime_func_type(c->cx, &item->of.func);
    bool good = takes(type, want);
    wasm_functype_delete(type);
    return good;
}

// Makes a copy of a module that `look_at` has passed. `limit` is the time for each call, or for all calls `together`.
// The copy may be dead already: `dead` says why.
static Copy *copy_new(const wasmtime_module_t *module, double limit, bool together) {
    Copy *c = calloc(1, sizeof *c);
    c->limit = limit;
    c->together = together;
    c->store = wasmtime_store_new(engine, NULL, NULL);
    wasmtime_store_epoch_deadline_callback(c->store, tick, c, NULL);
    c->cx = wasmtime_store_context(c->store);
    // No more memory than a device may have, one instance, and tables that can't grow without end.
    wasmtime_store_limiter(c->store, MEMORY, 1 << 16, 1, 16, 1);
    allow(c);
    wasmtime_instance_t instance;
    wasm_trap_t *trap = NULL;
    // A start function of the module runs here.
    wasmtime_error_t *e = wasmtime_instance_new(c->cx, module, NULL, 0, &instance, &trap);
    if (e) { c->dead = c->late ? LATE : BROKEN; wasmtime_error_delete(e); }
    if (trap) { c->dead = c->late ? LATE : BROKEN; wasm_trap_delete(trap); }
    if (c->dead) return c;
    wasmtime_extern_t item;
    #define FIND(text) (wasmtime_instance_export_get(c->cx, &instance, text, strlen(text), &item))
    if (!FIND("memory") || item.kind != WASMTIME_EXTERN_MEMORY) { c->dead = NOT_ONE; return c; }
    c->memory = item.of.memory;
    wasmtime_func_t version = { 0 }, *all_of[] = { &version, &c->describe, &c->make, &c->sound, &c->draw, &c->hand, &c->save, &c->load };
    for (size_t n = 0; n < sizeof NEEDS / sizeof *NEEDS; n++) {
        if (!FIND(NEEDS[n].name) || !is_func(c, &item, NEEDS[n].takes)) { c->dead = NOT_ONE; return c; }
        *all_of[n] = item.of.func;
    }
    if (!(FIND("pbd_alloc") && is_func(c, &item, "ii:i")) && !(FIND("blood_alloc") && is_func(c, &item, "ii:i"))) { c->dead = NOT_ONE; return c; }
    c->alloc = item.of.func;
    if (wasmtime_memory_data_size(c->cx, &c->memory) > MEMORY) { c->dead = TOO_MUCH; return c; }
    // What a compiler puts before everything else.
    if (FIND("_initialize") || FIND("__wasm_call_ctors")) {
        if (is_func(c, &item, ":") && !call(c, &item.of.func, NULL, 0, NULL, 0)) return c;
    }
    #undef FIND
    wasmtime_val_t out = i32(0);
    if (!call(c, &version, NULL, 0, &out, 1)) return c;
    if (out.of.i32 != VERSION) {
        snprintf(c->words, sizeof c->words, "IT IS MADE FOR INTERFACE %d, AND THIS PUREBLOOD HAS %d", out.of.i32, VERSION);
        c->dead = c->words;
    }
    return c;
}

// What the file says about itself. Answers its size, or 0.
static size_t copy_describe(Copy *c, uint8_t *text) {
    uint32_t place = room(c, TEXT);
    wasmtime_val_t in[2] = { i32(place), i32(TEXT) }, out = i32(0);
    if (!place || !call(c, &c->describe, in, 2, &out, 1)) return 0;
    uint32_t size = (uint32_t)out.of.i32;
    uint8_t *from = at(c, place, TEXT);
    if (!size || size > TEXT || !from) { c->dead = c->dead ?: "IT SAYS NOTHING ABOUT ITSELF, OR TOO MUCH"; return 0; }
    memcpy(text, from, size);
    return size;
}

// A number in plain digits, or 0.
static double number(const char *word) {
    if (!*word || strspn(word, "0123456789+-.eE") != strlen(word)) return 0;
    char *end;
    double v = strtod(word, &end);
    return *end ? 0 : v;
}

// Reads what the host needs of those words. A number that is none counts as 0, as in the browser.
static Shape shape_of(const uint8_t *text, size_t size) {
    Shape s = { .w = 62, .h = 94 };
    char line[400];
    for (size_t from = 0; from < size;) {
        size_t end = from;
        while (end < size && text[end] != '\n') end++;
        size_t n = end - from < sizeof line - 1 ? end - from : sizeof line - 1;
        memcpy(line, text + from, n);
        line[n] = 0;
        from = end + 1;
        char *words[8] = { 0 };
        int have = 0;
        for (char *w = line; have < 8; have++) {
            words[have] = w;
            char *gap = strchr(w, ' ');
            if (!gap) { have++; break; }
            *gap = 0;
            w = gap + 1;
        }
        #define NUMBER(i) (i < have ? number(words[i]) : 0)
        #define WHOLE(i, low, high) ({ double v = NUMBER(i); v != v ? low : v < low ? low : v > high ? high : (int)v; })
        if (!strcmp(words[0], "size")) { s.w = WHOLE(1, 40, 300); s.h = WHOLE(2, 40, 200); }
        if (!strcmp(words[0], "knob") && s.knobs < KNOBS) {
            for (int i = 0; i < 3; i++) { double v = NUMBER(4 + i); s.ends[s.knobs][i] = v == v ? (float)v : 0; }
            s.knobs++;
        }
        if (!strcmp(words[0], "pad") && s.pads < PADS) s.pads++;
        #undef NUMBER
        #undef WHOLE
    }
    return s;
}

// Makes the device. `pixels` is false where nobody draws.
static bool copy_start(Copy *c, float rate, Shape shape, bool pixels) {
    c->shape = shape;
    c->knobs = room(c, KNOBS * 4); c->in = room(c, FRAMES * 8); c->out = room(c, FRAMES * 8); c->lamps = room(c, LAMPS * 4); c->state = room(c, STATE);
    if (pixels) c->pixels = room(c, (uint32_t)(shape.w * shape.h * 4));
    wasmtime_val_t in = { .kind = WASMTIME_F32 }, out = i64(0);
    in.of.f32 = rate;
    if (c->dead || !call(c, &c->make, &in, 1, &out, 1)) return false;
    c->device = out.of.i64;
    if (!c->device) { c->dead = "IT CAN'T START"; return false; }
    uint8_t *lamps = at(c, c->lamps, LAMPS * 4);
    if (lamps) memset(lamps, 0, LAMPS * 4);
    return !c->dead;
}

// Computes 64 frames in `sound`, left and right in turn, and reads what the picture should know into `lamps`.
static bool copy_sound(Copy *c, const float *knobs, float *sound, float *lamps) {
    uint8_t *k = at(c, c->knobs, KNOBS * 4), *in = at(c, c->in, FRAMES * 8);
    if (!k || !in) return false;
    memcpy(k, knobs, KNOBS * 4);
    memcpy(in, sound, FRAMES * 8);
    wasmtime_val_t list[9] = { i64(c->device), i32(c->knobs), i32((uint32_t)c->shape.knobs), i32(c->in), i32(FRAMES * 2), i32(c->out), i32(FRAMES * 2), i32(c->lamps), i32(LAMPS) };
    if (!call(c, &c->sound, list, 9, NULL, 0)) return false;
    uint8_t *out = at(c, c->out, FRAMES * 8), *l = at(c, c->lamps, LAMPS * 4);
    if (!out || !l) return false;
    memcpy(sound, out, FRAMES * 8);
    memcpy(lamps, l, LAMPS * 4);
    return true;
}

// The picture, or nothing if it is the same as the last one.
static const uint32_t *copy_draw(Copy *c, const float *knobs, const float *lamps, double time) {
    uint8_t *k = at(c, c->knobs, KNOBS * 4), *l = at(c, c->lamps, LAMPS * 4);
    if (!k || !l) return NULL;
    memcpy(k, knobs, KNOBS * 4);
    memcpy(l, lamps, LAMPS * 4);
    uint32_t size = (uint32_t)(c->shape.w * c->shape.h);
    wasmtime_val_t list[8] = { i64(c->device), i32(c->knobs), i32((uint32_t)c->shape.knobs), i32(c->lamps), i32(LAMPS), { .kind = WASMTIME_F64 }, i32(c->pixels), i32(size) }, out = i32(0);
    list[5].of.f64 = time;
    if (!call(c, &c->draw, list, 8, &out, 1) || !out.of.i32) return NULL;
    return (const uint32_t *)at(c, c->pixels, (size_t)size * 4);
}

static bool copy_hand(Copy *c, const int32_t *hand) {
    wasmtime_val_t list[5] = { i64(c->device), i32((uint32_t)hand[0]), i32((uint32_t)hand[1]), i32((uint32_t)hand[2]), i32((uint32_t)hand[3]) };
    return call(c, &c->hand, list, 5, NULL, 0);
}

// What it wants to keep. Answers false if the copy is dead.
static bool copy_save(Copy *c, uint8_t *bytes, size_t *size) {
    wasmtime_val_t list[3] = { i64(c->device), i32(c->state), i32(STATE) }, out = i32(0);
    if (!call(c, &c->save, list, 3, &out, 1)) return false;
    uint8_t *from = at(c, c->state, STATE);
    if ((uint32_t)out.of.i32 > STATE || !from) { c->dead = c->dead ?: "IT WANTS TO KEEP TOO MUCH"; return false; }
    *size = (uint32_t)out.of.i32;
    memcpy(bytes, from, *size);
    return true;
}

static bool copy_load(Copy *c, const uint8_t *bytes, size_t size) {
    if (size > STATE) size = STATE;
    uint8_t *to = at(c, c->state, STATE);
    if (!to) return false;
    memcpy(to, bytes, size);
    wasmtime_val_t list[3] = { i64(c->device), i32(c->state), i32((uint32_t)size) };
    return call(c, &c->load, list, 3, NULL, 0);
}

// ---- trying a file out ----

// Calls everything once, as web/trial.js does: the knobs where they start and at their ends, with random, silent, loud and
// broken sound, every pad, the picture, and keeping and taking back. Two seconds are for all of it. This finds a file that
// hangs or breaks always, and not one that does so later: those are stopped when it happens.
static const char *try_out(const wasmtime_module_t *module, uint8_t *text, size_t *size, Shape *shape) {
    Copy *c = copy_new(module, TRIAL_MS, true);
    const char *why = NULL;
    static char words[96];
    float sound[FRAMES * 2], lamps[LAMPS] = { 0 }, knobs[KNOBS] = { 0 };
    uint32_t seed = 1;
    #define PLAY(blocks) for (int b = 0; b < blocks && !c->dead; b++) { \
        for (int i = 0; i < FRAMES * 2; i++) { seed = seed * 1664525u + 1013904223u; sound[i] = b % 4 == 0 ? (float)(seed >> 8) / 8388608.0f - 1 : b % 4 == 1 ? 0 : b % 4 == 2 ? (i & 32 ? 3 : -3) : (float)NAN; } \
        copy_sound(c, knobs, sound, lamps); }
    if (c->dead) goto done;
    *size = copy_describe(c, text);
    if (c->dead) goto done;
    *shape = shape_of(text, *size);
    if (!copy_start(c, 44100, *shape, true)) goto done;
    for (int end = 0; end < 3; end++) {
        for (int i = 0; i < shape->knobs; i++) knobs[i] = shape->ends[i][end];
        PLAY(64)
        copy_draw(c, knobs, lamps, end * 0.37);
    }
    for (int i = 0; i < shape->knobs; i++) knobs[i] = shape->ends[i][0];
    for (int part = 0; part < shape->pads && !c->dead; part++) {
        copy_hand(c, (int32_t[]){ part, 1, 1, 0 });
        copy_hand(c, (int32_t[]){ part, shape->w, shape->h, 1 });
        PLAY(4)
        copy_draw(c, knobs, lamps, 2 + part);
        copy_hand(c, (int32_t[]){ part, -40, -40, 2 });
    }
    uint8_t kept[STATE], junk[STATE];
    size_t n = 0;
    memset(junk, 255, sizeof junk);
    if (copy_save(c, kept, &n)) { copy_load(c, kept, 0); copy_load(c, kept, n); copy_load(c, junk, STATE); copy_load(c, kept, 0); }
    PLAY(64)
    copy_draw(c, knobs, lamps, 60);
    #undef PLAY
done:
    if (c->dead) {
        snprintf(words, sizeof words, "%s", c->dead == LATE ? "IT DOESN'T ANSWER IN TIME" : c->dead);
        why = words;
    }
    copy_free(c);
    return why;
}

// ---- the thread that reads and checks files ----

typedef struct Job {
    struct Job *next;
    char path[1024], want[65];
    bool dropped;
    double x, y;
    // The answer.
    const char *why;
    char words[96], hash[65];
    uint8_t *bytes, text[TEXT];
    size_t size, text_size;
    wasmtime_module_t *module;
    Shape shape;
} Job;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t more = PTHREAD_COND_INITIALIZER;
static Job *todo, *done;
static int busy;
static bool started;

static void check(Job *j) {
    // Only a plain file is opened: something else could keep this thread waiting for ever.
    struct stat about;
    FILE *f = !stat(j->path, &about) && S_ISREG(about.st_mode) ? fopen(j->path, "rb") : NULL;
    if (!f) { j->why = j->dropped ? "THE FILE CAN'T BE READ" : MISSING; return; }
    if (about.st_size > LARGEST) { fclose(f); j->why = "IT IS LARGER THAN 1 MB"; return; }
    j->bytes = malloc(LARGEST + 1);
    j->size = fread(j->bytes, 1, LARGEST + 1, f);
    fclose(f);
    if (j->size > LARGEST) { j->why = "IT IS LARGER THAN 1 MB"; return; }
    sha256(j->bytes, j->size, j->hash);
    // A file in the folder has its number as its name. If it is another file, it is not the one that the desk means.
    if (!j->dropped && strcmp(j->hash, j->want)) { j->why = MISSING; return; }
    wasmtime_error_t *e = wasmtime_module_new(engine, j->bytes, j->size, &j->module);
    if (e) { wasmtime_error_delete(e); j->module = NULL; j->why = NOT_ONE; return; }
    j->why = look_at(j->module, j->words, sizeof j->words);
    if (!j->why) {
        const char *why = try_out(j->module, j->text, &j->text_size, &j->shape);
        if (why) { snprintf(j->words, sizeof j->words, "%s", why); j->why = j->words; }
    }
}

static void *checker(void *nothing) {
    (void)nothing;
    for (;;) {
        pthread_mutex_lock(&lock);
        while (!todo) pthread_cond_wait(&more, &lock);
        Job *j = todo;
        todo = j->next;
        pthread_mutex_unlock(&lock);
        check(j);
        pthread_mutex_lock(&lock);
        j->next = NULL;
        Job **last = &done;
        while (*last) last = &(*last)->next;
        *last = j;
        pthread_mutex_unlock(&lock);
    }
    return NULL;
}

// Moves the epoch of the engine every millisecond, so that a call which is past its time ends.
static void *clock_thread(void *nothing) {
    (void)nothing;
    for (;;) {
        nanosleep(&(struct timespec){ 0, 1000000 }, NULL);
        wasmtime_engine_increment_epoch(engine);
    }
    return NULL;
}

// Wasmtime turns a file into code for this processor. A Mac program with the hardened runtime may not run code that it
// made, unless it is signed with the entitlement `com.apple.security.cs.allow-unsigned-executable-memory`: the system ends
// it. Our build is not hardened. If somebody signs it so, Wasmtime's own interpreter runs the files, about 30 times slower.
#ifdef __APPLE__
extern int csops(pid_t pid, unsigned int ops, void *useraddr, size_t usersize);
static bool no_made_code(void) {
    if (getenv("PUREBLOOD_GUEST_INTERPRETER")) return true;
    uint32_t flags = 0;
    // 0 asks for the status of the signature, and 0x10000 in it is the hardened runtime.
    return !csops(getpid(), 0, &flags, sizeof flags) && (flags & 0x10000);
}
#else
static bool no_made_code(void) { return getenv("PUREBLOOD_GUEST_INTERPRETER") != NULL; }
#endif

// The engine and its threads come with the first file, so a desk without guests pays nothing for them.
static void start(void) {
    if (started) return;
    started = true;
    wasm_config_t *config = wasm_config_new();
    wasmtime_config_epoch_interruption_set(config, true);
    // The stack of the audio thread is small. A device that goes deeper than this is stopped.
    wasmtime_config_max_wasm_stack_set(config, 128 << 10);
    wasmtime_config_wasm_threads_set(config, false);
    wasmtime_config_shared_memory_set(config, false);
    wasmtime_config_wasm_memory64_set(config, false);
    if (no_made_code()) { wasmtime_error_t *e = wasmtime_config_target_set(config, "pulley64"); if (e) wasmtime_error_delete(e); }
    engine = wasm_engine_new_with_config(config);
    pthread_t thread;
    pthread_create(&thread, NULL, clock_thread, NULL);
    pthread_detach(thread);
    pthread_create(&thread, NULL, checker, NULL);
    pthread_detach(thread);
}

static void ask(const char *path, const char *want, bool dropped, double x, double y) {
    start();
    Job *j = calloc(1, sizeof *j);
    snprintf(j->path, sizeof j->path, "%s", path);
    snprintf(j->want, sizeof j->want, "%s", want);
    j->dropped = dropped; j->x = x; j->y = y;
    pthread_mutex_lock(&lock);
    Job **last = &todo;
    while (*last) last = &(*last)->next;
    *last = j;
    busy++;
    pthread_cond_signal(&more);
    pthread_mutex_unlock(&lock);
}

// ---- between the two threads ----

static bool send_order(const Order *o) {
    unsigned to = atomic_load_explicit(&orders_in, memory_order_relaxed);
    if (to - atomic_load_explicit(&orders_out, memory_order_acquire) >= QUEUE) return false;
    orders[to % QUEUE] = *o;
    atomic_store_explicit(&orders_in, to + 1, memory_order_release);
    return true;
}

// Orders keep their order, also when the audio thread is slow to take them.
static void order(const Order *o) {
    if (!waiting_count && send_order(o)) return;
    // A hand that only moves may be lost when nobody takes orders.
    if (o->kind == HAND && o->hand[3] == 1 && waiting_count > QUEUE) return;
    if (waiting_count == waiting_room) waiting = realloc(waiting, (waiting_room = waiting_room * 2 + 16) * sizeof *waiting);
    waiting[waiting_count++] = *o;
}

static void send_waiting(void) {
    size_t sent = 0;
    while (sent < waiting_count && send_order(&waiting[sent])) sent++;
    memmove(waiting, waiting + sent, (waiting_count - sent) * sizeof *waiting);
    waiting_count -= sent;
}

void guests_play(uint64_t sound) {
    unsigned from = atomic_load_explicit(&orders_out, memory_order_relaxed), end = atomic_load_explicit(&orders_in, memory_order_acquire);
    for (; from != end; from++) {
        Order *o = &orders[from % QUEUE];
        Box *b = o->box;
        if (o->kind == OPEN) {
            if (playing_count < BOXES) playing[playing_count++] = b;
            else { b->voice->dead = "THERE ARE TOO MANY GUESTS ON THE DESK"; atomic_store(&b->fallen, true); }
        } else if (o->kind == CLOSE) {
            // Back to the window's thread, which frees it. Nothing of it is touched here after this.
            for (int i = 0; i < playing_count; i++) if (playing[i] == b) playing[i--] = playing[--playing_count];
            unsigned to = atomic_load_explicit(&retired_in, memory_order_relaxed);
            // The window's thread takes these away with every picture, so there is room. If not, the box is never freed.
            if (to - atomic_load_explicit(&retired_out, memory_order_acquire) >= QUEUE) continue;
            retired[to % QUEUE] = b;
            atomic_store_explicit(&retired_in, to + 1, memory_order_release);
        }
        else if (o->kind == HAND) copy_hand(b->voice, o->hand);
        else if (o->kind == LOAD) copy_load(b->voice, o->bytes, o->size);
    }
    atomic_store_explicit(&orders_out, from, memory_order_release);

    // The picture hears of the sound with every twelfth block, 57 times a second, as in the browser. So both draw the same.
    static unsigned blocks;
    bool tell = ++blocks % 12 == 0;
    for (int i = 0; i < playing_count; i++) {
        Box *b = playing[i];
        Copy *c = b->voice;
        // A hand or what was kept may have stopped it too.
        if (c->dead) { atomic_store(&b->fallen, true); continue; }
        // Each guest hears what its patch sent in the last block, and the patch hears the answer in the next one.
        float line[FRAMES * 2], knobs[KNOBS], lamps[LAMPS];
        if (!mtc_sound_guest_send(sound, b->serial, line, FRAMES * 2)) continue;
        for (int k = 0; k < KNOBS; k++) knobs[k] = atomic_load_explicit(&b->knobs[k], memory_order_relaxed);
        double began = now_ms();
        bool good = copy_sound(c, knobs, line, lamps);
        if (good && now_ms() - began >= SLOW_MS) {
            b->good = 0;
            if (++b->strikes >= STRIKES) { c->dead = "IT IS TOO SLOW FOR THE SOUND"; good = false; }
        } else if (++b->good >= FORGET) b->strikes = b->good = 0;
        if (!good) { atomic_store(&b->fallen, true); continue; }
        if (tell) for (int k = 0; k < LAMPS; k++) atomic_store_explicit(&b->lamps[k], lamps[k], memory_order_relaxed);
        mtc_sound_guest_take(sound, b->serial, line, FRAMES * 2);
    }
}

// ---- the window's thread ----

static Module *module_of(const char *hash) {
    for (int i = 0; i < known; i++) if (!strcmp(modules[i].hash, hash)) return &modules[i];
    return NULL;
}

static int find(uint64_t serial) {
    for (int i = 0; i < count; i++) if (boxes[i]->serial == serial) return i;
    return -1;
}

// The runtime of a box goes. Its copy for the sound is freed when the audio thread has let go of it.
static void leave(int i) {
    Box *b = boxes[i];
    boxes[i] = boxes[--count];
    copy_free(b->face);
    b->face = NULL;
    order(&(Order){ .kind = CLOSE, .box = b });
}

// A box has lost what ran for it. Its case stays, and sound passes it.
static void dismiss(uint64_t serial, const char *why) {
    int i = find(serial);
    if (i >= 0) leave(i);
    mtc_guest_ready(app, serial, false);
    if (why == MISSING) say("", why); else say("A GUEST DEVICE HAS STOPPED: ", why);
}

// Starts the file of a box: one copy here, which draws and takes the hands, and one for the sound.
static void open_box(uint64_t serial, const char *hash) {
    int old = find(serial);
    if (old >= 0) leave(old);
    Module *m = module_of(hash);
    if (!m) return dismiss(serial, MISSING);
    if (count >= BOXES) return dismiss(serial, "THERE ARE TOO MANY GUESTS ON THE DESK");
    Box *b = calloc(1, sizeof *b);
    b->serial = serial;
    snprintf(b->hash, sizeof b->hash, "%s", hash);
    for (int k = 0; k < m->shape.knobs; k++) atomic_store(&b->knobs[k], m->shape.ends[k][0]);
    // Starting may take as long as a hand, also for the copy that will have less time after that.
    b->face = copy_new(m->module, HAND_MS, false);
    b->voice = copy_new(m->module, HAND_MS, false);
    bool good = !b->face->dead && !b->voice->dead && copy_start(b->face, 44100, m->shape, true) && copy_start(b->voice, 44100, m->shape, false);
    b->voice->limit = SOUND_MS;
    if (!good) {
        const char *why = b->face->dead ?: b->voice->dead ?: BROKEN;
        char words[96];
        snprintf(words, sizeof words, "%s", why);
        copy_free(b->face); copy_free(b->voice); free(b);
        return dismiss(serial, words);
    }
    boxes[count++] = b;
    order(&(Order){ .kind = OPEN, .box = b });
    mtc_guest_ready(app, serial, true);
}

// Keeps a file in the folder, under its number. An older one of that name is the same file.
static void keep(const Job *j) {
    char path[1024], part[1040];
    snprintf(path, sizeof path, "%s/%s.pbd", folder, j->hash);
    if (!access(path, F_OK)) return;
    for (char *c = folder + 1; ; c++) {
        if (*c && *c != '/') continue;
        char was = *c;
        *c = 0;
        mkdir(folder, 0755);
        *c = was;
        if (!was) break;
    }
    snprintf(part, sizeof part, "%s.part", path);
    FILE *f = fopen(part, "wb");
    if (!f) return;
    bool good = fwrite(j->bytes, 1, j->size, f) == j->size;
    good = !fclose(f) && good;
    if (!good || rename(part, path)) remove(part);
}

// A file was checked. The program reads what it says about itself, and may refuse it too.
static void take(Job *j) {
    bool good = !j->why;
    if (good && !module_of(j->hash)) {
        if (known >= MODULES) { good = false; j->why = "THERE ARE TOO MANY KINDS OF GUESTS. START PUREBLOOD AGAIN"; }
        else if (!mtc_guest_module(app, (const uint8_t *)j->hash, 64, j->text, j->text_size)) { good = false; j->why = ""; }
        else {
            Module *m = &modules[known++];
            snprintf(m->hash, sizeof m->hash, "%s", j->hash);
            m->module = j->module;
            m->shape = j->shape;
            j->module = NULL;
        }
    }
    if (j->dropped) {
        if (good) { keep(j); mtc_guest_drop(app, (const uint8_t *)j->hash, 64, j->x, j->y); }
        // If the program refused it, it has said why.
        else if (*j->why) say("CAN'T USE THIS DEVICE: ", j->why);
    }
    if (j->module) wasmtime_module_delete(j->module);
    free(j->bytes);
}

// Boxes whose file is being read, by the number of the file.
static struct { uint64_t serial; char hash[65]; } hoping[BOXES];
static int hopes;

static void answer_hopes(const char *hash, bool good) {
    for (int i = 0; i < hopes; i++) {
        if (strcmp(hoping[i].hash, hash)) continue;
        uint64_t serial = hoping[i].serial;
        hoping[i--] = hoping[--hopes];
        if (good) open_box(serial, hash); else dismiss(serial, MISSING);
    }
}

// What the program wants of the host for a guest, as `App.next_guest_errand` says it.
static void errand(char *text) {
    char *words[8] = { 0 };
    int have = 0;
    for (char *w = text; have < 8; ) {
        words[have++] = w;
        char *gap = strchr(w, ' ');
        if (!gap) break;
        *gap = 0;
        w = gap + 1;
    }
    if (have < 2) return;
    uint64_t serial = strtoull(words[1], NULL, 10);
    int i = find(serial);
    if (!strcmp(words[0], "open") && have >= 3) {
        if (!good_hash(words[2])) return dismiss(serial, MISSING);
        for (int h = 0; h < hopes; h++) if (hoping[h].serial == serial) hoping[h--] = hoping[--hopes];
        if (module_of(words[2])) return open_box(serial, words[2]);
        if (i >= 0) leave(i);
        if (hopes >= BOXES) return dismiss(serial, MISSING);
        bool asked = false;
        for (int h = 0; h < hopes; h++) if (!strcmp(hoping[h].hash, words[2])) asked = true;
        hoping[hopes].serial = serial;
        snprintf(hoping[hopes++].hash, 65, "%s", words[2]);
        if (!asked) {
            char path[1024];
            snprintf(path, sizeof path, "%s/%s.pbd", folder, words[2]);
            ask(path, words[2], false, 0, 0);
        }
        return;
    }
    if (!strcmp(words[0], "close")) {
        for (int h = 0; h < hopes; h++) if (hoping[h].serial == serial) hoping[h--] = hoping[--hopes];
        if (i >= 0) leave(i);
        return;
    }
    if (i < 0) return;
    Box *b = boxes[i];
    if (!strcmp(words[0], "hand") && have >= 6) {
        Order o = { .kind = HAND, .box = b };
        for (int k = 0; k < 4; k++) o.hand[k] = (int32_t)strtol(words[2 + k], NULL, 10);
        copy_hand(b->face, o.hand);
        order(&o);
        // What it keeps may be different now, and that is a step for UNDO.
        uint8_t kept[STATE];
        size_t size = 0;
        if (copy_save(b->face, kept, &size)) mtc_guest_state(app, serial, kept, size);
    }
    if (!strcmp(words[0], "load")) {
        Order o = { .kind = LOAD, .box = b };
        const char *hex = have >= 3 ? words[2] : "";
        for (; o.size < STATE && hex[o.size * 2] && hex[o.size * 2 + 1]; o.size++) {
            char pair[3] = { hex[o.size * 2], hex[o.size * 2 + 1], 0 };
            o.bytes[o.size] = (uint8_t)strtoul(pair, NULL, 16);
        }
        copy_load(b->face, o.bytes, o.size);
        order(&o);
    }
    if (b->face->dead) {
        char words_of[96];
        snprintf(words_of, sizeof words_of, "%s", b->face->dead);
        dismiss(serial, words_of);
    }
}

void guests_begin(uint64_t program, const char *where) {
    app = program;
    snprintf(folder, sizeof folder, "%s", where);
}

void guests_drop(const char *path, double x, double y) { ask(path, "", true, x, y); }

bool guests_knob(const char *name, size_t size, float value) {
    if (!size || name[0] != '%') return false;
    // `%c7` is the third knob of box 7.
    char digits[24] = { 0 };
    if (size < 3 || size - 2 >= sizeof digits) return true;
    memcpy(digits, name + 2, size - 2);
    int i = find(strtoull(digits, NULL, 10)), knob = name[1] - 'a';
    if (i >= 0 && knob >= 0 && knob < KNOBS) atomic_store(&boxes[i]->knobs[knob], value);
    return true;
}

void guests_step(double now) {
    if (!app) return;
    // Files that were checked.
    for (;;) {
        pthread_mutex_lock(&lock);
        Job *j = done;
        if (j) { done = j->next; busy--; }
        pthread_mutex_unlock(&lock);
        if (!j) break;
        bool hoped = !j->dropped;
        char hash[65];
        snprintf(hash, sizeof hash, "%s", hoped ? j->want : j->hash);
        take(j);
        free(j);
        bool good = module_of(hash) != NULL;
        // A dropped file also wakes boxes that a desk file left waiting while it was read.
        if (hoped || good) answer_hopes(hash, good);
    }
    uint8_t text[700];
    for (uint64_t n; (n = mtc_guest_next(app, text, sizeof text - 1)) && n < sizeof text;) {
        text[n] = 0;
        errand((char *)text);
    }
    if (!started) return;
    send_waiting();
    // Copies for the sound that the audio thread has let go of.
    unsigned from = atomic_load_explicit(&retired_out, memory_order_relaxed);
    for (unsigned end = atomic_load_explicit(&retired_in, memory_order_acquire); from != end; from++) {
        Box *b = retired[from % QUEUE];
        copy_free(b->voice);
        free(b);
    }
    atomic_store_explicit(&retired_out, from, memory_order_release);
    // Copies that the audio thread has stopped.
    for (int i = 0; i < count; i++) {
        Box *b = boxes[i];
        if (!atomic_load(&b->fallen)) continue;
        char words[96];
        snprintf(words, sizeof words, "%s", b->voice->dead ?: BROKEN);
        dismiss(b->serial, words);
        i = -1;
    }
    // Each guest is asked for its picture, 30 times a second at most.
    if (now - drawn < 1.0 / 30 && now >= drawn) return;
    drawn = now;
    for (int i = 0; i < count; i++) {
        Box *b = boxes[i];
        float knobs[KNOBS], lamps[LAMPS];
        for (int k = 0; k < KNOBS; k++) knobs[k] = atomic_load_explicit(&b->knobs[k], memory_order_relaxed);
        for (int k = 0; k < LAMPS; k++) {
            float v = atomic_load_explicit(&b->lamps[k], memory_order_relaxed);
            // What isn't a number, or a very large one, is nothing for a picture.
            lamps[k] = v >= -1e6f && v <= 1e6f ? v : 0;
        }
        const uint32_t *pixels = copy_draw(b->face, knobs, lamps, now);
        if (pixels) mtc_guest_picture(app, b->serial, pixels, (size_t)(b->face->shape.w * b->face->shape.h));
        if (b->face->dead) {
            char words[96];
            snprintf(words, sizeof words, "%s", b->face->dead);
            dismiss(b->serial, words);
            i = -1;
        }
    }
}

bool guests_busy(void) {
    pthread_mutex_lock(&lock);
    bool any = busy > 0;
    pthread_mutex_unlock(&lock);
    return any;
}

int guests_alive(void) { return count; }

const char *guests_said(void) { return said; }

// ---- for tests ----

static uint32_t fnv(uint32_t h, const void *bytes, size_t size) {
    for (size_t i = 0; i < size; i++) h = (h ^ ((const uint8_t *)bytes)[i]) * 16777619u;
    return h;
}

// Runs one file alone, with made-up sound, and prints checksums of what it answers: its words, its sound every 500 blocks,
// its picture, and what it keeps. parity/guest.mjs prints the same for the code that runs guests in a browser, and all
// lines must be equal.
int guests_check(const char *path, int blocks) {
    start();
    Job *j = calloc(1, sizeof *j);
    snprintf(j->path, sizeof j->path, "%s", path);
    j->dropped = true;
    check(j);
    if (j->why) { printf("refused: %s\n", j->why); return 1; }
    printf("file %s\nwords %08x, %d by %d, %d knobs, %d pads\n", j->hash, fnv(2166136261u, j->text, j->text_size), j->shape.w, j->shape.h, j->shape.knobs, j->shape.pads);
    Copy *c = copy_new(j->module, 1000, false);
    if (!copy_start(c, 44100, j->shape, true)) { printf("stopped: %s\n", c->dead); return 1; }
    float knobs[KNOBS] = { 0 }, lamps[LAMPS] = { 0 }, sound[FRAMES * 2], top = 0;
    for (int i = 0; i < j->shape.knobs; i++) knobs[i] = j->shape.ends[i][0];
    uint32_t seed = 12345, sum = 2166136261u;
    double all = 0, slowest = 0;
    for (int b = 0; b < blocks; b++) {
        // Two sines and a little noise. The knobs go to other places now and then, and a hand comes by.
        for (int i = 0; i < FRAMES; i++) {
            double t = (b * (double)FRAMES + i) / 44100.0;
            seed = seed * 1664525u + 1013904223u;
            float n = (float)((seed >> 8) / 16777216.0 - 0.5) * 0.1f;
            sound[i * 2] = (float)(0.5 * sin(t * 6.283185307179586 * 220.0)) + n;
            sound[i * 2 + 1] = (float)(0.4 * sin(t * 6.283185307179586 * 331.0)) - n;
        }
        if (b % 700 == 699) for (int i = 0; i < j->shape.knobs; i++) {
            seed = seed * 1664525u + 1013904223u;
            // In two steps, so that the compiler doesn't join them into one with another last bit than the browser has.
            float above = (j->shape.ends[i][2] - j->shape.ends[i][1]) * (float)((seed >> 8) / 16777216.0);
            knobs[i] = j->shape.ends[i][1] + above;
        }
        if (b % 1900 == 1899 && j->shape.pads) { copy_hand(c, (int32_t[]){ b / 1900 % j->shape.pads, 3, 3, 0 }); copy_hand(c, (int32_t[]){ b / 1900 % j->shape.pads, 3, 3, 2 }); }
        double began = now_ms();
        if (!copy_sound(c, knobs, sound, lamps)) { printf("stopped in block %d: %s\n", b, c->dead); return 1; }
        double took = now_ms() - began;
        all += took;
        if (b > 100 && took > slowest) slowest = took;
        sum = fnv(sum, sound, sizeof sound);
        for (int i = 0; i < FRAMES * 2; i++) if (fabsf(sound[i]) > top) top = fabsf(sound[i]);
        if (b % 500 == 499) printf("block %d sound %08x lamps %08x loudest %08x\n", b + 1, sum, fnv(2166136261u, lamps, sizeof lamps), fnv(2166136261u, &top, sizeof top));
    }
    size_t size = (size_t)(j->shape.w * j->shape.h) * 4;
    for (int i = 0; i < 6; i++) {
        float shown[LAMPS] = { i * 0.19f };
        if (i == 3 && j->shape.pads) copy_hand(c, (int32_t[]){ 0, 2, 2, 0 });
        if (i == 5 && j->shape.pads) copy_hand(c, (int32_t[]){ 0, 2, 2, 2 });
        const uint32_t *pixels = copy_draw(c, knobs, shown, 1.25 + i * 0.41);
        if (pixels) printf("picture %d %08x\n", i, fnv(2166136261u, pixels, size)); else printf("picture %d %s\n", i, c->dead ?: "the same");
    }
    uint8_t kept[STATE];
    size_t n = 0;
    if (!copy_save(c, kept, &n)) { printf("stopped: %s\n", c->dead); return 1; }
    printf("keeps %zu bytes %08x\n", n, fnv(2166136261u, kept, n));
    fprintf(stderr, "one block %.3f microseconds, slowest %.1f\n", all / blocks * 1000, slowest * 1000);
    return 0;
}

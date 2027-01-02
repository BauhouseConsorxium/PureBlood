// A guest device for PureBlood in C: what the host calls, and tools for sound and pictures. It needs no C library.
// Include it in device.c, write the six functions that PB_DEVICE needs, and end that file with PB_DEVICE.
// Its interface has the version 1, as docs/guest-devices.md describes it. This file stays as it is.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define PB_FRAMES 64
#define PB_TAU 6.283185307179586
enum { PB_DOWN, PB_MOVE, PB_UP };

// ---- memory ----

extern uint8_t __heap_base;

// Room that is never given back, filled with 0. Ask for it in your `start` function, and not while sound is made.
// Answers 0 if there is none. A device may have 16 MiB in all.
static void *pb_room(uint32_t size, uint32_t align) {
    static uint32_t next;
    if (!next) next = (uint32_t)(uintptr_t)&__heap_base;
    if (align < 16) align = 16;
    if (align & (align - 1) || size > 16u << 20 || align > 65536) return 0;
    uint32_t at = (next + align - 1) & ~(align - 1), end = at + size, have = (uint32_t)__builtin_wasm_memory_size(0) << 16;
    if (end > 16u << 20) return 0;
    if (end > have && __builtin_wasm_memory_grow(0, (end - have + 65535) >> 16) == (unsigned long)-1) return 0;
    next = end;
    return (void *)(uintptr_t)at;
}

// ---- mathematics ----

static inline double pb_clamp(double x, double low, double high) { return x > low ? x < high ? x : high : low; }
static inline double pb_abs(double x) { return __builtin_fabs(x); }
static inline double pb_floor(double x) { return __builtin_floor(x); }
static inline double pb_sqrt(double x) { return __builtin_sqrt(x); }

static double pb_sin(double x) {
    x -= pb_floor(x / PB_TAU + 0.5) * PB_TAU;
    if (x > PB_TAU / 4) x = PB_TAU / 2 - x;
    if (x < -PB_TAU / 4) x = -PB_TAU / 2 - x;
    double q = x * x;
    return x * (1 - q / 6 * (1 - q / 20 * (1 - q / 42 * (1 - q / 72 * (1 - q / 110 * (1 - q / 156 * (1 - q / 210)))))));
}
static inline double pb_cos(double x) { return pb_sin(x + PB_TAU / 4); }

// e to the power of x.
static double pb_exp(double x) {
    if (!(x > -700)) return 0;
    if (x > 700) x = 700;
    double whole = pb_floor(x / 0.6931471805599453 + 0.5), r = x - whole * 0.6931471805599453, sum = 1;
    for (int i = 13; i > 0; i--) sum = 1 + sum * r / i;
    union { uint64_t bits; double value; } two = { (uint64_t)((int64_t)whole + 1023) << 52 };
    return sum * two.value;
}
// The natural logarithm of a number above 0.
static double pb_ln(double x) {
    union { double value; uint64_t bits; } u = { x };
    if (!(x > 1e-300)) return -690;
    int64_t power = (int64_t)(u.bits >> 52) - 1023;
    u.bits = (u.bits & 0xfffffffffffffull) | 0x3ff0000000000000ull;
    if (u.value > 1.4142135623730951) { u.value /= 2; power++; }
    double t = (u.value - 1) / (u.value + 1), q = t * t, sum = 0;
    for (int i = 21; i > 0; i -= 2) sum = sum * q + 1.0 / i;
    return 2 * t * sum + (double)power * 0.6931471805599453;
}
static inline double pb_pow(double x, double y) { return x > 0 ? pb_exp(y * pb_ln(x)) : 0; }

// ---- tools for the sound ----

// From `low` to `high` while v goes from 0 to 1, with equal steps sounding equal. For pitches, cutoffs and times.
static inline double pb_curve(double low, double high, double v) { return low * pb_pow(high / low, v); }
// A soft ceiling: quiet sound passes, and nothing gets louder than 1.
static inline double pb_soft_clip(double x) { return x / (1 + pb_abs(x)); }

// A number that follows another one a little slowly, so that nothing clicks. Call pb_glide once for each sample.
typedef struct { double value, speed; } pb_Glide;
static inline pb_Glide pb_glide_new(double value, double seconds, double rate) { return (pb_Glide){ value, 1 - pb_exp(-1 / (seconds * rate)) }; }
static inline double pb_glide(pb_Glide *g, double target) { return g->value += (target - g->value) * g->speed; }

// Random numbers from -1 to 1, the same in every run. Start with any seed.
static inline double pb_dice(uint32_t *seed) { *seed = *seed * 1664525u + 1013904223u; return (*seed >> 8) / 8388608.0 - 1; }

// ---- tools for the picture ----

enum { PB_INK = 0xff15101a, PB_WHITE = 0xfffff7e6, PB_CREAM = 0xffe8e2d0, PB_RED = 0xffd9483b, PB_ORANGE = 0xfff0852d, PB_GOLD = 0xfff5c04a,
       PB_STEEL0 = 0xff4d5160, PB_STEEL1 = 0xff7c8294, PB_STEEL2 = 0xffaab0bd, PB_STEEL3 = 0xffd8dce0 };

// Colours are 0xAARRGGBB. Where a dot is 0 the case has a hole, and the desk shows. What is drawn beyond the edges is left out.
typedef struct { uint32_t *dots; int w, h; } pb_Canvas;
static inline void pb_dot(pb_Canvas p, int x, int y, uint32_t color) { if (x >= 0 && y >= 0 && x < p.w && y < p.h) p.dots[y * p.w + x] = color; }
static void pb_box(pb_Canvas p, int x, int y, int w, int h, uint32_t color) { for (int j = y; j < y + h; j++) for (int i = x; i < x + w; i++) pb_dot(p, i, j, color); }
// A rectangle without its four corners.
static void pb_soft(pb_Canvas p, int x, int y, int w, int h, uint32_t color) { pb_box(p, x + 1, y, w - 2, h, color); pb_box(p, x, y + 1, w, h - 2, color); }
static void pb_disc(pb_Canvas p, int x, int y, int r, uint32_t color) {
    for (int j = -r; j <= r; j++) { int half = (int)pb_sqrt((r + 0.4) * (r + 0.4) - j * j); pb_box(p, x - half, y + j, half * 2 + 1, 1, color); }
}
static void pb_line(pb_Canvas p, int x0, int y0, int x1, int y1, uint32_t color) {
    int across = x1 > x0 ? x1 - x0 : x0 - x1, down = y1 > y0 ? y1 - y0 : y0 - y1, steps = across > down ? across : down;
    for (int i = 0; i <= steps; i++) { double t = steps ? (double)i / steps : 0; pb_dot(p, x0 + (int)pb_floor((x1 - x0) * t + 0.5), y0 + (int)pb_floor((y1 - y0) * t + 0.5), color); }
}
// Mixes a colour in with a pattern of dots: `from` at the upper edge and `to` at the lower one, each 0 to 1.
static void pb_dither(pb_Canvas p, int x, int y, int w, int h, uint32_t color, double from, double to) {
    static const uint8_t bayer[16] = { 1, 17, 5, 21, 25, 9, 29, 13, 7, 23, 3, 19, 31, 15, 27, 11 };
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) if ((from + (to - from) * j / h) * 32 > bayer[((y + j) & 3) * 4 + ((x + i) & 3)]) pb_dot(p, x + i, y + j, color);
}
// A colour between two others.
static uint32_t pb_mix(uint32_t a, uint32_t b, double v) {
    uint32_t c = 0xff;
    v = pb_clamp(v, 0, 1);
    for (int shift = 16; shift >= 0; shift -= 8) { double from = a >> shift & 255, to = b >> shift & 255; c = c << 8 | (uint32_t)(from + (to - from) * v); }
    return c;
}

// ---- what the host calls ----

#define PB_EXPORT(name) __attribute__((export_name(name)))

// Type is the struct with everything that the device remembers, W and H are the size of the case, and SAYS is the text about it.
// It calls:
//   bool start(Type *d, double rate)                                          false if it can't start
//   void sound(Type *d, const float *knobs, const float *in, float *out, float *lamps)     64 frames, left and right in turn
//   bool draw(Type *d, const float *knobs, const float *lamps, double time, pb_Canvas p)  false if nothing has changed
//   void hand(Type *d, int part, int x, int y, int phase)                     PB_DOWN, PB_MOVE or PB_UP on a pad
//   int save(Type *d, uint8_t *memory)                                        how many bytes it wrote, 256 at most
//   void load(Type *d, const uint8_t *memory, int size)                       0 bytes is how it leaves the factory
#define PB_DEVICE(Type, W, H, SAYS) \
    PB_EXPORT("pbd_alloc") uint32_t pb_alloc(uint32_t size, uint32_t align) { return (uint32_t)(uintptr_t)pb_room(size, align); } \
    PB_EXPORT("pbd_version") uint32_t pb_version(void) { return 1; } \
    PB_EXPORT("pbd_describe") uint32_t pb_describe(uint8_t *text, uint32_t room) { \
        if (room < sizeof(SAYS) - 1) return 0; \
        for (uint32_t i = 0; i < sizeof(SAYS) - 1; i++) text[i] = (uint8_t)(SAYS)[i]; \
        return sizeof(SAYS) - 1; } \
    PB_EXPORT("pbd_new") uint64_t pb_new(float rate) { \
        if (!(rate >= 8000 && rate <= 192000)) return 0; \
        Type *d = pb_room(sizeof *d, 16); \
        return d && start(d, rate) ? (uint64_t)(uintptr_t)d : 0; } \
    PB_EXPORT("pbd_sound") void pb_sound(uint64_t d, const float *knobs, uint32_t count, const float *in, uint32_t in_size, float *out, uint32_t out_size, float *lamps, uint32_t lamps_size) { \
        (void)count; if (in_size >= PB_FRAMES * 2 && out_size >= PB_FRAMES * 2 && lamps_size >= 8) sound((Type *)(uintptr_t)d, knobs, in, out, lamps); } \
    PB_EXPORT("pbd_draw") uint32_t pb_draw(uint64_t d, const float *knobs, uint32_t count, const float *lamps, uint32_t lamps_size, double time, uint32_t *pixels, uint32_t size) { \
        (void)count; return size >= (W) * (H) && lamps_size >= 8 && draw((Type *)(uintptr_t)d, knobs, lamps, time, (pb_Canvas){ pixels, W, H }); } \
    PB_EXPORT("pbd_hand") void pb_hand(uint64_t d, uint32_t part, int32_t x, int32_t y, uint32_t phase) { hand((Type *)(uintptr_t)d, (int)part, x, y, (int)phase); } \
    PB_EXPORT("pbd_save") uint32_t pb_save(uint64_t d, uint8_t *memory, uint32_t room) { return room >= 256 ? (uint32_t)save((Type *)(uintptr_t)d, memory) : 0; } \
    PB_EXPORT("pbd_load") void pb_load(uint64_t d, const uint8_t *memory, uint32_t size) { load((Type *)(uintptr_t)d, memory, (int)size); }

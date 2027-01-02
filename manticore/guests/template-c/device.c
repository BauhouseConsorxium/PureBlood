// A guest device to start from, in C: PLATES has four metal plates that ring when a hand taps them, and that the sound in the IN
// jack shakes. Everything here is yours to change. pureblood.h beside it talks to the host, and stays as it is.
#include "pureblood.h"

enum { W = 120, H = 100, PLATES = 4, PARTS = 3 };

// What the host has to know: the case, the knobs, the parts for the hand, the jacks, and the words that the host writes on it.
// The size comes first, and the order of the knobs and pads is their number in the code. docs/guest-devices.md has every line.
#define SAYS \
    "name PLATES\n" \
    "size 120 100\n" \
    "knob TUNE 30 18 0 -12 12\n" \
    "knob RING 60 18 0.5 0 1\n" \
    "knob VOL 90 18 0.6 0 1\n" \
    "pad 10 42 22 38 Tap it. Near the edge it sounds brighter\n" \
    "pad 36 42 22 38 Tap it. Near the edge it sounds brighter\n" \
    "pad 62 42 22 38 Tap it. Near the edge it sounds brighter\n" \
    "pad 88 42 22 38 Tap it. Near the edge it sounds brighter\n" \
    "in 6 90\n" \
    "out 113 90\n" \
    "text 31 29 e8e2d0 TUNE\n" \
    "text 61 29 e8e2d0 RING\n" \
    "text 91 29 e8e2d0 VOL\n" \
    "text 60 88 e8e2d0 PLATES\n" \
    "about Four metal plates on a board. Tap them, or send sound into the IN jack and they ring along. TUNE bends all of them, and RING is how long they sound.\n"
enum { TUNE, RING, VOL };

// Everything that the device remembers. Each box has two of these: one makes the sound, and the other one draws.
typedef struct {
    double rate;
    // Every plate has a few pitches at once, and each of them swings like a pendulum: where it is now, and where it was.
    double now[PLATES][PARTS], before[PLATES][PARTS];
    // What the hand has put into a plate, for the next sample.
    double knock[PLATES], edge[PLATES];
    double loud[PLATES];
    pb_Glide volume;
    int shown, held;
} Plates;

static const double PITCH[PLATES] = { 293.7, 349.2, 440.0, 523.3 }, PARTIAL[PARTS] = { 1, 2.76, 5.4 };

static bool start(Plates *d, double rate) {
    d->rate = rate;
    d->volume = pb_glide_new(0, 0.01, rate);
    d->shown = d->held = -1;
    return true;
}

// Computes one block: 64 frames in `in` and as many in `out`, left and right in turn. `lamps` are eight numbers for the picture.
static void sound(Plates *d, const float *knobs, const float *in, float *out, float *lamps) {
    double turn[PLATES][PARTS], keep[PARTS], seconds = pb_curve(0.15, 4, knobs[RING]), bend = pb_pow(2, knobs[TUNE] / 12.0);
    // High parts fade sooner.
    for (int k = 0; k < PARTS; k++) keep[k] = pb_exp(-PARTIAL[k] * 3 / (seconds * d->rate));
    for (int i = 0; i < PLATES; i++) for (int k = 0; k < PARTS; k++) {
        double pitch = PITCH[i] * PARTIAL[k] * bend;
        // A pitch above half the sample rate can't be made.
        turn[i][k] = pitch < d->rate * 0.45 ? 2 * keep[k] * pb_cos(PB_TAU * pitch / d->rate) : 0;
    }
    for (int n = 0; n < PB_FRAMES; n++) {
        double heard = (in[n * 2] + in[n * 2 + 1]) * 0.002, left = 0, right = 0;
        for (int i = 0; i < PLATES; i++) {
            double sum = 0;
            for (int k = 0; k < PARTS; k++) {
                double push = heard + d->knock[i] * (k ? d->edge[i] : 1 - d->edge[i] * 0.5);
                double next = turn[i][k] ? turn[i][k] * d->now[i][k] - keep[k] * keep[k] * d->before[i][k] + push : 0;
                // Numbers near nothing are slow for the processor, and one that is none must not stay here.
                if (!(pb_abs(next) < 1000)) next = 0;
                if (pb_abs(next) < 1e-12) next = 0;
                d->before[i][k] = d->now[i][k];
                sum += d->now[i][k] = next;
            }
            d->knock[i] = 0;
            d->loud[i] = pb_abs(sum) > d->loud[i] ? pb_abs(sum) : d->loud[i] * 0.9995;
            left += sum * (1 - i * 0.2);
            right += sum * (0.4 + i * 0.2);
        }
        double volume = pb_glide(&d->volume, knobs[VOL]);
        out[n * 2] = (float)(pb_soft_clip(left) * volume);
        out[n * 2 + 1] = (float)(pb_soft_clip(right) * volume);
    }
    for (int i = 0; i < PLATES; i++) lamps[i] = (float)d->loud[i];
}

// Draws the whole case. Answers false if it is the same as the last one, which saves the most time. The host draws the knobs, the
// jacks and the words over it.
static bool draw(Plates *d, const float *knobs, const float *lamps, double time, pb_Canvas p) {
    (void)knobs;
    int now = d->held + 1, swing[PLATES], step = (int)(time * 15) & 1;
    for (int i = 0; i < PLATES; i++) {
        swing[i] = (int)(pb_clamp(lamps[i], 0, 1) * 3 + 0.9);
        now = now * 8 + swing[i] * 2 + (swing[i] ? step : 0);
    }
    if (now == d->shown) return false;
    d->shown = now;
    for (int i = 0; i < W * H; i++) p.dots[i] = 0;
    // A wooden board with holes at its ends.
    pb_soft(p, 0, 0, W, H, PB_INK);
    pb_soft(p, 1, 1, W - 2, H - 2, 0xff6b4226);
    for (int y = 4; y < H - 3; y += 5) pb_box(p, 2, y, W - 4, 1, 0xff5a3620);
    pb_dither(p, 2, 2, W - 4, 40, 0xff8a5a34, 0.6, 0);
    pb_box(p, 2, 1, W - 4, 1, 0xffb07a48);
    for (int i = 0; i < PLATES; i++) {
        int x = 10 + i * 26, y = 42, move = swing[i] ? (step ? 1 : -1) * (swing[i] > 2 ? 1 : 0) : 0;
        pb_soft(p, x + 2, y + 3, 22, 38, PB_INK);
        uint32_t metal = pb_mix(0xff8d8f9c, 0xffffe2a0, swing[i] / 3.0);
        pb_soft(p, x + move, y, 22, 38, PB_INK);
        pb_soft(p, x + 1 + move, y + 1, 20, 36, metal);
        pb_dither(p, x + 2 + move, y + 2, 18, 34, PB_STEEL0, 0, 0.55);
        pb_box(p, x + 3 + move, y + 1, 16, 1, PB_WHITE);
        // The screws that hold it.
        pb_disc(p, x + 11, y + 5, 1, PB_INK);
        pb_disc(p, x + 11, y + 32, 1, PB_INK);
        if (d->held == i) pb_disc(p, x + 11, y + 18, 3, PB_RED);
    }
    return true;
}

// A hand on the pad number `part`. The place counts from the corner of the case, and can be outside of it.
static void hand(Plates *d, int part, int x, int y, int phase) {
    if (part < 0 || part >= PLATES) return;
    if (phase == PB_DOWN) {
        double from_middle = pb_clamp(pb_abs(y - 61.0) / 19, 0, 1);
        (void)x;
        d->knock[part] += 0.06;
        d->edge[part] = from_middle;
        d->held = part;
    }
    if (phase == PB_UP) d->held = -1;
}

// What the device keeps besides its knobs, 256 bytes at most. These plates keep nothing.
static int save(Plates *d, uint8_t *memory) { (void)d; (void)memory; return 0; }
// Goes back to what was kept. These bytes can be broken or from an older version. 0 bytes is how it leaves the factory.
static void load(Plates *d, const uint8_t *memory, int size) { (void)memory; (void)size; d->held = -1; }

PB_DEVICE(Plates, W, H, SAYS)

// Shows and plays one box without a window or an audio device. device.py builds and runs it.
// It is the Mac host itself with another `main`, so the sound and the pictures are those of the app.
//   look DESK OUT X Y W H SCALE SECONDS [ACTION ...]
// X Y W H is the part of the window with the box, and places in actions count from X Y. ACTION is one of
//   wait:SECONDS  click:U,V  hold:U,V,SECONDS  drag:U,V,U2,V2,SECONDS  key:LETTER,SECONDS
//   wheel:X,Y,STEPS, whose place counts from the corner of the window
// It writes OUT/desk.png, OUT/box.png with one picture for the start and one in the middle of each action, OUT/about.png, OUT/how.png,
// OUT/inside.png and OUT/sound.raw (two channels of 32 bit floats), and prints when each action began and how long the work took.
#define main host_main
#include "host.m"
#undef main

enum { W = DESK_W, H = DESK_H, FRAMES = 12 };
static uint32_t px[W * H], *strip;
static int at_x, at_y, box_w, box_h, shots;
static FILE *sound_file;
static double now = 100, slowest, all_sound, all_draw;
static long blocks, draws;

static void go(double seconds) {
    static double owed;
    float out[BLOCK * 2];
    for (double end = now + seconds; now < end - 1e-9; now += 1.0 / 60) {
        mtc_step(app, now);
        pump();
        // Recordings are read on another thread, and come back through the main queue.
        read_bank();
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0, true);
        for (owed += RATE / 60.0; owed >= BLOCK; owed -= BLOCK) {
            double from = CACurrentMediaTime();
            run_block(out);
            double ms = (CACurrentMediaTime() - from) * 1000;
            all_sound += ms; blocks++;
            if (ms > slowest) slowest = ms;
            if (sound_file) fwrite(out, sizeof out, 1, sound_file);
        }
        double from = CACurrentMediaTime();
        mtc_draw(app, W, H, W, px, W * H);
        all_draw += (CACurrentMediaTime() - from) * 1000; draws++;
    }
}

static void take(void) {
    if (shots == FRAMES) return;
    for (int y = 0; y < box_h; y++) for (int x = 0; x < box_w; x++) {
        int from_x = at_x + x, from_y = at_y + y;
        strip[y * box_w * FRAMES + shots * box_w + x] = from_x >= 0 && from_y >= 0 && from_x < W && from_y < H ? px[from_y * W + from_x] : 0;
    }
    shots++;
}

static void act(const char *what) {
    double v[5] = {0};
    const char *rest = strchr(what, ':');
    if (!rest) { fprintf(stderr, "no such action: %s\n", what); exit(2); }
    rest++;
    printf("action %ld %s\n", blocks * BLOCK, what);
    if (!strncmp(what, "key:", 4)) {
        double s = strchr(rest, ',') ? atof(strchr(rest, ',') + 1) : 0.3;
        mtc_key(app, (uint8_t)*rest, true); go(s / 2); take(); go(s / 2); mtc_key(app, (uint8_t)*rest, false);
        return;
    }
    sscanf(rest, "%lf,%lf,%lf,%lf,%lf", v, v + 1, v + 2, v + 3, v + 4);
    double x = at_x + v[0], y = at_y + v[1];
    if (!strncmp(what, "wait:", 5)) { go(v[0] / 2); take(); go(v[0] / 2); }
    else if (!strncmp(what, "click:", 6)) { mtc_mouse(app, 0, x, y); go(0.05); mtc_mouse(app, 4, 0, 0); go(0.05); take(); }
    else if (!strncmp(what, "hold:", 5)) { mtc_mouse(app, 0, x, y); go(v[2] / 2); take(); go(v[2] / 2); mtc_mouse(app, 4, 0, 0); }
    else if (!strncmp(what, "wheel:", 6)) { for (int i = 0; i < fabs(v[2]); i++) { mtc_wheel(app, v[0], v[1], v[2] < 0 ? -1 : 1); go(1.0 / 60); } go(0.5); take(); }
    else if (!strncmp(what, "drag:", 5)) {
        int n = MAX(2, (int)(v[4] * 60));
        mtc_mouse(app, 0, x, y);
        for (int i = 1; i <= n; i++) { mtc_mouse(app, 2, x + (v[2] - v[0]) * i / n, y + (v[3] - v[1]) * i / n); go(1.0 / 60); if (i == n / 2) take(); }
        mtc_mouse(app, 4, 0, 0);
    } else { fprintf(stderr, "no such action: %s\n", what); exit(2); }
}

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc < 9) { fprintf(stderr, "use device.py look\n"); return 2; }
        mach_timebase_info_data_t t;
        mach_timebase_info(&t);
        ns_per_tick = (double)t.numer / t.denom;
        app = mtc_new();
        sound = mtc_sound_new(RATE);
        if (!app || !sound) { fprintf(stderr, "the sound engine doesn't start\n"); return 1; }
        NSData *desk = [NSData dataWithContentsOfFile:@(argv[1])];
        NSString *out = @(argv[2]);
        at_x = atoi(argv[3]); at_y = atoi(argv[4]); box_w = atoi(argv[5]); box_h = atoi(argv[6]);
        int scale = atoi(argv[7]);
        strip = calloc(box_w * box_h * FRAMES, 4);
        mtc_step(app, now);
        mtc_draw(app, W, H, W, px, W * H);
        begin();
        if (!mtc_load_patch(app, (uint8_t *)"LOOK", 4, (uint8_t *)desk.bytes, desk.length)) { fprintf(stderr, "the app refuses the desk file\n"); return 1; }
        // The old boxes fade out, and new ones settle.
        go(1);
        slowest = all_sound = all_draw = 0; blocks = draws = 0;
        sound_file = fopen([out stringByAppendingPathComponent:@"sound.raw"].UTF8String, "wb");
        go(atof(argv[8]));
        take();
        for (int i = 9; i < argc; i++) act(argv[i]);
        printf("end %ld\ncost %.4f %.4f %.4f\n", blocks * BLOCK, all_sound / MAX(1, blocks), slowest, all_draw / MAX(1, draws));
        fclose(sound_file);
        sound_file = NULL;
        NSString *(^file)(NSString *) = ^(NSString *name) { return [out stringByAppendingPathComponent:name]; };
        save(file(@"desk.png").UTF8String, px, W, H, 2);
        // In rows, so that the picture doesn't get wider than one can look at.
        int across = MAX(1, MIN(shots, 1800 / (box_w * scale))), down = (shots + across - 1) / across;
        uint32_t *all = calloc(box_w * across * box_h * down, 4);
        for (int i = 0; i < shots; i++) for (int y = 0; y < box_h; y++)
            memcpy(all + ((i / across * box_h + y) * across + i % across) * box_w, strip + (y * FRAMES + i) * box_w, box_w * 4);
        save(file(@"box.png").UTF8String, all, box_w * across, box_h * down, scale);
        // The three pages, as a player opens them: I over the box, and then the tabs.
        mtc_mouse(app, 2, at_x + box_w / 2, at_y + box_h / 2);
        mtc_key(app, 'I', true); go(0.1);
        save(file(@"about.png").UTF8String, px, W, H, 2);
        mtc_mouse(app, 0, 468, 10); mtc_mouse(app, 4, 0, 0); go(0.1);
        save(file(@"how.png").UTF8String, px, W, H, 2);
        mtc_mouse(app, 0, 535, 10); mtc_mouse(app, 4, 0, 0); go(0.1);
        save(file(@"inside.png").UTF8String, px, W, H, 2);
        return 0;
    }
}

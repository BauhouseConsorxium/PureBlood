// The window, the files and the audio devices on Linux, as mac/host.m has them for the Mac. Blood draws the pixels and computes the samples.
// SDL2 opens the window and the audio devices, ffmpeg reads sounds and photos, and zenity asks for files.
//   PureBlood                      opens the window
//   PureBlood --run SECONDS        starts the sound at once, closes by itself and prints how it went.
//                                  A text after that switches the NEO on and types into its editor,
//                                  and a sound file after that goes through the loop cutter to a tape
//   PureBlood --shot FILE SECONDS  makes a PNG without a window or an audio device; 0 is the first screen
//                                  X Y X2 Y2 after that drag the mouse there and hold it. With a fifth number, let go and wait so long.
//                                  A text after that goes to the formula editor
//   PureBlood --sheet FILE X Y [X2 Y2]   makes a PNG of the schematic of the box at X Y, after a click at X2 Y2
//   PureBlood --cut FILE PNG [OUT]  reads a sound file and makes a PNG of the loop cutter. With OUT, keeps the WAV, puts the loop on the first
//                                  tape and writes 12 seconds of what comes out of its patch as a WAV
//   PureBlood --bench              times the drawing and the sound
//   PureBlood --guest PNG SECONDS FILE [DESK [OUT]]   drops a guest device, loads a desk file, plays so long without a window
//                                  or an audio device, prints checksums of the sound and makes a PNG. OUT gets the desk as a file.
//                                  - stands for no FILE or no DESK
//   PureBlood --guest-check FILE [BLOCKS]   runs a guest device alone and prints checksums, as parity/guest.mjs does
// Guest devices are kept in Music/Manticore/Guests, or in the folder that PUREBLOOD_GUESTS names.
#define _GNU_SOURCE
#include <SDL.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <iconv.h>
#include <locale.h>
#include <math.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <spawn.h>
#include <stdatomic.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef __SSE2__
#include <pmmintrin.h>
#endif
#include "manticore.h"
#include "../native/guest.h"

#define RATE 44100
#define BLOCK 64
#define DESK_W 640
#define DESK_H 400
#undef MIN
#undef MAX
#define MIN(a, b) ({ __typeof__(a) a_ = (a); __typeof__(b) b_ = (b); a_ < b_ ? a_ : b_; })
#define MAX(a, b) ({ __typeof__(a) a_ = (a); __typeof__(b) b_ = (b); a_ > b_ ? a_ : b_; })

static double seconds(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

// ---- queues between the main thread and the audio threads: one writer and one reader each ----

typedef struct { char name[24]; uint32_t size; float value; } Message;
#define MESSAGES 2048
#define LOG 16384
#define MIC 16384
static Message messages[MESSAGES];
static char log_bytes[LOG];
static float mic[MIC];
static atomic_uint messages_in, messages_out, log_in, log_out, mic_in, mic_out;

static uint64_t app, sound;
static atomic_long frames, failed, late;
static _Atomic float peak, worst_load;

// The sound of the last file, for listening to a loop before it goes on a tape. The main thread replaces it.
typedef struct Clip { float *samples; uint64_t size; double retired; struct Clip *next; } Clip;
static _Atomic(Clip *) clip;
static atomic_ullong loop_start, loop_end, loop_at;
static atomic_ullong loop_start_count;
static atomic_bool loop_on, loop_once;

// A loop on its way to a tape. The main thread fills it in while `size` is 0, and the audio thread sets that again at the end.
static struct { float *samples; uint64_t serial, at; atomic_ullong size; atomic_bool done; } load;
#define PIECE 8192
// Loads from this number on are sounds of the bank, as in bank.blood.
#define BANKED 1000000000
// See SETTLE in host.blood.
#define SETTLE 40

// Pictures of consoles on their way to the main thread. If nobody fetches them, they are dropped.
#define PICTURE (256 * 240)
#define PICTURES 4
static struct { uint64_t serial; uint8_t colors[PICTURE]; } pictures[PICTURES];
static atomic_uint pictures_in, pictures_out;
// ---- sound ----

// Mixes the sound of the cutter in, and turns the desk down meanwhile. A loop goes round, and a sound for the bank plays once.
static void play_clip(float *out) {
    static float loud;
    static uint64_t at, started;
    static bool over;
    Clip *c = atomic_load(&clip);
    bool on = atomic_load(&loop_on) && c;
    uint64_t count = atomic_load(&loop_start_count);
    if (count != started) { started = count; over = false; at = 0; }
    on = on && !over;
    if (!on && loud == 0) { at = 0; return; }
    bool once = atomic_load(&loop_once);
    uint64_t start = atomic_load(&loop_start), end = atomic_load(&loop_end);
    if (!c || end > c->size || end <= start) { loud = 0; return; }
    if (loud == 0 || at < start || at >= end) at = start;
    for (int i = 0; i < BLOCK; i++) {
        // A sound that plays once keeps its sharp beginning.
        loud += on ? (loud < 1 ? 1 / (once ? 16.0f : 256.0f) : 0) : -1 / 256.0f;
        if (loud < 0) loud = 0;
        float s = c->samples[at];
        // The same soft seam as on the tape.
        uint64_t left = end - at;
        if (left <= 256) { float k = (257 - left) / 256.0f; s = once ? s * (1 - k) : s * s * (1 - k) + (start >= left ? c->samples[start - left] : 0) * k; }
        for (int k = 0; k < 2; k++) out[i * 2 + k] = out[i * 2 + k] * (1 - loud) + s * 0.6f * loud;
        if (++at >= end) {
            if (once) { over = true; loud = 0; break; }
            at = start;
        }
    }
    atomic_store(&loop_at, at);
}

static void run_block(float *out) {
    // Look at the loop before the messages: the patch that it needs is among those then.
    uint64_t loading = atomic_load(&load.done) ? 0 : atomic_load(&load.size);
    unsigned at = atomic_load_explicit(&messages_out, memory_order_relaxed), end = atomic_load_explicit(&messages_in, memory_order_acquire);
    for (; at != end; at++) {
        Message *m = &messages[at % MESSAGES];
        mtc_sound_set(sound, (uint8_t *)m->name, m->size, m->value);
    }
    atomic_store_explicit(&messages_out, at, memory_order_release);

    float in[BLOCK] = {0};
    unsigned from = atomic_load_explicit(&mic_out, memory_order_relaxed), ready = atomic_load_explicit(&mic_in, memory_order_acquire) - from;
    // The two devices have their own clocks. Skip ahead if the microphone gets far in front.
    if (ready > 4096) { from += ready - 1024; ready = 1024; }
    if (ready >= BLOCK) { for (int i = 0; i < BLOCK; i++) in[i] = mic[(from + i) % MIC]; from += BLOCK; }
    atomic_store_explicit(&mic_out, from, memory_order_release);

    static int settled;
    if (!loading) settled = 0;
    // Only a tape has to settle first. A sound of the bank can come at once.
    else if (++settled > SETTLE || load.serial >= BANKED) {
        uint64_t n = MIN(PIECE, loading - load.at);
        if (mtc_sound_fill(sound, load.serial, loading, load.at, load.samples + load.at, n)) load.at += n;
        // The box is gone, or never came.
        else if (load.at || settled > SETTLE + 2000) load.at = loading;
        if (load.at >= loading) atomic_store(&load.done, true);
    }
    guests_play(sound);
    if (!mtc_sound_tick(sound, in, BLOCK, out, BLOCK * 2)) { memset(out, 0, BLOCK * 2 * sizeof *out); failed++; }
    play_clip(out);
    mtc_sound_finish(sound, out, BLOCK * 2);

    unsigned slot = atomic_load_explicit(&pictures_in, memory_order_relaxed);
    if (slot - atomic_load_explicit(&pictures_out, memory_order_acquire) < PICTURES) {
        uint64_t serial = mtc_sound_picture(sound, pictures[slot % PICTURES].colors, PICTURE);
        if (serial) { pictures[slot % PICTURES].serial = serial; atomic_store_explicit(&pictures_in, slot + 1, memory_order_release); }
    }

    static int count;
    if (++count % 12) return;
    char text[1024];
    size_t n = mtc_sound_log(sound, (uint8_t *)text, sizeof text);
    unsigned to = atomic_load_explicit(&log_in, memory_order_relaxed);
    if (to - atomic_load_explicit(&log_out, memory_order_acquire) + n > LOG) return; // nobody reads: drop it
    for (size_t i = 0; i < n; i++) log_bytes[(to + i) % LOG] = text[i];
    atomic_store_explicit(&log_in, to + (unsigned)n, memory_order_release);
}
static void render(void *ctx, Uint8 *bytes, int size) {
    static float block[BLOCK * 2];
    static int used = BLOCK;
#ifdef __SSE2__
    // Fading echoes end in numbers so small that this processor becomes slow with them.
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
#endif
    double start = seconds();
    float *out = (float *)bytes, top = peak;
    int count = size / (2 * (int)sizeof(float));
    for (int i = 0; i < count; i++, used++) {
        if (used == BLOCK) { run_block(block); used = 0; }
        for (int c = 0; c < 2; c++) { float s = out[i * 2 + c] = block[used * 2 + c]; if (fabsf(s) > top) top = fabsf(s); }
    }
    float load = (float)((seconds() - start) * RATE / count);
    peak = top;
    if (load > worst_load) worst_load = load;
    if (load > 1) late++;
    frames += count;
}

static SDL_AudioDeviceID speakers, microphone;

static bool start_output(void) {
    SDL_AudioSpec want = { .freq = RATE, .format = AUDIO_F32SYS, .channels = 2, .samples = 512, .callback = render };
    speakers = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0);
    if (speakers) SDL_PauseAudioDevice(speakers, 0);
    return speakers != 0;
}

static void heard(void *ctx, Uint8 *bytes, int size) {
    unsigned to = atomic_load_explicit(&mic_in, memory_order_relaxed), n = (unsigned)size / 4;
    if (to - atomic_load_explicit(&mic_out, memory_order_acquire) + n > MIC) return;
    for (unsigned i = 0; i < n; i++) mic[(to + i) % MIC] = ((float *)bytes)[i];
    atomic_store_explicit(&mic_in, to + n, memory_order_release);
}

static bool start_mic(void) {
    SDL_AudioSpec want = { .freq = RATE, .format = AUDIO_F32SYS, .channels = 1, .samples = 256, .callback = heard };
    microphone = SDL_OpenAudioDevice(NULL, 1, &want, NULL, 0);
    if (microphone) SDL_PauseAudioDevice(microphone, 0);
    return microphone != 0;
}

// Sounds that left the cutter. The audio thread may still read one for a moment.
static Clip *retired;

static void free_retired(void) {
    for (Clip **at = &retired; *at;) {
        Clip *c = *at;
        if (seconds() - c->retired < 1) { at = &c->next; continue; }
        *at = c->next;
        free(c->samples);
        free(c);
    }
}

// ---- between the program and the sound ----

// The time for the pictures of guest devices: the one that the program got last.
static double guest_now;

static void pump(void) {
    static uint8_t text[LOG];
    unsigned at = atomic_load_explicit(&log_out, memory_order_relaxed), size = atomic_load_explicit(&log_in, memory_order_acquire) - at;
    for (unsigned i = 0; i < size; i++) text[i] = log_bytes[(at + i) % LOG];
    atomic_store_explicit(&log_out, at + size, memory_order_release);
    if (size) mtc_read_log(app, text, size);

    unsigned seen = atomic_load_explicit(&pictures_out, memory_order_relaxed);
    for (unsigned end = atomic_load_explicit(&pictures_in, memory_order_acquire); seen != end; seen++) mtc_take_picture(app, pictures[seen % PICTURES].serial, pictures[seen % PICTURES].colors, PICTURE);
    atomic_store_explicit(&pictures_out, seen, memory_order_release);

    unsigned to = atomic_load_explicit(&messages_in, memory_order_relaxed);
    // Twice, because what the guests answer makes new messages.
    for (int round = 0; round < 2; round++) {
        while (to - atomic_load_explicit(&messages_out, memory_order_acquire) < MESSAGES) {
            Message *m = &messages[to % MESSAGES];
            m->size = (uint32_t)mtc_next_message(app, (uint8_t *)m->name, sizeof m->name, &m->value, 1);
            if (!m->size) break;
            // The knobs of a guest are for both of its copies. The sound engine ignores these names.
            guests_knob(m->name, m->size, m->value);
            to++;
            atomic_store_explicit(&messages_in, to, memory_order_release);
        }
        if (!round) guests_step(guest_now);
    }

    if (atomic_load(&load.done)) { free(load.samples); load.samples = NULL; load.at = 0; atomic_store(&load.size, 0); atomic_store(&load.done, false); }
    // Only after all messages, because the patch has to be there first.
    uint64_t loop = mtc_load_size(app);
    if (loop && !load.samples && to - atomic_load(&messages_out) < MESSAGES) {
        load.samples = malloc(loop * sizeof(float));
        load.serial = mtc_take_load(app, load.samples, loop);
        atomic_store(&load.size, loop);
    }

    // Another sound came into the cutter.
    uint64_t whole = mtc_clip_size(app);
    if (whole) {
        Clip *c = calloc(1, sizeof *c);
        c->size = whole;
        c->samples = malloc(whole * sizeof(float));
        mtc_copy_clip(app, c->samples, whole);
        atomic_store(&loop_on, false);
        Clip *old = atomic_exchange(&clip, c);
        // The audio thread may still read the old one for a moment.
        if (old) { old->retired = seconds(); old->next = retired; retired = old; }
    }

    uint64_t range[4] = {0};
    bool on = mtc_preview(app, range, 4);
    if (on) {
        atomic_store(&loop_start, range[0]); atomic_store(&loop_end, range[1]); atomic_store(&loop_once, range[2]);
        // The place of the last time means nothing for this one.
        if (atomic_load(&loop_start_count) != range[3]) atomic_store(&loop_at, range[0]); else mtc_preview_at(app, atomic_load(&loop_at));
        atomic_store(&loop_start_count, range[3]);
    }
    atomic_store(&loop_on, on);
}
// ---- texts, files and other programs ----

typedef struct { char *at; size_t size, room; } Text;

static void add_bytes(Text *t, const void *from, size_t size) {
    if (t->size + size + 1 > t->room) {
        t->room = MAX(t->room * 2, t->size + size + 64);
        t->at = realloc(t->at, t->room);
        if (!t->at) abort();
    }
    if (size) memcpy(t->at + t->size, from, size);
    t->size += size;
    t->at[t->size] = 0;
}
static void add(Text *t, const char *s) { add_bytes(t, s, strlen(s)); }

__attribute__((format(printf, 1, 2)))
static char *print(const char *format, ...) {
    char *out;
    va_list list;
    va_start(list, format);
    if (vasprintf(&out, format, list) < 0) abort();
    va_end(list);
    return out;
}

static const uint8_t *bytes(const char *s) { return (const uint8_t *)s; }

// Plain letters only, because the small font has no others. The caller frees it.
static char *plain(const char *text) {
    size_t left = strlen(text), room = left * 4 + 1;
    char *out = malloc(room), *to = out, *from = (char *)text;
    iconv_t c = iconv_open("ASCII//TRANSLIT", "UTF-8");
    room--;
    if (c == (iconv_t)-1) { for (; *from; from++) if (!(*from & 0x80)) *to++ = *from; *to = 0; return out; }
    while (left && iconv(c, &from, &left, &to, &room) == (size_t)-1) {
        if (errno == E2BIG || !left) break;
        // A byte that is no UTF-8.
        from++; left--;
    }
    iconv_close(c);
    *to = 0;
    return out;
}

static bool is_folder(const char *path) { struct stat s; return !stat(path, &s) && S_ISDIR(s.st_mode); }
static bool exists(const char *path) { return !access(path, F_OK); }

static void make_folder(const char *path) {
    char *p = strdup(path);
    for (char *c = p + 1; *c; c++) if (*c == '/') { *c = 0; mkdir(p, 0755); *c = '/'; }
    mkdir(p, 0755);
    free(p);
}

// The name of a file without its folder and its ending. The caller frees it.
static char *title_of(const char *path) {
    const char *slash = strrchr(path, '/');
    char *name = strdup(slash ? slash + 1 : path), *dot = strrchr(name, '.');
    if (dot && dot != name) *dot = 0;
    return name;
}
static bool ends_with(const char *name, const char *const *endings) {
    const char *dot = strrchr(name, '.');
    for (; dot && *endings; endings++) if (!strcasecmp(dot + 1, *endings)) return true;
    return false;
}

// Reads a whole file, or answers false if it can't or is larger than `most`.
static bool read_bytes(const char *path, size_t most, Text *out) {
    int f = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (f < 0) return false;
    struct stat s;
    char part[65536];
    ssize_t n = -1;
    if (!fstat(f, &s) && S_ISREG(s.st_mode)) while ((n = read(f, part, sizeof part)) > 0 && out->size <= most) add_bytes(out, part, (size_t)n);
    close(f);
    return n >= 0 && out->size <= most;
}

static bool write_all(int f, const char *from, size_t size) {
    while (size) {
        ssize_t n = write(f, from, size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        from += n; size -= (size_t)n;
    }
    return true;
}

// Writes a file that isn't there yet.
static bool write_new(const char *path, const char *from, size_t size) {
    int f = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (f < 0) return false;
    bool good = write_all(f, from, size);
    if (close(f)) good = false;
    if (!good) unlink(path);
    return good;
}

// Puts a file in a folder of ours under a plain name. An older file of that name stays, unless it is the same.
// Answers the name that it got, or NULL. The caller frees it.
static char *keep_file(const char *folder, const char *title, const char *other, const char *ending, const Text *what) {
    char *name = plain(title), *start = name;
    for (char *c = name; *c; c++) if (*c == '/' || *c == ':') *c = '-'; else if (*c < 32) *c = ' ';
    while (*start == '.') start++;
    if (strlen(start) > 180) start[180] = 0;
    make_folder(folder);
    char *got = NULL;
    for (int i = 1; i < 1000 && !got; i++) {
        const char *word = *start ? start : other;
        char *full = i == 1 ? print("%s.%s", word, ending) : print("%s %d.%s", word, i, ending), *path = print("%s/%s", folder, full);
        bool there = exists(path);
        Text old = {0};
        if (there ? read_bytes(path, what->size, &old) && old.size == what->size && !memcmp(old.at, what->at, old.size) : write_new(path, what->at, what->size)) got = strdup(full);
        free(old.at); free(path); free(full);
        if (!there && !got) break;
    }
    free(name);
    return got;
}

// Runs a program and keeps what it prints. Answers its exit code, or -1 if it isn't there.
static int run(const char *const *words, Text *out) {
    int ends[2];
    if (pipe2(ends, O_CLOEXEC)) return -1;
    posix_spawn_file_actions_t files;
    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_addopen(&files, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&files, ends[1], 1);
    posix_spawn_file_actions_addopen(&files, 2, "/dev/null", O_WRONLY, 0);
    pid_t child;
    int e = posix_spawnp(&child, words[0], &files, NULL, (char *const *)words, environ);
    posix_spawn_file_actions_destroy(&files);
    close(ends[1]);
    if (e) { close(ends[0]); return -1; }
    static _Thread_local char part[65536];
    for (ssize_t n; (n = read(ends[0], part, sizeof part)) > 0 || (n < 0 && errno == EINTR);) if (n > 0) add_bytes(out, part, (size_t)n);
    close(ends[0]);
    int status;
    while (waitpid(child, &status, 0) < 0) if (errno != EINTR) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : 255;
}
#define RUN(out, ...) run((const char *const[]){ __VA_ARGS__, NULL }, out)

static char *music, *music_folder, *library_folder, *cartridge_folder, *own_library;

static void find_folders(void) {
    const char *home = getenv("HOME") ?: "/tmp";
    Text t = {0};
    if (RUN(&t, "xdg-user-dir", "MUSIC") == 0 && t.size > 1) t.at[strcspn(t.at, "\n")] = 0;
    // Without a folder for music, that program answers the home folder.
    music = t.at && t.at[0] == '/' && strcmp(t.at, home) ? strdup(t.at) : print("%s/Music", home);
    free(t.at);
    music_folder = print("%s/Manticore", music);
    library_folder = print("%s/Library", music_folder);
    cartridge_folder = print("%s/Cartridges", music_folder);
    char *base = SDL_GetBasePath();
    own_library = print("%sLibrary", base ?: "./");
    SDL_free(base);
}

// ---- work beside the main thread ----

// `work` runs on a thread of its own, and `done` on the main thread after that.
typedef struct Job {
    void (*work)(struct Job *), (*done)(struct Job *);
    char *word, *path, *place;
    const char *why;
    const char *ask[12];
    Clip *clip;
    Text out;
    uint32_t *px;
    uint32_t w, h;
    int answer;
    struct Job *next;
} Job;

static pthread_mutex_t jobs_lock = PTHREAD_MUTEX_INITIALIZER;
static Job *jobs_done;
// So many ffmpegs at once.
static sem_t readers;

static void free_job(Job *j) {
    if (j->clip) { free(j->clip->samples); free(j->clip); }
    free(j->word); free(j->path); free(j->place); free(j->out.at); free(j->px);
    free(j);
}

static void *job_thread(void *at) {
    Job *j = at;
    j->work(j);
    pthread_mutex_lock(&jobs_lock);
    Job **end = &jobs_done;
    while (*end) end = &(*end)->next;
    *end = j;
    pthread_mutex_unlock(&jobs_lock);
    return NULL;
}

static void start_job(Job *j) {
    pthread_t t;
    if (pthread_create(&t, NULL, job_thread, j)) job_thread(j); else pthread_detach(t);
}

static void finish_jobs(void) {
    pthread_mutex_lock(&jobs_lock);
    Job *j = jobs_done;
    jobs_done = NULL;
    pthread_mutex_unlock(&jobs_lock);
    while (j) { Job *next = j->next; j->done(j); free_job(j); j = next; }
}

// ---- sound files ----

#define LONGEST_FILE (RATE * 600)

static void make_wav(Text *wav, const float *samples, uint32_t frames, uint32_t channels) {
    uint32_t size = frames * channels * 2, riff = size + 36, format = 16, rate = RATE, speed = RATE * channels * 2;
    uint16_t pcm = 1, count = (uint16_t)channels, frame = (uint16_t)(channels * 2), bits = 16;
    add(wav, "RIFF"); add_bytes(wav, &riff, 4); add(wav, "WAVEfmt "); add_bytes(wav, &format, 4);
    add_bytes(wav, &pcm, 2); add_bytes(wav, &count, 2); add_bytes(wav, &rate, 4); add_bytes(wav, &speed, 4);
    add_bytes(wav, &frame, 2); add_bytes(wav, &bits, 2); add(wav, "data"); add_bytes(wav, &size, 4);
    for (uint32_t i = 0; i < frames * channels; i++) { int16_t s = (int16_t)lrintf(fmaxf(-1, fminf(1, samples[i])) * 32767); add_bytes(wav, &s, 2); }
}

// Decodes a file, writes the WAV and mixes it to one channel. Answers why it didn't work, or NULL. Runs on any thread.
static const char *read_file(const char *path, bool keep, Clip **result, char **place) {
    char *url = print("file:%s", path);
    Text t = {0};
    sem_wait(&readers);
    int code = RUN(&t, "ffmpeg", "-v", "error", "-nostdin", "-i", url, "-vn", "-sn", "-dn", "-t", "600", "-ar", "44100", "-c:a", "pcm_f32le", "-f", "wav", "pipe:1");
    sem_post(&readers);
    free(url);
    if (code == -1) return "INSTALL FFMPEG, WHICH READS THE SOUND FILES";
    // The header tells how many channels there are. ffmpeg writes to a pipe, so the sizes of the last piece and of the file aren't known.
    uint16_t channels = 0;
    size_t at = 12;
    for (uint32_t size; at + 8 <= t.size; at += size + (size & 1)) {
        memcpy(&size, t.at + at + 4, 4);
        at += 8;
        if (!memcmp(t.at + at - 8, "data", 4)) break;
        if (!memcmp(t.at + at - 8, "fmt ", 4) && at + 4 <= t.size) memcpy(&channels, t.at + at + 2, 2);
    }
    if (!channels || at > t.size) { free(t.at); return "THIS FILE HAS NO SOUND THAT FFMPEG CAN READ"; }
    uint64_t count = MIN((t.size - at) / 4 / channels, (uint64_t)LONGEST_FILE);
    if (!count) { free(t.at); return "THIS FILE HAS NO SOUND"; }
    uint32_t kept = channels > 1 ? 2 : 1;
    float *all = malloc(count * kept * 4);
    for (uint64_t i = 0; i < count; i++) memcpy(all + i * kept, t.at + at + i * channels * 4, kept * 4);
    free(t.at);
    if (keep) {
        Text wav = {0};
        make_wav(&wav, all, (uint32_t)count, kept);
        char *title = title_of(path), *name = keep_file(music_folder, title, "Sound", "wav", &wav);
        const char *home = getenv("HOME") ?: "";
        size_t n = strlen(home);
        *place = !name ? NULL : n && !strncmp(music_folder, home, n) && music_folder[n] == '/' ? print("~%s/%s", music_folder + n, name) : print("%s/%s", music_folder, name);
        free(title); free(name); free(wav.at);
    } else *place = strdup("-");
    Clip *c = calloc(1, sizeof *c);
    c->size = count;
    c->samples = malloc(count * 4);
    for (uint64_t i = 0; i < count; i++) c->samples[i] = kept == 2 ? (all[i * 2] + all[i * 2 + 1]) / 2 : all[i];
    free(all);
    *result = c;
    return NULL;
}

static void refuse(const char *why) { mtc_refuse_file(app, bytes(why), strlen(why)); }

// Hands a file that was read to the program, on the main thread.
static bool take_clip(const char *path, const char *why, const Clip *c, const char *place) {
    if (why) { refuse(why); return false; }
    char *title = title_of(path), *name = plain(title), *where = plain(place ?: "COULD NOT BE WRITTEN");
    bool taken = mtc_take_file(app, bytes(name), strlen(name), bytes(where), strlen(where), c->samples, c->size);
    free(title); free(name); free(where);
    return taken;
}

// ---- cartridges ----

#define LARGEST_CARTRIDGE (2 << 20)

static void give_cartridge(const char *word, const Text *file) { mtc_take_cartridge(app, bytes(word), strlen(word), bytes(file->at ?: ""), file->size); }

// Copies a file that the player chose into our folder, because desk files only say the name.
static void choose_cartridge(const char *path) {
    Text file = {0};
    if (!read_bytes(path, LARGEST_CARTRIDGE, &file)) file.size = 0;
    if (mtc_try_cartridge(app, bytes(file.at ?: ""), file.size)) {
        char *title = title_of(path), *name = keep_file(cartridge_folder, title, "Cartridge", "nes", &file);
        if (name) { char *word = print("nes %s", name); give_cartridge(word, &file); free(word); }
        else refuse("THE CARTRIDGE CAN'T BE COPIED TO THE MUSIC FOLDER");
        free(title); free(name);
    }
    free(file.at);
}

// ---- the library ----

// As people sort names: 2 comes before 10, and large and small letters are the same.
static int by_name(const void *x, const void *y) {
    const char *a = *(char *const *)x, *b = *(char *const *)y, *a0 = a, *b0 = b;
    while (*a && *b) {
        if (isdigit((unsigned char)*a) && isdigit((unsigned char)*b)) {
            while (*a == '0') a++;
            while (*b == '0') b++;
            size_t n = strspn(a, "0123456789"), m = strspn(b, "0123456789");
            int d = n != m ? (n < m ? -1 : 1) : strncmp(a, b, n);
            if (d) return d;
            a += n; b += m;
            continue;
        }
        int d = tolower((unsigned char)*a) - tolower((unsigned char)*b);
        if (d) return d;
        a++; b++;
    }
    if (*a || *b) return *a ? 1 : -1;
    return strcmp(a0, b0);
}

// The names of what is in a folder, in order. Patches know only plain signs, so other names are left out.
static size_t names_in(const char *folder, char ***out) {
    size_t count = 0;
    *out = NULL;
    DIR *d = opendir(folder);
    if (!d) return 0;
    for (struct dirent *e; (e = readdir(d));) {
        bool good = e->d_name[0] != '.' && !strchr(e->d_name, '|');
        for (char *c = e->d_name; *c; c++) if (*c < 32 || *c > 126) good = false;
        if (!good) continue;
        if (count % 64 == 0) *out = realloc(*out, (count + 64) * sizeof(char *));
        (*out)[count++] = strdup(e->d_name);
    }
    closedir(d);
    if (count) qsort(*out, count, sizeof(char *), by_name);
    return count;
}
static void free_names(char **names, size_t count) { for (size_t i = 0; i < count; i++) free(names[i]); free(names); }

// Describes a folder without a library.txt: what is directly in it becomes a group, and every folder with sounds an instrument.
static void describe(Text *out, const char *root, const char *path, int depth) {
    static const char *const ENDINGS[] = { "wav", "aif", "aiff", "mp3", "m4a", "flac", "ogg", "opus", NULL }, *const PHOTOS[] = { "png", "jpg", "jpeg", "webp", "gif", NULL };
    char *folder = print("%s/%s", root, path), **names, *photo = NULL;
    size_t count = names_in(folder, &names), inside = 0;
    Text sounds = {0};
    for (size_t i = 0; i < count; i++) {
        char *full = print("%s/%s", folder, names[i]);
        struct stat s;
        // Links to other folders could go round in a circle.
        bool inner = !lstat(full, &s) && S_ISDIR(s.st_mode);
        free(full);
        if (!inner) {
            if (ends_with(names[i], ENDINGS)) { add(&sounds, "sound "); add(&sounds, names[i]); add(&sounds, "\n"); }
            else if (!photo && ends_with(names[i], PHOTOS)) photo = print("picture %s%s%s\n", path, *path ? "/" : "", names[i]);
            free(names[i]);
        } else names[inside++] = names[i];
    }
    const char *slash = strrchr(path, '/'), *title = !*path ? "SOUNDS" : slash ? slash + 1 : path;
    if (depth == 1 && inside) { char *line = print("group %s|%s\n%s", path, title, photo ?: ""); add(out, line); free(line); }
    if (sounds.size) { char *line = print("part %s|%s\n%s%s", path, title, photo ?: "", sounds.at); add(out, line); free(line); }
    if (depth <= 8 && out->size <= 4000000) {
        // First the instruments without a group, because all that comes after a group belongs to it.
        for (int grouped = 0; grouped < (depth ? 1 : 2); grouped++) for (size_t i = 0; i < inside; i++) {
            char *next = print("%s%s%s", path, *path ? "/" : "", names[i]);
            if (depth) describe(out, root, next, depth + 1);
            else {
                Text one = {0};
                describe(&one, root, next, 1);
                if (one.size && (strncmp(one.at, "group ", 6) == 0) == grouped) add_bytes(out, one.at, one.size);
                free(one.at);
            }
            free(next);
        }
    }
    free_names(names, inside);
    free(folder); free(photo); free(sounds.at);
}

static void library_work(Job *j) {
    char **names;
    size_t count = names_in(library_folder, &names);
    Text all = {0};
    for (size_t i = 0; i < count; i++) {
        char *folder = print("%s/%s", library_folder, names[i]), *about = print("%s/library.txt", folder);
        if (is_folder(folder)) {
            add(&all, "pack "); add(&all, names[i]); add(&all, "\n");
            Text text = {0};
            if (read_bytes(about, 16 << 20, &text)) {
                // Only the line before this may begin a folder.
                char *rest = text.at;
                for (char *line; rest && (line = strsep(&rest, "\r\n"));) if (strncmp(line, "pack ", 5)) { add(&all, line); add(&all, "\n"); }
            } else describe(&all, folder, "", 0);
            free(text.at);
        }
        free(folder); free(about);
    }
    free_names(names, count);
    j->word = plain(all.at ?: "");
    free(all.at);
}
static void library_done(Job *j) { mtc_take_library(app, bytes(j->word), strlen(j->word)); }

static void folder_work(Job *j) { RUN(&j->out, "xdg-open", library_folder); }
static void nothing(Job *j) {}

// Tells the program what is in the library, and shows its folder.
static void read_library(void) {
    if (mtc_wants_folder(app)) {
        make_folder(library_folder);
        Job *j = calloc(1, sizeof *j);
        j->work = folder_work; j->done = nothing;
        start_job(j);
    }
    if (!mtc_wants_library(app)) return;
    Job *j = calloc(1, sizeof *j);
    j->work = library_work; j->done = library_done;
    start_job(j);
}

static void photo_work(Job *j) {
    char *url = print("file:%s", j->path), head[16] = "";
    Text t = {0};
    sem_wait(&readers);
    RUN(&t, "ffmpeg", "-v", "error", "-nostdin", "-i", url, "-frames:v", "1", "-vf", "scale=w='min(480,iw)':h='min(480,ih)':force_original_aspect_ratio=decrease", "-pix_fmt", "rgba", "-c:v", "pam", "-f", "image2pipe", "pipe:1");
    sem_post(&readers);
    free(url);
    char *end = t.size ? memmem(t.at, t.size, "ENDHDR\n", 7) : NULL;
    if (end && sscanf(t.at, "%15s WIDTH %u HEIGHT %u", head, &j->w, &j->h) == 3 && j->w <= 480 && j->h <= 480 && t.size - (size_t)(end + 7 - t.at) >= (size_t)j->w * j->h * 4) {
        const uint8_t *from = (uint8_t *)end + 7;
        j->px = malloc((size_t)j->w * j->h * 4 + 4);
        for (size_t i = 0; i < (size_t)j->w * j->h; i++, from += 4) {
            uint32_t a = from[3];
            j->px[i] = a << 24 | (from[0] * a + 127) / 255 << 16 | (from[1] * a + 127) / 255 << 8 | (from[2] * a + 127) / 255;
        }
    } else { j->w = j->h = 0; j->px = calloc(1, 4); }
    free(t.at);
}
static void photo_done(Job *j) { mtc_take_photo(app, bytes(j->word), strlen(j->word), j->w, j->h, j->px, (size_t)j->w * j->h); }

// Reads the photos that the library shows, in a size that is enough for pixel art.
static void read_photos(void) {
    char name[512];
    for (size_t size; (size = mtc_wants_photo(app, (uint8_t *)name, sizeof name));) {
        Job *j = calloc(1, sizeof *j);
        j->word = strndup(name, size);
        j->path = print("%s/%s", library_folder, j->word);
        j->work = photo_work; j->done = photo_done;
        start_job(j);
    }
}

static void wav_work(Job *j) { j->why = read_file(j->path, false, &j->clip, &j->place); }
static void wav_done(Job *j) {
    static const float none[1];
    // Not every sound has to be there: the gongs, for example, can also be made from waves.
    if (!j->clip && exists(j->path)) fprintf(stderr, "%s: %s\n", j->path, j->why);
    mtc_take_wav(app, bytes(j->word), strlen(j->word), j->clip ? j->clip->samples : none, j->clip ? j->clip->size : 0);
}

// Reads the sounds of the bank and the library that come from our own folder.
static void read_bank(void) {
    char name[512];
    for (size_t size; (size = mtc_wants_wav(app, (uint8_t *)name, sizeof name));) {
        if (size < 4) continue;
        char *word = strndup(name, size);
        if (!strncmp(word, "nes ", 4)) {
            char *path = print("%s/%s", cartridge_folder, word + 4);
            Text file = {0};
            if (!read_bytes(path, LARGEST_CARTRIDGE, &file)) file.size = 0;
            give_cartridge(word, &file);
            free(path); free(file.at); free(word);
            continue;
        }
        Job *j = calloc(1, sizeof *j);
        bool library = !strncmp(word, "lib ", 4);
        j->word = word;
        j->path = print("%s/%s", library ? library_folder : music_folder, word + 4);
        // The sounds of the first desk are also beside the program, for whoever has no library.
        if (library && !exists(j->path)) { free(j->path); j->path = print("%s/%s", own_library, word + 4); }
        j->work = wav_work; j->done = wav_done;
        start_job(j);
    }
}

// ---- window ----

static SDL_Window *window;
static SDL_Renderer *renderer;
static SDL_Texture *texture;
static SDL_Cursor *cursors[5];
static uint32_t *pixels;
static int wide, high, scale = 1;
// `asking` while a window of zenity is open, and `reading` while a file of the player is decoded.
static bool asking, reading, closing, stale;
// The patch file that SAVE writes to, if there is one.
static char *desk_file;
static long drawn, skipped;
static double draw_ms, worst_ms;

static void step(void) {
    mtc_step(app, guest_now = seconds());
    finish_jobs();
    pump();
    free_retired();
    read_bank();
    read_library();
    read_photos();
}

static void frame(void) {
    double start = seconds();
    int w, h;
    if (SDL_GetRendererOutputSize(renderer, &w, &h) || w < 1 || h < 1) return;
    scale = MAX(1, MIN(w / DESK_W, h / DESK_H));
    w = (w + scale - 1) / scale;
    h = (h + scale - 1) / scale;
    if (!texture || w != wide || h != high) {
        if (texture) SDL_DestroyTexture(texture);
        texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
        if (!texture) return;
        // The GPU makes the small picture large, without smoothing.
        SDL_SetTextureScaleMode(texture, SDL_ScaleModeNearest);
        SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE);
        free(pixels);
        pixels = calloc((size_t)w * h, 4);
        wide = w; high = h;
        stale = true;
    }
    bool changed = mtc_draw(app, (uint32_t)w, (uint32_t)h, (uint64_t)w, pixels, (size_t)w * h);
    double ms = (seconds() - start) * 1000;
    draw_ms += ms;
    worst_ms = MAX(worst_ms, ms);
    if (changed) drawn++; else skipped++;
    if (!changed && !stale) return;
    stale = false;
    SDL_UpdateTexture(texture, NULL, pixels, w * 4);
    SDL_RenderClear(renderer);
    SDL_RenderCopy(renderer, texture, NULL, &(SDL_Rect){ 0, 0, w * scale, h * scale });
    SDL_RenderPresent(renderer);
}

// The pixel of the desk at a place in the window.
static void pixel(double x, double y, double *px, double *py) {
    int w = 1, h = 1, rw = 1, rh = 1;
    SDL_GetWindowSize(window, &w, &h);
    SDL_GetRendererOutputSize(renderer, &rw, &rh);
    *px = floor(x * rw / MAX(w, 1) / scale);
    *py = floor(y * rh / MAX(h, 1) / scale);
}

// ---- asking for files ----

enum { LARGEST_PATCH = 1 << 20 };

static void use_file(const char *path) {
    char *old = desk_file, *title = path ? title_of(path) : NULL, *text = title ? print("%s - PureBlood", title) : strdup("PureBlood");
    desk_file = path ? strdup(path) : NULL;
    SDL_SetWindowTitle(window, text);
    free(old); free(title); free(text);
}

static void save_to(const char *path) {
    char *text = malloc(LARGEST_PATCH), *part = print("%s.part-%d", path, (int)getpid());
    size_t size = mtc_patch(app, (uint8_t *)text, LARGEST_PATCH);
    const char *why = "";
    if (!size || size > LARGEST_PATCH) why = "THE PATCH IS TOO LARGE";
    // First beside the old file, so that one of the two is always whole.
    else if (!write_new(part, text, size)) why = strerror(errno);
    else if (rename(part, path)) { why = strerror(errno); unlink(part); }
    else use_file(path);
    char *title = title_of(path), *name = plain(title), *reason = plain(why);
    mtc_saved(app, bytes(name), strlen(name), bytes(reason), strlen(reason));
    free(title); free(name); free(reason); free(text); free(part);
}

static void open_from(const char *path) {
    Text text = {0};
    if (!read_bytes(path, LARGEST_PATCH, &text)) text.size = 0;
    char *title = title_of(path), *name = plain(title);
    if (mtc_load_patch(app, bytes(name), strlen(name), bytes(text.at ?: ""), text.size)) use_file(path);
    free(title); free(name); free(text.at);
    pump();
}

// Decoding takes a moment, so it doesn't run on the main thread.
static void load_work(Job *j) { j->why = read_file(j->path, true, &j->clip, &j->place); }
static void load_done(Job *j) { reading = false; take_clip(j->path, j->why, j->clip, j->place); pump(); }
static void load_sound(const char *path) {
    reading = true;
    Job *j = calloc(1, sizeof *j);
    j->path = strdup(path);
    j->work = load_work; j->done = load_done;
    start_job(j);
}

static void ask_work(Job *j) {
    j->answer = run(j->ask, &j->out);
    if (j->out.size) j->out.at[strcspn(j->out.at, "\n")] = 0;
}
// Answers the file that the player chose, or NULL.
static const char *chosen(Job *j) {
    asking = false;
    if (j->answer == -1) refuse("INSTALL ZENITY, WHICH ASKS FOR FILES. OR DROP A FILE ON THE WINDOW");
    return !j->answer && j->out.size && j->out.at[0] ? j->out.at : NULL;
}

static void ask_for(void (*done)(Job *), const char *title, const char *filter, const char *start, bool saving) {
    asking = true;
    Job *j = calloc(1, sizeof *j);
    int n = 0;
    // The job frees `word` and `place` after the answer.
    j->word = print("--title=%s", title);
    j->place = print("--filename=%s", start);
    j->ask[n++] = "zenity"; j->ask[n++] = "--file-selection"; j->ask[n++] = j->word; j->ask[n++] = j->place;
    j->ask[n++] = filter;
    if (saving) { j->ask[n++] = "--save"; j->ask[n++] = "--confirm-overwrite"; } else j->ask[n++] = "--file-filter=All files | *";
    j->work = ask_work; j->done = done;
    start_job(j);
}

static void open_done(Job *j) { const char *path = chosen(j); if (path) open_from(path); }
static void save_done(Job *j) {
    static const char *const ENDING[] = { "manticore", NULL };
    const char *path = chosen(j);
    if (!path) return;
    if (ends_with(path, ENDING)) { save_to(path); return; }
    char *full = print("%s.manticore", path);
    // zenity asked about the name without the ending, so this one may be somebody's work.
    if (exists(full)) { char *why = strdup("THERE IS A FILE OF THAT NAME. CHOOSE ANOTHER ONE"); mtc_saved(app, bytes(""), 0, bytes(why), strlen(why)); free(why); }
    else save_to(full);
    free(full);
}
static void sound_done(Job *j) { const char *path = chosen(j); if (path) load_sound(path); else if (j->answer != -1) refuse(""); }
static void cartridge_done(Job *j) { const char *path = chosen(j); if (path) choose_cartridge(path); else if (j->answer != -1) refuse(""); pump(); }

static void ask(void) {
    if (asking) return;
    uint32_t errand = mtc_wants_errand(app);
    char *folder = print("%s/", music);
    if (errand == 4) use_file(NULL);
    else if (errand == 1 && desk_file) save_to(desk_file);
    else if (errand == 3) ask_for(open_done, "Load a desk", "--file-filter=Desks | *.manticore", desk_file ?: folder, false);
    else if (errand) {
        char *start = desk_file ? strdup(desk_file) : print("%sMy desk.manticore", folder);
        ask_for(save_done, "Save the desk", "--file-filter=Desks | *.manticore", start, true);
        free(start);
    }
    if (!asking && mtc_wants_cartridge(app)) ask_for(cartridge_done, "Choose a cartridge: a .nes file with mapper 0, 1, 2, 3, 4 or 7", "--file-filter=Cartridges | *.nes *.NES", folder, false);
    if (!asking && mtc_wants_file(app) && !reading)
        ask_for(sound_done, "Choose a sound", "--file-filter=Sounds | *.wav *.WAV *.mp3 *.MP3 *.m4a *.M4A *.flac *.FLAC *.ogg *.opus *.aif *.aiff *.AIF *.mp4 *.MP4 *.mov *.MOV *.webm", folder, false);
    free(folder);
}

static void act(uint32_t errand) { mtc_act(app, errand); pump(); ask(); }

// ---- mouse and keys ----

static void mouse(uint32_t kind, double x, double y) {
    double px, py;
    pixel(x, y, &px, &py);
    mtc_mouse(app, kind, px, py);
    pump();
    SDL_Cursor *c = cursors[MIN(mtc_cursor(app), 4u)];
    if (c && c != SDL_GetCursor()) SDL_SetCursor(c);
    ask();
    if (mtc_wants_mic(app)) { mtc_set_mic(app, start_mic()); pump(); }
}

static void dropped(const char *path) {
    static const char *const CARTRIDGE[] = { "nes", NULL }, *const DESK[] = { "manticore", NULL }, *const GUEST[] = { "pbd", NULL };
    int x, y, left, top;
    double px, py;
    SDL_GetGlobalMouseState(&x, &y);
    SDL_GetWindowPosition(window, &left, &top);
    pixel(x - left, y - top, &px, &py);
    if (ends_with(path, DESK)) open_from(path);
    // The file is read and tried out on another thread. The box comes when that is done, or the bar says why not.
    else if (ends_with(path, GUEST)) guests_drop(path, px, py);
    else if (ends_with(path, CARTRIDGE)) { if (mtc_drop_cartridge(app, px, py)) choose_cartridge(path); }
    else if (!reading && mtc_drop_file(app, px, py)) load_sound(path);
    pump();
}

// The number of a key that isn't a letter: for the formula editor, or for the desk.
static uint8_t special(SDL_Keycode k, bool writing) {
    switch (k) {
        case SDLK_LEFT: return 1;
        case SDLK_RIGHT: return 2;
        case SDLK_UP: return 3;
        case SDLK_DOWN: return 4;
        case SDLK_HOME: return writing ? 5 : 0;
        case SDLK_END: return writing ? 6 : 0;
        case SDLK_BACKSPACE: return 8;
        case SDLK_DELETE: return 127;
        case SDLK_RETURN: case SDLK_KP_ENTER: return 13;
        case SDLK_ESCAPE: return 27;
        default: return 0;
    }
}

static uint8_t letter(SDL_Keycode k) {
    uint8_t s = special(k, false);
    if (s) return s;
    if (k == SDLK_KP_0) return '0';
    if (k >= SDLK_KP_1 && k <= SDLK_KP_9) return (uint8_t)('1' + (k - SDLK_KP_1));
    return k >= 32 && k < 127 ? (uint8_t)toupper((int)k) : 0;
}

static void key_down(const SDL_KeyboardEvent *e) {
    SDL_Keycode k = e->keysym.sym;
    if (k == SDLK_F11 && !e->repeat) { SDL_SetWindowFullscreen(window, SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN_DESKTOP ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP); return; }
    if (e->keysym.mod & (KMOD_CTRL | KMOD_GUI)) {
        bool shift = e->keysym.mod & KMOD_SHIFT;
        switch (k) {
            case SDLK_q: if (!e->repeat) closing = true; break;
            case SDLK_s: if (!e->repeat) act(shift ? 2 : 1); break;
            case SDLK_o: if (!e->repeat) act(3); break;
            case SDLK_z: act(shift ? 6 : 5); break;
            case SDLK_y: act(6); break;
            case SDLK_v: {
                char *text = SDL_GetClipboardText();
                if (text && *text) mtc_paste(app, bytes(text), strlen(text));
                SDL_free(text);
                pump();
                break;
            }
            case SDLK_c: {
                char text[513];
                size_t size = mtc_copy(app, (uint8_t *)text, 512);
                text[size] = 0;
                if (size) SDL_SetClipboardText(text);
                break;
            }
            default: break;
        }
        return;
    }
    // While the player writes, letters come as texts, and 0 only asks whether that is so. Then a key isn't for the keyboard.
    if (mtc_type(app, special(k, true))) { pump(); return; }
    uint8_t c = letter(k);
    if (c && !e->repeat) { mtc_key(app, c, true); pump(); ask(); }
}

static void event(const SDL_Event *e) {
    static bool held;
    switch (e->type) {
        case SDL_QUIT: closing = true; break;
        case SDL_WINDOWEVENT:
            if (e->window.event == SDL_WINDOWEVENT_FOCUS_LOST) mtc_release_all(app);
            if (e->window.event == SDL_WINDOWEVENT_EXPOSED || e->window.event == SDL_WINDOWEVENT_SIZE_CHANGED) stale = true;
            break;
        case SDL_RENDER_TARGETS_RESET: stale = true; break;
        case SDL_RENDER_DEVICE_RESET: if (texture) SDL_DestroyTexture(texture); texture = NULL; break;
        case SDL_MOUSEBUTTONDOWN:
            if (asking) break;
            if (e->button.button == SDL_BUTTON_LEFT) { held = true; mouse(e->button.clicks == 2, e->button.x, e->button.y); }
            if (e->button.button == SDL_BUTTON_RIGHT) mouse(5, e->button.x, e->button.y);
            break;
        // What was pressed before a question has to be let go during it.
        case SDL_MOUSEBUTTONUP: if (e->button.button == SDL_BUTTON_LEFT && held) { held = false; mouse(4, e->button.x, e->button.y); } break;
        case SDL_MOUSEMOTION: if (!asking) mouse(held && SDL_GetModState() & KMOD_SHIFT ? 3 : 2, e->motion.x, e->motion.y); break;
        case SDL_MOUSEWHEEL: {
            if (asking) break;
            double x = e->wheel.preciseX, y = e->wheel.preciseY, px, py;
            int mx, my;
            // Most mice have only one wheel. With Shift it moves the desk.
            if (SDL_GetModState() & KMOD_SHIFT && !x) { x = -y; y = 0; }
            if (fabs(x) > fabs(y)) { mtc_scroll(app, -x * 24); break; }
            SDL_GetMouseState(&mx, &my);
            pixel(mx, my, &px, &py);
            mtc_wheel(app, px, py, y);
            break;
        }
        case SDL_KEYDOWN: if (!asking) key_down(&e->key); break;
        case SDL_KEYUP: { uint8_t c = letter(e->key.keysym.sym); if (c) mtc_key(app, c, false); pump(); break; }
        case SDL_TEXTINPUT:
            // Shortcuts never come here, and outside the editor nobody takes the signs.
            if (!asking && mtc_type(app, 0)) { for (const char *c = e->text.text; *c; c++) if (*c >= 32 && *c < 127) mtc_type(app, (uint8_t)*c); pump(); }
            break;
        case SDL_DROPFILE: if (!asking) dropped(e->drop.file); SDL_free(e->drop.file); break;
        default: break;
    }
}

// Clicks and types as a player does, through the window's own events.
static void press(SDL_Keycode k, bool again) { event(&(SDL_Event){ .key = { .type = SDL_KEYDOWN, .state = SDL_PRESSED, .repeat = again, .keysym = { .sym = k } } }); }
static void write_formula(const char *text) {
    int left = MAX(0, (wide - DESK_W) / 2), top = MAX(0, (high - DESK_H) / 2), places[][2] = {{433, 173}, {370, 130}};
    for (int i = 0; i < 2; i++) for (int up = 0; up < 2; up++)
        event(&(SDL_Event){ .button = { .type = up ? SDL_MOUSEBUTTONUP : SDL_MOUSEBUTTONDOWN, .button = SDL_BUTTON_LEFT, .clicks = 1, .x = (left + places[i][0]) * scale, .y = (top + places[i][1]) * scale } });
    press(SDLK_END, false);
    for (int i = 0; i < 60; i++) press(SDLK_BACKSPACE, i % 2);
    for (; *text; text++) {
        press(tolower((unsigned char)*text), false);
        SDL_Event e = { .text = { .type = SDL_TEXTINPUT } };
        e.text.text[0] = *text;
        event(&e);
    }
}

static void report(void) {
    uint8_t text[512];
    size_t size = mtc_copy(app, text, sizeof text);
    if (size) printf("formula %.*s\n", (int)size, text);
    printf("%dx%d at %dx: %ld frames drawn, %ld unchanged, %.2f ms each, worst %.2f ms\n", wide, high, scale, drawn, skipped, draw_ms / (double)MAX(1L, drawn + skipped), worst_ms);
    printf("sound %.2f s, peak %.3f, failed blocks %ld, late callbacks %ld, worst load %.1f%%\n", (double)frames / RATE, (double)peak, (long)failed, (long)late, (double)worst_load * 100);
    fflush(stdout);
}

// ---- without a window ----

// From the first screen past the tables to the desk.
static void begin(void) { mtc_key(app, ' ', true); mtc_key(app, ' ', true); }

// Sounds and photos come while time stands still, so that pictures don't depend on how fast ffmpeg is.
static void wait_for_files(void) {
    for (int quiet = 0; quiet < 2;) {
        read_bank();
        read_library();
        read_photos();
        int busy;
        sem_getvalue(&readers, &busy);
        usleep(20000);
        pthread_mutex_lock(&jobs_lock);
        bool some = jobs_done != NULL;
        pthread_mutex_unlock(&jobs_lock);
        finish_jobs();
        quiet = some || busy < 4 ? 0 : quiet + 1;
    }
}

static void play_offline(double *now, double length) {
    float out[BLOCK * 2];
    static double owed;
    for (double end = *now + length; *now < end; *now += 1.0 / 60) {
        mtc_step(app, guest_now = *now);
        pump();
        for (owed += RATE / 60.0; owed >= BLOCK; owed -= BLOCK) run_block(out);
    }
}

// Waits until no file of a guest is being read any more. No sound is made meanwhile, so a test gives the same samples each time.
static void settle(double now) {
    for (int i = 0; i < 8000; i++) {
        mtc_step(app, guest_now = now);
        pump();
        if (!guests_busy()) break;
        usleep(1000);
    }
    pump();
}

static int save(const char *file, const uint32_t *px, int w, int h, int k);

static int guest(int count, char **at) {
    const char *png = at[0], *file = at[2], *desk = count > 3 ? at[3] : "-", *out = count > 4 ? at[4] : NULL;
    double length = atof(at[1]), now = 100;
    int w = 640, h = 400;
    uint32_t *px = calloc(w * h, 4);
    mtc_step(app, now);
    mtc_draw(app, w, h, w, px, w * h);
    begin();
    settle(now);
    if (strcmp(file, "-")) { guests_drop(file, 300, 200); settle(now); printf("dropped: guests %d, said \"%s\"\n", guests_alive(), guests_said()); }
    if (strcmp(desk, "-")) {
        Text text = {0};
        bool good = read_bytes(desk, 1 << 20, &text) && mtc_load_patch(app, bytes("test"), 4, bytes(text.at ?: ""), text.size);
        printf("desk %s\n", good ? "loaded" : "refused");
        free(text.at);
        settle(now);
    }
    printf("guests %d, said \"%s\"\n", guests_alive(), guests_said());
    float block[BLOCK * 2], top = 0;
    uint32_t sum = 2166136261u;
    double owed = 0, all = 0, slowest = 0;
    long n = 0;
    for (double end = now + length; now < end; now += 1.0 / 60) {
        mtc_step(app, guest_now = now);
        pump();
        for (owed += RATE / 60.0; owed >= BLOCK; owed -= BLOCK) {
            double t = seconds();
            run_block(block);
            t = (seconds() - t) * 1000;
            all += t;
            // The first blocks build the patches of the desk, which takes longer with or without guests.
            if (n >= 100 && t > slowest) slowest = t;
            for (size_t i = 0; i < sizeof block; i++) sum = (sum ^ ((uint8_t *)block)[i]) * 16777619u;
            for (int i = 0; i < BLOCK * 2; i++) top = MAX(top, fabsf(block[i]));
            if (++n % 500 == 0) printf("block %ld sound %08x loudest %.9g\n", n, sum, (double)top);
        }
    }
    printf("%ld blocks, failed blocks %ld, one block %.4f ms, slowest after the first hundred %.3f ms\n", n, (long)failed, all / MAX(1, n), slowest);
    printf("guests %d, said \"%s\"\n", guests_alive(), guests_said());
    mtc_step(app, guest_now = now);
    pump();
    mtc_draw(app, w, h, w, px, w * h);
    uint32_t seen = 2166136261u;
    for (int i = 0; i < w * h * 4; i++) seen = (seen ^ ((uint8_t *)px)[i]) * 16777619u;
    printf("picture %08x\n", seen);
    if (out) {
        Text text = { .at = malloc(1 << 20) };
        text.size = mtc_patch(app, (uint8_t *)text.at, 1 << 20);
        write_new(out, text.at, text.size);
        free(text.at);
    }
    return save(png, px, w, h, 2);
}

static uint32_t crc(uint32_t c, const uint8_t *from, size_t size) {
    for (size_t i = 0; i < size; i++) { c ^= from[i]; for (int k = 0; k < 8; k++) c = c >> 1 ^ (c & 1 ? 0xEDB88320 : 0); }
    return c;
}
static void put32(Text *t, uint32_t n) { uint8_t b[4] = { n >> 24, n >> 16, n >> 8, n }; add_bytes(t, b, 4); }
static void chunk(Text *png, const char *kind, const Text *what) {
    put32(png, (uint32_t)what->size);
    size_t from = png->size;
    add(png, kind);
    add_bytes(png, what->at, what->size);
    put32(png, ~crc(~0u, (uint8_t *)png->at + from, png->size - from));
}

// Writes a PNG, without making it small.
static int save(const char *file, const uint32_t *px, int w, int h, int k) {
    Text raw = {0}, head = {0}, data = {0}, png = {0}, none = {0};
    for (int y = 0; y < h * k; y++) {
        add_bytes(&raw, "", 1);
        for (int x = 0; x < w * k; x++) { uint32_t c = px[y / k * w + x / k]; uint8_t rgb[3] = { c >> 16, c >> 8, c }; add_bytes(&raw, rgb, 3); }
    }
    put32(&head, (uint32_t)(w * k)); put32(&head, (uint32_t)(h * k)); add_bytes(&head, "\x08\x02\0\0\0", 5);
    add_bytes(&data, "\x78\x01", 2);
    uint32_t a = 1, b = 0;
    for (size_t at = 0; at < raw.size; at += 65535) {
        uint16_t n = (uint16_t)MIN(raw.size - at, (size_t)65535), other = ~n;
        uint8_t last = at + n >= raw.size;
        add_bytes(&data, &last, 1); add_bytes(&data, &n, 2); add_bytes(&data, &other, 2); add_bytes(&data, raw.at + at, n);
    }
    for (size_t i = 0; i < raw.size; i++) { a = (a + (uint8_t)raw.at[i]) % 65521; b = (b + a) % 65521; }
    put32(&data, b << 16 | a);
    add_bytes(&png, "\x89PNG\r\n\x1a\n", 8);
    chunk(&png, "IHDR", &head); chunk(&png, "IDAT", &data); chunk(&png, "IEND", &none);
    FILE *f = fopen(file, "wb");
    bool good = f && fwrite(png.at, 1, png.size, f) == png.size;
    if (f && fclose(f)) good = false;
    if (!good) perror(file);
    free(raw.at); free(head.at); free(data.at); free(png.at);
    return good ? 0 : 1;
}

static int shot(const char *file, double length, int more, char **drag) {
    int w = DESK_W, h = DESK_H;
    uint32_t *px = calloc(w * h, 4);
    double now = 100;
    mtc_step(app, now);
    wait_for_files();
    if (length > 0) { mtc_draw(app, w, h, w, px, w * h); begin(); play_offline(&now, length); }
    else { mtc_step(app, now + 2.2); for (int i = 0; i < 25; i++) mtc_step(app, now += 0.1); }
    if (more >= 4) {
        double x = atof(drag[0]), y = atof(drag[1]), dx = atof(drag[2]) - x, dy = atof(drag[3]) - y;
        mtc_mouse(app, 0, x, y);
        for (int i = 1; i <= 10; i++) { mtc_mouse(app, 2, x + dx * i / 10, y + dy * i / 10); play_offline(&now, 0.03); }
        play_offline(&now, 1);
        if (more > 4) { mtc_mouse(app, 4, 0, 0); play_offline(&now, atof(drag[4])); }
        if (more > 5) { for (int i = 0; i < 300; i++) mtc_type(app, 127); for (char *c = drag[5]; *c; c++) mtc_type(app, (uint8_t)*c); play_offline(&now, 1); }
        wait_for_files();
        play_offline(&now, 0.1);
    }
    mtc_draw(app, w, h, w, px, w * h);
    return save(file, px, w, h, 2);
}

static int sheet(const char *file, int more, char **at) {
    int w = DESK_W, h = DESK_H;
    uint32_t *px = calloc(w * h, 4);
    double now = 100;
    mtc_step(app, now);
    mtc_draw(app, w, h, w, px, w * h);
    begin();
    play_offline(&now, 3);
    // Right of the window, the desk moves first.
    double x = atof(at[0]);
    if (x >= w) { mtc_scroll(app, w - x - 200); x = w - 200; }
    mtc_mouse(app, 5, x, atof(at[1]));
    if (more > 3) { mtc_mouse(app, 0, atof(at[2]), atof(at[3])); mtc_mouse(app, 4, 0, 0); }
    play_offline(&now, 0.1);
    mtc_draw(app, w, h, w, px, w * h);
    return save(file, px, w, h, 2);
}

static int cut(const char *file, const char *png, const char *out) {
    int w = DESK_W, h = DESK_H;
    uint32_t *px = calloc(w * h, 4);
    double now = 100;
    mtc_step(app, now);
    wait_for_files();
    mtc_draw(app, w, h, w, px, w * h);
    begin();
    double from = seconds();
    Clip *c = NULL;
    char *place = NULL;
    const char *why = read_file(file, out != NULL, &c, &place);
    mtc_drop_file(app, 0, 0);
    if (!take_clip(file, why, c, place)) { fprintf(stderr, "%s\n", why ?: "not taken"); return 1; }
    printf("%.3f s read in %.0f ms\n", (double)c->size / RATE, (seconds() - from) * 1000);
    mtc_key(app, ' ', true);
    play_offline(&now, 1.3);
    mtc_draw(app, w, h, w, px, w * h);
    if (save(png, px, w, h, 2)) return 1;
    if (!out) return 0;
    mtc_key(app, 13, true);
    float block[BLOCK * 2], *all = calloc(RATE * 13, 8);
    double slowest = 0;
    size_t n = 0;
    for (double end = now + 12, owed = 0; now < end; now += 1.0 / 60) {
        mtc_step(app, now);
        pump();
        for (owed += RATE / 60.0; owed >= BLOCK; owed -= BLOCK, n += BLOCK) {
            double t = seconds();
            run_block(block);
            slowest = MAX(slowest, (seconds() - t) * 1000);
            memcpy(all + n * 2, block, sizeof block);
        }
    }
    printf("slowest block %.3f ms\n", slowest);
    mtc_draw(app, w, h, w, px, w * h);
    char *second = print("%s.desk.png", png);
    save(second, px, w, h, 2);
    Text wav = {0};
    make_wav(&wav, all, (uint32_t)n, 2);
    FILE *f = fopen(out, "wb");
    bool good = f && fwrite(wav.at, 1, wav.size, f) == wav.size;
    if (f && fclose(f)) good = false;
    return good ? 0 : 1;
}

static int bench(void) {
    int w = 640, h = 400;
    uint32_t *px = calloc(w * h, 4);
    double now = 100, t;
    #define TIME(name, n, code) t = seconds(); for (int i = 0; i < n; i++) { code; } printf("%-28s %8.3f ms\n", name, (seconds() - t) * 1000 / n)
    mtc_step(app, now);
    TIME("first splash", 1, mtc_draw(app, w, h, w, px, w * h));
    TIME("splash frame", 50, mtc_step(app, now += 1.0 / 29); mtc_draw(app, w, h, w, px, w * h));
    begin();
    TIME("first desk", 1, mtc_draw(app, w, h, w, px, w * h));
    play_offline(&now, 6);
    TIME("playing", 1000, mtc_step(app, now += 1.0 / 29); mtc_draw(app, w, h, w, px, w * h));
    // The amp's cloth.
    mtc_mouse(app, 0, 550, 70);
    TIME("moving a box", 500, mtc_mouse(app, 2, 530 + i % 30, 70 + i % 30); mtc_step(app, now += 1.0 / 60); mtc_draw(app, w, h, w, px, w * h));
    mtc_mouse(app, 4, 0, 0);
    TIME("moving the desk", 200, mtc_scroll(app, i / 40 % 2 ? 9 : -9); mtc_step(app, now += 1.0 / 60); mtc_draw(app, w, h, w, px, w * h));
    mtc_scroll(app, 2000);
    // The FOG in each of its modes, in 16 bit and in 8. The spectral mode does its work in a few blocks out of many.
    float fog[BLOCK * 2];
    mtc_scroll(app, -350);
    // The FOG is now 290 pixels from the left.
    for (int i = 0; i < 8; i++) {
        double slow = 0, change = 0, all = 0;
        for (int b = 0; b < 3000; b++) {
            double from = seconds();
            run_block(fog);
            double ms = (seconds() - from) * 1000;
            all += ms;
            if (b == 0) change = ms; else slow = MAX(slow, ms);
        }
        printf("sound, FOG mode %d, %2d bit     %8.3f ms, slowest %.3f, first %.3f\n", i % 4, i < 4 ? 16 : 8, all / 3000, slow, change);
        mtc_mouse(app, 0, 290 + 48, 30 + 8); mtc_mouse(app, 4, 0, 0);
        if (i % 4 == 3) { mtc_mouse(app, 0, 290 + 88, 30 + 8); mtc_mouse(app, 4, 0, 0); }
        mtc_step(app, now += 1.0 / 60);
        double from = seconds();
        pump();
        printf("%-28s %8.3f ms\n", "  the change itself", (seconds() - from) * 1000);
    }
    mtc_scroll(app, 2000);
    // Sound: blocks of 64 frames last 1.45 ms, and the device asks for about 8 of them at a time.
    float out[BLOCK * 2];
    TIME("sound block, 16 boxes", 4000, run_block(out));
    double slowest = 0;
    for (int i = 0; i < 5; i++) {
        mtc_mouse(app, 0, 58 + i % 13 * 41, 360);
        mtc_mouse(app, 4, 0, 0);
        mtc_step(app, now += 1.0 / 60);
        pump();
        double from = seconds();
        run_block(out);
        slowest = MAX(slowest, (seconds() - from) * 1000);
    }
    printf("%-28s %8.3f ms\n", "slowest block adding a box", slowest);
    TIME("sound block, 21 boxes", 4000, run_block(out));
    mtc_step(app, now += 1.0 / 60);
    mtc_draw(app, w, h, w, px, w * h);
    mtc_mouse(app, 5, 300, 120);
    TIME("schematic", 1000, mtc_step(app, now += 1.0 / 29); mtc_draw(app, w, h, w, px, w * h));
    mtc_mouse(app, 5, 300, 120);
    TIME("playing, 21 boxes", 1000, mtc_step(app, now += 1.0 / 29); mtc_draw(app, w, h, w, px, w * h));
    return 0;
}
int main(int argc, char **argv) {
    // Only the letters. Numbers keep their point, whatever the language is.
    setlocale(LC_CTYPE, "");
    signal(SIGPIPE, SIG_IGN);
    sem_init(&readers, 0, 4);
    find_folders();
    app = mtc_new();
    sound = mtc_sound_new(RATE);
    if (!app || !sound) { fputs("the sound engine doesn't start\n", stderr); return 1; }
    const char *mode = argc > 1 ? argv[1] : "";
    // Where dropped guest devices are kept, beside the cartridges.
    guests_begin(app, getenv("PUREBLOOD_GUESTS") ?: print("%s/Guests", music_folder));
    if (!strcmp(mode, "--guest") && argc > 4) return guest(argc - 2, argv + 2);
    if (!strcmp(mode, "--guest-check") && argc > 2) return guests_check(argv[2], argc > 3 ? atoi(argv[3]) : 4000);
    if (!strcmp(mode, "--shot") && argc > 3) return shot(argv[2], atof(argv[3]), argc - 4, argv + 4);
    if (!strcmp(mode, "--sheet") && argc > 4) return sheet(argv[2], argc - 3, argv + 3);
    if (!strcmp(mode, "--cut") && argc > 3) return cut(argv[2], argv[3], argc > 4 ? argv[4] : NULL);
    if (!strcmp(mode, "--bench")) return bench();

    SDL_SetHint(SDL_HINT_APP_NAME, "PureBlood");
    setenv("SDL_VIDEO_X11_WMCLASS", "PureBlood", 0);
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
    SDL_SetHint(SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR, "0");
    if (SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "no window: %s\n", SDL_GetError()); return 1; }
    window = SDL_CreateWindow("PureBlood", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, DESK_W * 2, DESK_H * 2, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (window) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (window && !renderer) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    if (!renderer) { fprintf(stderr, "no window: %s\n", SDL_GetError()); return 1; }
    SDL_SetWindowMinimumSize(window, DESK_W, DESK_H);
    SDL_SystemCursor shapes[] = { SDL_SYSTEM_CURSOR_ARROW, SDL_SYSTEM_CURSOR_HAND, SDL_SYSTEM_CURSOR_SIZEALL, SDL_SYSTEM_CURSOR_HAND, SDL_SYSTEM_CURSOR_IBEAM };
    for (int i = 0; i < 5; i++) cursors[i] = SDL_CreateSystemCursor(shapes[i]);
    SDL_StartTextInput();
    // Without a sound card the desk still opens.
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) || !start_output()) fprintf(stderr, "no sound: %s\n", SDL_GetError());

    bool timed = !strcmp(mode, "--run") && argc > 2;
    double started = seconds(), length = timed ? atof(argv[2]) : 0;
    int stage = 0;
    while (!closing) {
        double next = seconds() + 0.015;
        step();
        // While nobody sees the window the music goes on, and SDL wouldn't wait for the screen.
        if (SDL_GetWindowFlags(window) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED)) next += 0.02; else frame();
        SDL_Event e;
        do {
            int left = (int)ceil((next - seconds()) * 1000);
            if (left > 0 ? SDL_WaitEventTimeout(&e, left) : SDL_PollEvent(&e)) event(&e); else break;
        } while (!closing && seconds() < next + 0.01);
        if (!timed) continue;
        double t = seconds() - started;
        if (stage == 0 && t > 3) { stage++; begin(); if (argc > 3 && *argv[3]) write_formula(argv[3]); }
        if (argc > 4) {
            if (stage == 1 && t > 5) { stage++; if (mtc_drop_file(app, 0, 0)) load_sound(argv[4]); }
            if (stage == 2 && t > 6) { stage++; mtc_key(app, ' ', true); }
            if (stage == 3 && t > 8) { stage++; mtc_key(app, 13, true); }
        }
        if (t > length) { report(); break; }
    }
    if (speakers) SDL_CloseAudioDevice(speakers);
    if (microphone) SDL_CloseAudioDevice(microphone);
    SDL_Quit();
    return 0;
}

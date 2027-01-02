// The window and the audio devices. Blood draws the pixels and computes the samples.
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
//                                  - stands for no FILE or no DESK. With PUREBLOOD_LISTEN the sound goes to the audio device
//   PureBlood --guest-check FILE [BLOCKS]   runs a guest device alone and prints checksums, as parity/guest.mjs does
// Guest devices are kept in Music/Manticore/Guests, or in the folder that PUREBLOOD_GUESTS names.
#import <AVFoundation/AVFoundation.h>
#import <AudioToolbox/AudioToolbox.h>
#import <Cocoa/Cocoa.h>
#import <IOSurface/IOSurfaceObjC.h>
#import <QuartzCore/QuartzCore.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <mach/mach_time.h>
#include <stdatomic.h>
#include "manticore.h"
#include "../native/guest.h"

#define RATE 44100
#define BLOCK 64
#define DESK_W 640
#define DESK_H 400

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
static double ns_per_tick;

// The sound of the last file, for listening to a loop before it goes on a tape. The main thread replaces it.
typedef struct { float *samples; uint64_t size; } Clip;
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

static OSStatus render(void *ctx, AudioUnitRenderActionFlags *flags, const AudioTimeStamp *time, UInt32 bus, UInt32 count, AudioBufferList *io) {
    static float block[BLOCK * 2];
    static int used = BLOCK;
    uint64_t start = mach_absolute_time();
    float *out = io->mBuffers[0].mData, top = peak;
    for (UInt32 i = 0; i < count; i++, used++) {
        if (used == BLOCK) { run_block(block); used = 0; }
        for (int c = 0; c < 2; c++) { float s = out[i * 2 + c] = block[used * 2 + c]; if (fabsf(s) > top) top = fabsf(s); }
    }
    float load = (float)((mach_absolute_time() - start) * ns_per_tick / (count * 1e9 / RATE));
    peak = top;
    if (load > worst_load) worst_load = load;
    if (load > 1) late++;
    frames += count;
    return noErr;
}

static OSStatus start_output(void) {
    AudioComponentDescription want = { kAudioUnitType_Output, kAudioUnitSubType_DefaultOutput, kAudioUnitManufacturer_Apple, 0, 0 };
    AudioStreamBasicDescription format = { RATE, kAudioFormatLinearPCM, kAudioFormatFlagsNativeFloatPacked, 8, 1, 8, 2, 32, 0 };
    AURenderCallbackStruct callback = { render, NULL };
    static AudioUnit unit;
    OSStatus e = AudioComponentInstanceNew(AudioComponentFindNext(NULL, &want), &unit);
    if (!e) e = AudioUnitSetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &format, sizeof format);
    if (!e) e = AudioUnitSetProperty(unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &callback, sizeof callback);
    if (!e) e = AudioUnitInitialize(unit);
    if (!e) e = AudioOutputUnitStart(unit);
    return e;
}

static void heard(void *ctx, AudioQueueRef queue, AudioQueueBufferRef buffer, const AudioTimeStamp *time, UInt32 packets, const AudioStreamPacketDescription *d) {
    unsigned to = atomic_load_explicit(&mic_in, memory_order_relaxed), n = buffer->mAudioDataByteSize / 4;
    if (to - atomic_load_explicit(&mic_out, memory_order_acquire) + n <= MIC) {
        for (unsigned i = 0; i < n; i++) mic[(to + i) % MIC] = ((float *)buffer->mAudioData)[i];
        atomic_store_explicit(&mic_in, to + n, memory_order_release);
    }
    AudioQueueEnqueueBuffer(queue, buffer, 0, NULL);
}

static bool start_mic(void) {
    AudioStreamBasicDescription format = { RATE, kAudioFormatLinearPCM, kAudioFormatFlagsNativeFloatPacked, 4, 1, 4, 1, 32, 0 };
    AudioQueueRef queue;
    if (AudioQueueNewInput(&format, heard, NULL, NULL, NULL, 0, &queue)) return false;
    for (int i = 0; i < 4; i++) {
        AudioQueueBufferRef buffer;
        if (AudioQueueAllocateBuffer(queue, 256 * 4, &buffer) || AudioQueueEnqueueBuffer(queue, buffer, 0, NULL)) return false;
    }
    return AudioQueueStart(queue, NULL) == noErr;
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
        Clip *c = malloc(sizeof *c);
        c->size = whole;
        c->samples = malloc(whole * sizeof(float));
        mtc_copy_clip(app, c->samples, whole);
        atomic_store(&loop_on, false);
        Clip *old = atomic_exchange(&clip, c);
        // The audio thread may still read the old one for a moment.
        if (old) dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), dispatch_get_main_queue(), ^{ free(old->samples); free(old); });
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

// ---- sound files ----

#define LONGEST_FILE (RATE * 600)

// Plain letters only, because the small font has no others.
static NSData *plain(NSString *text) {
    // The curly quotation marks in messages from macOS.
    for (NSString *mark in @[@"\u2018", @"\u2019"]) text = [text stringByReplacingOccurrencesOfString:mark withString:@"'"];
    for (NSString *mark in @[@"\u201c", @"\u201d"]) text = [text stringByReplacingOccurrencesOfString:mark withString:@"\""];
    return [text dataUsingEncoding:NSASCIIStringEncoding allowLossyConversion:YES] ?: [NSData data];
}

static NSString *music_folder(void) { return [NSSearchPathForDirectoriesInDomains(NSMusicDirectory, NSUserDomainMask, YES).firstObject stringByAppendingPathComponent:@"Manticore"]; }

// Writes 16 bit WAV into the Music folder. An older file of that name stays, unless it is the same. Answers the place.
static NSString *write_wav(NSString *name, const float *samples, uint32_t frames, uint32_t channels) {
    uint32_t bytes = frames * channels * 2;
    NSMutableData *wav = [NSMutableData dataWithCapacity:bytes + 44];
    uint32_t riff = bytes + 36, format = 16, rate = RATE, speed = RATE * channels * 2;
    uint16_t pcm = 1, count = channels, frame = channels * 2, bits = 16;
    [wav appendBytes:"RIFF" length:4]; [wav appendBytes:&riff length:4]; [wav appendBytes:"WAVEfmt " length:8]; [wav appendBytes:&format length:4];
    [wav appendBytes:&pcm length:2]; [wav appendBytes:&count length:2]; [wav appendBytes:&rate length:4]; [wav appendBytes:&speed length:4];
    [wav appendBytes:&frame length:2]; [wav appendBytes:&bits length:2]; [wav appendBytes:"data" length:4]; [wav appendBytes:&bytes length:4];
    [wav setLength:bytes + 44];
    int16_t *to = (int16_t *)((char *)wav.mutableBytes + 44);
    for (uint32_t i = 0; i < frames * channels; i++) to[i] = (int16_t)lrintf(fmaxf(-1, fminf(1, samples[i])) * 32767);
    NSString *folder = music_folder();
    // Patches name these files, and they know only plain signs.
    name = [[NSString alloc] initWithData:plain(name) encoding:NSASCIIStringEncoding];
    for (NSString *sign in @[@"/", @":"]) name = [name stringByReplacingOccurrencesOfString:sign withString:@"-"];
    while ([name hasPrefix:@"."]) name = [name substringFromIndex:1];
    if (!name.length) name = @"Sound";
    if (name.length > 180) name = [name substringToIndex:180];
    if (![NSFileManager.defaultManager createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:NULL]) return nil;
    for (int i = 1; i < 1000; i++) {
        NSString *path = [folder stringByAppendingPathComponent:i == 1 ? [name stringByAppendingString:@".wav"] : [NSString stringWithFormat:@"%@ %d.wav", name, i]];
        NSData *old = [NSData dataWithContentsOfFile:path options:NSDataReadingMappedIfSafe error:NULL];
        if ([old isEqualToData:wav]) return path;
        if ([wav writeToFile:path options:NSDataWritingWithoutOverwriting error:NULL]) return path;
        if (!old && ![NSFileManager.defaultManager fileExistsAtPath:path]) return nil;
    }
    return nil;
}

// Decodes a file, writes the WAV and mixes it to one channel. Answers why it didn't work, or nil. Runs on any thread.
static NSString *read_file(NSURL *url, bool keep, Clip **result, NSString **path) {
    ExtAudioFileRef file;
    if (ExtAudioFileOpenURL((__bridge CFURLRef)url, &file)) return @"THIS FILE HAS NO SOUND THAT MACOS CAN READ";
    AudioStreamBasicDescription from = {0};
    UInt32 size = sizeof from;
    ExtAudioFileGetProperty(file, kExtAudioFileProperty_FileDataFormat, &size, &from);
    UInt32 channels = from.mChannelsPerFrame > 1 ? 2 : 1;
    AudioStreamBasicDescription format = { RATE, kAudioFormatLinearPCM, kAudioFormatFlagsNativeFloatPacked, 4 * channels, 1, 4 * channels, channels, 32, 0 };
    if (!from.mChannelsPerFrame || ExtAudioFileSetProperty(file, kExtAudioFileProperty_ClientDataFormat, sizeof format, &format)) { ExtAudioFileDispose(file); return @"MACOS CAN'T DECODE THIS FILE"; }
    NSMutableData *all = [NSMutableData data];
    static const UInt32 STEP = 65536;
    float *part = malloc(STEP * 4 * channels);
    uint64_t frames = 0;
    OSStatus error = 0;
    while (frames < LONGEST_FILE) {
        AudioBufferList list = { 1, {{ channels, STEP * 4 * channels, part }} };
        UInt32 n = STEP;
        error = ExtAudioFileRead(file, &n, &list);
        if (error || !n) break;
        if (n > LONGEST_FILE - frames) n = (UInt32)(LONGEST_FILE - frames);
        [all appendBytes:part length:n * 4 * channels];
        frames += n;
    }
    free(part);
    ExtAudioFileDispose(file);
    if (!frames) return error ? @"MACOS CAN'T DECODE THIS FILE" : @"THIS FILE HAS NO SOUND";
    const float *sound = all.bytes;
    *path = keep ? write_wav(url.lastPathComponent.stringByDeletingPathExtension, sound, (uint32_t)frames, channels) : @"-";
    Clip *c = malloc(sizeof *c);
    c->size = frames;
    c->samples = malloc(frames * 4);
    for (uint64_t i = 0; i < frames; i++) c->samples[i] = channels == 2 ? (sound[i * 2] + sound[i * 2 + 1]) / 2 : sound[i];
    *result = c;
    return nil;
}

// Hands a file that was read to the program, on the main thread.
static bool take_clip(NSURL *url, NSString *why, Clip *c, NSString *path) {
    if (why) { NSData *text = plain(why); mtc_refuse_file(app, (uint8_t *)text.bytes, text.length); return false; }
    NSData *name = plain(url.lastPathComponent.stringByDeletingPathExtension), *place = plain(path ? path.stringByAbbreviatingWithTildeInPath : @"COULD NOT BE WRITTEN");
    if (!mtc_take_file(app, (uint8_t *)name.bytes, name.length, (uint8_t *)place.bytes, place.length, c->samples, c->size)) { free(c->samples); free(c); return false; }
    free(c->samples);
    free(c);
    return true;
}

// ---- cartridges ----

#define LARGEST_CARTRIDGE (2 << 20)

static NSString *cartridge_folder(void) { return [music_folder() stringByAppendingPathComponent:@"Cartridges"]; }

static NSData *read_cartridge(NSURL *url) {
    NSData *file = [[NSFileHandle fileHandleForReadingFromURL:url error:nil] readDataUpToLength:LARGEST_CARTRIDGE + 1 error:nil];
    return file.length > LARGEST_CARTRIDGE ? nil : file;
}

static void give_cartridge(NSData *word, NSData *file) { mtc_take_cartridge(app, (uint8_t *)word.bytes, word.length, (uint8_t *)(file.bytes ?: ""), file.length); }

// Copies a file that the player chose into our folder, because desk files only say the name. An older one of that name stays.
static void choose_cartridge(NSURL *url) {
    NSData *file = read_cartridge(url);
    if (!mtc_try_cartridge(app, (uint8_t *)(file.bytes ?: ""), file.length)) return;
    NSString *name = [[NSString alloc] initWithData:plain(url.lastPathComponent.stringByDeletingPathExtension) encoding:NSASCIIStringEncoding];
    for (NSString *sign in @[@"/", @":"]) name = [name stringByReplacingOccurrencesOfString:sign withString:@"-"];
    while ([name hasPrefix:@"."]) name = [name substringFromIndex:1];
    if (!name.length) name = @"Cartridge";
    if (name.length > 180) name = [name substringToIndex:180];
    [NSFileManager.defaultManager createDirectoryAtPath:cartridge_folder() withIntermediateDirectories:YES attributes:nil error:NULL];
    for (int i = 1; i < 1000; i++) {
        NSString *full = i == 1 ? [name stringByAppendingString:@".nes"] : [NSString stringWithFormat:@"%@ %d.nes", name, i], *path = [cartridge_folder() stringByAppendingPathComponent:full];
        if ([[NSData dataWithContentsOfFile:path] isEqualToData:file] || [file writeToFile:path options:NSDataWritingWithoutOverwriting error:NULL]) { give_cartridge(plain([@"nes " stringByAppendingString:full]), file); return; }
        if (![NSFileManager.defaultManager fileExistsAtPath:path]) break;
    }
    const char *why = "THE CARTRIDGE CAN'T BE COPIED TO THE MUSIC FOLDER";
    mtc_refuse_file(app, (uint8_t *)why, strlen(why));
}

static NSString *library_folder(void) { return [music_folder() stringByAppendingPathComponent:@"Library"]; }

// The names of what is in a folder, in order. Patches know only plain signs, so other names are left out.
static NSArray<NSString *> *names_in(NSString *folder) {
    NSMutableArray *out = [NSMutableArray array];
    for (NSString *name in [NSFileManager.defaultManager contentsOfDirectoryAtPath:folder error:NULL])
        if (![name hasPrefix:@"."] && ![name containsString:@"|"] && [name canBeConvertedToEncoding:NSASCIIStringEncoding]) [out addObject:name];
    return [out sortedArrayUsingSelector:@selector(localizedStandardCompare:)];
}

// Describes a folder without a library.txt: what is directly in it becomes a group, and every folder with sounds an instrument.
static void describe(NSMutableString *out, NSString *root, NSString *path, int depth) {
    NSString *folder = [root stringByAppendingPathComponent:path];
    NSMutableArray *inside = [NSMutableArray array];
    NSMutableString *sounds = [NSMutableString string];
    NSString *photo = @"";
    NSSet *endings = [NSSet setWithArray:@[@"wav", @"aif", @"aiff", @"mp3", @"m4a", @"flac"]];
    NSSet *pictures = [NSSet setWithArray:@[@"png", @"jpg", @"jpeg", @"webp", @"heic", @"gif"]];
    for (NSString *name in names_in(folder)) {
        NSString *kind = [NSFileManager.defaultManager attributesOfItemAtPath:[folder stringByAppendingPathComponent:name] error:NULL].fileType;
        // Links to other folders could go round in a circle.
        if ([kind isEqual:NSFileTypeDirectory]) [inside addObject:name]; else if ([endings containsObject:name.pathExtension.lowercaseString]) [sounds appendFormat:@"sound %@\n", name];
        else if (!photo.length && [pictures containsObject:name.pathExtension.lowercaseString]) photo = [NSString stringWithFormat:@"picture %@\n", [path stringByAppendingPathComponent:name]];
    }
    NSString *title = path.length ? path.lastPathComponent : @"SOUNDS";
    if (depth == 1 && inside.count) [out appendFormat:@"group %@|%@\n%@", path, title, photo];
    if (sounds.length) [out appendFormat:@"part %@|%@\n%@%@", path, title, photo, sounds];
    if (depth > 8 || out.length > 4000000) return;
    if (depth) { for (NSString *name in inside) describe(out, root, [path stringByAppendingPathComponent:name], depth + 1); return; }
    // First the instruments without a group, because all that comes after a group belongs to it.
    for (int grouped = 0; grouped < 2; grouped++) for (NSString *name in inside) {
        NSMutableString *one = [NSMutableString string];
        describe(one, root, name, 1);
        if ([one hasPrefix:@"group "] == grouped) [out appendString:one];
    }
}

// Tells the program what is in the library, and shows its folder.
static void read_library(void) {
    if (mtc_wants_folder(app)) {
        [NSFileManager.defaultManager createDirectoryAtPath:library_folder() withIntermediateDirectories:YES attributes:nil error:NULL];
        [NSWorkspace.sharedWorkspace openURL:[NSURL fileURLWithPath:library_folder()]];
    }
    if (!mtc_wants_library(app)) return;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSMutableString *all = [NSMutableString string];
        for (NSString *name in names_in(library_folder())) {
            NSString *folder = [library_folder() stringByAppendingPathComponent:name];
            BOOL is_folder = NO;
            if (![NSFileManager.defaultManager fileExistsAtPath:folder isDirectory:&is_folder] || !is_folder) continue;
            [all appendFormat:@"pack %@\n", name];
            NSString *text = [NSString stringWithContentsOfFile:[folder stringByAppendingPathComponent:@"library.txt"] encoding:NSUTF8StringEncoding error:NULL];
            if (text) {
                // Only the line before this may begin a folder.
                for (NSString *line in [text componentsSeparatedByCharactersInSet:NSCharacterSet.newlineCharacterSet]) if (![line hasPrefix:@"pack "]) [all appendFormat:@"%@\n", line];
            } else describe(all, folder, @"", 0);
        }
        NSData *text = plain(all);
        dispatch_async(dispatch_get_main_queue(), ^{ mtc_take_library(app, (uint8_t *)text.bytes, text.length); });
    });
}

// Reads the photos that the library shows, in a size that is enough for pixel art.
static void read_photos(void) {
    uint8_t name[512];
    for (size_t size; (size = mtc_wants_photo(app, name, sizeof name));) {
        NSData *word = [NSData dataWithBytes:name length:size];
        NSString *file = [library_folder() stringByAppendingPathComponent:[[NSString alloc] initWithData:word encoding:NSASCIIStringEncoding]];
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            CGImageSourceRef source = CGImageSourceCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:file], NULL);
            NSDictionary *how = @{ (id)kCGImageSourceCreateThumbnailFromImageAlways: @YES, (id)kCGImageSourceCreateThumbnailWithTransform: @YES, (id)kCGImageSourceThumbnailMaxPixelSize: @480 };
            CGImageRef image = source ? CGImageSourceCreateThumbnailAtIndex(source, 0, (__bridge CFDictionaryRef)how) : NULL;
            size_t w = image ? CGImageGetWidth(image) : 0, h = image ? CGImageGetHeight(image) : 0;
            uint32_t *px = calloc(MAX(w * h, 1), 4);
            if (image) {
                CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
                CGContextRef to = CGBitmapContextCreate(px, w, h, 8, w * 4, space, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
                if (to) { CGContextDrawImage(to, CGRectMake(0, 0, w, h), image); CGContextRelease(to); }
                CGColorSpaceRelease(space);
                CGImageRelease(image);
            }
            if (source) CFRelease(source);
            dispatch_async(dispatch_get_main_queue(), ^{ mtc_take_photo(app, (uint8_t *)word.bytes, word.length, (uint32_t)w, (uint32_t)h, px, w * h); free(px); });
        });
    }
}

// Reads the sounds of the bank and the library that come from our own folder.
static void read_bank(void) {
    uint8_t name[512];
    for (size_t size; (size = mtc_wants_wav(app, name, sizeof name));) {
        NSData *word = [NSData dataWithBytes:name length:size];
        NSString *file = [[NSString alloc] initWithData:word encoding:NSASCIIStringEncoding];
        if ([file hasPrefix:@"nes "]) { give_cartridge(word, read_cartridge([NSURL fileURLWithPath:[cartridge_folder() stringByAppendingPathComponent:[file substringFromIndex:4]]])); continue; }
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            Clip *c = NULL;
            NSString *path = nil;
            NSString *name = [file substringFromIndex:4], *place = [[file hasPrefix:@"lib "] ? library_folder() : music_folder() stringByAppendingPathComponent:name];
            // The sounds of the first desk are also in the program, for whoever has no library.
            if ([file hasPrefix:@"lib "] && ![NSFileManager.defaultManager fileExistsAtPath:place]) place = [[NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"Library"] stringByAppendingPathComponent:name];
            read_file([NSURL fileURLWithPath:place], false, &c, &path);
            dispatch_async(dispatch_get_main_queue(), ^{
                mtc_take_wav(app, (uint8_t *)word.bytes, word.length, c ? c->samples : (float *)"", c ? c->size : 0);
                if (c) { free(c->samples); free(c); }
            });
        });
    }
}

// ---- window ----

@interface Desk : NSView <NSApplicationDelegate, NSWindowDelegate>
@end

@implementation Desk {
    CALayer *picture;
    IOSurface *surfaces[3];
    CADisplayLink *link;
    NSTimer *slow;
    double stepped;
    int next, scale;
    bool reading;
    // The patch file that SAVE writes to, if there is one.
    NSURL *file;
    long drawn, skipped;
    double draw_ms, worst_ms;
}

- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { return YES; }
- (BOOL)isOpaque { return YES; }

- (instancetype)initWithFrame:(NSRect)frame {
    self = [super initWithFrame:frame];
    self.layer = [CALayer layer];
    self.wantsLayer = YES;
    self.layer.backgroundColor = CGColorGetConstantColor(kCGColorBlack);
    self.layerContentsRedrawPolicy = NSViewLayerContentsRedrawNever;
    picture = [CALayer layer];
    // The GPU makes the small picture large, without smoothing.
    picture.magnificationFilter = kCAFilterNearest;
    picture.opaque = YES;
    picture.anchorPoint = CGPointZero;
    picture.actions = @{ @"contents": NSNull.null, @"bounds": NSNull.null, @"position": NSNull.null };
    [self.layer addSublayer:picture];
    [self addTrackingArea:[[NSTrackingArea alloc] initWithRect:NSZeroRect options:NSTrackingMouseMoved | NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect owner:self userInfo:nil]];
    [self registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
    self.accessibilityElement = YES;
    self.accessibilityRole = NSAccessibilityImageRole;
    self.accessibilityLabel = @"A desk with two cassette players, a small keyboard, three effect pedals, a delay, a drone box, a Benjolin, a box of grains, two mixers, a pocket synthesizer and an amplifier. More can be added, such as a game console with a small television";
    return self;
}

- (void)viewDidMoveToWindow {
    if (!self.window || link) return;
    link = [self displayLinkWithTarget:self selector:@selector(frame:)];
    link.preferredFrameRateRange = CAFrameRateRangeMake(30, 60, 60);
    [link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    // The display link rests while the window is hidden or covered, but the music goes on.
    slow = [NSTimer timerWithTimeInterval:0.05 target:self selector:@selector(tick) userInfo:nil repeats:YES];
    slow.tolerance = 0.02;
    [NSRunLoop.mainRunLoop addTimer:slow forMode:NSRunLoopCommonModes];
}

- (void)step {
    stepped = guest_now = CACurrentMediaTime();
    mtc_step(app, stepped);
    pump();
    read_bank();
    read_library();
    read_photos();
}

- (void)tick {
    // Nobody sees a window that is covered, so nothing is drawn. Asked here, because no message comes if it was covered from the start.
    bool covered = !(self.window.occlusionState & NSWindowOcclusionStateVisible);
    if (link.paused != covered) link.paused = covered;
    if (CACurrentMediaTime() - stepped > 0.04) [self step];
}

- (void)frame:(CADisplayLink *)sender {
    [self step];
    double start = CACurrentMediaTime(), dpr = self.window.backingScaleFactor;
    NSSize size = [self convertSizeToBacking:self.bounds.size];
    scale = MAX(1, (int)MIN(size.width / DESK_W, size.height / DESK_H));
    int w = (int)ceil(size.width / scale), h = (int)ceil(size.height / scale);
    if (w < 1 || h < 1) return;
    if (!surfaces[0] || surfaces[0].width != w || surfaces[0].height != h) {
        for (int i = 0; i < 3; i++)
            surfaces[i] = [[IOSurface alloc] initWithProperties:@{ IOSurfacePropertyKeyWidth: @(w), IOSurfacePropertyKeyHeight: @(h), IOSurfacePropertyKeyBytesPerElement: @4, IOSurfacePropertyKeyPixelFormat: @((uint32_t)'BGRA') }];
        picture.bounds = CGRectMake(0, 0, w * scale / dpr, h * scale / dpr);
        picture.position = CGPointZero;
    }
    IOSurface *s = surfaces[next];
    if (s.inUse) { next = (next + 1) % 3; s = surfaces[next]; }
    [s lockWithOptions:0 seed:NULL];
    size_t stride = s.bytesPerRow / 4;
    bool changed = mtc_draw(app, w, h, stride, s.baseAddress, stride * h);
    [s unlockWithOptions:0 seed:NULL];
    if (changed) {
        picture.contents = s;
        next = (next + 1) % 3;
    }
    double ms = (CACurrentMediaTime() - start) * 1000;
    if (changed) drawn++; else skipped++;
    draw_ms += ms;
    if (ms > worst_ms) worst_ms = ms;
}

- (NSPoint)pixel:(NSEvent *)event {
    NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
    double k = self.window.backingScaleFactor / MAX(1, scale);
    return NSMakePoint(floor(p.x * k), floor(p.y * k));
}

- (void)mouse:(NSEvent *)event kind:(uint32_t)kind {
    NSPoint p = [self pixel:event];
    mtc_mouse(app, kind, p.x, p.y);
    pump();
    NSCursor *cursors[] = { NSCursor.arrowCursor, NSCursor.openHandCursor, NSCursor.closedHandCursor, NSCursor.pointingHandCursor, NSCursor.IBeamCursor };
    [cursors[MIN(mtc_cursor(app), 4)] set];
    [self ask];
    if (mtc_wants_mic(app))
        [AVCaptureDevice requestAccessForMediaType:AVMediaTypeAudio completionHandler:^(BOOL allowed) {
            dispatch_async(dispatch_get_main_queue(), ^{ mtc_set_mic(app, allowed && start_mic()); pump(); });
        }];
}

// Decoding takes a moment, so it doesn't run on the main thread.
- (void)load:(NSURL *)url {
    reading = true;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        Clip *c = NULL;
        NSString *path = nil, *why = read_file(url, true, &c, &path);
        dispatch_async(dispatch_get_main_queue(), ^{ self->reading = false; take_clip(url, why, c, path); pump(); });
    });
}

// ---- patch files ----

enum { LARGEST_PATCH = 1 << 20 };

- (void)useFile:(NSURL *)url {
    file = url;
    self.window.title = url ? [url.lastPathComponent.stringByDeletingPathExtension stringByAppendingString:@" - PureBlood"] : @"PureBlood";
}

- (void)saveTo:(NSURL *)url {
    NSMutableData *text = [NSMutableData dataWithLength:LARGEST_PATCH];
    size_t size = mtc_patch(app, text.mutableBytes, text.length);
    NSError *error = nil;
    NSString *why = @"";
    if (!size || size > text.length) why = @"THE PATCH IS TOO LARGE";
    else {
        text.length = size;
        if (![text writeToURL:url options:NSDataWritingAtomic error:&error]) why = error.localizedDescription ?: @"THE FILE CAN'T BE WRITTEN";
        else [self useFile:url];
    }
    NSData *name = plain(url.lastPathComponent.stringByDeletingPathExtension), *reason = plain(why);
    mtc_saved(app, (uint8_t *)name.bytes, name.length, (uint8_t *)reason.bytes, reason.length);
}

- (void)openFrom:(NSURL *)url {
    NSFileHandle *from = [NSFileHandle fileHandleForReadingFromURL:url error:nil];
    // One byte more than allowed, to notice a file that is too large.
    NSData *text = [from readDataUpToLength:LARGEST_PATCH + 1 error:nil];
    if (text.length > LARGEST_PATCH) text = nil;
    NSData *name = plain(url.lastPathComponent.stringByDeletingPathExtension);
    if (mtc_load_patch(app, (uint8_t *)name.bytes, name.length, (uint8_t *)(text.bytes ?: ""), text.length)) [self useFile:url];
    pump();
}

- (void)askPatch {
    uint32_t errand = mtc_wants_errand(app);
    if (!errand) return;
    UTType *type = [UTType typeWithFilenameExtension:@"manticore"];
    if (errand == 4) [self useFile:nil];
    else if (errand == 1 && file) [self saveTo:file];
    else if (errand == 3) {
        NSOpenPanel *panel = [NSOpenPanel openPanel];
        panel.allowedContentTypes = @[type];
        [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse answer) { if (answer == NSModalResponseOK && panel.URL) [self openFrom:panel.URL]; }];
    } else {
        NSSavePanel *panel = [NSSavePanel savePanel];
        panel.allowedContentTypes = @[type];
        panel.nameFieldStringValue = file ? file.lastPathComponent : @"My desk.manticore";
        [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse answer) { if (answer == NSModalResponseOK && panel.URL) [self saveTo:panel.URL]; }];
    }
}

- (void)act:(NSMenuItem *)item {
    if (self.window.attachedSheet) return;
    mtc_act(app, (uint32_t)item.tag);
    pump();
    [self askPatch];
}

- (void)ask {
    [self askPatch];
    if (mtc_wants_cartridge(app)) {
        NSOpenPanel *panel = [NSOpenPanel openPanel];
        UTType *type = [UTType typeWithFilenameExtension:@"nes"];
        if (type) panel.allowedContentTypes = @[type];
        panel.message = @"Choose a cartridge: a .nes file with mapper 0, 1, 2, 3, 4 or 7";
        [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse answer) {
            if (answer == NSModalResponseOK && panel.URL) choose_cartridge(panel.URL); else mtc_refuse_file(app, (uint8_t *)"", 0);
        }];
    }
    if (!mtc_wants_file(app)) return;
    if (reading) return;
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.allowedContentTypes = @[UTTypeAudio, UTTypeMPEG4Movie, UTTypeQuickTimeMovie];
    panel.message = @"Choose a sound: M4A, MP3, WAV, AIFF or the sound of an MP4";
    [panel beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse answer) {
        if (answer == NSModalResponseOK && panel.URL) [self load:panel.URL]; else mtc_refuse_file(app, (uint8_t *)"", 0);
    }];
}

- (NSURL *)dropped:(id<NSDraggingInfo>)info {
    return [info.draggingPasteboard readObjectsForClasses:@[NSURL.class] options:@{ NSPasteboardURLReadingFileURLsOnlyKey: @YES }].firstObject;
}
- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)info { return [self dropped:info] && !reading ? NSDragOperationCopy : NSDragOperationNone; }
- (BOOL)performDragOperation:(id<NSDraggingInfo>)info {
    NSURL *url = [self dropped:info];
    NSPoint p = [self convertPoint:info.draggingLocation fromView:nil];
    double k = self.window.backingScaleFactor / MAX(1, scale);
    if (url && [url.pathExtension.lowercaseString isEqual:@"pbd"]) {
        // The file is read and tried out on another thread. The box comes when that is done, or the bar says why not.
        guests_drop(url.fileSystemRepresentation, floor(p.x * k), floor(p.y * k));
        return YES;
    }
    if (url && [url.pathExtension.lowercaseString isEqual:@"nes"]) {
        if (!mtc_drop_cartridge(app, floor(p.x * k), floor(p.y * k))) return NO;
        choose_cartridge(url);
        return YES;
    }
    if (!url || reading || !mtc_drop_file(app, floor(p.x * k), floor(p.y * k))) return NO;
    [self load:url];
    return YES;
}

- (void)mouseDown:(NSEvent *)e { [self mouse:e kind:e.clickCount == 2]; }
- (void)rightMouseDown:(NSEvent *)e { [self mouse:e kind:5]; }
- (void)mouseUp:(NSEvent *)e { [self mouse:e kind:4]; }
- (void)mouseMoved:(NSEvent *)e { [self mouse:e kind:2]; }
- (void)mouseDragged:(NSEvent *)e { [self mouse:e kind:e.modifierFlags & NSEventModifierFlagShift ? 3 : 2]; }
- (void)scrollWheel:(NSEvent *)e {
    NSPoint p = [self pixel:e];
    double side = e.scrollingDeltaX;
    if (fabs(side) > fabs(e.scrollingDeltaY)) { mtc_scroll(app, e.hasPreciseScrollingDeltas ? side * self.window.backingScaleFactor / MAX(1, scale) : side * 12); return; }
    mtc_wheel(app, p.x, p.y, e.hasPreciseScrollingDeltas ? e.scrollingDeltaY / 6 : e.scrollingDeltaY);
}

// The formula editor needs signs as they are typed, and keys that repeat.
- (BOOL)type:(NSEvent *)e {
    if (e.modifierFlags & (NSEventModifierFlagCommand | NSEventModifierFlagControl) || !e.characters.length) return NO;
    unichar c = [e.characters characterAtIndex:0];
    switch (c) {
        case NSLeftArrowFunctionKey: c = 1; break;
        case NSRightArrowFunctionKey: c = 2; break;
        case NSUpArrowFunctionKey: c = 3; break;
        case NSDownArrowFunctionKey: c = 4; break;
        case NSHomeFunctionKey: c = 5; break;
        case NSEndFunctionKey: c = 6; break;
        case NSDeleteCharacter: c = 8; break;
        case NSDeleteFunctionKey: c = 127; break;
        case NSEnterCharacter: c = 13; break;
        case 13: case 27: break;
        default: if (c < 32 || c > 126) c = 0;
    }
    // While the player writes, a sign that means nothing isn't a key for the keyboard either.
    bool taken = mtc_type(app, (uint8_t)c);
    if (taken) pump();
    return taken;
}
- (void)paste:(id)sender {
    NSData *text = [[NSPasteboard.generalPasteboard stringForType:NSPasteboardTypeString] dataUsingEncoding:NSUTF8StringEncoding];
    if (text.length) mtc_paste(app, (uint8_t *)text.bytes, text.length);
    pump();
}
- (void)copy:(id)sender {
    uint8_t text[512];
    size_t size = mtc_copy(app, text, sizeof text);
    if (!size) return;
    [NSPasteboard.generalPasteboard clearContents];
    [NSPasteboard.generalPasteboard setString:[[NSString alloc] initWithBytes:text length:size encoding:NSASCIIStringEncoding] forType:NSPasteboardTypeString];
}

- (BOOL)key:(NSEvent *)e down:(bool)down {
    NSString *s = e.charactersIgnoringModifiers.uppercaseString;
    // The arrows, for the game of a console.
    unichar arrows[] = { NSLeftArrowFunctionKey, NSRightArrowFunctionKey, NSUpArrowFunctionKey, NSDownArrowFunctionKey };
    for (int i = 0; i < 4; i++) if (s.length && [s characterAtIndex:0] == arrows[i]) return mtc_key(app, (uint8_t)(i + 1), down);
    if (!s.length || [s characterAtIndex:0] > 127) return NO;
    return mtc_key(app, (uint8_t)[s characterAtIndex:0], down);
}
- (void)keyDown:(NSEvent *)e { if ([self type:e]) return; if (!e.isARepeat && ![self key:e down:true]) [super keyDown:e]; }
- (void)keyUp:(NSEvent *)e { [self key:e down:false]; pump(); }
- (void)windowDidResignKey:(NSNotification *)n { mtc_release_all(app); }
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)a { return YES; }

// Clicks and types as a player does, through the window's own events.
- (void)write:(NSString *)text {
    double k = MAX(1, scale) / self.window.backingScaleFactor;
    double left = MAX(0, ((int)surfaces[0].width - DESK_W) / 2), top = MAX(0, ((int)surfaces[0].height - DESK_H) / 2);
    double places[][2] = {{433, 173}, {370, 130}};
    for (int i = 0; i < 2; i++) {
        NSPoint at = [self convertPoint:NSMakePoint((left + places[i][0]) * k, (top + places[i][1]) * k) toView:nil];
        for (int up = 0; up < 2; up++)
            [self.window sendEvent:[NSEvent mouseEventWithType:up ? NSEventTypeLeftMouseUp : NSEventTypeLeftMouseDown location:at modifierFlags:0 timestamp:0 windowNumber:self.window.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1]];
    }
    NSMutableString *keys = [NSMutableString stringWithFormat:@"%C", (unichar)NSEndFunctionKey];
    for (int i = 0; i < 60; i++) [keys appendString:@"\x7f"];
    [keys appendString:text];
    for (NSUInteger i = 0; i < keys.length; i++) {
        NSString *c = [keys substringWithRange:NSMakeRange(i, 1)];
        [self keyDown:[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:self.window.windowNumber context:nil characters:c charactersIgnoringModifiers:c isARepeat:i % 2 keyCode:0]];
    }
}

- (void)report {
    uint8_t text[512];
    size_t size = mtc_copy(app, text, sizeof text);
    if (size) printf("formula %.*s\n", (int)size, text);
    printf("%dx%d at %dx: %ld frames drawn, %ld unchanged, %.2f ms each, worst %.2f ms\n", (int)surfaces[0].width, (int)surfaces[0].height, scale, drawn, skipped, draw_ms / MAX(1, drawn + skipped), worst_ms);
    printf("sound %.2f s, peak %.3f, failed blocks %ld, late callbacks %ld, worst load %.1f%%\n", (double)frames / RATE, (double)peak, (long)failed, (long)late, (double)worst_load * 100);
    fflush(stdout);
}
@end

// ---- without a window ----

// From the first screen past the tables to the desk.
static void begin(void) { mtc_key(app, ' ', true); mtc_key(app, ' ', true); }

static void play_offline(double *now, double seconds) {
    float out[BLOCK * 2];
    static double owed;
    for (double end = *now + seconds; *now < end; *now += 1.0 / 60) {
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
    double seconds = atof(at[1]), now = 100;
    int w = 640, h = 400;
    uint32_t *px = calloc(w * h, 4);
    mtc_step(app, now);
    mtc_draw(app, w, h, w, px, w * h);
    begin();
    settle(now);
    if (strcmp(file, "-")) { guests_drop(file, 300, 200); settle(now); printf("dropped: guests %d, said \"%s\"\n", guests_alive(), guests_said()); }
    if (strcmp(desk, "-")) {
        NSData *text = [NSData dataWithContentsOfFile:@(desk)];
        printf("desk %s\n", mtc_load_patch(app, (uint8_t *)"test", 4, (uint8_t *)(text.bytes ?: ""), text.length) ? "loaded" : "refused");
        settle(now);
    }
    printf("guests %d, said \"%s\"\n", guests_alive(), guests_said());
    bool listen = getenv("PUREBLOOD_LISTEN") != NULL;
    if (listen) {
        // The real audio device asks for the blocks.
        OSStatus e = start_output();
        if (e) { fprintf(stderr, "no sound: audio device error %d\n", (int)e); return 1; }
        for (double end = CACurrentMediaTime() + seconds; CACurrentMediaTime() < end; usleep(16000)) { mtc_step(app, guest_now = now += 0.016); pump(); }
        printf("sound %.2f s, peak %.3f, failed blocks %ld, late callbacks %ld, worst load %.1f%%\n", (double)frames / RATE, (double)peak, (long)failed, (long)late, (double)worst_load * 100);
    } else {
        float block[BLOCK * 2], top = 0;
        uint32_t sum = 2166136261u;
        double owed = 0, all = 0, slowest = 0;
        long n = 0;
        for (double end = now + seconds; now < end; now += 1.0 / 60) {
            mtc_step(app, guest_now = now);
            pump();
            for (owed += RATE / 60.0; owed >= BLOCK; owed -= BLOCK) {
                double t = CACurrentMediaTime();
                run_block(block);
                t = (CACurrentMediaTime() - t) * 1000;
                all += t;
                // The first blocks build the patches of the desk, which takes longer with or without guests.
                if (n >= 100 && t > slowest) slowest = t;
                for (size_t i = 0; i < sizeof block; i++) sum = (sum ^ ((uint8_t *)block)[i]) * 16777619u;
                for (int i = 0; i < BLOCK * 2; i++) top = MAX(top, fabsf(block[i]));
                if (++n % 500 == 0) printf("block %ld sound %08x loudest %.9g\n", n, sum, (double)top);
            }
        }
        printf("%ld blocks, failed blocks %ld, one block %.4f ms, slowest after the first hundred %.3f ms\n", n, (long)failed, all / MAX(1, n), slowest);
    }
    printf("guests %d, said \"%s\"\n", guests_alive(), guests_said());
    mtc_step(app, guest_now = now);
    pump();
    mtc_draw(app, w, h, w, px, w * h);
    uint32_t seen = 2166136261u;
    for (int i = 0; i < w * h * 4; i++) seen = (seen ^ ((uint8_t *)px)[i]) * 16777619u;
    printf("picture %08x\n", seen);
    if (out) {
        NSMutableData *text = [NSMutableData dataWithLength:1 << 20];
        text.length = mtc_patch(app, text.mutableBytes, text.length);
        [text writeToFile:@(out) atomically:YES];
    }
    return save(png, px, w, h, 2);
}

static int save(const char *file, const uint32_t *px, int w, int h, int k) {
    NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:w * k pixelsHigh:h * k bitsPerSample:8 samplesPerPixel:3 hasAlpha:NO isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:w * k * 3 bitsPerPixel:24];
    for (int y = 0; y < h * k; y++) for (int x = 0; x < w * k; x++) {
        uint32_t c = px[y / k * w + x / k];
        uint8_t *to = rep.bitmapData + (y * w * k + x) * 3;
        to[0] = c >> 16; to[1] = c >> 8; to[2] = c;
    }
    return [[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:@(file) atomically:YES] ? 0 : 1;
}

static int shot(const char *file, double seconds, int more, char **drag) {
    int w = 640, h = 400, k = 2;
    uint32_t *px = calloc(w * h, 4);
    double now = 100;
    mtc_step(app, now);
    if (seconds > 0) { mtc_draw(app, w, h, w, px, w * h); begin(); play_offline(&now, seconds); }
    else mtc_step(app, now + 2.2);
    if (seconds <= 0) for (int i = 0; i < 25; i++) mtc_step(app, now += 0.1);
    if (more >= 4) {
        double x = atof(drag[0]), y = atof(drag[1]), dx = atof(drag[2]) - x, dy = atof(drag[3]) - y;
        mtc_mouse(app, 0, x, y);
        for (int i = 1; i <= 10; i++) { mtc_mouse(app, 2, x + dx * i / 10, y + dy * i / 10); play_offline(&now, 0.03); }
        play_offline(&now, 1);
        if (more > 4) { mtc_mouse(app, 4, 0, 0); play_offline(&now, atof(drag[4])); }
        if (more > 5) { for (int i = 0; i < 300; i++) mtc_type(app, 127); for (char *c = drag[5]; *c; c++) mtc_type(app, (uint8_t)*c); play_offline(&now, 1); }
    }
    mtc_draw(app, w, h, w, px, w * h);
    return save(file, px, w, h, k);
}

static int sheet(const char *file, int more, char **at) {
    int w = 640, h = 400;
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
    int w = 640, h = 400;
    uint32_t *px = calloc(w * h, 4);
    double now = 100, from = CACurrentMediaTime();
    mtc_step(app, now);
    mtc_draw(app, w, h, w, px, w * h);
    begin();
    NSURL *url = [NSURL fileURLWithPath:@(file)];
    Clip *c = NULL;
    NSString *path = nil, *why = read_file(url, out != NULL, &c, &path);
    mtc_drop_file(app, 0, 0);
    double length = c ? (double)c->size / RATE : 0; // take_clip frees it
    if (!take_clip(url, why, c, path)) { fprintf(stderr, "%s\n", why.UTF8String ?: "not taken"); return 1; }
    printf("%.3f s read in %.0f ms\n", length, (CACurrentMediaTime() - from) * 1000);
    mtc_key(app, ' ', true);
    play_offline(&now, 1.3);
    mtc_draw(app, w, h, w, px, w * h);
    if (save(png, px, w, h, 2)) return 1;
    if (!out) return 0;
    mtc_key(app, 13, true);
    float block[BLOCK * 2], *sound = calloc(RATE * 13, 8);
    double slowest = 0;
    size_t n = 0;
    for (double end = now + 12, owed = 0; now < end; now += 1.0 / 60) {
        mtc_step(app, now);
        pump();
        for (owed += RATE / 60.0; owed >= BLOCK; owed -= BLOCK, n += BLOCK) {
            double t = CACurrentMediaTime();
            run_block(block);
            slowest = MAX(slowest, (CACurrentMediaTime() - t) * 1000);
            memcpy(sound + n * 2, block, sizeof block);
        }
    }
    printf("slowest block %.3f ms\n", slowest);
    mtc_draw(app, w, h, w, px, w * h);
    save([@(png) stringByAppendingString:@".desk.png"].UTF8String, px, w, h, 2);
    AudioStreamBasicDescription format = { RATE, kAudioFormatLinearPCM, kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked, 4, 1, 4, 2, 16, 0 }, client = { RATE, kAudioFormatLinearPCM, kAudioFormatFlagsNativeFloatPacked, 8, 1, 8, 2, 32, 0 };
    ExtAudioFileRef to;
    AudioBufferList list = { 1, {{ 2, (UInt32)(n * 8), sound }} };
    if (ExtAudioFileCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:@(out)], kAudioFileWAVEType, &format, NULL, kAudioFileFlags_EraseFile, &to)) return 1;
    ExtAudioFileSetProperty(to, kExtAudioFileProperty_ClientDataFormat, sizeof client, &client);
    ExtAudioFileWrite(to, (UInt32)n, &list);
    return ExtAudioFileDispose(to) ? 1 : 0;
}

static int bench(void) {
    int w = 640, h = 400;
    uint32_t *px = calloc(w * h, 4);
    double now = 100, t;
    #define TIME(name, n, code) t = CACurrentMediaTime(); for (int i = 0; i < n; i++) { code; } printf("%-28s %8.3f ms\n", name, (CACurrentMediaTime() - t) * 1000 / n)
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
            double from = CACurrentMediaTime();
            run_block(fog);
            double ms = (CACurrentMediaTime() - from) * 1000;
            all += ms;
            if (b == 0) change = ms; else slow = MAX(slow, ms);
        }
        printf("sound, FOG mode %d, %2d bit     %8.3f ms, slowest %.3f, first %.3f\n", i % 4, i < 4 ? 16 : 8, all / 3000, slow, change);
        mtc_mouse(app, 0, 290 + 48, 30 + 8); mtc_mouse(app, 4, 0, 0);
        if (i % 4 == 3) { mtc_mouse(app, 0, 290 + 88, 30 + 8); mtc_mouse(app, 4, 0, 0); }
        mtc_step(app, now += 1.0 / 60);
        double from = CACurrentMediaTime();
        pump();
        printf("%-28s %8.3f ms\n", "  the change itself", (CACurrentMediaTime() - from) * 1000);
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
        double from = CACurrentMediaTime();
        run_block(out);
        slowest = MAX(slowest, (CACurrentMediaTime() - from) * 1000);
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
    @autoreleasepool {
        mach_timebase_info_data_t t;
        mach_timebase_info(&t);
        ns_per_tick = (double)t.numer / t.denom;
        app = mtc_new();
        sound = mtc_sound_new(RATE);
        if (!app || !sound) { fputs("the sound engine doesn't start\n", stderr); return 1; }
        NSString *mode = argc > 1 ? @(argv[1]) : @"";
        // Where dropped guest devices are kept, beside the cartridges.
        guests_begin(app, (getenv("PUREBLOOD_GUESTS") ? @(getenv("PUREBLOOD_GUESTS")) : [music_folder() stringByAppendingPathComponent:@"Guests"]).fileSystemRepresentation);
        if ([mode isEqual:@"--guest"] && argc > 4) return guest(argc - 2, argv + 2);
        if ([mode isEqual:@"--guest-check"] && argc > 2) return guests_check(argv[2], argc > 3 ? atoi(argv[3]) : 4000);
        if ([mode isEqual:@"--shot"] && argc > 3) return shot(argv[2], atof(argv[3]), argc - 4, argv + 4);
        if ([mode isEqual:@"--sheet"] && argc > 4) return sheet(argv[2], argc - 3, argv + 3);
        if ([mode isEqual:@"--cut"] && argc > 3) return cut(argv[2], argv[3], argc > 4 ? argv[4] : NULL);
        if ([mode isEqual:@"--bench"]) return bench();

        NSApplication *a = NSApplication.sharedApplication;
        a.activationPolicy = NSApplicationActivationPolicyRegular;
        NSMenu *bar = [NSMenu new], *menu = [NSMenu new];
        [bar addItem:[NSMenuItem new]];
        [menu addItemWithTitle:@"Quit PureBlood" action:@selector(terminate:) keyEquivalent:@"q"];
        bar.itemArray[0].submenu = menu;
        [bar addItem:[NSMenuItem new]];
        NSMenu *files = [[NSMenu alloc] initWithTitle:@"File"];
        NSString *titles[] = { @"Save", @"Save As...", @"Load..." }, *keys[] = { @"s", @"S", @"o" };
        for (int i = 0; i < 3; i++) [files addItemWithTitle:titles[i] action:@selector(act:) keyEquivalent:keys[i]].tag = i + 1;
        bar.itemArray[1].submenu = files;
        [bar addItem:[NSMenuItem new]];
        NSMenu *edit = [[NSMenu alloc] initWithTitle:@"Edit"];
        [edit addItemWithTitle:@"Undo" action:@selector(act:) keyEquivalent:@"z"].tag = 5;
        [edit addItemWithTitle:@"Redo" action:@selector(act:) keyEquivalent:@"Z"].tag = 6;
        [edit addItem:NSMenuItem.separatorItem];
        [edit addItemWithTitle:@"Copy Formula" action:@selector(copy:) keyEquivalent:@"c"];
        [edit addItemWithTitle:@"Paste" action:@selector(paste:) keyEquivalent:@"v"];
        bar.itemArray[2].submenu = edit;
        a.mainMenu = bar;

        NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 1280, 800) styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable backing:NSBackingStoreBuffered defer:NO];
        window.title = @"PureBlood";
        window.contentMinSize = NSMakeSize(DESK_W, DESK_H);
        window.collectionBehavior = NSWindowCollectionBehaviorFullScreenPrimary;
        window.releasedWhenClosed = NO;
        window.tabbingMode = NSWindowTabbingModeDisallowed;
        Desk *desk = [[Desk alloc] initWithFrame:NSMakeRect(0, 0, 1280, 800)];
        window.contentView = desk;
        window.delegate = desk;
        a.delegate = desk;
        [window center];
        [window makeFirstResponder:desk];
        [window makeKeyAndOrderFront:nil];
        OSStatus e = start_output();
        if (e) fprintf(stderr, "no sound: audio device error %d\n", (int)e);
        if ([mode isEqual:@"--run"] && argc > 2) {
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC * 3), dispatch_get_main_queue(), ^{ begin(); if (argc > 3) [desk write:@(argv[3])]; });
            if (argc > 4) {
                dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC * 5), dispatch_get_main_queue(), ^{ if (mtc_drop_file(app, 0, 0)) [desk load:[NSURL fileURLWithPath:@(argv[4])]]; });
                dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC * 6), dispatch_get_main_queue(), ^{ mtc_key(app, ' ', true); });
                dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC * 8), dispatch_get_main_queue(), ^{ mtc_key(app, 13, true); });
            }
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(NSEC_PER_SEC * atof(argv[2]))), dispatch_get_main_queue(), ^{ [desk report]; [a terminate:nil]; });
        } else [a activateIgnoringOtherApps:YES];
        [a run];
    }
    return 0;
}

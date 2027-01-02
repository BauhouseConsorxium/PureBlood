// Guest devices for the hosts that are not a browser: the Mac and Linux. guest.c runs the files with Wasmtime, and
// docs/guest-devices.md has the interface and the limits. A host calls these few functions, and nothing else about guests.
#ifndef PUREBLOOD_GUEST_H
#define PUREBLOOD_GUEST_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Once, before everything else. `folder` is where dropped files are kept, as their SHA-256 and `.pbd`.
void guests_begin(uint64_t app, const char *folder);
// A file was dropped at this pixel of the desk. It is read, checked and tried out on a thread of its own.
void guests_drop(const char *path, double x, double y);
// On the window's thread, after each step of the program: errands, new files, pictures, and devices that were stopped.
void guests_step(double now);
// On the window's thread, for a message of the program. True if it was the knob of a guest, which the sound doesn't need.
bool guests_knob(const char *name, size_t size, float value);
// On the audio thread, before each block of the sound. It asks for no memory and waits for nothing.
void guests_play(uint64_t sound);

// For tests: whether a file is still being checked, how many devices run, and what was said last.
bool guests_busy(void);
int guests_alive(void);
const char *guests_said(void);
// For tests: runs one file alone and prints checksums of what it answers. See parity/guest.mjs.
int guests_check(const char *path, int blocks);
#endif

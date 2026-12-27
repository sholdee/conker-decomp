/* play_window.h, for Linux and Windows. */
#define _DEFAULT_SOURCE /* MAP_ANONYMOUS and MAP_NORESERVE */
#include "play_window.h"

#include <stddef.h>
#include <stdint.h>

#ifndef PORT_64BIT
void *play_reserveWindow(void) {
    return NULL;
}

void play_releaseWindow(void *window) {
    (void)window;
}

int play_commitWindow(void *at, unsigned bytes) {
    (void)at;
    (void)bytes;
    return 0;
}
#else
static const uintptr_t size = (uintptr_t)1 << 32;

/* Twice the size always holds an aligned window. */
static uintptr_t aligned(void *p) {
    return ((uintptr_t)p + size - 1) & ~(size - 1);
}

#ifdef _WIN32
#include <windows.h>

/* Windows cannot give back a part of a reservation. So this gives back the whole one and takes the window from it.
   Another thread can take these addresses between the two calls. */
void *play_reserveWindow(void) {
    for (int i = 0; i < 16; i++) {
        void *p = VirtualAlloc(NULL, size * 2, MEM_RESERVE, PAGE_NOACCESS);
        if (!p) return NULL;
        VirtualFree(p, 0, MEM_RELEASE);
        p = VirtualAlloc((void *)aligned(p), size, MEM_RESERVE, PAGE_NOACCESS);
        if (p) return p;
    }
    return NULL;
}

void play_releaseWindow(void *window) {
    VirtualFree(window, 0, MEM_RELEASE);
}

int play_commitWindow(void *at, unsigned bytes) {
    return VirtualAlloc(at, bytes, MEM_COMMIT, PAGE_READWRITE) != NULL;
}
#else
#include <sys/mman.h>
#include <unistd.h>

void *play_reserveWindow(void) {
    char *p = mmap(NULL, size * 2, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) return NULL;
    char *window = (char *)aligned(p);
    if (window != p) munmap(p, (size_t)(window - p));
    munmap(window + size, size - (size_t)(window - p));
    return window;
}

void play_releaseWindow(void *window) {
    munmap(window, size);
}

int play_commitWindow(void *at, unsigned bytes) {
    uintptr_t page = (uintptr_t)sysconf(_SC_PAGESIZE), first = (uintptr_t)at & ~(page - 1);
    return !mprotect((void *)first, ((uintptr_t)at + bytes - first + page - 1) & ~(page - 1), PROT_READ | PROT_WRITE);
}
#endif
#endif

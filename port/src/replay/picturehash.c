/* The picture check. See picturehash.h. */
#include "picturehash.h"
#include "port/host.h"
#include "stale.h"
#include <string.h>

uint64_t port_pictureHash(const uint16_t *pixels, unsigned count) {
    if (pixels == NULL) return 0;
    uint64_t h = 0xcbf29ce484222325ull;
    for (unsigned i = 0; i < count; i++) {
        h = (h ^ pixels[i]) * 0x100000001b3ull;
    }
    return h;
}

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

void port_pictureHashHeader(uint8_t out[PICHASH_HEADER], unsigned pointerBits) {
    memcpy(out, "NPH1", 4);
    put32(out + 4, PICHASH_RECORD);
    put32(out + 8, pointerBits);
    put32(out + 12, 0);
}

void port_pictureHashRecord(uint8_t out[PICHASH_RECORD], uint32_t task, uint32_t state, uint32_t width,
                            uint32_t height, uint64_t hash0, uint64_t hash1) {
    put32(out, task);
    put32(out + 4, state);
    put32(out + 8, width << 16 | (height & 0xffff));
    put32(out + 12, 0);
    put32(out + 16, (uint32_t)hash0);
    put32(out + 20, (uint32_t)(hash0 >> 32));
    put32(out + 24, (uint32_t)hash1);
    put32(out + 28, (uint32_t)(hash1 >> 32));
}

int port_pictureHashParse(const char *path, const char *picture, const char **error) {
    *error = NULL;
    if (path == NULL || path[0] == '\0') return 0;
    if (picture == NULL || strcmp(picture, "1") != 0) {
        *error = "PORT_PICTURE_HASH needs the software picture (PORT_PICTURE=1)";
        return 0;
    }
    return 1;
}

int port_pictureHashOn(void) {
    /* 0 until the first call, then 1 (off) or 2 (on). Zero at start, so it is in .bss and the program's .data,
       and the game's data after it, keep their addresses. */
    static int state;
    if (state == 0) {
        const char *error;
        state = 1 + port_pictureHashParse(host_getenv("PORT_PICTURE_HASH"), host_getenv("PORT_PICTURE"), &error);
    }
    return state == 2;
}

/* The oracle's STATE count. Weak: not every program has the oracle. */
unsigned port_oracleFrameCount(void) __attribute__((weak));

static uint16_t *const *gameFramebuffers;
static const int32_t *gameWidth, *gameHeight;
static int fd = -2; /* -2: the variables are not read yet, -1: off */
static uint32_t task;

void port_pictureHashGame(uint16_t *const *framebuffers, const int32_t *width, const int32_t *height) {
    gameFramebuffers = framebuffers;
    gameWidth = width;
    gameHeight = height;
}

static const char *writeAll(const uint8_t *bytes, unsigned length) {
    while (length) {
        int n = host_fileWrite(fd, bytes, length);
        if (n <= 0) return "picture hash: write failed";
        bytes += n;
        length -= (unsigned)n;
    }
    return NULL;
}

void port_pictureHashClose(void) {
    if (fd >= 0) host_fileClose(fd);
    fd = -1;
}

const char *port_pictureHashOpen(const char *path) {
    if (gameFramebuffers == NULL || gameWidth == NULL || gameHeight == NULL)
        return "PORT_PICTURE_HASH needs the game's framebuffers (port_pictureHashGame)";
    fd = host_fileOpen(path, 1);
    if (fd < 0) return "picture hash: cannot open the file of PORT_PICTURE_HASH";
    task = 0;
    uint8_t header[PICHASH_HEADER];
    port_pictureHashHeader(header, (unsigned)(sizeof(void *) * 8));
    return writeAll(header, sizeof header);
}

void port_pictureHashTask(void) {
    if (fd == -1) return;
    if (fd == -2) {
        const char *error, *path = host_getenv("PORT_PICTURE_HASH");
        int on = port_pictureHashParse(path, host_getenv("PORT_PICTURE"), &error);
        if (error) port_fatal("%s", error);
        fd = -1;
        if (!on) return;
        error = port_pictureHashOpen(path);
        if (error) port_fatal("%s: %s", error, path);
    }
    uint32_t width = *gameWidth > 0 && *gameWidth <= 1024 ? (uint32_t)*gameWidth : 0;
    uint32_t height = *gameHeight > 0 && *gameHeight <= 1024 ? (uint32_t)*gameHeight : 0;
    /* The hash reads the framebuffers: not a game read. */
    port_staleSuspend();
    uint64_t hash0 = port_pictureHash(gameFramebuffers[0], width * height);
    uint64_t hash1 = port_pictureHash(gameFramebuffers[1], width * height);
    port_staleResume();
    uint8_t record[PICHASH_RECORD];
    port_pictureHashRecord(record, ++task, port_oracleFrameCount ? port_oracleFrameCount() : 0, width, height, hash0,
                           hash1);
    const char *error = writeAll(record, sizeof record);
    if (error) port_fatal("%s", error);
}

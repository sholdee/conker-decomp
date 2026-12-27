/*
 * The loader of the ROM-equal runs of a release program (ADR 0025, port/include/port/romtables.h).
 * port/package/romtables.py fills the map after the link.
 *
 * Each run comes from one of two kinds of source, as the copy search found it: the ROM file itself (the start of the
 * ROM, init_data and the debugger segment, which the ROM stores unpacked), or one packed stream of the game segment
 * (the game_data segment, or one 4 KiB page of the game code), unpacked with the port's inflate. The main of
 * romtables_main.c calls it first, before the main of main.c: before the renderer, the ROM mapping and its
 * converters, and any game code. So it reads the ROM file itself, as the file holds it, and checks it as port_romLoad
 * does. It stops through port_romTablesFail, never through port_fatal.
 */
#include "port/romtables.h"
#include "port/host.h"
#include "port/inflate.h"
#include "port/memory.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

/* The map. romtables.py finds it by its magic and writes it in the program file. It is not const, and it is read
   through a volatile pointer, so the compiler cannot assume its contents. */
PortRomTablesMap port_romTablesMap __attribute__((used, aligned(16))) = {
    PORT_ROMTABLES_MAGIC, PORT_ROMTABLES_VERSION, PORT_ROMTABLES_CAPACITY, 0, 0, 0, 0, 0, {{0}}, {{0}}};

/* The loader's own log line, as port_log writes it. The loader calls no port function that can run code of the port or
   of the game (the reference scan of romtables.py, romrefs.py): it uses the C library, the inflate and its stop. */
static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fputs("conker: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

static uint32_t fnv(const unsigned char *p, unsigned n) {
    uint32_t h = 2166136261u;
    unsigned i;
    for (i = 0; i < n; i++) {
        h = (h ^ p[i]) * 16777619u;
    }
    return h;
}

static FILE *gRom;
static unsigned gRomSize;
static unsigned char *gUnpacked[PORT_ROMTABLES_STREAMS];

static unsigned be32(const unsigned char *p) {
    return (unsigned)p[0] << 24 | (unsigned)p[1] << 16 | (unsigned)p[2] << 8 | p[3];
}

/* size bytes of the ROM file from off. The loader reads only the parts that it needs, so it allocates little memory
   before main maps its fixed ranges. */
static void readRom(unsigned off, void *dst, unsigned size) {
    if (off > gRomSize || size > gRomSize - off || fseek(gRom, (long)off, SEEK_SET) != 0 ||
        fread(dst, 1, size, gRom) != size) {
        port_romTablesFail("ROM tables: cannot read 0x%X bytes at 0x%X of the ROM", size, off);
    }
}

/* Opens the ROM file, with the checks and messages of port_romLoad. */
static void openRom(const char *path) {
    unsigned char head[0x40];
    long n;
    gRom = fopen(path, "rb");
    if (gRom == NULL || fseek(gRom, 0, SEEK_END) != 0 || (n = ftell(gRom)) < 0) {
        port_romTablesFail("cannot open %s", path);
    }
    gRomSize = n > (long)PORT_ROM_MAX ? PORT_ROM_MAX : (unsigned)n; /* port_romLoad reads at most this much too */
    if (gRomSize < 0x1000) {
        port_romTablesFail("%s is not a big-endian (.z64) N64 ROM", path);
    }
    readRom(0, head, sizeof(head));
    if (be32(head) != 0x80371240u) {
        port_romTablesFail("%s is not a big-endian (.z64) N64 ROM", path);
    }
    if (memcmp(head + 0x20, "CONKER BFD", 10) != 0 || head[0x3E] != 'E') {
        port_romTablesFail("%s is not the US ROM of Conker's Bad Fur Day", path);
    }
}

static void wrongRom(const char *what, unsigned i) {
    port_romTablesFail("ROM tables: %s %u made from this ROM is not the one of the US ROM. Is this the US ROM?", what,
                       i);
}

/* Stream i, unpacked when an entry first needs it. The packed bytes are checked before the inflate reads them, so the
   inflate only ever unpacks the bytes that the tool unpacked, to the size that it recorded. */
static const unsigned char *stream(volatile const PortRomTablesMap *map, unsigned i, unsigned *size) {
    PortRomTablesStream st;
    unsigned char *packed;
    if (i >= map->streams || i >= PORT_ROMTABLES_STREAMS) {
        port_romTablesFail("ROM tables: stream %u is not in the map", i);
    }
    memcpy(&st, (const void *)&map->stream[i], sizeof(st));
    if (gUnpacked[i] == NULL) {
        if (st.romOff > gRomSize || st.packed == 0 || st.packed > gRomSize - st.romOff || st.size == 0 ||
            st.size > PORT_ROM_MAX) {
            wrongRom("the packed stream", i);
        }
        packed = malloc(st.packed);
        gUnpacked[i] = malloc(st.size);
        if (packed == NULL || gUnpacked[i] == NULL) {
            port_romTablesFail("out of memory");
        }
        readRom(st.romOff, packed, st.packed);
        if (fnv(packed, st.packed) != st.hash) {
            wrongRom("the packed stream", i);
        }
        if (port_inflate(packed, gUnpacked[i]) != st.size) {
            port_romTablesFail("ROM tables: stream %u did not unpack to 0x%X bytes", i, st.size);
        }
        free(packed);
    }
    *size = st.size;
    return gUnpacked[i];
}

/* The run's bytes: the source with each group of `width` bytes reversed, counted from the source's offset 0. src is
   a buffer for the groups that the run touches (the run's size plus 8). */
static void make(volatile const PortRomTablesMap *map, const PortRomTablesEntry *e, unsigned i, unsigned char *src,
                 unsigned char *dst) {
    unsigned w = e->width, lo, hi, size, k;
    if (w != 1 && w != 2 && w != 4) {
        port_romTablesFail("ROM tables: run %u has width %u", i, w);
    }
    lo = e->srcOff - e->srcOff % w;
    hi = e->srcOff + e->size; /* the end of the last group that the run touches */
    hi = hi < e->srcOff ? 0 : hi + (w - hi % w) % w;
    if (e->source == 0) {
        size = gRomSize;
        if (hi != 0 && hi <= size) {
            readRom(lo, src, hi - lo);
        }
    } else {
        const unsigned char *s = stream(map, e->source - 1u, &size);
        if (hi != 0 && hi <= size) {
            memcpy(src, s + lo, hi - lo);
        }
    }
    if (hi == 0 || hi > size) {
        port_romTablesFail("ROM tables: run %u (0x%X bytes at +0x%X) is outside its source of 0x%X bytes", i,
                           e->size, e->srcOff, size);
    }
    for (k = 0; k < e->size; k++) {
        unsigned o = e->srcOff + k;
        dst[k] = src[o - o % w + (w - 1 - o % w) - lo];
    }
}

static void writable(void *at, unsigned size, int on, unsigned long *saved) {
    uintptr_t lo = (uintptr_t)at & ~(uintptr_t)0xFFF, hi = ((uintptr_t)at + size + 0xFFF) & ~(uintptr_t)0xFFF;
#ifdef _WIN32
    DWORD before;
    if (!VirtualProtect((void *)lo, hi - lo, on ? PAGE_READWRITE : (DWORD)*saved, &before)) {
        port_romTablesFail("ROM tables: VirtualProtect of 0x%llX failed", (unsigned long long)lo);
    }
    if (on) {
        *saved = before;
    }
#else
    /* romtables.py takes no run from a page that can execute, so the page was read-only. */
    (void)saved;
    if (mprotect((void *)lo, hi - lo, on ? PROT_READ | PROT_WRITE : PROT_READ) != 0) {
        port_romTablesFail("ROM tables: mprotect of 0x%llX failed", (unsigned long long)lo);
    }
#endif
}

unsigned port_loadRomTables(const char *romPath) {
    volatile const PortRomTablesMap *map = &port_romTablesMap;
    unsigned i, count = map->count, flags = map->flags, bad = 0, bytes = 0, fromRom = 0;
    unsigned char *buf, *src;
    int zeroed = (flags & PORT_ROMTABLES_ZEROED) != 0;
    if (!(flags & PORT_ROMTABLES_FILLED)) {
        say("ROM tables: the map is empty (romtables.py did not run), nothing to load");
        return 0;
    }
    if (map->version != PORT_ROMTABLES_VERSION || count > PORT_ROMTABLES_CAPACITY ||
        map->streams > PORT_ROMTABLES_STREAMS) {
        port_romTablesFail("ROM tables: the map is not valid (%u runs, %u streams)", count, map->streams);
    }
    /* The map holds link addresses. If the system loaded the program elsewhere (Windows relocates a program whose
       address range is taken), they are wrong: stop before any write. */
    if (map->home != (uint64_t)(uintptr_t)&port_romTablesMap) {
        port_romTablesFail("ROM tables: the program is not at its link address (the map is at 0x%llX, linked at "
                           "0x%llX)",
                           (unsigned long long)(uintptr_t)&port_romTablesMap, (unsigned long long)map->home);
    }
    openRom(romPath);
    buf = malloc(0x10000);
    src = malloc(0x10000 + 8);
    if (buf == NULL || src == NULL) {
        port_romTablesFail("out of memory");
    }
    for (i = 0; i < count; i++) {
        PortRomTablesEntry e;
        unsigned char *dst;
        memcpy(&e, (const void *)&map->entries[i], sizeof(e));
        dst = (unsigned char *)(uintptr_t)e.addr;
        if (e.size == 0 || e.size > 0x10000) {
            port_romTablesFail("ROM tables: run %u is not valid", i);
        }
        make(map, &e, i, src, buf);
        if (fnv(buf, e.size) != e.hash) {
            if (zeroed) {
                wrongRom("run", i);
            }
            say("ROM tables check: run %u (0x%X bytes at 0x%llX): the hash differs", i, e.size,
                (unsigned long long)e.addr);
        }
        if (zeroed) {
            unsigned long saved = 0;
            unsigned k;
            for (k = 0; k < e.size; k++) {
                if (dst[k] != 0) {
                    port_romTablesFail("ROM tables: run %u at 0x%llX is not zero in the program", i,
                                       (unsigned long long)e.addr);
                }
            }
            if (e.flags & PORT_ROMTABLES_READONLY) {
                writable(dst, e.size, 1, &saved);
            }
            memcpy(dst, buf, e.size);
            if (e.flags & PORT_ROMTABLES_READONLY) {
                writable(dst, e.size, 0, &saved);
            }
        } else if (memcmp(dst, buf, e.size) != 0) {
            unsigned k, first = e.size, n = 0;
            for (k = 0; k < e.size; k++) {
                if (dst[k] != buf[k]) {
                    n++;
                    if (first == e.size) {
                        first = k;
                    }
                }
            }
            say("ROM tables check: run %u (0x%X bytes at 0x%llX, source %u +0x%X, width %u): %u bytes differ, "
                "the first at +0x%X", i, e.size, (unsigned long long)e.addr, e.source, e.srcOff, e.width, n, first);
            bad++;
        }
        bytes += e.size;
        fromRom += e.source == 0 ? e.size : 0;
    }
    free(buf);
    free(src);
    fclose(gRom);
    gRom = NULL;
    for (i = 0; i < PORT_ROMTABLES_STREAMS; i++) {
        free(gUnpacked[i]);
        gUnpacked[i] = NULL;
    }
    say("ROM tables: %s %u runs, %u bytes (%u from the ROM file, %u from %u unpacked streams); %u runs differ",
        zeroed ? "loaded" : "checked", count, bytes, fromRom, bytes - fromRom, map->streams, bad);
    if (getenv("PORT_ROM_TABLES_EXIT") != NULL) { /* as host_exit, which the play programs wrap */
        fflush(stderr);
        _exit(bad != 0);
    }
    return bad;
}

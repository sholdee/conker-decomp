/*
 * Loads the game data that the matching build takes from the ROM (ADR 0013). The table
 * (port_romData, from port/tools/romdata.py) gives each object's ROM offset, N64 address, size and declared
 * type. The program links each symbol at its N64 address, inside the RAM that the platform maps at 0x80000000
 * (ADR 0012). At start-up this copies the bytes from the user's ROM there and converts them by the type.
 *
 * A pointer in the data keeps its N64 value. It stays valid when it points into another loaded object, or into
 * the RAM that the port keeps at N64 addresses (the heap and the fixed buffers, from gPageSlots up). Any other
 * pointer, for example to a game global that the host links elsewhere, is logged.
 */
#include "port/romdata.h"
#include "port/convert.h"
#include "port/inflate.h"
#include "port/host.h"
#include "port/memory.h"
#include "port/rom.h"
#include "port/typeconv.h"

#include <stdint.h>
#include <string.h>

extern char gPageSlots[]; /* layout.ld: the start of the heap arena at its N64 address */

static int keptAtN64Address(unsigned addr) {
    unsigned i;
    if (addr >= (unsigned)(uintptr_t)gPageSlots && addr < PORT_RAM_BASE + PORT_RAM_SIZE) {
        return 1;
    }
    for (i = 0; i < port_romDataCount; i++) {
        if (addr - port_romData[i].vram < port_romData[i].size) {
            return 1;
        }
    }
    return 0;
}

static unsigned *gHashes; /* of each object after loading, for port_checkRomData */
static unsigned gLoaded;

static unsigned hashOf(const unsigned char *p, unsigned n) {
    unsigned h = 2166136261u, i;
    for (i = 0; i < n; i++) {
        h = (h ^ p[i]) * 16777619u;
    }
    return h;
}

/* Converts one object at its N64 address, checks its pointers and remembers its hash. */
static void finish(unsigned i) {
    const PortRomData *d = &port_romData[i];
    unsigned char *dst = (unsigned char *)port_hostPtr(d->vram);
    unsigned k;
    if (d->type[0] != '\0') {
        int t = port_typeFind(d->type);
        if (t < 0 || port_typeDescs[t].size == 0) {
            port_fatal("ROM data %s: no layout for its type %s", d->name, d->type);
        }
        port_convertType(d->type, dst, d->size / port_typeDescs[t].size);
    } else if (d->width > 1) {
        port_convertScalars(dst, d->width, d->size / d->width);
    }
    if (d->pointer) {
        for (k = 0; k + 4 <= d->size; k += 4) {
            unsigned v;
            memcpy(&v, dst + k, 4);
            if (v != 0 && !keptAtN64Address(v)) {
                port_log("ROM data %s+0x%X: the pointer 0x%08X points at data that the port keeps elsewhere",
                         d->name, k, v);
            }
        }
    }
    if (gHashes == NULL) {
        gHashes = host_alloc(port_romDataCount * 4 + 4);
    }
    gHashes[i] = hashOf(dst, d->size) | 1u; /* never 0: 0 marks an object not loaded */
    gLoaded++;
}

static void checkPlace(const PortRomData *d) {
    if (d->vram < PORT_RAM_BASE || d->vram + d->size > PORT_RAM_BASE + PORT_RAM_SIZE) {
        port_fatal("ROM data %s: 0x%X bytes at 0x%08X are outside the RAM", d->name, d->size, d->vram);
    }
}

unsigned port_loadRomData(void) {
    unsigned i, k, n = 0;
    for (i = 0; i < port_romDataCount; i++) {
        const PortRomData *d = &port_romData[i];
        if (d->source != 0) {
            continue;
        }
        checkPlace(d);
        if (d->rom + d->size > port_romSize()) {
            port_fatal("ROM data %s: ROM 0x%X (0x%X bytes) is outside the ROM", d->name, d->rom, d->size);
        }
        for (k = d->rom & ~3u; k < d->rom + d->size; k += 4) {
            if (port_romIsConverted(k)) {
                port_fatal("ROM data %s: ROM 0x%X is also a word that a converter changed", d->name, k);
            }
        }
        memcpy(port_hostPtr(d->vram), (const void *)port_hostPtr(PORT_ROM_BASE + d->rom), d->size);
        finish(i);
        n++;
    }
    return n;
}

unsigned port_loadGameData(void *compressed) {
    unsigned i, n = 0;
    unsigned char *unpacked;
    if (port_gameDataSize == 0) {
        return 0;
    }
    unpacked = host_alloc(port_gameDataSize + 0x10000); /* room for the unpacker's last block */
    port_rawUnpack = 1; /* the objects are converted one by one below, by their declared types */
    boot_decompress(compressed, unpacked, host_alloc(0x10000));
    port_rawUnpack = 0;
    for (i = 0; i < port_romDataCount; i++) {
        const PortRomData *d = &port_romData[i];
        if (d->source != 1) {
            continue;
        }
        checkPlace(d);
        if (d->rom + d->size > port_gameDataSize) {
            port_fatal("ROM data %s: +0x%X (0x%X bytes) is outside the unpacked game_data", d->name, d->rom, d->size);
        }
        memcpy(port_hostPtr(d->vram), unpacked + d->rom, d->size);
        finish(i);
        n++;
    }
    port_log("ROM data: unpacked the game data and loaded %u objects at their N64 addresses", n);
    return n;
}

unsigned port_checkRomData(void) {
    unsigned i, changed = 0, checked = 0;
    for (i = 0; i < port_romDataCount && gHashes != NULL; i++) {
        const PortRomData *d = &port_romData[i];
        if (!d->readonly || gHashes[i] == 0) {
            continue;
        }
        checked++;
        if ((hashOf((const unsigned char *)port_hostPtr(d->vram), d->size) | 1u) != gHashes[i]) {
            if (changed == 0) {
                port_log("ROM data check: %s at 0x%08X changed after loading", d->name, d->vram);
            }
            changed++;
        }
    }
    for (i = 0; i < port_romDataCount && gHashes != NULL; i++) {
        const PortRomData *d = &port_romData[i];
        const unsigned char *b = (const unsigned char *)port_hostPtr(d->vram);
        /* one sample for port/tests/romdata_boot_check.py: a value that byte order changes */
        if (d->readonly && gHashes[i] != 0 && d->size >= 4 && d->width >= 2 && b[0] != b[d->width - 1]) {
            port_log("ROM data sample: %s width %u bytes %02x%02x%02x%02x", d->name, d->width, b[0], b[1], b[2], b[3]);
            break;
        }
    }
    port_log("ROM data check: %u of %u read-only objects changed after loading", changed, checked);
    return changed;
}

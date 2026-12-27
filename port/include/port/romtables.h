/*
 * The ROM-equal runs of a release program (ADR 0025, CMake option PORT_ROM_TABLES).
 *
 * The game's C files define tables with their values, so a compiled game program holds bytes that equal the ROM. In a
 * release build, port/package/romtables.py finds those runs in the linked program with the copy search of
 * port/package/romequal.py. It writes the place of each run into the map below and sets the run's bytes to zero. At
 * start-up port_loadRomTables makes each run again from the player's ROM and writes it back, before any game code
 * runs. The map holds addresses, lengths, source offsets and hashes, never the bytes.
 *
 * Without the tool the map is empty and the loader does nothing. After `romtables.py --check` the map is filled and
 * the bytes stay: the loader then compares each run that it makes with the compiled bytes (the check program).
 */
#ifndef PORT_ROMTABLES_H
#define PORT_ROMTABLES_H

#include <stdint.h>

#define PORT_ROMTABLES_MAGIC "S64-ROMTABLES-v1" /* 16 characters, no terminator in the map */
#define PORT_ROMTABLES_VERSION 1
#define PORT_ROMTABLES_CAPACITY 4096
#define PORT_ROMTABLES_STREAMS 16

enum {
    PORT_ROMTABLES_FILLED = 1, /* romtables.py wrote the map */
    PORT_ROMTABLES_ZEROED = 2, /* and set the runs to zero (a release program); else it is a check program */
};

enum {
    PORT_ROMTABLES_READONLY = 1, /* entry flag: the run's pages are read-only, so the loader unprotects them */
};

/* A packed stream of the ROM (an rzip of the game segment) that the loader unpacks with port_inflate. The tool
   unpacked it too and checked it against the extracted file. The loader unpacks it only if the packed bytes have this
   hash, so a wrong ROM never reaches the inflate. */
typedef struct {
    uint32_t romOff; /* the first byte of the DEFLATE stream (after the rzip's size word) */
    uint32_t packed; /* the stream's length */
    uint32_t size;   /* the unpacked length */
    uint32_t hash;   /* FNV-1a of the packed bytes */
} PortRomTablesStream;

typedef struct {
    uint64_t addr;   /* the run's address in the program */
    uint32_t size;   /* bytes */
    uint32_t srcOff; /* the offset of the run's first byte in its source */
    uint8_t source;  /* 0: the ROM file as it is; 1 + i: stream i, unpacked */
    uint8_t width;   /* 1, 2 or 4: the source is read with each group of `width` bytes reversed (from offset 0) */
    uint8_t flags;   /* PORT_ROMTABLES_READONLY */
    uint8_t pad;
    uint32_t hash;   /* FNV-1a of the run's compiled bytes */
} PortRomTablesEntry;

typedef struct {
    char magic[16];
    uint32_t version, capacity, count, flags;
    uint32_t streams, pad;
    uint64_t home; /* the map's own address at the link: the loader stops if the program is loaded elsewhere */
    PortRomTablesStream stream[PORT_ROMTABLES_STREAMS];
    PortRomTablesEntry entries[PORT_ROMTABLES_CAPACITY];
} PortRomTablesMap;

/* The loader's own stop: "conker: " and the message on stderr, a message box on Windows when the program has no
   stderr, then _exit(2). It never calls port_fatal: that path reads strings and calls functions of the port, and before
   the loader is done a run can still be zero. host_win32.c stops through it too when host_mapFixed fails, since with
   PORT_ROM_TABLES the main of romtables.c maps the fixed ranges before the loader on Windows. */
__attribute__((noreturn, format(printf, 1, 2))) void port_romTablesFail(const char *fmt, ...);

/* Makes each run of the map from the ROM file at romPath. A release program: checks the run's hash and writes it.
   A check program: compares it with the compiled bytes and logs each difference. A wrong ROM stops the program with
   a message. Returns the number of runs that differ (always 0 in a release program). With PORT_ROM_TABLES_EXIT set,
   the program ends after the load, with status 1 if a run differs. The main of romtables.c calls it before the main
   of main.c: before the renderer starts, before the ROM is mapped and converted, and before any game code. On Windows
   it runs after the fixed address ranges are mapped (host_mapFixed), so that its memory cannot take them. It reads
   only the parts of the ROM file that it needs and frees all its memory before it returns. Before it writes
   anything, it checks that the map is at its link address. */
unsigned port_loadRomTables(const char *romPath);

#endif

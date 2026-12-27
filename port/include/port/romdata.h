/* The game data that the matching build takes from the ROM, loaded at start-up (port/src/data/romdata.c, ADR 0013). */
#ifndef PORT_ROMDATA_H
#define PORT_ROMDATA_H

typedef struct {
    const char *name;
    unsigned rom;           /* source 0: its offset in the ROM; source 1: its offset in the unpacked game_data */
    unsigned vram;          /* its N64 address, where the port links the symbol */
    unsigned size;          /* bytes */
    const char *type;       /* a struct type for the generic converter, or "" for scalars */
    unsigned char width;    /* the width of each scalar: 1, 2, 4 or 8 */
    unsigned char pointer;  /* 1 if each scalar is a pointer */
    unsigned char source;   /* 0: stored as it is in the ROM (init_data); 1: in the packed game_data segment */
    unsigned char readonly; /* 1 if it is in .rodata: the game never writes it */
} PortRomData;

/* port/tools/genstubs.py writes the table (port/tools/romdata.py). */
extern const PortRomData port_romData[];
extern const unsigned port_romDataCount;
extern const unsigned port_gameDataVram, port_gameDataSize;

/* Copies each object of source 0 from the ROM to its N64 address and converts it to host byte order, as the
   N64's boot copies init_data. Logs the pointers that do not point at data that the port keeps at its N64
   address. Returns the number of objects loaded. */
unsigned port_loadRomData(void);
/* The same for the objects of source 1, from the packed game_data segment that boot_entry read from the ROM:
   called where the N64 unpacks that segment, after the cold-reset clear (a port edit in bootmain.c). */
unsigned port_loadGameData(void *compressed);
/* Checks that each read-only object still holds what was loaded. Logs the first object that changed.
   Returns the number of objects that changed. */
unsigned port_checkRomData(void);

#endif

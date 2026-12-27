/* The port's memory map: the symbols that the matching build's linker defines (conker/undefined_syms.us.txt,
   conker/symbol_addrs.us.txt) and that game code uses as addresses. The platform maps the N64's RAM at its
   KSEG0 address, 0x80000000 (port/docs/adr/0012-game-ram-at-its-n64-address.md), so these keep their US
   values. The game's own globals are host globals: the host linker places them. This file only assigns
   symbols, so the linker adds it to its default script. */

/* RAM after the init .bss (undefined_syms.us.txt): the TLB slot table, the audio heap, the game .bss range
   that game_clearBss clears, the flag word after it and the heap, which runs to gHeapEnd. */
gPageSlots = 0x80043B40;
gAudioHeapMemory = 0x80044B20;
game_data_BSS_START = 0x800B0DC0;
D_800E9D00 = 0x800E9D00;
D_800E9D10 = 0x800E9D10;

/* The boot parameters that IPL3 leaves in low RAM (osTvType, osRomBase, osResetType, osCicId, osMemSize).
   port/src/platform/main.c writes their values. */
D_80000300 = 0x80000300;
D_80000308 = 0x80000308;
D_8000030C = 0x8000030C;
D_80000310 = 0x80000310;
D_8000031C = 0x8000031C;
osTvType = 0x80000300;
osRomBase = 0x80000308;
osResetType = 0x8000030C;
osCicId = 0x80000310;
osMemSize = 0x80000318;

/* ROM positions of the US ROM (docs/formats/containers.md, "ROM layout"). They are numbers, not RAM. */
ucode_ROM_START = 0x2D4B0;
font_ROM_START = 0x40F10;
game_us_rzip_ROM_START = 0x42450;
debugger_us_ROM_START = 0x19EA88;
compressed_ROM_START = 0x1A37E0;
/* The spawn records that the debugger segment holds (gBaseSpawnRecords and D_16004A58), as ROM offsets: the
   matching build defines them in undefined_syms.us.txt. level_loadSpawnTable reads them with rom_read. */
D_1A33F0 = 0x1A33F0;
D_1A34E0 = 0x1A34E0;
assets_offsets_table_ROM_START = 0xAB1950;

/* The end of the game code. boot_mainThread computes the number of code pages from it: 507 in US. The host
   links the game code directly, so the port keeps the US size, and the page table read stays in its buffer. */
D_151FA130 = music_init + 0x1FA130;

/* Second names of game symbols (conker/undefined_syms.us.txt). */
/* Model display lists load the physical identity matrix through segment zero. */
D_89470 = gIdentityMtx - 0x80000000;
D_800cc280 = gCameraYawAngle;
D_800cc2bc = debug_conker;

/* The two lists of collision_findPropsInBox, in one block of port/src/asm/propboxquery.c: gSurfSetA's overflow runs
   into gSurfSetB, as on the N64. */
gSurfSetA = gPortSurfSets;
gSurfSetB = gPortSurfSets + 0x50;

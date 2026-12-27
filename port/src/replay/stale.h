/* Stale picture memory.

   A picture task that stops early leaves the rest of its display list undone. The memory that the rest would
   have written keeps older values: it is stale. In a replay, a read of stale memory by game code stops the
   run by name (port/src/replay/staletrap.c).

   This file has the bookkeeping and the decoder of the trap. It keeps no hidden state: the caller gives the
   storage, so the unit tests can drive it (port/tests/test_stale.c).

   - The map has one entry for each byte of N64 RAM: 0 for clean memory, or the number of the record that
     marked it. So a mark, a clear and a search are exact, also for 8-bit images and byte stores.
   - A record names one image of one stopped task: the task, its stop reason, the command and the RDP modes
     at the stop, and the image. */
#ifndef PORT_STALE_H
#define PORT_STALE_H
#include <stdint.h>

/* The unit of the page counts. A host page is one or more of these (staletrap.c). */
#define STALE_PAGE 4096u

typedef struct {
    uint32_t task;     /* the picture task's number */
    uint32_t state;    /* the STATE records written before the stop */
    const char *reason; /* the stop reason of the task (a string literal of picture.c) */
    uint32_t pc, w0, w1; /* the command where the task stopped, and its address */
    uint32_t modes[4];  /* othermode high and low, combiner high and low, at the stop */
    const char *what;   /* the image: "color image", "depth image", ... */
    uint32_t image;     /* the image's address */
    const char *how;    /* NULL if the scan of the rest of the list found the image; else why it fell back */
    /* NULL; or the record marks the pixels that later draws stored with the unknown noise generator
       word, and this says how the task lost the word: "stopped at" (reason is the
       stop) or "drew in development past" (reason is the unmeasured rejection) */
    const char *noise;
    /* NULL; or the record marks the pixels that later two-cycle draws stored with the unknown carried memory colour
       (raster.h), and this says how it became unknown: "stopped at" (reason is the
       stop), "drew" (a port draw whose effect on the value is not modelled: the draw,
       or a span of it), "drew in development past" (a development draw of an unmeasured
       mode; reason is the rule) or "is unknown from" (reason is "power-on") */
    const char *carry;
} StaleStop;

typedef struct {
    uint32_t base, size;   /* the memory: size is a multiple of STALE_PAGE */
    uint16_t *owner;       /* size entries */
    uint32_t *pageCount;   /* size / STALE_PAGE entries: the stale bytes of each page */
    StaleStop *records;    /* records[0] is unused: 0 means clean */
    unsigned count, capacity;
    uint32_t stale;        /* stale bytes in all */
} Stale;

/* owner and pageCount must be zero. capacity counts records[0]. */
void stale_init(Stale *m, uint32_t base, uint32_t size, uint16_t *owner, uint32_t *pageCount,
                StaleStop *records, unsigned capacity);
/* Adds a record and returns its number, or 0 when the records are full (the caller stops by name). */
unsigned stale_record(Stale *m, const StaleStop *stop);
/* Marks [addr, addr + bytes) as stale, written by record id. The part outside the memory is ignored. */
void stale_mark(Stale *m, unsigned id, uint32_t addr, uint32_t bytes);
/* Marks a rectangle of an image: pixels of pixelBytes (1 or 2), rows of stride pixels, capacity pixels in
   all. right and bottom are exclusive. The rectangle is clipped to the image. */
void stale_markRect(Stale *m, unsigned id, uint32_t image, uint32_t pixelBytes, uint32_t stride,
                    uint32_t capacity, uint32_t left, uint32_t top, uint32_t right, uint32_t bottom);
/* [addr, addr + bytes) was written: it is clean again. */
void stale_clear(Stale *m, uint32_t addr, uint32_t bytes);
/* [addr, addr + bytes) was written with a value that read the spans [from[i], from[i] + fromBytes[i]): a blend
   read the old color, or a depth test the old depth. If a span holds a stale byte, the
   written bytes take its record (the first span's first); else they are clean again. */
void stale_carry(Stale *m, uint32_t addr, uint32_t bytes, const uint32_t *from, const uint32_t *fromBytes,
                 unsigned count);
/* The record of the first stale byte of [addr, addr + bytes), or NULL. *at gets the byte's address. */
const StaleStop *stale_find(const Stale *m, uint32_t addr, uint32_t bytes, uint32_t *at);
/* 1 if a STALE_PAGE-aligned span holds a stale byte. */
int stale_pages(const Stale *m, uint32_t addr, uint32_t bytes);

/* The memory operand of one i386 instruction, for the trap. The decoder knows the forms that compiled C and
   the C library use. Load sizes may be too large (a bound); store sizes are exact. */
enum { STALE_LOAD = 1, STALE_STORE = 2, STALE_MODIFY = 3, STALE_STRING = 4 };
/* Where the operand is: after a ModRM byte, at a 32-bit address after the opcode (moffs), at ESI, at EDI, or
   at both (movs, cmps). */
enum { STALE_AT_MODRM = 1, STALE_AT_MOFFS, STALE_AT_ESI, STALE_AT_EDI, STALE_AT_BOTH };
typedef struct {
    int kind;      /* STALE_LOAD, STALE_STORE, STALE_MODIFY (reads, then writes), or STALE_STRING (movs:
                      the source is a load, the destination a store); 0 for an access that the trap cannot
                      size or place */
    unsigned size; /* bytes */
    int form;      /* STALE_AT_... */
    unsigned at;   /* the index of the ModRM byte (STALE_AT_MODRM) or of the address (STALE_AT_MOFFS) */
    int flat;      /* 0 if a prefix (fs, gs, address size) makes the address unknown */
    unsigned imm;     /* the bytes of the immediate after the displacement (for a RIP-relative address) */
    /* The x86-64 decoder only (stale_decode64); the i386 decoder leaves them 0 (scale 1). */
    unsigned rex;     /* the REX bits (W R X B), also from a VEX or EVEX prefix */
    unsigned scale;   /* EVEX: the factor of an 8-bit displacement (the memory operand's size, or 1) */
    unsigned addr32;  /* 1 if an address-size prefix makes the address 32 bits */
    unsigned element; /* EVEX with a mask register: the bytes of one element; 0 if the access has no mask */
    unsigned mask;    /* EVEX: the mask register (1 to 7), 0 for none */
} StaleAccess;
/* Returns 0 and fills a, or -1 for an instruction that the decoder does not know. */
int stale_decode(const uint8_t *code, StaleAccess *a);
/* The operand's address, from the registers (EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI). For STALE_AT_BOTH it is
   the source (ESI). Returns -1 if it cannot be known. */
int stale_address(const uint8_t *code, const StaleAccess *a, const uint32_t regs[8], uint32_t *address);
/* The trap's decision for one fault at address, by the instruction at code. write is the write bit of the
   page-fault error code. A store clears exactly the bytes it writes. Returns the record of a stale read (*at
   gets the first stale byte), or NULL. a gets the access; its kind is 0 if the trap cannot place it, and then
   the 16 bytes from address count as read. A fault that the CPU reports as a read never clears. */
const StaleStop *stale_fault(Stale *m, const uint8_t *code, const uint32_t regs[8], uint32_t address, int write,
                             StaleAccess *a, uint32_t *at);

/* The same for one x86-64 instruction (the 64-bit build). It adds the REX prefix, the VEX and EVEX prefixes of
   the C library's string functions, RIP-relative and 64-bit addresses, and the 64-bit forms (movsxd, movbe, a
   push or call of 8 bytes, cmpxchg16b). Returns 0 and fills a, or -1 for an instruction that it does not know. */
int stale_decode64(const uint8_t *code, StaleAccess *a);
/* The operand's address from the 16 registers (RAX, RCX, RDX, RBX, RSP, RBP, RSI, RDI, R8 to R15); a RIP-relative
   address counts from the end of the instruction at code. Returns -1 if it cannot be known. */
int stale_address64(const uint8_t *code, const StaleAccess *a, const uint64_t regs[16], uint64_t *address);
/* stale_fault for an x86-64 instruction. masks holds the mask registers k0 to k7, or is NULL if they are not
   known: then an access under a mask counts as one that the trap cannot place. For an access that the trap cannot
   place, the 64 bytes from address count as read (one zmm operand), not 16. */
const StaleStop *stale_fault64(Stale *m, const uint8_t *code, const uint64_t regs[16], const uint64_t masks[8],
                               uint32_t address, int write, StaleAccess *a, uint32_t *at);

/* The program's trap (staletrap.c). It protects each host page that holds stale memory. A fault there decodes
   the instruction: a read of stale memory stops the run by name, a store clears what it writes, and any other
   access runs one instruction with the page open. Host code that reads or writes RAM (the picture tasks, the
   AV output, the ROM copy) runs between port_staleSuspend and port_staleResume, which nest. */
/* Arms the trap once, if a replay (PORT_ORACLE_REPLAY) draws the software picture (PORT_PICTURE=1), and
   returns its map; else NULL. */
Stale *port_staleArm(void);
/* The map of the armed trap, or NULL. */
Stale *port_staleMap(void);
void port_staleSuspend(void);
void port_staleResume(void);
/* Host code wrote [addr, addr + bytes): it is clean. The picture's draws call it for each pixel they store
   (the written hooks of PortRaster and PortShadowSurface). */
void port_staleWritten(const void *addr, unsigned bytes);
/* Host code wrote [addr, addr + bytes) with a value that read memory: color is the 2-byte color pixel that a
   blend read, depth the 2-byte depth pixel that a depth test read, or NULL. A stale read keeps the mark on what
   it writes (stale_carry); else this is port_staleWritten. The rasterizer calls it (the carried hook of
   PortRaster, also for sprites), and so do the blends of picture.c's fill and texture rectangles. */
void port_staleCarried(const void *addr, unsigned bytes, const void *color, const void *depth);
/* A picture task loads texels from [addr, addr + bytes) of RAM: if that holds stale memory, the run stops by
   name. task, pc, w0 and w1 name the load. */
void port_staleLoad(uint32_t addr, uint32_t bytes, unsigned task, uint32_t pc, uint32_t w0, uint32_t w1);
/* Opens every page and disarms the trap: the run stops. */
void port_staleRelease(void);
/* From the SIGSEGV handler (Linux) or the vectored handler with EXCEPTION_POINTERS (Windows): 1 if the trap's fault. */
int port_staleFault(void *address, void *context);

#endif

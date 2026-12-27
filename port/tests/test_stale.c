/* Stale picture memory: the map, the decoder of the trap, and the trap itself.

   The trap part maps the port's RAM at its N64 address, as the program does, and arms the program's trap.
   A read of stale memory must stop by name (in a child process), a read of clean memory on the same page must
   not, and a write clears what it writes. On Windows the child is this program again (child, below), and the trap
   is that of staletrap_win32.c. */
#define _GNU_SOURCE
#include "../src/replay/stale.h"
#include "port/host.h"
#include "port/memory.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define SIZE WINDOWS_SIZE /* windows.h has a type SIZE; the test's constant SIZE keeps its name */
#include <windows.h>
#undef SIZE
#else
#include <sys/wait.h>
#include <unistd.h>
#include "nocore.h"
#endif

static int failures;
#ifdef _WIN32
static unsigned gChildTarget; /* in a Windows child: the call of child that it runs (from 1); 0 in the parent */
#endif

static void expect(int ok, const char *what) {
#ifdef _WIN32
    if (gChildTarget != 0) return; /* the parent checks */
#endif
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", what);
        failures++;
    }
}

enum { BASE = 0x10000, SIZE = 2 * STALE_PAGE, RECORDS = 4 };
static uint16_t owner[SIZE];
static uint32_t pageCount[SIZE / STALE_PAGE];
static StaleStop records[RECORDS];

static void testMap(void) {
    Stale m;
    uint32_t at = 0;
    StaleStop stop = {.task = 7, .reason = "triangle cycle or combiner", .what = "camera z row"};
    stale_init(&m, BASE, SIZE, owner, pageCount, records, RECORDS);
    unsigned id = stale_record(&m, &stop);
    expect(id == 1, "the first record is 1");

    /* A 4 x 3 rectangle at (2, 1) of an image 8 pixels wide at BASE + 0x100, capacity 20 pixels: row 2 is
       cut at pixel 20. */
    stale_markRect(&m, id, BASE + 0x100, 2, 8, 20, 2, 1, 6, 4);
    expect(m.stale == 2 * (4 + 2), "the rectangle is clipped to the capacity");
    expect(stale_find(&m, BASE + 0x100 + 2 * (8 + 2), 2, &at) == &records[1] && at == BASE + 0x100 + 2 * 10,
           "a read of a marked pixel finds its record");
    expect(stale_find(&m, BASE + 0x100 + 2 * (8 + 1), 2, &at) == NULL, "the pixel left of the rectangle is clean");
    expect(stale_find(&m, BASE + 0x100 + 2 * (8 + 6), 2, &at) == NULL, "the pixel right of the rectangle is clean");
    expect(stale_find(&m, BASE + 0x100 + 2 * (8 + 1) + 1, 4, &at) != NULL && at == BASE + 0x100 + 2 * 10,
           "a 4-byte read that reaches into the rectangle finds its first stale byte");
    expect(stale_find(&m, BASE + 0x100 + 2 * 18 + 1, 1, &at) != NULL, "a byte read of a marked pixel finds it");
    expect(stale_pages(&m, BASE, STALE_PAGE) && !stale_pages(&m, BASE + STALE_PAGE, STALE_PAGE),
           "only the first page holds stale memory");

    /* Marks and clears are exact to the byte: an 8-bit image and byte stores. */
    stale_markRect(&m, id, BASE + STALE_PAGE, 1, 64, 64 * 64, 3, 0, 6, 1);
    expect(m.stale == 12 + 3 && stale_pages(&m, BASE + STALE_PAGE, STALE_PAGE), "an 8-bit rectangle marks its bytes");
    expect(stale_find(&m, BASE + STALE_PAGE + 2, 1, &at) == NULL && stale_find(&m, BASE + STALE_PAGE + 6, 1, &at) == NULL,
           "the bytes beside an 8-bit rectangle are clean");
    stale_clear(&m, BASE + STALE_PAGE + 3, 1);
    expect(m.stale == 14 && stale_find(&m, BASE + STALE_PAGE + 3, 1, &at) == NULL, "a byte store clears its byte");
    stale_clear(&m, BASE + STALE_PAGE + 4, 1);
    stale_clear(&m, BASE + STALE_PAGE + 5, 1);
    expect(m.stale == 12 && !stale_pages(&m, BASE + STALE_PAGE, STALE_PAGE), "byte stores clear a whole span");

    /* A rewrite of one row clears that row only. */
    stale_clear(&m, BASE + 0x100 + 2 * 8, 2 * 8);
    expect(m.stale == 4 && stale_find(&m, BASE + 0x100 + 2 * 10, 2, &at) == NULL &&
           stale_find(&m, BASE + 0x100 + 2 * 18, 2, &at) != NULL, "a rewritten row is clean, the next is not");

    /* The memory's edges clip, and full records give 0, which the caller stops on. */
    stale_mark(&m, id, BASE - 4, 8);
    expect(m.stale == 8, "a mark that starts before the memory is clipped");
    expect(stale_record(&m, &stop) == 2 && stale_record(&m, &stop) == 3 && stale_record(&m, &stop) == 0,
           "full records give 0");
}

static void decodes(const char *what, const uint8_t *code, int kind, unsigned size) {
    StaleAccess a = {0};
    int ok = stale_decode(code, &a) == 0 && a.kind == kind && a.size == size;
    if (kind == 0) ok = stale_decode(code, &a) != 0;
    expect(ok, what);
}

static void testDecoder(void) {
    decodes("movzwl (%esi)", (const uint8_t[]){0x0f, 0xb7, 0x06}, STALE_LOAD, 2);
    decodes("movw %ax, (%esi)", (const uint8_t[]){0x66, 0x89, 0x06}, STALE_STORE, 2);
    decodes("movw $0xfffc, (%esi)", (const uint8_t[]){0x66, 0xc7, 0x06, 0xfc, 0xff}, STALE_STORE, 2);
    decodes("movl %eax, (%esi)", (const uint8_t[]){0x89, 0x06}, STALE_STORE, 4);
    decodes("movl (%esi), %eax", (const uint8_t[]){0x8b, 0x06}, STALE_LOAD, 4);
    decodes("movb %al, (%esi)", (const uint8_t[]){0x88, 0x06}, STALE_STORE, 1);
    decodes("orl $1, (%esi)", (const uint8_t[]){0x83, 0x0e, 0x01}, STALE_MODIFY, 4);
    decodes("cmpl $1, (%esi)", (const uint8_t[]){0x83, 0x3e, 0x01}, STALE_LOAD, 4);
    decodes("addw %ax, (%esi)", (const uint8_t[]){0x66, 0x01, 0x06}, STALE_MODIFY, 2);
    decodes("incl (%esi)", (const uint8_t[]){0xff, 0x06}, STALE_MODIFY, 4);
    decodes("movups %xmm0, (%esi)", (const uint8_t[]){0x0f, 0x11, 0x06}, STALE_STORE, 16);
    decodes("movss %xmm0, (%esi)", (const uint8_t[]){0xf3, 0x0f, 0x11, 0x06}, STALE_STORE, 4);
    decodes("movsd (%esi), %xmm0", (const uint8_t[]){0xf2, 0x0f, 0x10, 0x06}, STALE_LOAD, 8);
    decodes("movq %xmm0, (%esi)", (const uint8_t[]){0x66, 0x0f, 0xd6, 0x06}, STALE_STORE, 8);
    decodes("movdqu %xmm0, (%esi)", (const uint8_t[]){0xf3, 0x0f, 0x7f, 0x06}, STALE_STORE, 16);
    decodes("movd %xmm0, (%esi)", (const uint8_t[]){0x66, 0x0f, 0x7e, 0x06}, STALE_STORE, 4);
    decodes("pextrw $0, %xmm0, (%esi)", (const uint8_t[]){0x66, 0x0f, 0x3a, 0x15, 0x06, 0x00}, STALE_STORE, 2);
    decodes("fstps (%esi)", (const uint8_t[]){0xd9, 0x1e}, STALE_STORE, 4);
    decodes("fstpl (%esi)", (const uint8_t[]){0xdd, 0x1e}, STALE_STORE, 8);
    decodes("fldl (%esi)", (const uint8_t[]){0xdd, 0x06}, STALE_LOAD, 8);
    decodes("fistpll (%esi)", (const uint8_t[]){0xdf, 0x3e}, STALE_STORE, 8);
    decodes("rep movsl", (const uint8_t[]){0xf3, 0xa5, 0x90}, STALE_STRING, 4);
    decodes("rep stosb", (const uint8_t[]){0xf3, 0xaa, 0x90}, STALE_STORE, 1);
    decodes("cvttps2dq (%esi), %xmm0", (const uint8_t[]){0xf3, 0x0f, 0x5b, 0x06}, STALE_LOAD, 16);
    decodes("sete (%esi)", (const uint8_t[]){0x0f, 0x94, 0x06}, STALE_STORE, 1);
    decodes("VEX vmovdqu (unknown)", (const uint8_t[]){0xc5, 0xfa, 0x7f, 0x06}, 0, 0);
    decodes("lea (unknown: no access)", (const uint8_t[]){0x8d, 0x06}, 0, 0);
    decodes("cmpsw", (const uint8_t[]){0x66, 0xa7, 0x90}, STALE_LOAD, 2);
    decodes("lodsb", (const uint8_t[]){0xac, 0x90}, STALE_LOAD, 1);
    decodes("movl %eax, moffs", (const uint8_t[]){0xa3, 0x00, 0x01, 0x01, 0x80}, STALE_STORE, 4);

    StaleAccess a;
    stale_decode((const uint8_t[]){0xf3, 0xa5, 0x90}, &a);
    expect(a.form == STALE_AT_BOTH && a.flat, "movs reads ESI and writes EDI");
    stale_decode((const uint8_t[]){0xf3, 0xab, 0x90}, &a);
    expect(a.form == STALE_AT_EDI, "stos writes EDI");
    stale_decode((const uint8_t[]){0x66, 0x0f, 0xd6, 0x46, 0x08}, &a);
    expect(a.form == STALE_AT_MODRM && a.at == 3, "the ModRM byte of a two-byte opcode");
    stale_decode((const uint8_t[]){0x66, 0x0f, 0x3a, 0x15, 0x06, 0x00}, &a);
    expect(a.form == STALE_AT_MODRM && a.at == 4, "the ModRM byte of a three-byte opcode");
    stale_decode((const uint8_t[]){0x65, 0x8b, 0x06}, &a);
    expect(!a.flat, "a gs prefix makes the address unknown");
}

/* The operand's address from ModRM, SIB and displacement, with registers EAX..EDI = 0x1000 * (n + 1). */
static void addresses(const char *what, const uint8_t *code, uint32_t want) {
    static const uint32_t regs[8] = {0x1000, 0x2000, 0x3000, 0x4000, 0x5000, 0x6000, 0x7000, 0x8000};
    StaleAccess a;
    uint32_t got = 0;
    int ok = stale_decode(code, &a) == 0 && stale_address(code, &a, regs, &got) == 0 && got == want;
    if (want == 0) ok = stale_decode(code, &a) != 0 || stale_address(code, &a, regs, &got) != 0;
    expect(ok, what);
}

static void testAddress(void) {
    addresses("(%esi)", (const uint8_t[]){0x8b, 0x06}, 0x7000);
    addresses("-2(%ebp)", (const uint8_t[]){0x66, 0x89, 0x45, 0xfe}, 0x5ffe);
    addresses("0x100(%ecx)", (const uint8_t[]){0x89, 0x81, 0x00, 0x01, 0x00, 0x00}, 0x2100);
    addresses("0x80010000 absolute", (const uint8_t[]){0x8b, 0x05, 0x00, 0x00, 0x01, 0x80}, 0x80010000);
    addresses("4(%ebx,%edx,2)", (const uint8_t[]){0x0f, 0xb7, 0x44, 0x53, 0x04}, 0x4000 + 0x6000 + 4);
    addresses("(,%eax,4) + disp32", (const uint8_t[]){0x8b, 0x04, 0x85, 0x10, 0x00, 0x00, 0x00}, 0x4010);
    addresses("(%esp)", (const uint8_t[]){0x89, 0x04, 0x24}, 0x5000);
    addresses("moffs", (const uint8_t[]){0xa1, 0x34, 0x12, 0x00, 0x80}, 0x80001234);
    addresses("stosl at EDI", (const uint8_t[]){0xab, 0x90}, 0x8000);
    addresses("fs:(%esi) is unknown", (const uint8_t[]){0x64, 0x8b, 0x06}, 0);
    addresses("a register operand has no address", (const uint8_t[]){0x89, 0xc6}, 0);
}

/* The x86-64 decoder (the 64-bit build): REX, VEX and EVEX forms, encoded by the toolchain's assembler. */
static void decodes64(const char *what, const uint8_t *code, int kind, unsigned size) {
    StaleAccess a = {0};
    int ok = stale_decode64(code, &a) == 0 && a.kind == kind && a.size == size;
    if (kind == 0) ok = stale_decode64(code, &a) != 0;
    expect(ok, what);
}

static void testDecoder64(void) {
    decodes64("movl %eax, (%rsi)", (const uint8_t[]){0x89, 0x06}, STALE_STORE, 4);
    decodes64("movq %rax, (%rsi)", (const uint8_t[]){0x48, 0x89, 0x06}, STALE_STORE, 8);
    decodes64("movzwl (%r8)", (const uint8_t[]){0x41, 0x0f, 0xb7, 0x00}, STALE_LOAD, 2);
    decodes64("movw $0xfffc, (%rsi)", (const uint8_t[]){0x66, 0xc7, 0x06, 0xfc, 0xff}, STALE_STORE, 2);
    decodes64("movslq (%rsi), %rax", (const uint8_t[]){0x48, 0x63, 0x06}, STALE_LOAD, 4);
    decodes64("vmovdqu %ymm0, (%rdi)", (const uint8_t[]){0xc5, 0xfe, 0x7f, 0x07}, STALE_STORE, 32);
    decodes64("vmovdqu (%rsi), %xmm0", (const uint8_t[]){0xc5, 0xfa, 0x6f, 0x06}, STALE_LOAD, 16);
    decodes64("vmovdqu64 %ymm16, (%rdi)", (const uint8_t[]){0x62, 0xe1, 0xfe, 0x28, 0x7f, 0x07}, STALE_STORE, 32);
    decodes64("vmovdqu8 (%rsi), %zmm17{%k2}{z}", (const uint8_t[]){0x62, 0xe1, 0x7f, 0xca, 0x6f, 0x0e}, STALE_LOAD, 64);
    decodes64("vpcmpeqb (%rsi), %ymm16, %k1", (const uint8_t[]){0x62, 0xf1, 0x7d, 0x20, 0x74, 0x0e}, STALE_LOAD, 32);
    decodes64("vptestnmb (%rdi), %ymm16, %k0", (const uint8_t[]){0x62, 0xf2, 0x7e, 0x20, 0x26, 0x07}, STALE_LOAD, 32);
    decodes64("vpbroadcastd (%rsi), %zmm16", (const uint8_t[]){0x62, 0xe2, 0x7d, 0x48, 0x58, 0x06}, STALE_LOAD, 4);
    decodes64("vpaddd (%rsi){1to16}", (const uint8_t[]){0x62, 0xe1, 0x7d, 0x50, 0xfe, 0x0e}, STALE_LOAD, 4);
    decodes64("rep movsq", (const uint8_t[]){0xf3, 0x48, 0xa5}, STALE_STRING, 8);
    decodes64("rep stosb", (const uint8_t[]){0xf3, 0xaa, 0x90}, STALE_STORE, 1);
    decodes64("movbe (%rsi), %eax", (const uint8_t[]){0x0f, 0x38, 0xf0, 0x06}, STALE_LOAD, 4);
    decodes64("pushq (%rsi)", (const uint8_t[]){0xff, 0x36}, STALE_LOAD, 8);
    decodes64("cmpxchg16b (%rsi)", (const uint8_t[]){0x48, 0x0f, 0xc7, 0x0e}, STALE_MODIFY, 16);
    decodes64("movq %xmm0, (%rsi)", (const uint8_t[]){0x66, 0x0f, 0xd6, 0x06}, STALE_STORE, 8);
    decodes64("movq (%rsi), %xmm1", (const uint8_t[]){0xf3, 0x0f, 0x7e, 0x0e}, STALE_LOAD, 8);
    decodes64("movq %xmm0, (%rsi) (REX.W 66 0F 7E)", (const uint8_t[]){0x66, 0x48, 0x0f, 0x7e, 0x06}, STALE_STORE, 8);
    decodes64("lea (unknown: no access)", (const uint8_t[]){0x48, 0x8d, 0x06}, 0, 0);
    decodes64("movq %mm0, (%rsi) (REX.W 0F 7E)", (const uint8_t[]){0x48, 0x0f, 0x7e, 0x06}, STALE_STORE, 8);
    decodes64("vmovddup (%rsi), %ymm1", (const uint8_t[]){0xc5, 0xff, 0x12, 0x0e}, STALE_LOAD, 32);
    decodes64("vmovddup (%rsi), %xmm1", (const uint8_t[]){0xc5, 0xfb, 0x12, 0x0e}, STALE_LOAD, 8);
    decodes64("vcvttps2dq (%rsi), %ymm1", (const uint8_t[]){0xc5, 0xfe, 0x5b, 0x0e}, STALE_LOAD, 32);
    /* stores that the decoder cannot place: they must not count as reads */
    decodes64("vmaskmovps %ymm1, %ymm2, (%rdi) (unknown)", (const uint8_t[]){0xc4, 0xe2, 0x6d, 0x2e, 0x0f}, 0, 0);
    decodes64("vpmovqb %zmm1, (%rdi) (unknown)", (const uint8_t[]){0x62, 0xf2, 0x7e, 0x48, 0x32, 0x0f}, 0, 0);
    decodes64("vpcompressd %zmm1, (%rdi){%k1} (unknown)", (const uint8_t[]){0x62, 0xf2, 0x7d, 0x49, 0x8b, 0x0f}, 0,
              0);
    decodes64("vcvtps2ph $0, %ymm1, (%rdi) (unknown)", (const uint8_t[]){0xc4, 0xe3, 0x7d, 0x1d, 0x0f, 0x00}, 0, 0);
    decodes64("vextracti32x4 $1, %zmm1, (%rdi){%k1} (unknown)",
              (const uint8_t[]){0x62, 0xf3, 0x7d, 0x49, 0x39, 0x0f, 0x01}, 0, 0);
    /* forms that read less than the vector, or a scalar: the exact size (also the EVEX displacement factor) */
    decodes64("vpmovzxbw 0x20(%rdi), %zmm0", (const uint8_t[]){0x62, 0xf2, 0x7d, 0x48, 0x30, 0x47, 0x01}, STALE_LOAD,
              32);
    decodes64("vpmovzxbq 0x10(%rdi), %zmm0", (const uint8_t[]){0x62, 0xf2, 0x7d, 0x48, 0x32, 0x47, 0x02}, STALE_LOAD,
              8);
    decodes64("vpsrlw 0x10(%rdi), %zmm1, %zmm2", (const uint8_t[]){0x62, 0xf1, 0x75, 0x48, 0xd1, 0x57, 0x01},
              STALE_LOAD, 16);
    decodes64("vcvtps2pd 0x20(%rdi), %zmm0", (const uint8_t[]){0x62, 0xf1, 0x7c, 0x48, 0x5a, 0x47, 0x01}, STALE_LOAD,
              32);
    decodes64("vcvtdq2pd 0x20(%rdi), %zmm0", (const uint8_t[]){0x62, 0xf1, 0x7e, 0x48, 0xe6, 0x47, 0x01}, STALE_LOAD,
              32);
    decodes64("vcvtph2ps 0x20(%rdi), %zmm0", (const uint8_t[]){0x62, 0xf2, 0x7d, 0x48, 0x13, 0x47, 0x01}, STALE_LOAD,
              32);
    decodes64("vbroadcasti32x8 0x20(%rdi), %zmm0", (const uint8_t[]){0x62, 0xf2, 0x7d, 0x48, 0x5b, 0x47, 0x01},
              STALE_LOAD, 32);
    decodes64("vfmadd213sd 8(%rdi), %xmm1, %xmm16", (const uint8_t[]){0x62, 0xe2, 0xf5, 0x08, 0xa9, 0x47, 0x01},
              STALE_LOAD, 8);
    decodes64("vrndscaless $1, 4(%rdi), %xmm1, %xmm16",
              (const uint8_t[]){0x62, 0xe3, 0x75, 0x08, 0x0a, 0x47, 0x01, 0x01}, STALE_LOAD, 4);
    /* forms that the decoder does not know: the 64-byte fallback of stale_fault64 covers them */
    decodes64("vpmovusdw %zmm1, (%rdi) (unknown: a narrowing store)",
              (const uint8_t[]){0x62, 0xf2, 0x7e, 0x48, 0x13, 0x0f}, 0, 0);
    /* Instructions without a ModRM byte, exactly as long as the literal: the decoder reads no byte past them (the
       sanitizer of Debug checks it) */
    decodes64("movsq (no ModRM)", (const uint8_t[]){0x48, 0xa5}, STALE_STRING, 8);
    decodes64("syscall (no ModRM, unknown)", (const uint8_t[]){0x0f, 0x05}, 0, 0);
    decodes64("cpuid (no ModRM, unknown)", (const uint8_t[]){0x0f, 0xa2}, 0, 0);
    decodes("movsl (no ModRM)", (const uint8_t[]){0xa5}, STALE_STRING, 4);
    decodes("ret (no ModRM, unknown)", (const uint8_t[]){0xc3}, 0, 0);
    decodes64("vpexpandd 4(%rdi), %zmm0{%k1} (unknown)", (const uint8_t[]){0x62, 0xf2, 0x7d, 0x49, 0x89, 0x47, 0x01},
              0, 0);
    decodes64("vhaddps (%rdi), %ymm1, %ymm1 (unknown)", (const uint8_t[]){0xc5, 0xf7, 0x7c, 0x0f}, 0, 0);
    decodes64("vcvttps2udq (%rdi), %zmm1 (unknown)", (const uint8_t[]){0x62, 0xf1, 0x7c, 0x48, 0x78, 0x0f}, 0, 0);
    decodes64("vpsrlw $3, (%rdi), %zmm1 (unknown)", (const uint8_t[]){0x62, 0xf1, 0x75, 0x48, 0x71, 0x17, 0x03}, 0,
              0);

    StaleAccess a;
    stale_decode64((const uint8_t[]){0x62, 0xe1, 0x7f, 0x29, 0x7f, 0x07}, &a);
    expect(a.kind == STALE_STORE && a.size == 32 && a.mask == 1 && a.element == 1,
           "vmovdqu8 %ymm16, (%rdi){%k1}: a store of bytes under k1");
    stale_decode64((const uint8_t[]){0x62, 0xe1, 0xfe, 0x28, 0x7f, 0x47, 0x01}, &a);
    expect(a.scale == 32 && a.at == 5, "EVEX: an 8-bit displacement counts in units of the operand");
    stale_decode64((const uint8_t[]){0x62, 0xf1, 0x75, 0x5a, 0xfe, 0x16}, &a);
    expect(a.kind == STALE_LOAD && a.size == 4 && a.mask == 0,
           "vpaddd (%rsi){1to16}, %zmm1, %zmm2{%k2}: a masked broadcast reads its element");
    stale_decode64((const uint8_t[]){0x62, 0xf1, 0x75, 0x4a, 0xfe, 0x16}, &a);
    expect(a.kind == STALE_LOAD && a.size == 64 && a.mask == 0,
           "vpaddd (%rsi), %zmm1, %zmm2{%k2}: a masked load of unknown elements reads the whole operand");
}

/* x86-64 addresses, with RAX..R15 = 0x1000 * (n + 1). */
static void addresses64(const char *what, const uint8_t *code, uint64_t want) {
    static const uint64_t regs[16] = {0x1000, 0x2000, 0x3000, 0x4000, 0x5000, 0x6000, 0x7000, 0x8000,
                                      0x9000, 0xa000, 0xb000, 0xc000, 0xd000, 0xe000, 0xf000, 0x10000};
    StaleAccess a;
    uint64_t got = 0;
    int ok = stale_decode64(code, &a) == 0 && stale_address64(code, &a, regs, &got) == 0 && got == want;
    if (want == 0) ok = stale_decode64(code, &a) != 0 || stale_address64(code, &a, regs, &got) != 0;
    expect(ok, what);
}

static void testAddress64(void) {
    static const uint8_t ripLoad[] = {0x8b, 0x05, 0x00, 0x01, 0x00, 0x00},
                         ripStore[] = {0xc7, 0x05, 0x00, 0x01, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00};
    addresses64("(%r9)", (const uint8_t[]){0x41, 0x8b, 0x01}, 0xa000);
    addresses64("8(%rsi,%r10,4)", (const uint8_t[]){0x42, 0x8b, 0x44, 0x96, 0x08}, 0x7000 + 4 * 0xb000 + 8);
    addresses64("(%r12)", (const uint8_t[]){0x41, 0x8b, 0x04, 0x24}, 0xd000);
    addresses64("0(%r13)", (const uint8_t[]){0x41, 0x8b, 0x45, 0x00}, 0xe000);
    addresses64("0x100(%rip)", ripLoad, (uint64_t)(uintptr_t)ripLoad + 6 + 0x100);
    addresses64("movl $1, 0x100(%rip): after the immediate", ripStore, (uint64_t)(uintptr_t)ripStore + 10 + 0x100);
    addresses64("movabs 0x80001234, %rax", (const uint8_t[]){0x48, 0xa1, 0x34, 0x12, 0x00, 0x80, 0, 0, 0, 0},
                0x80001234);
    addresses64("vmovdqu64 %ymm16, 0x20(%rdi)", (const uint8_t[]){0x62, 0xe1, 0xfe, 0x28, 0x7f, 0x47, 0x01}, 0x8020);
    addresses64("vmovd %xmm16, 8(%rdi)", (const uint8_t[]){0x62, 0xe1, 0x7d, 0x08, 0x7e, 0x47, 0x02}, 0x8008);
    addresses64("vpminub 0x40(%rsi)", (const uint8_t[]){0x62, 0xe1, 0x75, 0x40, 0xda, 0x56, 0x01}, 0x7040);
    addresses64("vpmovzxbw 0x20(%rdi): disp8 times 32", (const uint8_t[]){0x62, 0xf2, 0x7d, 0x48, 0x30, 0x47, 0x01},
                0x8020);
    addresses64("vpmovzxbq 0x10(%rdi): disp8 times 8", (const uint8_t[]){0x62, 0xf2, 0x7d, 0x48, 0x32, 0x47, 0x02},
                0x8010);
    addresses64("vpsrlw 0x10(%rdi): disp8 times 16", (const uint8_t[]){0x62, 0xf1, 0x75, 0x48, 0xd1, 0x57, 0x01},
                0x8010);
    addresses64("vcvtps2pd 0x20(%rdi): disp8 times 32", (const uint8_t[]){0x62, 0xf1, 0x7c, 0x48, 0x5a, 0x47, 0x01},
                0x8020);
    addresses64("vbroadcasti32x8 0x20(%rdi): disp8 times 32",
                (const uint8_t[]){0x62, 0xf2, 0x7d, 0x48, 0x5b, 0x47, 0x01}, 0x8020);
    addresses64("vfmadd213sd 8(%rdi): disp8 times 8", (const uint8_t[]){0x62, 0xe2, 0xf5, 0x08, 0xa9, 0x47, 0x01},
                0x8008);
    addresses64("vrndscaless $1, 4(%rdi): disp8 times 4",
                (const uint8_t[]){0x62, 0xe3, 0x75, 0x08, 0x0a, 0x47, 0x01, 0x01}, 0x8004);
    addresses64("rep movsq at RSI", (const uint8_t[]){0xf3, 0x48, 0xa5}, 0x7000);
    addresses64("-8(%rbp)", (const uint8_t[]){0x48, 0x8b, 0x45, 0xf8}, 0x5ff8);
    addresses64("fs:(%rsi) is unknown", (const uint8_t[]){0x64, 0x8b, 0x06}, 0);

    static const uint64_t high[16] = {0, 0x100002000ull};
    StaleAccess a;
    uint64_t got = 0;
    const uint8_t addr32[] = {0x67, 0x8b, 0x01};
    expect(stale_decode64(addr32, &a) == 0 && stale_address64(addr32, &a, high, &got) == 0 && got == 0x2000,
           "an address-size prefix keeps 32 bits");
}

/* stale_fault64: a store under a mask clears the elements of its set bits only. */
static void testFault64(void) {
    Stale m;
    uint32_t at = 0;
    uint64_t regs[16] = {0}, masks[8] = {0, 0x3};
    StaleAccess a;
    StaleStop stop = {.task = 9, .reason = "triangle cycle or combiner", .what = "framebuffer"};
    const uint8_t maskedStore[] = {0x62, 0xe1, 0x7f, 0x29, 0x7f, 0x07}, maskedLoad[] = {0x62, 0xe1, 0x7f, 0xc9, 0x6f, 0x0f};
    memset(owner, 0, sizeof owner);
    memset(pageCount, 0, sizeof pageCount);
    stale_init(&m, BASE, SIZE, owner, pageCount, records, RECORDS);
    unsigned id = stale_record(&m, &stop);
    stale_mark(&m, id, BASE + 0x100, 4);
    regs[7] = PORT_H + BASE + 0x100;
    expect(stale_fault64(&m, maskedStore, regs, masks, BASE + 0x100, 1, &a, &at) == NULL && m.stale == 2 &&
           stale_find(&m, BASE + 0x102, 2, &at) != NULL, "a masked store clears the bytes of its mask only");
    expect(stale_fault64(&m, maskedLoad, regs, masks, BASE + 0x100, 0, &a, &at) == NULL,
           "a masked load does not read the bytes outside its mask");
    masks[1] = 0x4;
    expect(stale_fault64(&m, maskedLoad, regs, masks, BASE + 0x102, 0, &a, &at) == &records[id] && at == BASE + 0x102,
           "a masked load of a stale byte stops");
    expect(stale_fault64(&m, maskedStore, regs, NULL, BASE + 0x102, 1, &a, &at) == &records[id] && a.kind == 0,
           "without the mask registers a masked store cannot be placed");

    /* An access that the decoder does not know reads the 64 bytes from the fault address: a ymm or zmm operand
       reaches past 16 bytes. */
    static const struct {
        const char *what;
        uint8_t code[8];
        uint32_t offset;
    } unknown[] = {
        {"vhaddps (%rdi), %ymm1, %ymm1: a stale byte at 20 stops", {0xc5, 0xf7, 0x7c, 0x0f}, 20},
        {"vcvttps2udq (%rdi), %zmm1: a stale byte at 40 stops", {0x62, 0xf1, 0x7c, 0x48, 0x78, 0x0f}, 40},
        {"vpsrlw $3, (%rdi), %zmm1: a stale byte at 40 stops", {0x62, 0xf1, 0x75, 0x48, 0x71, 0x17, 0x03}, 40},
        {"an unknown access: a stale byte at 63 stops", {0x62, 0xf1, 0x7c, 0x48, 0x78, 0x0f}, 63},
    };
    for (unsigned i = 0; i < sizeof unknown / sizeof unknown[0]; i++) {
        memset(owner, 0, sizeof owner);
        memset(pageCount, 0, sizeof pageCount);
        stale_init(&m, BASE, SIZE, owner, pageCount, records, RECORDS);
        id = stale_record(&m, &stop);
        stale_mark(&m, id, BASE + 0x200 + unknown[i].offset, 1);
        regs[7] = PORT_H + BASE + 0x200;
        expect(stale_fault64(&m, unknown[i].code, regs, masks, BASE + 0x200, 0, &a, &at) == &records[id] &&
                   a.kind == 0 && at == BASE + 0x200 + unknown[i].offset, unknown[i].what);
    }
    memset(owner, 0, sizeof owner);
    memset(pageCount, 0, sizeof pageCount);
    stale_init(&m, BASE, SIZE, owner, pageCount, records, RECORDS);
    id = stale_record(&m, &stop);
    stale_mark(&m, id, BASE + 0x200 + 64, 1);
    expect(stale_fault64(&m, unknown[1].code, regs, masks, BASE + 0x200, 0, &a, &at) == NULL,
           "an unknown access does not read past 64 bytes");
    /* vpmovzxbw 0x20(%rdi), %zmm0 reads the 32 bytes at RDI + 0x20 */
    static const uint8_t movzx[] = {0x62, 0xf2, 0x7d, 0x48, 0x30, 0x47, 0x01};
    memset(owner, 0, sizeof owner);
    memset(pageCount, 0, sizeof pageCount);
    stale_init(&m, BASE, SIZE, owner, pageCount, records, RECORDS);
    id = stale_record(&m, &stop);
    stale_mark(&m, id, BASE + 0x220 + 31, 1);
    expect(stale_fault64(&m, movzx, regs, masks, BASE + 0x220, 0, &a, &at) == &records[id] && a.kind == STALE_LOAD &&
               a.size == 32 && at == BASE + 0x220 + 31, "vpmovzxbw 0x20(%rdi), %zmm0: its last byte is read");
}

/* The decisions of the fault handler, without a fault. Two pages of memory at BASE, with [BASE + 0xffe,
   BASE + 0x1010) stale: it starts 2 bytes before the second page. */
static void testFault(void) {
    Stale m;
    uint32_t at = 0, regs[8] = {0};
    StaleAccess a;
    StaleStop stop = {.task = 9, .reason = "triangle cycle or combiner", .what = "framebuffer"};
    const uint8_t storeLong[] = {0x89, 0x06}, movsw[] = {0x66, 0xa5, 0x90},
                  cmpsw[] = {0x66, 0xa7, 0x90}, stosw[] = {0x66, 0xab, 0x90};
    memset(owner, 0, sizeof owner);
    memset(pageCount, 0, sizeof pageCount);
    stale_init(&m, BASE, SIZE, owner, pageCount, records, RECORDS);
    unsigned id = stale_record(&m, &stop);

    /* A store that the CPU reports as a read is not a store: it never clears, and a stale span stops. */
    stale_mark(&m, id, BASE + 0x100, 4);
    regs[6] = BASE + 0x100;
    expect(stale_fault(&m, storeLong, regs, BASE + 0x100, 0, &a, &at) == &records[id] && a.kind == 0 && m.stale == 4,
           "a read fault on a decoded store stops and clears nothing");
    expect(stale_fault(&m, storeLong, regs, BASE + 0x100, 1, &a, &at) == NULL && a.kind == STALE_STORE && m.stale == 0,
           "a write fault on a decoded store clears its bytes");

    /* A store that crosses into a protected page faults at the page's start: it clears only what it writes. */
    stale_mark(&m, id, BASE + 0xffe, 0x12);
    regs[6] = BASE + 0xffe;
    expect(stale_fault(&m, storeLong, regs, BASE + 0x1000, 1, &a, &at) == NULL && m.stale == 0x12 - 4 &&
           stale_find(&m, BASE + 0x1002, 2, &at) != NULL && at == BASE + 0x1002,
           "a crossing store clears its 4 bytes and no more");
    /* A fault outside the decoded operand: the registers do not explain it, so the 16 bytes from it count. */
    regs[6] = BASE + 0x200;
    expect(stale_fault(&m, storeLong, regs, BASE + 0x1000, 1, &a, &at) == &records[id] && a.kind == 0,
           "a fault outside the operand is an access that the trap cannot place");

    /* movs: the source is read, the destination written, on one page or two, in either direction. */
    regs[6] = BASE + 0x800;
    regs[7] = BASE + 0x1004;
    expect(stale_fault(&m, movsw, regs, BASE + 0x1004, 1, &a, &at) == NULL &&
           stale_find(&m, BASE + 0x1004, 2, &at) == NULL && stale_find(&m, BASE + 0x1006, 2, &at) != NULL,
           "movs from clean memory clears its destination");
    regs[6] = BASE + 0x1008;
    regs[7] = BASE + 0x100a;
    expect(stale_fault(&m, movsw, regs, BASE + 0x1008, 0, &a, &at) == &records[id] && at == BASE + 0x1008,
           "movs from stale memory stops");
    regs[6] = BASE + 0x1000;
    regs[7] = BASE + 0x100c;
    expect(stale_fault(&m, movsw, regs, BASE + 0x1000, 0, &a, &at) == NULL &&
           stale_find(&m, BASE + 0x100c, 2, &at) == NULL,
           "movs on one page: the read fault of the source clears the destination");
    regs[6] = BASE + 0x900;
    regs[7] = BASE + 0x100e;
    expect(stale_fault(&m, cmpsw, regs, BASE + 0x900, 0, &a, &at) == &records[id] && at == BASE + 0x100e,
           "cmps reads both operands");
    expect(stale_fault(&m, stosw, regs, BASE + 0x100e, 1, &a, &at) == NULL &&
           stale_find(&m, BASE + 0x100e, 2, &at) == NULL, "stos clears at EDI");
}


#define RAM(offset) ((volatile uint16_t *)port_hostPtr(PORT_RAM_BASE + (offset)))
enum { PAGE = 0x10000, STALE_AT = PAGE + 0x100, STALE_BYTES = 0x40 };

/* Runs f in a child. Returns 1 if the child stopped with a message that contains want, 0 if it exited cleanly. */
#ifdef _WIN32
/* Windows has no fork. The child is this program again with the arguments "child N": it runs testTrap from the start
   and, at its N-th call of child, runs f and exits. So f meets the parent's trap state, as after a fork. */
static unsigned gChildCalls;

static int setenv(const char *name, const char *value, int overwrite) {
    (void)overwrite;
    return _putenv_s(name, value);
}

static int child(void (*f)(void), const char *want, char *out, unsigned size) {
    char self[MAX_PATH], command[MAX_PATH + 32];
    SECURITY_ATTRIBUTES inherit = {sizeof(inherit), NULL, TRUE};
    STARTUPINFOA start;
    PROCESS_INFORMATION process;
    HANDLE readEnd, writeEnd;
    DWORD n, status = 1;
    unsigned used = 0;
    gChildCalls++;
    if (gChildTarget != 0) {
        if (gChildCalls == gChildTarget) {
            f();
            fflush(stderr);
            _exit(0);
        }
        if (size != 0) out[0] = 0; /* the parent's output of this call is not here, and the checks after it read out */
        return 0;
    }
    DWORD length = GetModuleFileNameA(NULL, self, sizeof(self));
    if (length == 0 || length >= sizeof(self) || !CreatePipe(&readEnd, &writeEnd, &inherit, 0)) return -1;
    SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);
    snprintf(command, sizeof(command), "\"%s\" child %u", self, gChildCalls);
    memset(&start, 0, sizeof(start));
    start.cb = sizeof(start);
    start.dwFlags = STARTF_USESTDHANDLES;
    start.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    start.hStdOutput = writeEnd;
    start.hStdError = writeEnd;
    fflush(stderr);
    if (!CreateProcessA(NULL, command, NULL, NULL, TRUE, 0, NULL, NULL, &start, &process)) {
        CloseHandle(readEnd);
        CloseHandle(writeEnd);
        return -1;
    }
    CloseHandle(writeEnd);
    while (used + 1 < size && ReadFile(readEnd, out + used, size - 1 - used, &n, NULL) && n > 0) used += (unsigned)n;
    out[used] = 0;
    CloseHandle(readEnd);
    WaitForSingleObject(process.hProcess, INFINITE);
    GetExitCodeProcess(process.hProcess, &status);
    CloseHandle(process.hProcess);
    CloseHandle(process.hThread);
    if (status == 0) return 0;
    return strstr(out, want) != NULL;
}
#else
static int child(void (*f)(void), const char *want, char *out, unsigned size) {
    int pipefd[2];
    if (pipe(pipefd) != 0) return -1;
    fflush(stderr);
    pid_t pid = fork();
    if (pid == 0) {
        test_noCoreFile();
        dup2(pipefd[1], 2);
        close(pipefd[0]);
        f();
        _exit(0);
    }
    close(pipefd[1]);
    unsigned used = 0;
    ssize_t n;
    while (used + 1 < size && (n = read(pipefd[0], out + used, size - 1 - used)) > 0) used += (unsigned)n;
    out[used] = 0;
    close(pipefd[0]);
    int status = 0;
    waitpid(pid, &status, 0);
    if (WIFEXITED(status) && WEXITSTATUS(status) == 0) return 0;
    return strstr(out, want) != NULL;
}
#endif

static void readStale(void) {
    volatile uint16_t v = *RAM(STALE_AT + 0x10);
    (void)v;
}

static void modifyStale(void) {
    *RAM(STALE_AT + 0x12) |= 1;
}

/* An aligned 4-byte read whose low half the CPU wrote and whose high half is stale. */
static void readStraddling(void) {
    volatile uint32_t v = *(volatile uint32_t *)port_hostPtr(PORT_RAM_BASE + STALE_AT + 0x10);
    (void)v;
}

#if defined(__x86_64__)
static void readVector(void) {
    __asm__ volatile("vmovdqu (%0), %%ymm0" : : "r"(RAM(PAGE + 0xb00)) : "ymm0", "memory");
}
#endif

static void readClean(void) {
    volatile uint16_t v = *RAM(PAGE);
    v = *RAM(STALE_AT + STALE_BYTES);
    (void)v;
}

/* rep movsw of count halfwords, forwards, or backwards from the last halfword. */
static void movsWords(uint32_t fromWord, uint32_t toWord, uint32_t count, int backward) {
    void *from = port_hostPtr(fromWord), *to = port_hostPtr(toWord);
    if (backward) __asm__ volatile("std; rep movsw; cld" : "+S"(from), "+D"(to), "+c"(count) : : "memory");
    else __asm__ volatile("rep movsw" : "+S"(from), "+D"(to), "+c"(count) : : "memory");
}

static void movsStale(void) {
    movsWords(PORT_RAM_BASE + PAGE + 0x600, PORT_RAM_BASE + PAGE + 0x700, 2, 0);
}

/* The C library's memcpy, with a size that the compiler cannot see: SSE forms on i386, VEX or EVEX on x86-64. */
static volatile size_t gLibrarySize = 32;

static char gLibraryCopy[64];

static void memcpyStale(void) {
    memcpy(gLibraryCopy, port_hostPtr(PORT_RAM_BASE + PAGE + 0x900), gLibrarySize);
    __asm__ volatile("" : : "r"(gLibraryCopy) : "memory");
}

#ifdef _WIN32
/* A single step that is not the trap's: the trap's handler must pass it on to the next handler. */
static volatile unsigned gOtherSteps;

static LONG CALLBACK otherStep(EXCEPTION_POINTERS *e) {
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
    e->ContextRecord->EFlags &= ~0x100u;
    gOtherSteps++;
    return EXCEPTION_CONTINUE_EXECUTION;
}

static void stepAfterRelease(void) {
    if (AddVectoredExceptionHandler(0, otherStep) == NULL) _exit(4);
    __asm__ volatile("pushfq\n\torq $0x100, (%%rsp)\n\tpopfq\n\tnop" : : : "memory", "cc");
    if (gOtherSteps != 1) _exit(5);
}
#endif

static int clean(const Stale *m, uint32_t offset, uint32_t bytes) {
    uint32_t at;
    return stale_find(m, PORT_RAM_BASE + offset, bytes, &at) == NULL;
}

/* A store whose value read stale memory keeps the mark. */
static void testCarry(void) {
    Stale m;
    uint32_t at = 0;
    StaleStop color = {.task = 3, .what = "framebuffer"}, depth = {.task = 4, .what = "z-buffer"};
    memset(owner, 0, sizeof owner);
    memset(pageCount, 0, sizeof pageCount);
    stale_init(&m, BASE, SIZE, owner, pageCount, records, RECORDS);
    unsigned colorId = stale_record(&m, &color), depthId = stale_record(&m, &depth);
    const uint32_t pixel = BASE + 0x10, other = BASE + 0x20, z = BASE + STALE_PAGE + 0x10, two[2] = {2, 2};
    stale_mark(&m, colorId, pixel, 2);
    stale_mark(&m, depthId, z, 2);

    /* A blend of a marked color pixel keeps its mark; an opaque store of it clears it. */
    stale_carry(&m, pixel, 2, &pixel, two, 1);
    expect(stale_find(&m, pixel, 2, &at) == &records[colorId] && m.stale == 4, "a blend of a stale pixel keeps it stale");
    /* A depth test of marked depth marks the clean color pixel that it writes, and the depth it writes. */
    const uint32_t reads[2] = {other, z};
    stale_carry(&m, other, 2, reads, two, 2);
    expect(stale_find(&m, other, 2, &at) == &records[depthId] && at == other,
           "a store after a depth test of stale depth takes the depth's record");
    stale_carry(&m, z, 2, &z, two, 1);
    expect(stale_find(&m, z, 2, &at) == &records[depthId], "a depth store after a stale depth test keeps the mark");
    /* The first marked span names the record. */
    const uint32_t both[2] = {pixel, z};
    stale_carry(&m, BASE + 0x30, 2, both, two, 2);
    expect(stale_find(&m, BASE + 0x30, 2, &at) == &records[colorId], "the first stale span gives the record");
    /* Reads of clean memory, or none, clear what the store writes. */
    const uint32_t clean2[2] = {BASE + 0x40, BASE + STALE_PAGE + 0x40};
    stale_carry(&m, other, 2, clean2, two, 2);
    stale_carry(&m, pixel, 2, NULL, NULL, 0);
    expect(stale_find(&m, other, 2, &at) == NULL && stale_find(&m, pixel, 2, &at) == NULL && m.stale == 4,
           "a store that read clean memory clears");
}

static void testTrap(void) {
    char out[4096];
    setenv("PORT_ORACLE_REPLAY", "test", 1);
    setenv("PORT_PICTURE", "1", 1);
#ifndef _WIN32
    host_installFaultHandler(); /* Windows: the trap's vectored handler needs no other, and host_win32.c's filter
                                   stops a program that is not at the game's image base */
#endif
    host_mapFixed(PORT_RAM_BASE, PORT_RAM_SIZE, 2, "the test's RAM");
    Stale *m = port_staleArm();
    expect(m != NULL && port_staleMap() == m, "a replay with the software picture arms the trap");
    if (!m) return;
    for (unsigned i = 0; i < 0x1000; i += 2) *RAM(PAGE + i) = (uint16_t)i;

    StaleStop stop = {.task = 1549, .reason = "triangle cycle or combiner", .w0 = 0x062c3230, .w1 = 0x0036383a,
                      .modes = {0x19ac3f, 0x0c184dd8, 0x26a004, 0x151092ff}, .what = "camera z row",
                      .image = PORT_RAM_BASE + STALE_AT};
    port_staleSuspend();
    stale_mark(m, stale_record(m, &stop), PORT_RAM_BASE + STALE_AT, STALE_BYTES);
    port_staleResume();

    expect(child(readClean, "", out, sizeof out) == 0, "a read of clean memory on a stale page does not stop");
    readClean();
    expect(*RAM(PAGE + 0x20) == 0x20, "a clean neighbour reads its value through the trap");
    *RAM(PAGE + 0x22) = 0x1234;
    expect(*RAM(PAGE + 0x22) == 0x1234, "a clean neighbour takes a write through the trap");
    expect(child(readStale, "picture task 1549 (in STATE 0) stopped at triangle cycle or combiner", out, sizeof out) == 1,
           "a read of stale memory stops by name");
    expect(strstr(out, "mode 19ac3f 0c184dd8") != NULL && strstr(out, "camera z row") != NULL,
           "the stop names the mode and the image");
    expect(child(modifyStale, "2 bytes at 0x80010112", out, sizeof out) == 1,
           "a read-modify-write of stale memory stops");

    /* A store clears what it writes, and only that. */
    *RAM(STALE_AT + 0x10) = 0xfffc;
    expect(*RAM(STALE_AT + 0x10) == 0xfffc, "a stored stale halfword reads back");
    expect(child(readStale, "", out, sizeof out) == 0, "a read of a halfword that the CPU wrote does not stop");
    /* The wants name the address: on Windows the child logs the trap's arm line again, which also says "stale picture
       memory" and "a read of". */
    expect(child(modifyStale, "2 bytes at 0x80010112", out, sizeof out) == 1, "the halfword next to it is still stale");
    expect(child(readStraddling, "a read of 4 bytes", out, sizeof out) == 1,
           "a read that starts on clean memory and reaches into stale memory stops");

    /* A later task that rewrites the span clears it, and the page opens again. */
    port_staleSuspend();
    port_staleWritten(port_hostPtr(PORT_RAM_BASE + STALE_AT), STALE_BYTES);
    port_staleResume();
    expect(m->stale == 0, "a rewrite clears the span");
    expect(child(modifyStale, "", out, sizeof out) == 0, "a read after a rewrite does not stop");

    /* movs with source and destination on one page, forwards and backwards: the destination is clean after. */
    for (unsigned i = 0; i < 8; i += 2) *RAM(PAGE + 0x300 + i) = (uint16_t)(0x300 + i);
    StaleStop again = stop;
    unsigned id = stale_record(m, &again);
    port_staleSuspend();
    stale_mark(m, id, PORT_RAM_BASE + PAGE + 0x400, 8);
    stale_mark(m, id, PORT_RAM_BASE + PAGE + 0x500, 8);
    port_staleResume();
    movsWords(PORT_RAM_BASE + PAGE + 0x300, PORT_RAM_BASE + PAGE + 0x400, 4, 0);
    expect(clean(m, PAGE + 0x400, 8) && m->stale == 8, "movs on one page clears its destination");
    movsWords(PORT_RAM_BASE + PAGE + 0x306, PORT_RAM_BASE + PAGE + 0x506, 4, 1);
    expect(clean(m, PAGE + 0x500, 8) && m->stale == 0, "a backward movs on one page clears its destination");
    expect(*RAM(PAGE + 0x400) == 0x300 && *RAM(PAGE + 0x506) == 0x306, "movs copies through the trap");

    /* movs from stale memory stops, and byte stores clear byte by byte. */
    port_staleSuspend();
    stale_mark(m, id, PORT_RAM_BASE + PAGE + 0x600, 4);
    stale_mark(m, id, PORT_RAM_BASE + PAGE + 0x800, 2);
    port_staleResume();
    expect(child(movsStale, "a read of 2 bytes at 0x80010600", out, sizeof out) == 1, "movs from stale memory stops");
    *(volatile uint8_t *)port_hostPtr(PORT_RAM_BASE + PAGE + 0x800) = 1;
    expect(!clean(m, PAGE + 0x801, 1) && clean(m, PAGE + 0x800, 1), "a byte store clears its byte only");
    *(volatile uint8_t *)port_hostPtr(PORT_RAM_BASE + PAGE + 0x801) = 2;
    expect(clean(m, PAGE + 0x800, 2), "two byte stores clear a halfword");

    /* The C library's memset clears what it writes, also a short one (a masked store of AVX-512), and its memcpy
       from stale memory stops. */
    port_staleSuspend();
    stale_mark(m, id, PORT_RAM_BASE + PAGE + 0x900, 0x40);
    stale_mark(m, id, PORT_RAM_BASE + PAGE + 0xa00, 8);
    port_staleResume();
    expect(child(memcpyStale, "bytes at 0x800109", out, sizeof out) == 1, "memcpy from stale memory stops");
    gLibrarySize = 0x40;
    memset(port_hostPtr(PORT_RAM_BASE + PAGE + 0x900), 0x5a, gLibrarySize);
    expect(clean(m, PAGE + 0x900, 0x40) && *RAM(PAGE + 0x93e) == 0x5a5a, "memset clears what it writes");
    gLibrarySize = 7;
    memset(port_hostPtr(PORT_RAM_BASE + PAGE + 0xa00), 0x5a, gLibrarySize);
    expect(clean(m, PAGE + 0xa00, 7) && !clean(m, PAGE + 0xa07, 1), "a short memset clears its bytes only");
    port_staleSuspend();
    port_staleWritten(port_hostPtr(PORT_RAM_BASE + PAGE + 0xa07), 1);
    port_staleResume();

    /* A store from a clean page into a protected one clears only the bytes that it writes. */
    enum { Q = 0x20000 };
    port_staleSuspend();
    stale_mark(m, id, PORT_RAM_BASE + Q + 0x1000, 0x10);
    port_staleResume();
    uint32_t value = 0x11223344;
    void *where = port_hostPtr(PORT_RAM_BASE + Q + 0xffe);
    __asm__ volatile("movl %0, (%1)" : : "r"(value), "r"(where) : "memory");
    expect(clean(m, Q + 0x1000, 2) && !clean(m, Q + 0x1002, 1), "a crossing store clears its 2 bytes on the page");
    expect(*RAM(Q + 0x1000) == 0x1122, "a crossing store writes through the trap");

#if defined(__x86_64__)
    if (__builtin_cpu_supports("avx")) {
        port_staleSuspend();
        stale_mark(m, id, PORT_RAM_BASE + PAGE + 0xb00 + 24, 1);
        port_staleResume();
        expect(child(readVector, "a read of 32 bytes at 0x80010B00 (stale from 0x80010B18)", out, sizeof out) == 1,
               "vmovdqu stops on stale byte 24 of a 32-byte read");
    }
#endif
    port_staleRelease();
    expect(port_staleMap() == NULL, "a stop disarms the trap");
#ifdef _WIN32
    expect(child(stepAfterRelease, "", out, sizeof out) == 0,
           "a single step that is not the trap's goes to the next handler");
#endif
}

int main(int argc, char **argv) {
#ifdef _WIN32
    if (argc == 3 && strcmp(argv[1], "child") == 0) {
        /* A child that stops must not open an error dialog (as host_installFaultHandler) */
        SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
        gChildTarget = (unsigned)atoi(argv[2]);
        testTrap();
        return 2; /* the child's call of child exits first */
    }
#else
    (void)argc;
    (void)argv;
#endif
    testMap();
    testCarry();
    testDecoder();
    testAddress();
    testFault();
    testDecoder64();
    testAddress64();
    testFault64();
    testTrap();
    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    printf("stale: all tests passed\n");
    return 0;
}

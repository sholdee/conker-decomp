/* Stale picture memory: the bookkeeping and the decoder. See stale.h. */
#include "stale.h"
#include "port/memory.h"
#include <string.h>

void stale_init(Stale *m, uint32_t base, uint32_t size, uint16_t *owner, uint32_t *pageCount,
                StaleStop *records, unsigned capacity) {
    m->base = base;
    m->size = size;
    m->owner = owner;
    m->pageCount = pageCount;
    m->records = records;
    m->capacity = capacity;
    m->count = 1;
    m->stale = 0;
}

unsigned stale_record(Stale *m, const StaleStop *stop) {
    if (m->count >= m->capacity) return 0;
    m->records[m->count] = *stop;
    return m->count++;
}

/* The bytes [first, end) of [addr, addr + bytes), as offsets in the memory, clipped to it. */
static int span(const Stale *m, uint32_t addr, uint32_t bytes, uint32_t *first, uint32_t *end) {
    uint64_t lo = addr, hi = (uint64_t)addr + bytes;
    if (lo < m->base) lo = m->base;
    if (hi > (uint64_t)m->base + m->size) hi = (uint64_t)m->base + m->size;
    if (lo >= hi) return 0;
    *first = (uint32_t)(lo - m->base);
    *end = (uint32_t)(hi - m->base);
    return 1;
}

static void set(Stale *m, uint32_t offset, uint16_t id) {
    uint16_t old = m->owner[offset];
    uint32_t page = offset / STALE_PAGE;
    if (!old && id) {
        m->pageCount[page]++;
        m->stale++;
    } else if (old && !id) {
        m->pageCount[page]--;
        m->stale--;
    }
    m->owner[offset] = id;
}

void stale_mark(Stale *m, unsigned id, uint32_t addr, uint32_t bytes) {
    uint32_t g, end;
    if (id == 0 || !span(m, addr, bytes, &g, &end)) return;
    for (; g < end; g++) set(m, g, (uint16_t)id);
}

void stale_markRect(Stale *m, unsigned id, uint32_t image, uint32_t pixelBytes, uint32_t stride,
                    uint32_t capacity, uint32_t left, uint32_t top, uint32_t right, uint32_t bottom) {
    if (stride == 0) return;
    if (right > stride) right = stride;
    for (uint32_t y = top; y < bottom && left < right; y++) {
        uint64_t first = (uint64_t)y * stride + left, last = (uint64_t)y * stride + right;
        if (first >= capacity) break;
        if (last > capacity) last = capacity;
        stale_mark(m, id, image + (uint32_t)(first * pixelBytes), (uint32_t)((last - first) * pixelBytes));
    }
}

void stale_clear(Stale *m, uint32_t addr, uint32_t bytes) {
    uint32_t g, end;
    if (m->stale == 0 || !span(m, addr, bytes, &g, &end)) return;
    for (; g < end; g++) {
        if (m->owner[g]) set(m, g, 0);
    }
}

void stale_carry(Stale *m, uint32_t addr, uint32_t bytes, const uint32_t *from, const uint32_t *fromBytes,
                 unsigned count) {
    uint32_t at;
    for (unsigned i = 0; i < count; i++) {
        const StaleStop *s = stale_find(m, from[i], fromBytes[i], &at);
        if (s != NULL) {
            stale_mark(m, (unsigned)(s - m->records), addr, bytes);
            return;
        }
    }
    stale_clear(m, addr, bytes);
}

const StaleStop *stale_find(const Stale *m, uint32_t addr, uint32_t bytes, uint32_t *at) {
    uint32_t g, end;
    if (m->stale == 0 || !span(m, addr, bytes, &g, &end)) return NULL;
    for (; g < end; g++) {
        if (m->owner[g]) {
            *at = m->base + g;
            return &m->records[m->owner[g]];
        }
    }
    return NULL;
}

int stale_pages(const Stale *m, uint32_t addr, uint32_t bytes) {
    if (m->stale == 0) return 0;
    for (uint32_t at = addr; at - addr < bytes; at += STALE_PAGE) {
        if (at - m->base < m->size && m->pageCount[(at - m->base) / STALE_PAGE]) return 1;
    }
    return 0;
}

/* The decoder of i386 (stale_decode) and x86-64 (stale_decode64). It finds the kind and size of the memory operand,
   and where its address comes from. */
static int access(StaleAccess *a, int kind, unsigned size) {
    a->kind = kind;
    a->size = size;
    return 0;
}

static int string(StaleAccess *a, int kind, unsigned size, int form) {
    a->form = form;
    return access(a, kind, size);
}

/* x87 memory forms, D8 to DF, by reg field: the operand size, and 1 for a store. */
static int x87(unsigned op, unsigned reg, StaleAccess *a) {
    static const uint8_t size[8][8] = {
        {4, 4, 4, 4, 4, 4, 4, 4}, {4, 0, 4, 4, 28, 2, 28, 2}, {4, 4, 4, 4, 4, 4, 4, 4},
        {4, 4, 4, 4, 0, 10, 0, 10}, {8, 8, 8, 8, 8, 8, 8, 8}, {8, 8, 8, 8, 108, 0, 108, 2},
        {2, 2, 2, 2, 2, 2, 2, 2}, {2, 2, 2, 2, 10, 8, 10, 8},
    };
    /* The stores: fst, fstp, fist, fistp, fisttp, fbstp, fnstcw, fnstsw, fnstenv, fnsave. */
    static const uint8_t store[8] = {0x00, 0xcc, 0x00, 0x8e, 0x00, 0xce, 0x00, 0xce};
    unsigned bytes = size[op - 0xd8][reg];
    if (!bytes) return -1;
    return access(a, store[op - 0xd8] >> reg & 1 ? STALE_STORE : STALE_LOAD, bytes);
}

/* The reg field of a ModRM byte. The decoder reads it only for an opcode that has a ModRM byte: the instruction can
   end at the end of a mapped page. */
static unsigned field(const uint8_t *modrm) {
    return (*modrm >> 3) & 7;
}

/* SSE and MMX forms, 0F 10 to 0F FF. prefix: 0, 0x66, 0xF3 or 0xF2. */
static int sse(unsigned op, unsigned prefix, const uint8_t *modrm, StaleAccess *a) {
    unsigned packed = prefix == 0xf3 ? 4 : prefix == 0xf2 ? 8 : 16, mmx = prefix == 0x66 ? 16 : 8;
    switch (op) {
    case 0x10: return access(a, STALE_LOAD, packed);
    case 0x11: return access(a, STALE_STORE, packed);
    case 0x12: case 0x16: return access(a, STALE_LOAD, prefix == 0xf3 ? 16 : 8);
    case 0x13: case 0x17: return access(a, STALE_STORE, 8);
    case 0x14: case 0x15: case 0x28: return access(a, STALE_LOAD, 16);
    case 0x29: case 0x2b: return access(a, STALE_STORE, 16);
    case 0x2a: return access(a, STALE_LOAD, prefix == 0xf3 || prefix == 0xf2 ? 4 : 8);
    case 0x2c: case 0x2d: return access(a, STALE_LOAD, prefix == 0x66 ? 16 : prefix == 0xf3 ? 4 : 8);
    case 0x2e: case 0x2f: return access(a, STALE_LOAD, prefix == 0x66 ? 8 : 4);
    case 0x6e: return access(a, STALE_LOAD, 4);
    case 0x6f: return access(a, STALE_LOAD, prefix ? 16 : 8);
    case 0x7e: return prefix == 0xf3 ? access(a, STALE_LOAD, 8) : access(a, STALE_STORE, 4);
    case 0x7f: return access(a, STALE_STORE, prefix ? 16 : 8);
    case 0x5b: return access(a, STALE_LOAD, 16);
    case 0xc2: return access(a, STALE_LOAD, packed);
    case 0xc4: return access(a, STALE_LOAD, 2);
    case 0xc6: return access(a, STALE_LOAD, 16);
    case 0xc7: return field(modrm) == 1 ? access(a, STALE_MODIFY, 8) : -1;
    case 0xd6: return prefix == 0x66 ? access(a, STALE_STORE, 8) : -1;
    case 0xe7: return access(a, STALE_STORE, mmx);
    case 0xf7: return -1;
    default:
        break;
    }
    if (op >= 0x50 && op < 0x70) return access(a, STALE_LOAD, op < 0x60 ? packed : mmx);
    if (op >= 0x70 && op < 0x77) return op >= 0x71 && op <= 0x73 ? -1 : access(a, STALE_LOAD, prefix ? 16 : 8);
    if (op >= 0xd0) return access(a, STALE_LOAD, prefix == 0x66 || prefix == 0xf2 || prefix == 0xf3 ? 16 : 8);
    return -1;
}

/* The VEX and EVEX forms of the 64-bit build: the C library's string functions use them (memcpy, memset, strlen).
   code[i] is the first byte of the prefix. */
static int vex(const uint8_t *code, unsigned i, StaleAccess *a) {
    unsigned map, pp, vl, w, b = 0, mask = 0, rex, evex = code[i] == 0x62;
    if (code[i] == 0xc5) {
        rex = (~code[i + 1] >> 5) & 4;
        map = 1;
        w = 0;
        vl = code[i + 1] & 4 ? 32 : 16;
        pp = code[i + 1] & 3;
        i += 2;
    } else if (code[i] == 0xc4) {
        rex = (~code[i + 1] >> 5) & 7;
        map = code[i + 1] & 0x1f;
        w = code[i + 2] >> 7;
        vl = code[i + 2] & 4 ? 32 : 16;
        pp = code[i + 2] & 3;
        i += 3;
    } else {
        unsigned p0 = code[i + 1], p1 = code[i + 2], p2 = code[i + 3];
        if ((p1 & 4) == 0) return -1;
        rex = (~p0 >> 5) & 7;
        map = p0 & 7;
        w = p1 >> 7;
        pp = p1 & 3;
        vl = 16u << ((p2 >> 5) & 3);
        b = (p2 >> 4) & 1;
        mask = p2 & 7;
        if (vl > 64) return -1;
        i += 4;
    }
    a->rex = rex | w << 3;
    unsigned op = code[i++], prefix = pp == 1 ? 0x66 : pp == 2 ? 0xf3 : pp == 3 ? 0xf2 : 0;
    a->form = STALE_AT_MODRM;
    a->at = i;
    unsigned scalar = prefix == 0xf3 ? 4 : prefix == 0xf2 ? 8 : vl;
    unsigned element = 0, size, kind = STALE_LOAD;
    if (map == 1) {
        switch (op) {
        case 0x10: case 0x11:
            size = scalar;
            kind = op == 0x11 ? STALE_STORE : STALE_LOAD;
            element = prefix == 0xf3 || prefix == 0xf2 ? scalar : w ? 8 : 4;
            break;
        case 0x12: case 0x16:
            /* vmovsldup and vmovshdup (F3) read the vector; vmovddup (F2) 8 bytes at xmm, else the vector */
            size = prefix == 0xf3 || (prefix == 0xf2 && vl > 16) ? vl : 8;
            break;
        case 0x13: case 0x17: size = 8; kind = STALE_STORE; break;
        case 0x28: size = vl; element = w ? 8 : 4; break;
        case 0x29: case 0x2b: size = vl; kind = STALE_STORE; element = w ? 8 : 4; break;
        case 0x2e: case 0x2f: size = prefix == 0x66 ? 8 : 4; break;
        case 0x6e: size = w ? 8 : 4; break;
        case 0x6f: case 0x7f:
            size = vl;
            kind = op == 0x7f ? STALE_STORE : STALE_LOAD;
            /* vmovdqu8 and 16 (F2), vmovdqu32 and 64 (F3), vmovdqa32 and 64 (66) */
            element = prefix == 0xf2 ? (w ? 2 : 1) : (w ? 8 : 4);
            break;
        case 0x7e:
            if (prefix == 0xf3) size = 8;
            else {
                size = w ? 8 : 4;
                kind = STALE_STORE;
            }
            break;
        case 0xd6: if (prefix != 0x66) return -1; size = 8; kind = STALE_STORE; break;
        case 0xe7: size = vl; kind = STALE_STORE; break;
        case 0x70: case 0x71: case 0x72: case 0x73: case 0xc2: case 0xc4: case 0xc5: case 0xc6:
            if (op >= 0x71 && op <= 0x73) return -1;
            a->imm = 1;
            size = op == 0xc2 ? scalar : op == 0xc4 ? 2 : vl;
            break;
        case 0xf7: return -1;
        /* vpsrlw, vpsrld, vpsrlq, vpsraw, vpsrad (and q), vpsllw, vpslld, vpsllq: the count is 16 bytes */
        case 0xd1: case 0xd2: case 0xd3: case 0xe1: case 0xe2: case 0xf1: case 0xf2: case 0xf3: size = 16; break;
        /* vcvtps2pd (no prefix) and vcvtdq2pd (F3, W0) read half the vector */
        case 0x5a: size = prefix == 0 ? vl / 2 : scalar; break;
        case 0xe6: size = prefix == 0xf3 && !w ? vl / 2 : vl; break;
        default:
            if ((op >= 0x14 && op <= 0x15) || (op >= 0x51 && op <= 0x6d) || (op >= 0x74 && op <= 0x76) ||
                op >= 0xd0) {
                size = op >= 0x51 && op <= 0x5f && op != 0x5b ? scalar : vl; /* 5B: vcvt(t)ps2dq, vcvtdq2ps */
                break;
            }
            return -1;
        }
    } else if (map == 2) {
        switch (op) {
        case 0x18: case 0x58: size = 4; break;
        case 0x19: case 0x59: size = 8; break;
        case 0x78: size = 1; break;
        case 0x79: size = 2; break;
        case 0x1a: case 0x5a: size = 16; break;
        case 0x1b: case 0x5b: size = 32; break; /* vbroadcastf32x8 and i32x8, f64x4 and i64x4 */
        case 0x13:
            if (prefix == 0xf3) return -1; /* EVEX F3: vpmovusdw, a narrowing store */
            size = vl / 2;                 /* vcvtph2ps */
            break;
        /* vpmovsx (20 to 25) and vpmovzx (30 to 35): half, quarter or eighth of the vector */
        case 0x20: case 0x23: case 0x25: case 0x30: case 0x33: case 0x35:
            if (prefix == 0xf3) return -1; /* EVEX F3: vpmovwb and the other narrowing stores */
            size = vl / 2;
            break;
        case 0x21: case 0x24: case 0x31: case 0x34:
            if (prefix == 0xf3) return -1;
            size = vl / 4;
            break;
        case 0x22: case 0x32:
            if (prefix == 0xf3) return -1;
            size = vl / 8;
            break;
        /* the scalar forms: fused multiply-add ss and sd, and EVEX vscalefss, vgetexpss, vrcp14ss, vrsqrt14ss,
           vrcp28ss and vrsqrt28ss (VEX 2D is vmaskmovpd, a load of the vector) */
        case 0x99: case 0x9b: case 0x9d: case 0x9f: case 0xa9: case 0xab: case 0xad: case 0xaf:
        case 0xb9: case 0xbb: case 0xbd: case 0xbf:
            size = w ? 8 : 4;
            break;
        case 0x2d: case 0x43: case 0x4d: case 0x4f: case 0xcb: case 0xcd: size = evex ? (w ? 8 : 4) : vl; break;
        case 0x62: case 0x88: case 0x89: return -1; /* vpexpand and vexpand: the elements are not known */
        case 0xf0: case 0xf1: case 0xf2: case 0xf3: case 0xf5: case 0xf6: case 0xf7: size = w ? 8 : 4; break;
        case 0x2e: case 0x2f: case 0x8e: return -1; /* vmaskmovps and pd, vpmaskmovd and q: stores under a vector */
        case 0x63: case 0x8a: case 0x8b: return -1; /* vpcompress and vcompress: stores of the selected elements */
        default:
            /* EVEX F3: vpmovqb and the other narrowing stores */
            if (prefix == 0xf3 && op >= 0x10 && op <= 0x15) return -1;
            if (op >= 0x90 && op <= 0x93) return -1; /* gathers */
            if (op >= 0xa0 && op <= 0xa3) return -1; /* scatters */
            size = vl;
            break;
        }
    } else if (map == 3) {
        a->imm = 1;
        switch (op) {
        case 0x14: size = 1; kind = STALE_STORE; break;
        case 0x15: size = 2; kind = STALE_STORE; break;
        case 0x16: size = w ? 8 : 4; kind = STALE_STORE; break;
        case 0x17: size = 4; kind = STALE_STORE; break;
        case 0x19: case 0x39: size = 16; kind = STALE_STORE; break;
        case 0x1b: case 0x3b: size = 32; kind = STALE_STORE; break;
        case 0x1d: return -1; /* vcvtps2ph: a store of half the vector */
        case 0x18: case 0x38: size = 16; break;
        case 0x1a: case 0x3a: size = 32; break;
        case 0x20: size = 1; break;
        case 0x21: size = 4; break;
        case 0x22: size = w ? 8 : 4; break;
        /* the scalar forms: vroundss and sd (EVEX vrndscaless and sd), and EVEX vgetmantss, vrangess,
           vfixupimmss, vreducess and vfpclassss (and sd) */
        case 0x0a: size = 4; break;
        case 0x0b: size = 8; break;
        case 0x27: case 0x51: case 0x55: case 0x57: case 0x67: size = w ? 8 : 4; break;
        /* the scalar forms of FMA4 (VEX only) */
        case 0x6a: case 0x6e: case 0x7a: case 0x7e: size = evex ? vl : 4; break;
        case 0x6b: case 0x6f: case 0x7b: case 0x7f: size = evex ? vl : 8; break;
        default: size = vl; break;
        }
    } else {
        return -1;
    }
    /* EVEX: a broadcast reads one element; an 8-bit displacement counts in units of the operand (each form above
       gives the exact size of its operand, so the size is the factor) */
    if (b) size = element = w ? 8 : 4;
    if (evex) a->scale = size;
    if (mask && (b || element == 0 || size % element != 0)) {
        /* A broadcast reads its element under any mask bit, and the elements of the other forms are not known: a
           load counts as a read of the whole operand. A store cannot be placed. */
        if (kind == STALE_STORE) return -1;
        mask = 0;
    }
    if (mask) {
        a->mask = mask;
        a->element = element;
    }
    return access(a, (int)kind, size);
}

/* The decoder of both modes. x64 adds the REX, VEX and EVEX prefixes and the forms that differ in 64-bit mode. */
static int decode(const uint8_t *code, StaleAccess *a, int x64) {
    unsigned osize = 4, prefix = 0, i = 0, op;
    a->flat = 1;
    a->rex = a->imm = a->addr32 = a->element = a->mask = 0;
    a->scale = 1;
    for (;; i++) {
        op = code[i];
        if (op == 0x64 || op == 0x65 || (op == 0x67 && !x64)) a->flat = 0;
        if (op == 0x67 && x64) a->addr32 = 1;
        if (op == 0x66) {
            osize = 2;
            if (!prefix) prefix = 0x66;
        } else if (op == 0xf2 || op == 0xf3) {
            prefix = op;
        } else if (op != 0xf0 && op != 0x67 && op != 0x26 && op != 0x2e && op != 0x36 && op != 0x3e &&
                   op != 0x64 && op != 0x65) {
            break;
        }
        if (i == 14) return -1;
    }
    if (x64 && (op == 0xc4 || op == 0xc5 || op == 0x62)) return vex(code, i, a);
    if (x64 && op >= 0x40 && op < 0x50) {
        a->rex = op & 15;
        if (op & 8) osize = 8;
        op = code[++i];
    }
    i++;
    a->form = STALE_AT_MODRM;
    a->at = i;
    /* the ModRM byte, if the opcode has one: read only then (field) */
    const uint8_t *modrm = code + i;
    unsigned imm = osize == 2 ? 2 : 4;
    if (op < 0x40 && (op & 7) < 4) {
        unsigned size = op & 1 ? osize : 1;
        if ((op & 7) >= 2 || (op & 0x38) == 0x38) return access(a, STALE_LOAD, size); /* r, m and cmp */
        return access(a, STALE_MODIFY, size);
    }
    if (op >= 0xd8 && op <= 0xdf) return x87(op, field(modrm), a);
    switch (op) {
    case 0x63: if (x64) return access(a, STALE_LOAD, osize == 2 ? 2 : 4); return -1; /* movsxd */
    case 0x69: a->imm = imm; return access(a, STALE_LOAD, osize);
    case 0x6b: a->imm = 1; return access(a, STALE_LOAD, osize);
    case 0x85: case 0x8b: return access(a, STALE_LOAD, osize);
    case 0x84: case 0x8a: return access(a, STALE_LOAD, 1);
    case 0x80: case 0x82: a->imm = 1; return access(a, field(modrm) == 7 ? STALE_LOAD : STALE_MODIFY, 1);
    case 0x81: case 0x83:
        a->imm = op == 0x81 ? imm : 1;
        return access(a, field(modrm) == 7 ? STALE_LOAD : STALE_MODIFY, osize);
    case 0x86: case 0xd0: case 0xd2: return access(a, STALE_MODIFY, 1);
    case 0xc0: a->imm = 1; return access(a, STALE_MODIFY, 1);
    case 0x87: case 0xd1: case 0xd3: return access(a, STALE_MODIFY, osize);
    case 0xc1: a->imm = 1; return access(a, STALE_MODIFY, osize);
    case 0x88: return access(a, STALE_STORE, 1);
    case 0x89: return access(a, STALE_STORE, osize);
    case 0xa0: return string(a, STALE_LOAD, 1, STALE_AT_MOFFS);
    case 0xa1: return string(a, STALE_LOAD, osize, STALE_AT_MOFFS);
    case 0xa2: return string(a, STALE_STORE, 1, STALE_AT_MOFFS);
    case 0xa3: return string(a, STALE_STORE, osize, STALE_AT_MOFFS);
    case 0x8c: return access(a, STALE_STORE, 2);
    case 0x8e: return access(a, STALE_LOAD, 2);
    case 0x8f: return field(modrm) == 0 ? access(a, STALE_STORE, x64 && osize != 2 ? 8 : osize) : -1;
    case 0xa4: return string(a, STALE_STRING, 1, STALE_AT_BOTH);
    case 0xa5: return string(a, STALE_STRING, osize, STALE_AT_BOTH);
    case 0xa6: return string(a, STALE_LOAD, 1, STALE_AT_BOTH);
    case 0xa7: return string(a, STALE_LOAD, osize, STALE_AT_BOTH);
    case 0xaa: return string(a, STALE_STORE, 1, STALE_AT_EDI);
    case 0xab: return string(a, STALE_STORE, osize, STALE_AT_EDI);
    case 0xac: return string(a, STALE_LOAD, 1, STALE_AT_ESI);
    case 0xad: return string(a, STALE_LOAD, osize, STALE_AT_ESI);
    case 0xae: return string(a, STALE_LOAD, 1, STALE_AT_EDI);
    case 0xaf: return string(a, STALE_LOAD, osize, STALE_AT_EDI);
    case 0xc6: a->imm = 1; return field(modrm) == 0 ? access(a, STALE_STORE, 1) : -1;
    case 0xc7: a->imm = imm; return field(modrm) == 0 ? access(a, STALE_STORE, osize) : -1;
    case 0xf6: case 0xf7: {
        unsigned reg = field(modrm);
        if (reg < 2) a->imm = op == 0xf6 ? 1 : imm;
        return access(a, reg == 2 || reg == 3 ? STALE_MODIFY : STALE_LOAD, op == 0xf6 ? 1 : osize);
    }
    case 0xfe: return field(modrm) < 2 ? access(a, STALE_MODIFY, 1) : -1;
    case 0xff: {
        unsigned reg = field(modrm);
        if (reg < 2) return access(a, STALE_MODIFY, osize);
        /* call, jmp and push: 8 bytes in 64-bit mode */
        return reg == 2 || reg == 4 || reg == 6 ? access(a, STALE_LOAD, x64 && osize != 2 ? 8 : 4) : -1;
    }
    case 0x0f:
        break;
    default:
        return -1;
    }
    op = code[i++];
    a->at = i;
    modrm = code + i;
    if (op == 0x38 || op == 0x3a) {
        unsigned third = code[i];
        a->at = i + 1;
        if (op == 0x3a) a->imm = 1;
        if (x64 && op == 0x38 && (third == 0xf0 || third == 0xf1)) {
            /* movbe, or crc32 (F2) */
            if (prefix == 0xf2) return access(a, STALE_LOAD, third == 0xf0 ? 1 : osize);
            return access(a, third == 0xf0 ? STALE_LOAD : STALE_STORE, osize);
        }
        if (op == 0x3a && third >= 0x14 && third <= 0x17) {
            if (x64 && third == 0x16 && osize == 8) return access(a, STALE_STORE, 8); /* pextrq */
            return access(a, STALE_STORE, third == 0x14 ? 1 : third == 0x15 ? 2 : 4);
        }
        return access(a, STALE_LOAD, prefix == 0x66 ? 16 : 8);
    }
    if (op >= 0x40 && op < 0x50) return access(a, STALE_LOAD, osize);
    if (op >= 0x90 && op < 0xa0) return access(a, STALE_STORE, 1);
    if ((op >= 0x70 && op <= 0x73) || op == 0xc2 || op == 0xc4 || op == 0xc5 || op == 0xc6) a->imm = 1;
    switch (op) {
    case 0xa3: case 0xaf: return access(a, STALE_LOAD, osize);
    case 0xa4: case 0xac: a->imm = 1; return access(a, STALE_MODIFY, osize);
    case 0xab: case 0xb3: case 0xbb: case 0xa5: case 0xad: case 0xb1: case 0xc1:
        return access(a, STALE_MODIFY, osize);
    case 0xb0: case 0xc0: return access(a, STALE_MODIFY, 1);
    case 0xb6: case 0xbe: return access(a, STALE_LOAD, 1);
    case 0xb7: case 0xbf: return access(a, STALE_LOAD, 2);
    case 0xba: {
        unsigned reg = field(modrm);
        a->imm = 1;
        return reg < 4 ? -1 : access(a, reg == 4 ? STALE_LOAD : STALE_MODIFY, osize);
    }
    default:
        break;
    }
    if (x64) {
        /* the 64-bit forms of REX.W */
        if (op == 0xc7 && field(modrm) == 1) return access(a, STALE_MODIFY, osize == 8 ? 16 : 8); /* cmpxchg16b */
        if (op == 0xc3) return access(a, STALE_STORE, osize);                                       /* movnti */
        if (osize == 8 && (op == 0x6e || op == 0x2a)) return access(a, STALE_LOAD, 8);
        if (osize == 8 && op == 0x7e && prefix != 0xf3) return access(a, STALE_STORE, 8);
    }
    return sse(op, prefix, modrm, a);
}

int stale_decode(const uint8_t *code, StaleAccess *a) {
    return decode(code, a, 0);
}

int stale_decode64(const uint8_t *code, StaleAccess *a) {
    return decode(code, a, 1);
}

static uint32_t word(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

int stale_address(const uint8_t *code, const StaleAccess *a, const uint32_t regs[8], uint32_t *address) {
    if (!a->flat) return -1;
    switch (a->form) {
    case STALE_AT_MOFFS: *address = word(code + a->at); return 0;
    case STALE_AT_ESI: case STALE_AT_BOTH: *address = regs[6]; return 0;
    case STALE_AT_EDI: *address = regs[7]; return 0;
    case STALE_AT_MODRM: break;
    default: return -1;
    }
    const uint8_t *p = code + a->at;
    unsigned mod = p[0] >> 6, rm = p[0] & 7;
    uint32_t ea;
    p++;
    if (mod == 3) return -1;
    if (rm == 4) {
        unsigned scale = p[0] >> 6, index = (p[0] >> 3) & 7, base = p[0] & 7;
        p++;
        ea = index == 4 ? 0 : regs[index] << scale;
        if (base == 5 && mod == 0) {
            ea += word(p);
            p += 4;
        } else {
            ea += regs[base];
        }
    } else if (rm == 5 && mod == 0) {
        ea = word(p);
        p += 4;
    } else {
        ea = regs[rm];
    }
    if (mod == 1) ea += (uint32_t)(int32_t)(int8_t)p[0];
    if (mod == 2) ea += word(p);
    *address = ea;
    return 0;
}

/* The x86-64 address: 16 registers, 64-bit arithmetic, RIP-relative forms and the scaled EVEX displacement. */
int stale_address64(const uint8_t *code, const StaleAccess *a, const uint64_t regs[16], uint64_t *address) {
    uint64_t ea;
    if (!a->flat) return -1;
    switch (a->form) {
    case STALE_AT_MOFFS:
        ea = a->addr32 ? word(code + a->at) : word(code + a->at) | (uint64_t)word(code + a->at + 4) << 32;
        break;
    case STALE_AT_ESI: case STALE_AT_BOTH: ea = regs[6]; break;
    case STALE_AT_EDI: ea = regs[7]; break;
    case STALE_AT_MODRM: {
        const uint8_t *p = code + a->at;
        unsigned mod = p[0] >> 6, rm = p[0] & 7, rip = 0;
        p++;
        if (mod == 3) return -1;
        if (rm == 4) {
            unsigned scale = p[0] >> 6, index = ((p[0] >> 3) & 7) | (a->rex & 2) << 2, base = p[0] & 7;
            p++;
            ea = index == 4 ? 0 : regs[index] << scale;
            if (base == 5 && mod == 0) {
                ea += (uint64_t)(int64_t)(int32_t)word(p);
                p += 4;
            } else {
                ea += regs[base | (a->rex & 1) << 3];
            }
        } else if (rm == 5 && mod == 0) {
            ea = (uint64_t)(int64_t)(int32_t)word(p);
            p += 4;
            rip = 1;
        } else {
            ea = regs[rm | (a->rex & 1) << 3];
        }
        if (mod == 1) ea += (uint64_t)((int64_t)(int8_t)p[0] * (int64_t)a->scale), p++;
        if (mod == 2) ea += (uint64_t)(int64_t)(int32_t)word(p), p += 4;
        if (rip) ea += (uint64_t)(uintptr_t)(p + a->imm); /* from the end of the instruction */
        break;
    }
    default:
        return -1;
    }
    *address = a->addr32 ? (uint32_t)ea : ea;
    return 0;
}

static int inside(uint32_t address, uint32_t start, unsigned size) {
    return address - start < size;
}

const StaleStop *stale_fault(Stale *m, const uint8_t *code, const uint32_t regs[8], uint32_t address, int write,
                             StaleAccess *a, uint32_t *at) {
    uint32_t start;
    const StaleStop *s;
    if (stale_decode(code, a) == 0 && stale_address(code, a, regs, &start) == 0) {
        if (a->form == STALE_AT_BOTH) {
            /* movs reads ESI and writes EDI, cmps reads both. With rep, the trap flag stops after each element,
               so [ESI, ESI + size) and [EDI, EDI + size) are the current element in either direction. */
            uint32_t destination = regs[7];
            if (inside(address, start, a->size) || inside(address, destination, a->size)) {
                if ((s = stale_find(m, start, a->size, at)) != NULL) return s;
                if (a->kind == STALE_STRING) {
                    stale_clear(m, destination, a->size);
                    return NULL;
                }
                return stale_find(m, destination, a->size, at);
            }
        } else if (inside(address, start, a->size) && (a->kind != STALE_STORE || write)) {
            /* A store clears exactly what it writes, also when it starts on the page before. */
            if (a->kind != STALE_STORE) return stale_find(m, start, a->size, at);
            stale_clear(m, start, a->size);
            return NULL;
        }
    }
    /* The trap cannot place the access, or the CPU reports a read where the decoder sees a store. */
    a->kind = 0;
    a->size = 16;
    return stale_find(m, address, 16, at);
}

/* The bytes of an access under a mask: the elements whose mask bit is set. */
static const StaleStop *findMasked(const Stale *m, uint32_t start, const StaleAccess *a, uint64_t k, uint32_t *at) {
    const StaleStop *s;
    for (unsigned e = 0; e * a->element < a->size; e++) {
        if ((k >> e & 1) && (s = stale_find(m, start + e * a->element, a->element, at)) != NULL) return s;
    }
    return NULL;
}

static void clearMasked(Stale *m, uint32_t start, const StaleAccess *a, uint64_t k) {
    for (unsigned e = 0; e * a->element < a->size; e++) {
        if (k >> e & 1) stale_clear(m, start + e * a->element, a->element);
    }
}

const StaleStop *stale_fault64(Stale *m, const uint8_t *code, const uint64_t regs[16], const uint64_t masks[8],
                               uint32_t address, int write, StaleAccess *a, uint32_t *at) {
    uint64_t start64, destination64;
    const StaleStop *s;
    if (stale_decode64(code, a) == 0 && stale_address64(code, a, regs, &start64) == 0 && port_inWindow64(start64) &&
        (a->mask == 0 || masks != NULL)) {
        uint32_t start = (uint32_t)start64;
        if (a->form == STALE_AT_BOTH) {
            /* As stale_fault: with rep, the trap flag stops after each element. */
            destination64 = a->addr32 ? (uint32_t)regs[7] : regs[7];
            uint32_t destination = (uint32_t)destination64;
            if (port_inWindow64(destination64) &&
                (inside(address, start, a->size) || inside(address, destination, a->size))) {
                if ((s = stale_find(m, start, a->size, at)) != NULL) return s;
                if (a->kind == STALE_STRING) {
                    stale_clear(m, destination, a->size);
                    return NULL;
                }
                return stale_find(m, destination, a->size, at);
            }
        } else if (inside(address, start, a->size) && (a->kind != STALE_STORE || write)) {
            if (a->mask != 0) {
                /* AVX-512 under a mask register: only the elements of the set bits are read or written */
                if (a->kind != STALE_STORE) return findMasked(m, start, a, masks[a->mask], at);
                clearMasked(m, start, a, masks[a->mask]);
                return NULL;
            }
            if (a->kind != STALE_STORE) return stale_find(m, start, a->size, at);
            stale_clear(m, start, a->size);
            return NULL;
        }
    }
    /* An access that the trap cannot place: at 64 bits one operand can be 64 bytes (a zmm register), so the 64
       bytes from the fault address count as read. */
    a->kind = 0;
    a->size = 64;
    return stale_find(m, address, 64, at);
}

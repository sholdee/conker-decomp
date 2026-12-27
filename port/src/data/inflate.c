/*
 * A C equivalent of the game's hand-written inflate (the .s files of conker/src/init/Boot/Inflate; ADR 0008), written from
 * RFC 1951, docs/formats/containers.md ("rzip") and the original's words. port/tests/test_equivalents.c checks it, and
 * port/tools/equiv/specs/inflate.py compares it with the original.
 *
 * boot_decompress(src, dst, work) unpacks one rzip at src into dst and returns the number of bytes written,
 * or 0 if the stream is bad. As in inflatestream.s, the stream starts 2 bytes after src if the first halfword
 * is 0x1172, else 4 bytes after it (after the size word). The size word is in host order: the ROM converter
 * turns each rzip's size word around (port/src/data/convert.c). After the unpack, the converter of the file's format
 * (found by the ROM offset that src was read from) turns the unpacked bytes into host order.
 *
 * work is the game's work area (gDecompressWork). The game reads what inflate leaves there: the shadow code
 * uses the same memory as its face flags (gShadowFaceFlags, levelmodels.c), and a gather that runs after a
 * decompress and before the next cull reads the code tables. So this decoder builds its code
 * tables in the work area exactly as the original does (huftBuild, from huftbuild.s), and decodes with them.
 * Each table entry is 4 bytes in N64 order: e (the extra bits, or 16 + the bits of a subtable, or 15 for the
 * end of the block, 16 for a literal, 99 for no code), b (the bits of the code) and v (a big-endian halfword:
 * the value, or the index of the subtable). Each table starts with a header entry, of which only v is written:
 * the index of the next table of the same build, or 0. The table count restarts at 0 for each block. With no
 * work area (port_inflate, or a NULL work), the tables go into a private buffer.
 *
 * Fixed blocks use tables of the decoder's own (the original builds them once in its own memory,
 * boot_initInflateFixedTables), so they do not touch the work area. Stored blocks do not either.

 */
#include "port/memory.h"
#include "port/convert.h"
#include "port/inflate.h"
#include "port/rom.h"

#include <string.h>

typedef struct {
    const unsigned char *in;
    unsigned bits; /* $gp: the bit buffer */
    int nbits;     /* $fp */
    unsigned char *out;
    unsigned outLen;
    unsigned char *pool; /* $s6: the table entries */
    unsigned hufts;      /* $f19: the entries used in this block */
    int error;
} Stream;

static const unsigned short kMask[17] = { 0x0000, 0x0001, 0x0003, 0x0007, 0x000F, 0x001F, 0x003F, 0x007F, 0x00FF,
                                          0x01FF, 0x03FF, 0x07FF, 0x0FFF, 0x1FFF, 0x3FFF, 0x7FFF, 0xFFFF };
/* gInflateCopyLengths and gInflateLengthExtraBits, for the codes 257 to 287 */
static const unsigned short kLenBase[31] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                                             35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258, 0, 0 };
static const unsigned char kLenExtra[31] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
                                             3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0, 99, 99 };
/* gInflateCopyDists and gInflateDistExtraBits, for the codes 0 to 29 */
static const unsigned short kDistBase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
                                              257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289,
                                              16385, 24577 };
static const unsigned char kDistExtra[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
                                              7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
/* gInflateCodeLengthOrder */
static const unsigned char kOrder[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };

/* MIPS shifts use the low 5 bits of the amount */
static unsigned shl(unsigned v, int n) { return v << (n & 31); }
static unsigned shr(unsigned v, int n) { return v >> (n & 31); }

static void need(Stream *s, int n) {
    while (s->nbits < n) {
        s->bits |= shl(*s->in++, s->nbits);
        s->nbits += 8;
    }
}

static void drop(Stream *s, int n) {
    s->bits = shr(s->bits, n);
    s->nbits -= n;
}

static unsigned char *entry(const Stream *s, unsigned index) { return s->pool + 4 * (size_t)(index & 0xFFFF); }

static void putEntry(Stream *s, unsigned index, unsigned e, unsigned b, unsigned v) {
    unsigned char *p = entry(s, index);
    p[0] = (unsigned char)e;
    p[1] = (unsigned char)b;
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
}

static void putIndex(unsigned char *p, unsigned v) { /* a halfword in N64 order */
    p[0] = (unsigned char)(v >> 8);
    p[1] = (unsigned char)v;
}

/*
 * boot_huftBuild: the tables of the code whose n lengths are b[]. Symbols below sBase are literals (e 16, or 15
 * from 256); the others take their value from base[] and their extra bits from extra[]. The index of the first
 * table goes to *t (a halfword in N64 order, so that the caller's frame and a header entry are alike), and the
 * bits of the first table to *m, which gives the bits that the caller wants. Returns 1 for an incomplete code
 * that is not a single code of 1 bit, else 0. As in the original, it does not check for too many codes of a
 * length, and a missing code gets an entry with e 99 and the v of the entry before.
 */
static int huftBuild(Stream *s, const unsigned *b, int n, int sBase, const unsigned short *base,
                     const unsigned char *extra, unsigned char *t, int *m) {
    unsigned c[17], x[17], v[288], u[17];
    int i, j, k, g, l, h, w, z, f, y, a, p, xp;
    unsigned q = 0, re = 0, rb = 0, rv = 0, jj;

    if (n == 0) {
        return 1;
    }
    memset(c, 0, sizeof(c));
    for (i = 0; i < n; i++) {
        c[b[i]]++;
    }
    if (c[0] == (unsigned)n) {
        putIndex(t, 0);
        *m = 0;
        return 0;
    }
    l = *m;
    for (j = 1; j < 16 && c[j] == 0; j++) {
    }
    if (c[j] == 0) {
        j = 17;
    }
    k = j;
    if (l < j) {
        l = j;
    }
    for (i = 16; i != 0 && c[i] == 0; i--) {
    }
    g = i;
    if (i < l) {
        l = i;
    }
    *m = l;
    y = (int)shl(1, j);
    while (j < i) {
        y -= (int)c[j];
        j++;
        y = (int)shl((unsigned)y, 1);
    }
    a = (int)c[i];
    c[i] = (unsigned)y;
    y -= a;
    x[1] = 0;
    for (j = 0, xp = 2, p = 1; p < i; p++) {
        j += (int)c[p];
        x[xp++] = (unsigned)j;
    }
    for (i = 0; i < n; i++) {
        if (b[i] != 0) {
            v[x[b[i]]++] = (unsigned)i;
        }
    }
    x[0] = 0;
    i = 0;
    p = 0;
    h = -1;
    w = -l;
    u[0] = 0;
    z = 0;
    for (; k <= g; k++) {
        a = (int)c[k];
        while (a-- != 0) {
            while (k > w + l) { /* a new table */
                h++;
                w += l;
                z = g - w;
                if (l < z) {
                    z = l;
                }
                j = k - w;
                f = (int)shl(1, j);
                if (a + 1 < f) { /* too few codes of length k: try a bigger table */
                    f -= a + 1;
                    xp = k;
                    if (++j < z) {
                        for (;;) {
                            unsigned cc = c[++xp];
                            f = (int)shl((unsigned)f, 1);
                            if (!((int)cc < f)) {
                                break;
                            }
                            j++;
                            f -= (int)cc;
                            if (!(j < z)) {
                                break;
                            }
                        }
                    }
                }
                z = (int)shl(1, j);
                putIndex(t, s->hufts + 1);
                t = entry(s, s->hufts) + 2;
                putIndex(t, 0);
                q = s->hufts + 1;
                u[h] = q;
                if (h != 0) { /* the entry of the table before that points to this one */
                    x[h] = (unsigned)i;
                    rb = (unsigned)l;
                    re = 16 + (unsigned)j;
                    rv = s->hufts + 1;
                    putEntry(s, u[h - 1] + shr((unsigned)i, w - l), re, rb, rv);
                }
                s->hufts += (unsigned)z + 1;
            }
            rb = (unsigned)(k - w);
            if (p >= n) {
                re = 99;
            } else if ((int)v[p] < sBase) {
                rv = v[p];
                re = v[p] < 256 ? 16 : 15;
                p++;
            } else {
                re = extra[v[p] - (unsigned)sBase];
                rv = base[v[p] - (unsigned)sBase];
                p++;
            }
            f = (int)shl(1, k - w);
            for (jj = shr((unsigned)i, w); (int)jj < z; jj += (unsigned)f) {
                putEntry(s, q + jj, re, rb, rv);
            }
            for (jj = shl(1, k - 1); (unsigned)i & jj; jj >>= 1) {
                i ^= (int)jj;
            }
            i ^= (int)jj;
            while (((unsigned)i & (shl(1, w) - 1)) != x[h]) {
                h--;
                w -= l;
            }
        }
    }
    return y != 0 && g != 1;
}

/* One symbol of the table that starts at index tl, with bl bits: returns its entry, past its subtables. */
static const unsigned char *decodeEntry(Stream *s, unsigned tl, int bl) {
    const unsigned char *p;
    unsigned e;
    need(s, bl);
    p = entry(s, tl + (s->bits & kMask[bl]));
    e = p[0];
    while (e > 16) {
        if (e == 99) {
            return p;
        }
        drop(s, p[1]);
        e -= 16;
        need(s, (int)e);
        p = entry(s, (unsigned)(p[2] << 8 | p[3]) + (s->bits & kMask[e]));
        e = p[0];
    }
    drop(s, p[1]);
    return p;
}

/* boot_inflateCodes */
static void codes(Stream *s, unsigned tl, unsigned td, int bl, int bd) {
    for (;;) {
        const unsigned char *p = decodeEntry(s, tl, bl);
        unsigned e = p[0], len, d, i;
        if (e == 99) {
            s->error = 1;
            return;
        }
        if (e == 16) {
            s->out[s->outLen++] = p[3];
            continue;
        }
        if (e == 15) {
            return;
        }
        need(s, (int)e);
        len = (unsigned)(p[2] << 8 | p[3]) + (s->bits & kMask[e]);
        drop(s, (int)e);
        p = decodeEntry(s, td, bd);
        e = p[0];
        if (e == 99) {
            s->error = 1;
            return;
        }
        need(s, (int)e);
        d = (unsigned)(p[2] << 8 | p[3]) + (s->bits & kMask[e]);
        drop(s, (int)e);
        if (d > s->outLen) {
            s->error = 1;
            return;
        }
        for (i = 0; i < len; i++, s->outLen++) {
            s->out[s->outLen] = s->out[s->outLen - d];
        }
    }
}

static void stored(Stream *s) {
    unsigned len, nlen;
    s->in -= s->nbits >> 3; /* the whole bytes that the bit buffer holds; the rest of the current byte is dropped */
    s->bits = 0;
    s->nbits = 0;
    len = s->in[0] | (unsigned)s->in[1] << 8;
    nlen = s->in[2] | (unsigned)s->in[3] << 8;
    if (len != (~nlen & 0xFFFF)) {
        s->error = 1;
        return;
    }
    memcpy(s->out + s->outLen, s->in + 4, len);
    s->in += 4 + len;
    s->outLen += len;
}

static void fixed(Stream *s) {
    unsigned char own[0xC00], tl[2], td[2];
    unsigned lengths[288];
    unsigned char *pool = s->pool;
    unsigned hufts = s->hufts;
    int i, bl = 7, bd = 5;
    for (i = 0; i < 144; i++) lengths[i] = 8;
    for (; i < 256; i++) lengths[i] = 9;
    for (; i < 280; i++) lengths[i] = 7;
    for (; i < 288; i++) lengths[i] = 8;
    s->pool = own;
    s->hufts = 0;
    huftBuild(s, lengths, 288, 257, kLenBase, kLenExtra, tl, &bl);
    for (i = 0; i < 30; i++) lengths[i] = 5;
    huftBuild(s, lengths, 30, 0, kDistBase, kDistExtra, td, &bd);
    codes(s, (unsigned)(tl[0] << 8 | tl[1]), (unsigned)(td[0] << 8 | td[1]), bl, bd);
    s->pool = pool;
    s->hufts = hufts;
}

static void dynamic(Stream *s) {
    unsigned lengths[316];
    unsigned char tl[2], td[2];
    int nlen, ndist, ncode, i, bl = 7, bd, last = 0;
    need(s, 14);
    nlen = (int)(s->bits & 0x1F) + 257;
    ndist = (int)(s->bits >> 5 & 0x1F) + 1;
    ncode = (int)(s->bits >> 10 & 0xF) + 4;
    drop(s, 14);
    if (nlen > 286 || ndist > 30) {
        s->error = 1;
        return;
    }
    for (i = 0; i < ncode; i++) {
        need(s, 3);
        lengths[kOrder[i]] = s->bits & 7;
        drop(s, 3);
    }
    for (; i < 19; i++) {
        lengths[kOrder[i]] = 0;
    }
    huftBuild(s, lengths, 19, 19, NULL, NULL, tl, &bl); /* the original does not test this result */
    for (i = 0; i < nlen + ndist;) {
        unsigned tli = (unsigned)(tl[0] << 8 | tl[1]);
        const unsigned char *p;
        unsigned sym, rep;
        need(s, bl);
        p = entry(s, tli + (s->bits & kMask[bl]));
        drop(s, p[1]);
        sym = (unsigned)(p[2] << 8 | p[3]);
        if (sym < 16) {
            lengths[i++] = sym;
            last = (int)sym;
            continue;
        }
        if (sym == 16) {
            need(s, 2);
            rep = 3 + (s->bits & 3);
            drop(s, 2);
        } else {
            if (sym == 17) {
                need(s, 3);
                rep = 3 + (s->bits & 7);
                drop(s, 3);
            } else {
                need(s, 7);
                rep = 11 + (s->bits & 0x7F);
                drop(s, 7);
            }
            last = 0;
        }
        if ((unsigned)i + rep > (unsigned)(nlen + ndist)) {
            s->error = 1;
            return;
        }
        while (rep-- > 0) {
            lengths[i++] = (unsigned)last;
        }
    }
    bl = 9;
    if (huftBuild(s, lengths, nlen, 257, kLenBase, kLenExtra, tl, &bl)) {
        s->error = 1;
        return;
    }
    bd = 6;
    if (huftBuild(s, lengths + nlen, ndist, 0, kDistBase, kDistExtra, td, &bd)) {
        s->error = 1;
        return;
    }
    codes(s, (unsigned)(tl[0] << 8 | tl[1]), (unsigned)(td[0] << 8 | td[1]), bl, bd);
}

static unsigned inflate(const void *stream, void *dst, void *work) {
    static unsigned char own[0x4000]; /* the tables when there is no work area */
    Stream s;
    int last;
    memset(&s, 0, sizeof(s));
    s.in = stream;
    s.out = dst;
    s.pool = work != NULL ? work : own;
    do {
        unsigned type;
        s.hufts = 0; /* boot_inflate: each block starts its tables at the start of the work area */
        need(&s, 3);
        last = (int)(s.bits & 1);
        type = s.bits >> 1 & 3;
        drop(&s, 3);
        if (type == 0) {
            stored(&s);
        } else if (type == 1) {
            fixed(&s);
        } else if (type == 2) {
            dynamic(&s);
        } else {
            s.error = 1;
        }
    } while (!last && !s.error);
    return s.error ? 0 : s.outLen;
}

unsigned port_inflate(const void *stream, void *dst) {
    return inflate(stream, dst, NULL);
}

int boot_decompress(void *src, void *dst, void *work) {
    unsigned first, n;
#if PORT_H || PORT_64BIT
    /* The game calls this through a declaration with no prototype, so in a 64-bit build the 3 addresses come as 32-bit
       words with an undefined top half, without PORT_H (port/memory.h). So all 3 buffers must be in
       the window (below 4 GB when PORT_H is 0): a caller with a buffer outside it, such as a stack buffer, faults. */
    src = port_hostPtr((uint32_t)(uintptr_t)src);
    dst = port_hostPtr((uint32_t)(uintptr_t)dst);
    work = port_hostPtr((uint32_t)(uintptr_t)work);
#endif
    memcpy(&first, src, 4);
    n = inflate((const unsigned char *)src + ((first >> 16) == 0x1172 ? 2 : 4), dst, work);
    if (n != 0) {
        port_convertUnpacked(port_romSourceOf(src), dst, n);
    }
    return (int)n;
}

void boot_initInflateFixedTables(void) {
}

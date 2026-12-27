#include "audiomp3.h"

#include <stdint.h>
#include <string.h>

static unsigned half(const unsigned char *p) {
    return (unsigned)p[0] * 256 + p[1];
}

static int signedHalf(const unsigned char *p) {
    unsigned v = half(p);
    return (int)(v ^ 0x8000) - 0x8000;
}

static void put(unsigned char *p, int value) {
    p[0] = (unsigned)value >> 8;
    p[1] = (unsigned char)value;
}

static int sat(int value) {
    return value > 32767 ? 32767 : value < -32768 ? -32768 : value;
}

static int add(int a, int b) { return sat(a + b); }
static int sub(int a, int b) { return sat(a - b); }

/* Signed sample times unsigned fraction. The cosine butterflies truncate
 * before doubling. Moving that doubling into the product changes odd samples. */
static int fraction(int a, unsigned b) {
    return (int)((int64_t)a * b >> 16);
}

static int scale(int a, const unsigned char *gain) {
    return sat(a * signedHalf(gain) + fraction(a, half(gain + 2)));
}

/* The three successive butterfly widths are 8, 4 and 2. Each difference
 * has its own cosine factor, shared between groups within a stage. */
static void butterflies(int x[16], const unsigned char *d) {
    static const unsigned char factor8[] = {0x10,0x14,0x1c,0x18,0x2a,0x26,0x1e,0x22};
    static const unsigned char factor4[] = {0x12,0x1a,0x28,0x20};
    static const unsigned char factor2[] = {0x16,0x24};
    const unsigned char *factors[] = {factor8, factor4, factor2};
    for (int stage = 0; stage < 3; stage++) {
        int width = 8 >> stage;
        for (int base = 0; base < 16; base += 2 * width) {
            for (int i = 0; i < width; i++) {
                int a = x[base+i], b = x[base+i+width];
                x[base+i] = add(a, b);
                x[base+i+width] = fraction(sub(a, b), half(d + factors[stage][i]));
            }
        }
    }
}

/* Synthesis history is two banks of 17 rows. Successive time slots swap
 * banks and step back one halfword within every 16-halfword row. */
static void evenRows(const int x[16], unsigned char *a, unsigned char *b, const unsigned char *d) {
    int f0 = add(x[0], x[1]), f1 = fraction(sub(x[0], x[1]), half(d+0x50));
    int f2 = sub(0, add(x[2], x[3])), f3 = scale(sub(x[2], x[3]), d+0x54);
    put(a, f1);
    put(b+0x200, sub(0, f0));
    put(b, sub(0, f1));
    put(b+0x100, f2);
    put(a+0x100, add(f3, f2));

    int f4 = sub(0, add(x[4], x[5])), f5 = scale(sub(x[4], x[5]), d+0x54);
    int f6 = add(x[6], x[7]), f7 = scale(sub(x[6], x[7]), d+0x58);
    put(b+0x180, f4);
    f5 = sub(f5, f4);
    f4 = sub(0, f4);
    f6 = add(f6, f6);
    put(a+0x180, sub(f7, f5));
    put(b+0x80, sub(f4, f6));
    put(a+0x80, sub(f5, f6));

    int f8 = add(x[8], x[9]), f9 = scale(sub(x[8], x[9]), d+0x54);
    int f10 = add(x[10], x[11]), f11 = scale(sub(x[10], x[11]), d+0x58);
    int f12 = add(x[12], x[13]), f13 = scale(sub(x[12], x[13]), d+0x58);
    int f14 = add(x[14], x[15]), f15 = scale(sub(x[14], x[15]), d+0x5c);
    f2 = add(f8, f9);
    f11 = add(f11, f2);
    f10 = add(f10, f10);
    f13 = sub(f13, f2);
    f12 = add(f12, f12);
    f3 = add(f8, f10);
    f14 = add(f14, f14);
    f13 = add(f13, f12);
    f14 = add(f14, f14);
    f15 = sub(f15, f11);
    f14 = sub(0, sub(f14, f3));
    put(a+0x40, add(f9, f14));
    put(a+0xc0, sub(f13, f10));
    put(a+0x140, sub(sub(f11, f2), f13));
    put(a+0x1c0, f15);
    f12 = sub(f8, f12);
    put(b+0x140, f12);
    put(b+0x1c0, sub(0, f8));
    put(b+0x40, f14);
    put(b+0xc0, sub(sub(0, f10), f12));
}

static void oddRows(const int x[16], unsigned char *a, unsigned char *b, const unsigned char *d) {
    int f0 = sat((int)(((int64_t)x[0] + x[1]) * half(d+0x2c) >> 16));
    int f1 = sat((int)(((int64_t)x[0]*half(d+0x50) + 2*(int64_t)x[1]*signedHalf(d+0x52)) >> 16));
    int f2 = sub(0, add(x[2], x[3])), f3 = scale(sub(x[2], x[3]), d+0x54);
    int f4 = add(add(x[4], x[5]), f0), f5 = add(scale(sub(x[4], x[5]), d+0x54), f1);
    int f6 = add(x[6], x[7]);
    f6 = sub(add(add(f6, f6), f0), f2);
    int f7 = add(add(add(scale(sub(x[6], x[7]), d+0x58), f0), f1), f3);
    put(b+0x1e0, sub(0, f0));
    f0 = sub(0, sub(0, f0));

    int f8 = add(x[8], x[9]), f9 = scale(sub(x[8], x[9]), d+0x54);
    int f10 = add(x[10], x[11]), f11 = scale(sub(x[10], x[11]), d+0x58);
    int f12 = add(x[12], x[13]), f13 = scale(sub(x[12], x[13]), d+0x58);
    int f14 = add(x[14], x[15]), f15 = scale(sub(x[14], x[15]), d+0x5c);
    f10 = add(add(f10, f10), f8);
    f11 = add(add(f11, f8), f9);
    f12 = sub(f4, add(f12, f12));
    put(b+0x120, f12);
    f13 = sub(sub(f13, f12), f5);
    f14 = add(f14, f14);
    f14 = sub(f6, add(f14, f14));
    put(b+0x20, f14);
    put(a+0x20, add(f14, f1));
    put(a+0x1e0, sub(f15, f7));
    f9 = add(f9, f10);
    f1 = sub(f9, add(f1, f6));
    put(b+0x60, sub(f10, f6));
    put(b+0xa0, sub(f4, add(f10, f2)));
    put(b+0xe0, sub(f2, f12));
    f5 = add(f4, f5);
    put(b+0x160, sub(f8, f4));
    put(b+0x1a0, sub(f0, f8));
    put(a+0x1a0, sub(f7, f11));
    put(a+0x60, f1);
    put(a+0x160, sub(sub(f11, f3), f5));
    put(a+0x120, sub(f3, f13));
    put(a+0xe0, add(f13, f2));
    put(a+0xa0, sub(sub(f5, f2), f9));
}

static void updateHistory(unsigned char *d, unsigned char *a, unsigned char *b, const unsigned char *input) {
    static const unsigned char order[] = {0,1,3,2,7,6,4,5,15,14,12,13,8,9,11,10};
    int even[16], odd[16];
    for (int i = 0; i < 16; i++) {
        int band = order[i];
        int left = signedHalf(input + 2*band), right = signedHalf(input + 2*(31-band));
        even[i] = add(left, right);
        int diff = fraction(sub(left, right), half(d + 0x30 + 2*band));
        odd[i] = band <= 10 ? add(diff, diff) : diff;
    }
    butterflies(even, d);
    evenRows(even, a, b, d);
    butterflies(odd, d);
    oddRows(odd, a, b, d);
}

static int windowProduct(const unsigned char *row, const unsigned char *window, int i) {
    return sat((signedHalf(row+2*i) * signedHalf(window+2*i) + 0x4000) >> 15);
}

/* Fold 16 taps. The console rounds each product and saturates each pairwise
 * addition. Even at the same precision, a single sum can clip differently. */
static int windowSum(const unsigned char *row, const unsigned char *window, int reverse) {
    int sums[2];
    for (int lane = 0; lane < 2; lane++) {
        int parts[2];
        for (int v = 0; v < 2; v++) {
            int i = 8*v + 4*lane;
            int evens = add(windowProduct(row,window,i), windowProduct(row,window,i+2));
            int odds = add(windowProduct(row,window,i+1), windowProduct(row,window,i+3));
            parts[v] = reverse ? sub(evens, odds) : add(evens, odds);
        }
        sums[lane] = add(parts[0], parts[1]);
    }
    return add(sums[0], sums[1]);
}

static int centerSample(const unsigned char *row, const unsigned char *window, int parity) {
    int sums[2];
    for (int lane = 0; lane < 2; lane++) {
        int i = 4*lane + parity;
        sums[lane] = add(add(windowProduct(row,window,i), windowProduct(row,window,i+2)),
                         add(windowProduct(row,window,i+8), windowProduct(row,window,i+10)));
    }
    return add(sums[0], sums[1]);
}

static void synthesizeSlot(unsigned char *d, int bank, int rotation, int slot) {
    const unsigned char *gain = d + 0xce8;
    unsigned char *a = d + 0x8a0 + 0x220*bank;
    unsigned char *b = d + 0x8a0 + 0x220*(1-bank);
    unsigned char *out = d + 0xe70 + 0x40*slot;
    updateHistory(d, a+rotation, b+rotation, d + 0xcf0 + 0x40*slot);
    const unsigned char *window = d + 0x80 - rotation;
    for (int i = 0; i < 16; i++) {
        put(out+2*i, scale(windowSum(a+0x20*i, window+0x40*i, 0), gain));
    }
    int odd = (rotation & 2) == 0;
    put(out+32, scale(centerSample(a+0x200, window+0x400, odd), gain));
    window = d + 0x4be - rotation;
    const unsigned char *backGain = odd ? gain : gain+4;
    for (int i = 0; i < 16; i++) {
        put(out+34+2*i, scale(windowSum(a+0x20*(15-i), window+0x40*i, 1), backGain));
    }
}

void port_audioMp3Block(unsigned char dmem[4096], const unsigned char ucodeData[0xb50],
                        unsigned char state[0x440], unsigned char block[0x488],
                        unsigned rotation) {
    unsigned char commandCache[0x140];
    memcpy(commandCache, dmem+0x2c0, sizeof(commandCache));
    memcpy(dmem+0x8a0, state, 0x440);
    memcpy(dmem+0x10, ucodeData+0x2c0, 0x890);
    /* Stage each group before PCM overwrites the preceding input/header. */
    for (int group = 0; group < 3; group++) {
        int start = group == 0 ? 0 : 8 + group*0x180;
        int end = 8 + (group+1)*0x180;
        for (int i = start; i < end; i += 2) {
            uint16_t word;
            memcpy(&word, block+i, sizeof(word));
            put(dmem + 0xce8 + i - group*0x180, word);
        }
        for (int slot = 0; slot < 6; slot++) {
            synthesizeSlot(dmem, slot & 1, rotation & 30, slot);
            rotation -= 2;
        }
        memcpy(block+group*0x180, dmem+0xe70, 0x180);
    }
    memcpy(state, dmem+0x8a0, 0x440);
    memcpy(dmem+0xff0, dmem+0xce8, 4);
    memcpy(dmem+0x10, ucodeData+0x10, 0x2b0);
    memcpy(dmem+0x2c0, commandCache, sizeof(commandCache));
}

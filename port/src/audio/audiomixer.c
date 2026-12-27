/* Conker's n_audio command fields come from n_abi.h and abi.h. Buffer sizes
   and transfers follow the US microcode handlers (docs/formats/audio-engine.md).
   Addresses in commands are relative to the sample workspace in DMEM. */
#include "port/audiomixer.h"
#include <stdint.h>
#include <string.h>

enum { BASE = 0x500, END = 0xfa0, MONO_BYTES = 0x170, LEFT = 0x9e0, RIGHT = 0xb50 };

static int fits(unsigned start, unsigned count, unsigned end) {
    return start <= end && count <= end - start;
}

static int half(const unsigned char *p) {
    return (int16_t)((unsigned)p[0] << 8 | p[1]);
}

static void putHalf(unsigned char *p, int value) {
    p[0] = (uint16_t)value >> 8;
    p[1] = (unsigned char)value;
}

static int saturate(int value) {
    return value < -32768 ? -32768 : value > 32767 ? 32767 : value;
}

static int fractionProduct(int a, int b) {
    return saturate((a * b + 0x4000) >> 15);
}

/* The voice and stream filter keeps the previous two input and output
   samples. The original performs a rounded fractional multiply at each tap
   and saturates its intermediate adds, including the doubled feedback. */
static enum AudioResult voicePole(struct PortAudioMixer *mixer, unsigned char *ram, unsigned ramSize,
                                  unsigned w0, unsigned w1) {
    unsigned char *dmem = mixer->dmem;
    unsigned bus = BASE + (w0 & 0xffff), state = (w1 & 0xffffff) & ~7u;
    int a = half(dmem + 0x400), b = half(dmem + 0x402);
    int c = half(dmem + 0x410), d = half(dmem + 0x412);
    int x0 = 0, x1 = 0, y0 = 0, y1 = 0;
    if ((bus & 15) || !fits(bus, MONO_BYTES, END) || !fits(state, 8, ramSize)) return AUDIO_RANGE;
    if (!b) return AUDIO_FILTER_MODE;
    if (!(w0 & 0x10000)) {
        x0 = half(ram + state);
        x1 = half(ram + state + 2);
        y0 = half(ram + state + 4);
        y1 = half(ram + state + 6);
    }
    for (unsigned i = 0; i < MONO_BYTES; i += 2) {
        int x = half(dmem + bus + i);
        int feed = saturate(fractionProduct(x, a) + fractionProduct(x1, b));
        feed = saturate(feed + fractionProduct(x0, a));
        int y = saturate(feed + saturate(2 * fractionProduct(y0, d)));
        y = saturate(y + saturate(2 * fractionProduct(y1, c)));
        putHalf(dmem + bus + i, y);
        x0 = x1;
        x1 = x;
        y0 = y1;
        y1 = y;
    }
    putHalf(ram + state, x0);
    putHalf(ram + state + 2, x1);
    putHalf(ram + state + 4, y0);
    putHalf(ram + state + 6, y1);
    memcpy(dmem + END, ram + state, 8);
    for (unsigned i = 0; i < 16; i += 2) {
        putHalf(mixer->filterHistory + i, fractionProduct(half(dmem + bus + MONO_BYTES + i), a));
    }
    return AUDIO_OK;
}

/* Handler 0x1934, the reverb form. Each group combines the last output
   sample, the earlier inputs in that group, and the current input. */
static enum AudioResult reverbPole(struct PortAudioMixer *mixer, unsigned char *ram, unsigned ramSize,
                                   unsigned w0, unsigned w1) {
    unsigned char *dmem = mixer->dmem;
    unsigned bus = w1 >> 24 ? BASE + MONO_BYTES : BASE;
    unsigned state = (w1 & 0xffffff) & ~7u;
    int coef[8], scaled[8], gain = (int16_t)w0;
    if (!fits(state, 8, ramSize)) return AUDIO_RANGE;
    if (half(dmem + 0x400) || half(dmem + 0x402)) return voicePole(mixer, ram, ramSize, w0, w1);
    for (unsigned j = 0; j < 8; j++) {
        coef[j] = half(dmem + 0x410 + 2*j);
        scaled[j] = (coef[j] * (int)(uint16_t)(w0 << 2)) >> 16;
        putHalf(dmem + 0x410 + 2*j, scaled[j]);
    }
    if ((w0 << 2) & 0x10000) memset(mixer->filterHistory, 0, 16);
    else memcpy(mixer->filterHistory + 8, ram + state, 8);
    /* The handler stores its previous vector in the preceding 16 bytes,
       including before the selected bus on the first iteration. */
    memcpy(dmem + bus - 16, mixer->filterHistory, 16);
    for (unsigned i = 0; i < MONO_BYTES; i += 16) {
        int previous = half(mixer->filterHistory + 14);
        unsigned char *input = dmem + bus + i;
        for (unsigned j = 0; j < 8; j++) {
            int64_t sum = (int64_t)coef[j] * previous + (int64_t)half(input + 2*j) * gain;
            for (unsigned k = 0; k < j; k++) sum += (int64_t)scaled[j-1-k] * half(input + 2*k);
            putHalf(mixer->filterHistory + 2*j, saturate((int)(sum >> 14)));
        }
        memcpy(input, mixer->filterHistory, 16);
    }
    memcpy(ram + state, mixer->filterHistory + 8, 8);
    return AUDIO_OK;
}

/* The four-tap table has 64 fractional phases at DMEM 0xc0. The
   microcode rounds each product and saturates each pairwise vector add. */
static enum AudioResult resample(struct PortAudioMixer *mixer, unsigned char *ram, unsigned ramSize,
                                 unsigned w0, unsigned w1) {
    unsigned char *dmem = mixer->dmem;
    unsigned state = (w0 & 0xffffff) & ~7u;
    unsigned input = BASE + ((w1 >> 2) & 0xfff) - 8;
    unsigned output = (w1 & 3) ? BASE + MONO_BYTES : BASE;
    unsigned pitch = ((w1 >> 14) & 0xffff) * 2;
    unsigned phase;
    int init = (w1 >> 30) != 0;
    if (!fits(state, 16, ramSize)) return AUDIO_RANGE;
    phase = init ? 0 : (uint16_t)half(ram + state + 8);
    if (!fits(input, 8 + 2 * ((phase + (MONO_BYTES/2)*pitch) >> 16), END)) return AUDIO_RANGE;
    if (init) memset(dmem + input, 0, 8);
    else {
        memcpy(dmem + END, ram + state, 16);
        memcpy(dmem + input, ram + state, 8);
    }
    for (unsigned i = 0; i < MONO_BYTES; i += 16) {
        unsigned char result[16];
        for (unsigned j = 0; j < 16; j += 2) {
            unsigned taps = 0xc0 + 8 * (phase >> 10);
            int product[4];
            for (unsigned k = 0; k < 4; k++) {
                int value = half(dmem + input + k*2) * half(dmem + taps + k*2);
                product[k] = saturate((value + 0x4000) >> 15);
            }
            int sample = saturate(product[0] + product[1]) + saturate(product[2] + product[3]);
            putHalf(result + j, saturate(sample));
            phase += pitch;
            input += 2 * (phase >> 16);
            phase &= 0xffff;
        }
        memcpy(dmem + output + i, result, 16);
    }
    memcpy(dmem + END, dmem + input, 8);
    putHalf(dmem + END + 8, phase);
    memcpy(ram + state, dmem + END, 16);
    memcpy(mixer->filterHistory, dmem + 0x60, 16);
    return AUDIO_OK;
}

/* Each nine-byte frame supplies two eight-sample predictions. The codebook
   stores two rows per predictor. Earlier residuals in this group use the
   second row, while the previous two decoded samples use both rows. */
static enum AudioResult decodeAdpcm(struct PortAudioMixer *mixer, unsigned char *ram, unsigned ramSize,
                                    unsigned w0, unsigned w1) {
    unsigned char *dmem = mixer->dmem;
    unsigned state = (w0 & 0xffffff) & ~7u;
    unsigned output = BASE + (w1 & 0xfff);
    unsigned input = BASE + ((w1 >> 12) & 15);
    unsigned frames = (((w1 >> 16) & 0xfff) + 31) / 32;
    unsigned flags = w1 >> 28;
    unsigned history = flags & 2 ? ((unsigned)dmem[0xffd] << 16 | (unsigned)dmem[0xffe] << 8 |
                                   dmem[0xfff]) & ~7u : state;
    if ((output & 15) || !fits(output, 32 + frames * 32, END) ||
        !fits(state, 32, ramSize) || (!(flags & 1) && !fits(history, 32, ramSize))) return AUDIO_RANGE;
    if (frames && input < output + 32 + frames * 32 && output < input + frames * 9) return AUDIO_RANGE;
    if (flags & 1) memset(dmem + output, 0, 32);
    else memcpy(dmem + output, ram + history, 32);
    output += 32;
    /* The book is at 0x400 + 32 * the predictor index, for each index 0 to 15. The microcode masks the header with
       0xf, shifts it by 5 and adds 0x400 with no bound (US text, IMEM 0x1500 to 0x150c for the first frame, 0x159c,
       0x15a8 and 0x15b0 for the next). Nothing bounds these DMEM loads or makes them fault (cxd4 su.c: LBU, line
       461; LQV, line 1333; LRV, line 1407). So indexes 8 to 15 read DMEM 0x500 to 0x5ff, the sample buffers (Barn
       to Cog Land audio task 123,101 decodes a frame with index 15 after a one-predictor book), and such a book
       can lie in this command's own history or output.
       The microcode loads the first book after the history is in DMEM (0x1534 to 0x1570). It loads each later
       book into registers before it stores the frame before it: LRV at 0x1618 to 0x1670 and LQV at 0x1674 and
       0x167c, then SQV at 0x1688 and 0x1694. Both groups of a frame use those registers. So a book of frame f in
       the output of frame f - 1, frame f or a later frame gives the bytes from before this command, and a book in
       the history or in the output of frame f - 2 or earlier gives the stored samples. Here each book is copied
       at the same points. A read of DMEM at each product would differ for two reasons: the book of frame f would
       see frame f - 1 stored, and the second group of frame f would see the first group stored. */
    unsigned char book[32], result[32];
    unsigned header = dmem[input];
    memcpy(book, dmem + 0x400 + 32 * (header & 15), 32);
    for (unsigned frame = 0; frame < frames; frame++) {
        unsigned scale = header >> 4;
        input++;
        if (scale > 12) scale = 12;
        for (unsigned group = 0; group < 2; group++) {
            const unsigned char *previous = group ? result + 16 : dmem + output;
            int prev0 = half(previous - 4), prev1 = half(previous - 2);
            int residual[8];
            for (unsigned j = 0; j < 8; j++) {
                unsigned byte = dmem[input + j/2];
                int nibble = (j & 1) ? byte & 15 : byte >> 4;
                residual[j] = (nibble >= 8 ? nibble - 16 : nibble) * (1 << scale);
                int64_t sum = (int64_t)residual[j] * 2048 +
                              (int64_t)prev0 * half(book + 2*j) +
                              (int64_t)prev1 * half(book + 16 + 2*j);
                for (unsigned k = 0; k < j; k++) sum += (int64_t)residual[k] * half(book + 16 + 2*(j-1-k));
                /* A book in the sample buffers can make the sum pass 2^31. The microcode adds each product
                   shifted left by 16 into the 48-bit accumulator, so the sum wraps at 32 bits (cxd4
                   vu/multiply.c, VMADH at line 707, changes only the middle and high slices VACC_M and VACC_H).
                   The readout (IMEM 0x15e8 to 0x1608, and 0x165c to 0x1680 for the second group) takes the high
                   and middle slices with VSAR, then multiplies them by v31[1] with VMUDN and VMADH. v31[1] is
                   0x20 (LQV at 0x140c loads v31 from DMEM 0x60; measured in the ROM's DMEM data image, which is
                   not committed). So VMADH's clamp of accumulator bits 47 to 16 is the wrapped sum shifted right
                   by 11 and saturated. */
                putHalf(result + 16*group + 2*j, saturate((int32_t)(uint32_t)sum >> 11));
                if (group == 0) putHalf(mixer->filterHistory + 2*j, residual[j]);
            }
            input += 4;
        }
        if (frame + 1 < frames) {
            header = dmem[input];
            memcpy(book, dmem + 0x400 + 32 * (header & 15), 32);
        }
        memcpy(dmem + output, result, 32);
        output += 32;
    }
    memcpy(ram + state, dmem + output - 32, 32);
    return AUDIO_OK;
}

static void setVolume(unsigned char *dmem, unsigned w0, unsigned w1) {
    unsigned flags = w0 >> 16;
    if (flags & 4) {
        if (flags & 2) {
            putHalf(dmem + 0xff0, w0);
            putHalf(dmem + 0xfec, w1 >> 16);
            putHalf(dmem + 0xfee, w1);
        }
        putHalf(dmem + 0xfe6, w0);
        putHalf(dmem + 0xfe8, w1 >> 16);
        putHalf(dmem + 0xfea, w1);
    }
    putHalf(dmem + 0xfe0, w0);
    putHalf(dmem + 0xfe2, w1 >> 16);
    putHalf(dmem + 0xfe4, w1);
}

static enum AudioResult envelope(struct PortAudioMixer *mixer, unsigned char *ram, unsigned ramSize,
                                 unsigned w0, unsigned w1) {
    unsigned char *dmem = mixer->dmem;
    unsigned state = (w1 & 0xffffff) & ~7u;
    int init = (w0 >> 16) & 1;
    if (!fits(state, 80, ramSize)) return AUDIO_RANGE;
    if (!init) memcpy(dmem + END, ram + state, 80);
    memcpy(mixer->filterHistory, dmem + 0x90, 16);
    for (unsigned side = 0; side < 2; side++) {
        unsigned params = 0xfe0 + 6*side;
        int target = half(dmem + params), rate = half(dmem + params + 2);
        unsigned rateFrac = (uint16_t)half(dmem + params + 4);
        int initial = side ? (int16_t)w0 : half(dmem + 0xff0);
        int dry = half(dmem + 0xfec), wet = half(dmem + 0xfee);
        int amount = side ? wet : dry;
        int polarity = amount & 1 ? -32768 : 32767;
        for (unsigned lane = 0; lane < 8; lane++) {
            unsigned pos = END + 32*side + 2*lane;
            int current = half(dmem + pos);
            unsigned fraction = (uint16_t)half(dmem + pos + 16);
            if (init) {
                unsigned phase = (uint16_t)half(dmem + 0x90 + 2*lane);
                int64_t value = (int64_t)initial * 65536 + (int64_t)phase * rate + ((phase * rateFrac) >> 16);
                current = saturate((int)(value >> 16));
                fraction = value < INT32_MIN ? 0 : value > INT32_MAX ? 65535 : (uint16_t)value;
            }
            for (unsigned i = lane; i < MONO_BYTES/2; i += 8) {
                if (!init || i >= 8) {
                    fraction += rateFrac;
                    current = saturate(current + rate + (int)(fraction >> 16));
                    fraction &= 65535;
                }
                if (rate < 0 ? current < target : current > target) current = target;
                int sign = i < 8 ? fractionProduct(amount & 2 ? half(dmem + 0xa0 + lane*2) : 32767,
                                                   polarity) : polarity;
                int sample = fractionProduct(half(dmem + BASE + 2*i), sign);
                unsigned main = LEFT + side * MONO_BYTES + 2*i;
                for (unsigned bus = 0; bus < 2; bus++) {
                    unsigned dst = main + bus * (2*MONO_BYTES);
                    int gain = fractionProduct(current, bus ? wet : dry);
                    int64_t sum = (int64_t)half(dmem + dst)*32767 + (int64_t)sample*gain + 0x4000;
                    putHalf(dmem + dst, saturate((int)(sum >> 15)));
                }
            }
            putHalf(dmem + pos, current);
            putHalf(dmem + pos + 16, (int)fraction);
        }
    }
    memcpy(ram + state, dmem + END, 80);
    return AUDIO_OK;
}

enum AudioResult port_audioCommand(struct PortAudioMixer *mixer, unsigned char *ram, unsigned ramSize,
                                   unsigned w0, unsigned w1, unsigned nextOpcode) {
    unsigned char *dmem = mixer->dmem;
    unsigned opcode = w0 >> 24;
    unsigned from, to, count, i;
    switch (opcode) {
    case 0: /* Rare's gain adjustment for the number of active filtered voices. */
        to = BASE + (w0 & 0xffffff);
        if (!fits(to, MONO_BYTES, END)) return AUDIO_RANGE;
        if (to & 15) return AUDIO_MIX_ALIGNMENT;
        for (i = 0; i < MONO_BYTES; i += 2) {
            int sample = saturate(half(dmem + to + i) * (int16_t)w1);
            putHalf(dmem + to + i, (sample * (int)(w1 >> 16)) >> 16);
        }
        break;
    case 1:
        return decodeAdpcm(mixer, ram, ramSize, w0, w1);
    case 3:
        return envelope(mixer, ram, ramSize, w0, w1);
    case 9:
        setVolume(dmem, w0, w1);
        break;
    case 15: /* A_SETLOOP stores the physical history address for A_ADPCM. */
        dmem[0xffc] = 0;
        dmem[0xffd] = w1 >> 16;
        dmem[0xffe] = w1 >> 8;
        dmem[0xfff] = w1;
        break;
    case 2: /* A_CLEARBUFF writes two eight-byte vectors per iteration, even for count zero. */
    case 10: /* A_DMEMMOVE reads a whole 16-byte group before writing it. */
        from = BASE + (w0 & 0xffffff);
        to = opcode == 10 ? BASE + (w1 >> 16) : from;
        count = ((w1 & 0xffff) + 15) & ~15u;
        if (!count) count = 16;
        if (!fits(from, count, END) || !fits(to, count, END)) return AUDIO_RANGE;
        if (opcode == 2) {
            memset(dmem + to, 0, count);
        } else {
            for (i = 0; i < count; i += 16) memmove(dmem + to + i, dmem + from + i, 16);
        }
        break;
    case 4: /* A_LOADBUFF */
    case 6: /* A_SAVEBUFF */
    case 11: /* A_LOADADPCM: coefficient DMA to 0x400 */
        from = (w1 & 0xffffff) & ~7u;
        count = opcode == 11 ? w0 & 0xffff : (w0 >> 12) & 0xfff;
        if (!count) return opcode == 11 ? AUDIO_RANGE : AUDIO_OK;
        /* The command's count bit 0 reaches SP_MEM_ADDR bit 12. Such a
           transfer would select instruction memory instead of sample DMEM. */
        if (opcode != 11 && (count & 1)) return AUDIO_RANGE;
        count = (count + 7) & ~7u;
        to = opcode == 11 ? 0x400 : (BASE + (w0 & 0xfff)) & ~7u;
        if (!fits(from, count, ramSize) || !fits(to, count, opcode == 11 ? BASE : END)) return AUDIO_RANGE;
        if (opcode == 6) {
            memcpy(ram + from, dmem + to, count);
        } else if (opcode == 11 && nextOpcode == 14) {
            /* Each CPU-built filter table is emitted directly before A_POLEF
               (n_reverb, n_mainbus, voicelowpass and mp3player). The bank's
               ADPCM books stay in ROM order in port/src/data/convert_audio.c. */
            if ((w0 & 0xffff) != 32 || (w1 & 7)) return AUDIO_RANGE;
            for (i = 0; i < count; i += 2) {
                uint16_t value;
                memcpy(&value, ram + from + i, sizeof(value));
                putHalf(dmem + to + i, value);
            }
        } else {
            memcpy(dmem + to, ram + from, count);
        }
        break;
    case 12: { /* A_MIXER, VMULF of destination followed by VMACF of source. */
        int unity = half(dmem + 0x6a), gain = (int16_t)w0;
        from = BASE + (w1 >> 16);
        to = BASE + (w1 & 0xffff);
        if (!fits(from, MONO_BYTES, END) || !fits(to, MONO_BYTES, END)) return AUDIO_RANGE;
        /* Game buses are vector aligned. Unaligned LQV and SQV need their
           own lane rules. Keep them visible if a task introduces this form. */
        if ((from | to) & 15) return AUDIO_MIX_ALIGNMENT;
        putHalf(mixer->filterHistory, gain);
        unsigned char input[16], output[16], mixed[16];
        memcpy(input, dmem + from, 16);
        memcpy(output, dmem + to, 16);
        for (i = 0; i < MONO_BYTES; i += 16) {
            for (unsigned j = 0; j < 16; j += 2) {
                int64_t sum = (int64_t)half(output + j) * unity + (int64_t)half(input + j) * gain + 0x4000;
                int sample = (int)(sum >> 15);
                putHalf(mixed + j, saturate(sample));
            }
            /* The next source and destination are in vector registers when
               this vector is stored. This matters for overlapping buses. */
            if (i + 16 < MONO_BYTES) {
                memcpy(input, dmem + from + i + 16, 16);
                memcpy(output, dmem + to + i + 16, 16);
            }
            memcpy(dmem + to + i, mixed, 16);
        }
        break;
    }
    case 13: /* A_INTERLEAVE writes all 184 stereo frames. Its second command word is unused. */
        for (i = 0; i < MONO_BYTES; i += 2) {
            memcpy(dmem + BASE + 2*i, dmem + LEFT + i, 2);
            memcpy(dmem + BASE + 2*i + 2, dmem + RIGHT + i, 2);
        }
        break;
    case 5:
        return resample(mixer, ram, ramSize, w0, w1);
    case 14:
        return reverbPole(mixer, ram, ramSize, w0, w1);
    default:
        return AUDIO_OPCODE;
    }
    return AUDIO_OK;
}

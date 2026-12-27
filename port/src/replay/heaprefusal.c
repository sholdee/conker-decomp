/*
 * The heap refusal list in replay (port/src/replay/heaprefusal.h). port/src/replay/oracle.c loads it from
 * PORT_ORACLE_HEAP_REFUSALS, and the counted port edits of heap_alloc call it through port_heapRefuses.
 */
#include "heaprefusal.h"
#include "port/host.h"

#define MAIN_THREAD 3
enum { K_PADS = 2, K_STATE = 6 };
/* Words of the recording's fixed header (port/oracle/orc.py, HEADER_FIELDS). */
enum { H_FRAMES_RUN = 9, H_HEAP_ALLOC_FAILURES = 36, H_RECIPE = 38 };

/* zlib's CRC32 of the words' bytes, continued from crc. The host is little-endian, as the file. */
static unsigned crcWords(unsigned crc, const unsigned *words, unsigned n) {
    const unsigned char *p = (const unsigned char *)words;
    unsigned c = ~crc, i;
    int k;
    for (i = 0; i < n * 4; i++) {
        c ^= p[i];
        for (k = 0; k < 8; k++) {
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
        }
    }
    return ~c;
}

int hrefuse_check(const unsigned *list, unsigned listWords, const unsigned *rec, unsigned recWords, unsigned first,
                  char *why, unsigned whySize) {
    static const char *const names[] = {"frames_run", "pads_crc", "recipe_sha256"};
    unsigned binding[10], count, states = 0, pads = 0, at, i;
    if (listWords < HREFUSE_HEADER_WORDS || list[0] != HREFUSE_MAGIC || list[1] != HREFUSE_VERSION) {
        port_format(why, whySize, "heap refusals: not a heap refusal list of version %u", HREFUSE_VERSION);
        return 1;
    }
    count = list[2];
    if (count > (listWords - HREFUSE_HEADER_WORDS) / HREFUSE_ROW_WORDS ||
        listWords != HREFUSE_HEADER_WORDS + count * HREFUSE_ROW_WORDS) {
        port_format(why, whySize, "heap refusals: %u words for %u rows", listWords, count);
        return 1;
    }
    if (count != rec[H_HEAP_ALLOC_FAILURES]) {
        port_format(why, whySize, "heap refusals: the list has %u rows, and %u heap allocations failed", count,
                    rec[H_HEAP_ALLOC_FAILURES]);
        return 1;
    }
    for (at = first; at < recWords; at += 1 + ((rec[at] >> 8) & 0xFFFF)) {
        unsigned kind = rec[at] & 0xFF, thread = rec[at] >> 24;
        if (thread == MAIN_THREAD && kind == K_PADS) {
            pads = crcWords(pads, rec + at, 1 + ((rec[at] >> 8) & 0xFFFF));
        } else if (thread == MAIN_THREAD && kind == K_STATE) {
            states++;
        }
    }
    binding[0] = rec[H_FRAMES_RUN];
    binding[1] = pads;
    for (i = 0; i < 8; i++) {
        binding[2 + i] = rec[H_RECIPE + i];
    }
    for (i = 0; i < 10; i++) {
        if (list[3 + i] != binding[i]) {
            port_format(why, whySize,
                        "heap refusals: the list belongs to another recording: %s 0x%08X, the recording's 0x%08X",
                        names[i < 2 ? i : 2], list[3 + i], binding[i]);
            return 1;
        }
    }
    for (i = 0; i < count; i++) {
        const unsigned *row = list + HREFUSE_HEADER_WORDS + i * HREFUSE_ROW_WORDS;
        const unsigned *prev = row - HREFUSE_ROW_WORDS; /* read only when i > 0 */
        if (row[0] == 0 || row[0] >= states) {
            port_format(why, whySize, "heap refusals: row %u is in logic frame %u of a recording with %u STATE records",
                        i, row[0], states);
            return 1;
        }
        if (i > 0 && (row[0] < prev[0] || (row[0] == prev[0] && row[1] <= prev[1]))) {
            port_format(why, whySize, "heap refusals: row %u (frame %u call %u) is not after the row before it", i,
                        row[0], row[1]);
            return 1;
        }
        if (((row[3] >> 8) & 0xFF) > 4 || (row[3] >> 16) > 1) {
            port_format(why, whySize, "heap refusals: row %u: align and fromEnd out of range (0x%08X)", i, row[3]);
            return 1;
        }
    }
    return 0;
}

void hrefuse_init(HeapRefusals *h, const unsigned *rows, unsigned count, int listed) {
    h->rows = rows;
    h->count = count;
    h->next = 0;
    h->frame = 0;
    h->ordinal = 0;
    h->listed = listed;
    h->taken = 0;
    h->overridden = 0;
#ifdef HREFUSE_WIDE
    h->listedSize = 0;
    h->portSize = 0;
#endif
}

int hrefuse_call(HeapRefusals *h, unsigned frame, unsigned size, unsigned tag, unsigned align, unsigned fromEnd, int own,
                 char *why, unsigned whySize) {
    const unsigned *row;
    unsigned ordinal;
    if (frame != h->frame) {
        h->frame = frame;
        h->ordinal = 0;
    }
    ordinal = h->ordinal++;
    row = h->next < h->count ? h->rows + h->next * HREFUSE_ROW_WORDS : 0;
    if (row != 0 && (row[0] < frame || (row[0] == frame && row[1] < ordinal))) {
        port_format(why, whySize, "heap: listed refusal not reached at frame %u call %u", row[0], row[1]);
        return -1;
    }
    if (row != 0 && row[0] == frame && row[1] == ordinal) {
#ifdef HREFUSE_WIDE
        if (size < row[2] || row[3] != (tag | align << 8 | fromEnd << 16)) {
            port_format(why, whySize,
                        "heap: listed refusal differs at frame %u call %u: the reference refused size 0x%X tag %u align "
                        "%u fromEnd %u, the port asks for size 0x%X tag %u align %u fromEnd %u (the 64-bit size must be "
                        "at least the reference's)",
                        frame, ordinal, row[2], row[3] & 0xFF, (row[3] >> 8) & 0xFF, row[3] >> 16, size, tag, align,
                        fromEnd);
            return -1;
        }
        h->listedSize = row[2];
        h->portSize = size;
#else
        if (row[2] != size || row[3] != (tag | align << 8 | fromEnd << 16)) {
            port_format(why, whySize,
                        "heap: listed refusal differs at frame %u call %u: the reference refused size 0x%X tag %u align "
                        "%u fromEnd %u, the port asks for size 0x%X tag %u align %u fromEnd %u",
                        frame, ordinal, row[2], row[3] & 0xFF, (row[3] >> 8) & 0xFF, row[3] >> 16, size, tag, align,
                        fromEnd);
            return -1;
        }
#endif
        h->next++;
        h->taken++;
        return 1;
    }
    if (own && h->listed) {
        if (h->overridden < HREFUSE_KEPT) {
            h->kept[h->overridden][0] = frame;
            h->kept[h->overridden][1] = ordinal;
            h->kept[h->overridden][2] = size;
        }
        h->overridden++;
        return 0;
    }
    if (own) {
        port_format(why, whySize,
                    "heap: refusal not in the reference at frame %u call %u (size 0x%X tag %u align %u fromEnd %u): the "
                    "port's largest free block is under 0x7800 bytes",
                    frame, ordinal, size, tag, align, fromEnd);
        return -1;
    }
    return 0;
}

int hrefuse_endFrame(HeapRefusals *h, unsigned frame, char *why, unsigned whySize) {
    const unsigned *row = h->next < h->count ? h->rows + h->next * HREFUSE_ROW_WORDS : 0;
    if (row != 0 && row[0] <= frame) {
        port_format(why, whySize, "heap: listed refusal not reached at frame %u call %u (the port made %u mode 1 calls "
                    "in frame %u)", row[0], row[1], h->frame == row[0] ? h->ordinal : 0, row[0]);
        return 1;
    }
    return 0;
}

int hrefuse_decide(HeapRefusals *h, int replaying, int thread, int mainThread, unsigned frame, unsigned size,
                   unsigned tag, unsigned align, unsigned fromEnd, int own, char *why, unsigned whySize) {
    if (!replaying) {
        return own != 0;
    }
    if (thread != mainThread) {
        port_format(why, whySize, "heap: a mode 1 heap_alloc call of thread %d in frame %u (size 0x%X, tag %u): the "
                    "reference has them on the main thread only", thread, frame, size, tag);
        return -1;
    }
    return hrefuse_call(h, frame, size, tag, align, fromEnd, own, why, whySize);
}

int hrefuse_exhausted(int replaying, unsigned frame, unsigned size, unsigned tag, unsigned align, unsigned fromEnd,
                      unsigned mode, char *why, unsigned whySize) {
    if (!replaying) {
        return 0;
    }
    port_format(why, whySize, "heap: out of memory at frame %u: heap_alloc mode %u found no free block for size 0x%X "
                "(tag %u, align %u, fromEnd %u)", frame, mode, size, tag, align, fromEnd);
    return 1;
}

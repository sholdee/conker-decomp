/*
 * The heap refusal list in replay (port/oracle/README.md, "Heap refusals"). The original's heap_alloc refuses
 * a mode 1 call when its largest free block is under 0x7800 bytes. That result follows from the N64's heap
 * layout, which the port does not have. So the reference lists the refused calls (port/oracle/orc.py,
 * HEAP_REFUSALS), and in replay the port refuses exactly those calls. A call is named by its logic frame (the
 * STATE records before it) and its ordinal among the main thread's mode 1 calls of that frame.
 *
 * This file has scalar types only, so a test links it without the game (port/tests/test_heaprefusal.c).
 */
#ifndef PORT_HEAPREFUSAL_H
#define PORT_HEAPREFUSAL_H

#define HREFUSE_MAGIC 0x31465248u /* the bytes "HRF1" */
#define HREFUSE_VERSION 1u
#define HREFUSE_HEADER_WORDS 13u
#define HREFUSE_ROW_WORDS 6u
#define HREFUSE_KEPT 8u /* the unlisted calls that went on, kept for the log: the first ones */

/* The 64-bit rule. The game structs of the 64-bit build hold 8-byte pointers, so a listed call
   can ask for more bytes than the N64 did. With HREFUSE_WIDE a listed call matches on its logic frame and ordinal
   when the port's size is at least the listed size and the tag, align and fromEnd are equal; the walk keeps both
   sizes for the log. Without it (the 32-bit build) the size must be equal, as before. The 64-bit build sets it;
   port/CMakeLists.txt also builds the test with it in every build (test heaprefusal_wide). */
#if defined(PORT_64BIT) && !defined(HREFUSE_WIDE)
#define HREFUSE_WIDE 1
#endif

typedef struct HeapRefusals {
    const unsigned *rows; /* HREFUSE_ROW_WORDS words a row: frame, ordinal, size, tag | align << 8 | fromEnd << 16,
                             and two N64 return addresses for people */
    unsigned count;       /* rows */
    unsigned next;        /* the next row that the replay must reach */
    unsigned frame;       /* the logic frame of ordinal */
    unsigned ordinal;     /* the main thread's mode 1 calls in that frame so far */
    int listed;           /* the replay has a list: it decides which calls are refused */
    unsigned taken;       /* listed calls refused */
    unsigned overridden;  /* unlisted calls that the game's rule refuses, which went on (listed only) */
    unsigned kept[HREFUSE_KEPT][3]; /* the first min(overridden, HREFUSE_KEPT) of them: frame, ordinal, size */
#ifdef HREFUSE_WIDE
    unsigned listedSize;  /* the last refused listed call: the size of the list's row */
    unsigned portSize;    /* and the size that the port asked for */
#endif
} HeapRefusals;

/* Checks the list (listWords words of the file) against the recording (recWords words; its records start at word
   first): the magic, version and size; the row count equals the header's heap_alloc_failures; the binding words
   (frames_run, the CRC32 of the main thread's PADS records, recipe_sha256) are the recording's; the rows are sorted
   by (frame, ordinal), none is in logic frame 0 or at or past the recording's last STATE record, and align and
   fromEnd are in range. Returns 0, or 1 with the reason in why. */
int hrefuse_check(const unsigned *list, unsigned listWords, const unsigned *rec, unsigned recWords, unsigned first,
                  char *why, unsigned whySize);
/* Starts the walk of a checked list. listed: the replay has a list (the rows; count may be 0). Without one (rows
   NULL, count 0), no call is refused. */
void hrefuse_init(HeapRefusals *h, const unsigned *rows, unsigned count, int listed);
/* One mode 1 call of heap_alloc on the main thread in logic frame `frame`, with its requested size (before
   heap_alloc rounds it), tag, align and fromEnd. own: the game's own rule refuses the call. Returns 1 to refuse the
   call (a listed call, whatever own says) and 0 to go on (an unlisted call). With a list, the list decides in both
   directions: an unlisted call that own refuses goes on, and overridden counts it,
   and kept holds the first ones. Returns -1 with the reason in why in three cases: a
   listed call whose fields differ (with HREFUSE_WIDE: whose size is under the listed
   size, or whose other fields differ); a listed call of an earlier ordinal or frame
   that the replay did not reach; and, without a list, a call that own refuses. */
int hrefuse_call(HeapRefusals *h, unsigned frame, unsigned size, unsigned tag, unsigned align, unsigned fromEnd, int own,
                 char *why, unsigned whySize);
/* The end of logic frame `frame` (the port writes its STATE record). Returns 0, or 1 with the reason in why when a
   listed call of this frame or before was not reached. */
int hrefuse_endFrame(HeapRefusals *h, unsigned frame, char *why, unsigned whySize);
/* The decision of port_heapRefuses, at the mode 1 threshold test. replaying: strict replay runs and has not ended.
   thread: the calling thread's id; mainThread: the main thread's. Without a replay returns own (0 or 1): the game's
   own rule. In replay, a call off the main thread returns -1 with the reason in why, and a call of the main thread
   is hrefuse_call. */
int hrefuse_decide(HeapRefusals *h, int replaying, int thread, int mainThread, unsigned frame, unsigned size,
                   unsigned tag, unsigned align, unsigned fromEnd, int own, char *why, unsigned whySize);
/* The decision of port_heapExhausted, where the free-list search of heap_alloc found no block (mode 0 trapped
   before). Without a replay returns 0: heap_alloc returns NULL, as on the N64. In replay returns 1 with the reason
   in why: the reference had no such NULL (its list holds threshold refusals only), so the run stops by name. */
int hrefuse_exhausted(int replaying, unsigned frame, unsigned size, unsigned tag, unsigned align, unsigned fromEnd,
                      unsigned mode, char *why, unsigned whySize);

#endif

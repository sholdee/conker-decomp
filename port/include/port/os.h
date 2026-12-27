/* The platform layer's own interface between its parts (port/src/platform/os.c, vi.c, sp.c, pi.c). Game code does
   not include it. It uses SDK types, so only files built with port_game_abi include it. */
#ifndef PORT_OS_H
#define PORT_OS_H

#include <ultra64.h>

/* Absolute virtual CPU counts converted to elapsed host time for live pacing. */
static inline u64 port_realtimeNanoseconds(u64 cycles) {
    u64 seconds = cycles / OS_CPU_COUNTER;
    return seconds * 1000000000ull + OS_CYCLES_TO_NSEC(cycles % OS_CPU_COUNTER);
}

/* Live pacing (PORT_REALTIME=1): the most retraces that the event loop may be late and still run them back to
   back to catch up. A retrace is 16.7 ms, and the game makes one 33 ms sound DMA every 2 retraces. The sound
   helper (port/tools/live_audio.py) asks for short DMAs above 50 ms of queued sound and drops a whole packet
   above 125 ms. So the room above the steady queue is 75 ms: 4 retraces (2 DMAs, 67 ms) fit, 5 or more do not.
   Less than 4 would also drop the time of a slow game frame (a frame is 2 retraces), which the loop can repay. */
#define REALTIME_LATE_RETRACES 4

/* Live pacing: the start time for an event due at DUE nanoseconds after START, when the host clock reads NOW.
   If the event is more than REALTIME_LATE_RETRACES retraces late, the loop moves its start forward so the event
   is due now, and the owed time is not run. An N64 does not run faster than real time after a host stall, and
   a fast catch-up fills the sound helper's queue. A smaller delay is run fast, so the game keeps real time. */
static inline u64 port_realtimeStart(u64 start, u64 due, u64 now) {
    u64 limit = port_realtimeNanoseconds((u64)REALTIME_LATE_RETRACES * (OS_CPU_COUNTER / 60));
    return now > start + due + limit ? now - due : start;
}

/* Free play: the later controller read. The launcher samples the controller when the game asks for it
   (osContGetReadData in cont.c). The graphics task built from that read starts some retraces later (2 in a scene at
   30 pictures a second), and the game's work between the two takes no virtual time. So in real time the read can wait
   until shortly before that retrace: the press then reaches the picture sooner, and the game does the same work in
   the same order. A read waits only for a start that the previous read predicts: AHEAD is the number of retraces from
   that read to its graphics task (port_latePadAhead), and TASK the host time at which the retrace of the predicted
   start is due (0 if the loop does not pace in real time). BUSY is the longest time that the game had work after one
   of the last PORT_LATE_PAD_FRAMES reads, until the event loop first had nothing to run on time: the frame build and
   the retraces that the wait delays. port_latePadAt gives the host time of the read: MARGIN and BUSY before TASK, or
   0 (at once) when that time has passed, lies more than PORT_LATE_PAD_MAX ahead, or BUSY is unknown (MAX). */
#define PORT_LATE_PAD_MARGIN 4000000ull /* ns: the host timer and the frames that work longer than the last ones */
#define PORT_LATE_PAD_MAX 40000000ull   /* ns: never more than one game frame and a field late */
#define PORT_LATE_PAD_FRAMES 64         /* reads: about 2 s at 30 pictures a second */
static inline unsigned port_latePadAhead(u32 readRetrace, u32 taskRetrace) {
    u32 ahead = taskRetrace - readRetrace;
    return ahead >= 1 && ahead <= 3 ? ahead : 0;
}
static inline u64 port_latePadAt(u64 task, u64 busy, u64 now) {
    u64 at = task - PORT_LATE_PAD_MARGIN - busy;
    return busy < PORT_LATE_PAD_MAX && task > PORT_LATE_PAD_MARGIN + busy && at > now && at - now <= PORT_LATE_PAD_MAX
               ? at
               : 0;
}
/* The self-disable of the later read: port_latePadStrike takes each read that waited (READ counts the live reads, AT
   is the wake time and WOKE the host time after the sleep) and returns 1 when the wait must turn off, after 3 wakes
   more than PORT_LATE_PAD_MARGIN late within PORT_LATE_PAD_STRIKE_READS reads. */
#define PORT_LATE_PAD_STRIKE_READS 300 /* reads: about 10 s at 30 pictures a second */
typedef struct {
    u32 read[3];    /* the reads of the last 3 late wakes, oldest first */
    unsigned count; /* late wakes so far, up to 3 */
} PortLatePadStrikes;
static inline int port_latePadStrike(PortLatePadStrikes *s, u32 read, u64 at, u64 woke) {
    if (woke <= at || woke - at <= PORT_LATE_PAD_MARGIN) {
        return 0; /* on time, or early */
    }
    s->read[0] = s->read[1];
    s->read[1] = s->read[2];
    s->read[2] = read;
    s->count += s->count < 3;
    return s->count == 3 && s->read[2] - s->read[0] < PORT_LATE_PAD_STRIKE_READS;
}
/* os.c, read only (no thread runs, the count does not move): the host time at which the retrace AFTER retraces after
   the next one is due, or 0 if the event loop does not pace in real time (PORT_REALTIME). */
u64 port_retraceDueNanoseconds(unsigned after);
/* sp.c, plain data, so that sp.c needs neither os.c nor cont.c (unit tests link sp.c with stubs). The event loop of
   os.c keeps port_spNextRetrace at the index of the next retrace. While port_spTaskWanted is set, the next graphics
   task start copies that index to port_spTaskRetrace and clears it. While port_spIdleWanted is set, the event loop of
   os.c, when it first has nothing to run and its next event is not yet due, puts the host time in port_spIdleAt and
   clears it. */
extern u32 port_spNextRetrace, port_spTaskRetrace;
extern int port_spTaskWanted, port_spIdleWanted;
extern u64 port_spIdleAt;

/* os.c: sends the message that osSetEventMesg set for an event (no block). */
void port_postEvent(OSEvent e);
/* os.c: the event loop, after boot_entry. It never returns. */
void port_runEventLoop(void) __attribute__((noreturn));
/* vi.c: one retrace: the swap, then the message of osViSetEvent. */
void port_retrace(u32 index);
void port_liveAiRetrace(void);
void port_replayFinalVi(void);
void port_drainGraphics(u32 target);
/* os.c, free play: the main thread waits until the audio thread has finished one more dispatch. */
void port_waitAudioDispatch(void);
/* os.c: one-based audio_handleFrame dispatch at the AI queue call, before n_alAudioFrame. */
u32 port_audioDispatchOrdinal(void);
/* sp.c: an RSP task that has not ended yet, and its end (the SP and DP events). */
int port_rspPending(void);
void port_rspFinish(void);
/* oracle.c: called at each osRecvMesg, before it takes a message (the oracle's sync point). */
void port_beforeRecv(OSMesgQueue *mq, s32 flag);

/* heapcheck.c: with PORT_HEAPCHECK=1, stops at the first broken link of the game's heap. */
void port_heapCheck(const char *where);

/* cont.c, free play: the launcher's answer to a controller read on PORT_LIVE_PAD_FD is buttons << 16 | (u8)stick_x << 8 |
   (u8)stick_y. While no controller is attached, the launcher sends PORT_LIVE_PAD_ABSENT (port/oracle/live_movie.py,
   ReconnectingPad). A real word never has that value: its buttons would be 0xFFFF, and the N64 button bits 0x0040 and
   0x0080 are never set. The launcher's map sets neither, and the native movie format refuses both (live_movie.py,
   map_pad and check_sample). For that word the channel does not answer, as on the N64 with no controller in the port:
   CONT_NO_RESPONSE_ERROR and no input. The game's padread.c then clears the pad's bit of gConnectedPads, and its HUD
   shows the game's own message. The next real word sets the bit again. */
#define PORT_LIVE_PAD_ABSENT 0xFFFFFFFFu

static inline void port_livePad(OSContPad *pad, u32 word) {
    if (word == PORT_LIVE_PAD_ABSENT) {
        pad->button = 0;
        pad->stick_x = 0;
        pad->stick_y = 0;
        pad->errno = CONT_NO_RESPONSE_ERROR;
        return;
    }
    pad->button = (u16)(word >> 16);
    pad->stick_x = (s8)(word >> 8);
    pad->stick_y = (s8)word;
    pad->errno = 0;
}

#endif

/*
 * The SDK's controller calls, for the host. Written from the libultra manual pages of osContInit,
 * osContStartReadData and osContGetReadData. One standard controller is in port 1, with no pak; ports 2 to 4
 * do not answer. In free play with PORT_LIVE_PADS (the launcher's boot mask, see livePadMask), the ports of the mask
 * have a standard controller at boot, and each read takes one pad word per port. With PORT_LIVE_PAKS (the pak mask,
 * see livePakMask), the controllers of the mask have a Rumble Pak, and each read sends their motors first. In a replay, the
 * recording gives the ports instead: each port whose error byte is 0 in the first PADS
 * record has a standard controller with no pak, as port 1 (port/oracle/README.md, "Controllers at boot"). The SDK
 * reads the controllers through the SI and the PIF. The host has neither: a read ends at
 * once, with the SI event that the game set (osSetEventMesg(OS_EVENT_SI)). Headless, the pads have no
 * buttons. In a replay, the recording's PADS records give them (port_oraclePads).
 *
 * Without a pak mask (below), the pak calls (__osContRamRead, __osContRamWrite) find no pak and return PFS_ERR_NOPACK. In the 2.0G code of
 * the US build (conker/src/libultra/io/contramwrite.c), a controller with no pak gets PFS_ERR_NOPACK from
 * __osPfsGetStatus after the CRC check fails, and a port that does not answer gets its channel error. The
 * callers test only for 0 (padinit.c, padread.c) or ignore the result, so any value that is not 0 gives the
 * same state. The reference emulator has no pak either (tools/dyntrace/m64run.py sets plugin 1): at frame 240
 * of an attract run, osMotorInit has run on channel 0, and gRumblePakPresent is 0 for all four channels.
 */
#include <ultra64.h>
#include "structs.h"
extern s32 level, gCurrentTaskId;
extern u8 gCutsceneStates[], gFrontEndState, gCheckpointSpawn, gConnectedPads;
static void movieEeprom(int fd);
extern Actor movement_obj[];

#include "cameraturn.h"
#include "port/host.h"
#include "port/oracle.h"
#include "port/os.h"
#include <string.h>

/* The SDK's controller globals that the game's EEPROM code reads (the US build links them from the init segment's
   controller.c, which the platform replaces). */
u8 __osContLastCmd;
OSTimer __osEepromTimer;
OSMesgQueue __osEepromTimerQ;
OSMesg __osEepromTimerMsg;

/* Free play with up to four controllers: PORT_LIVE_PADS is the launcher's boot mask, a bit for each port that has a
   controller when the game starts (port 1 is bit 0). Port 1 always has one: the launcher gives it the keyboard or the
   first controller, and an absent pad word later makes it not answer. 0 without the variable: then port 1 alone
   answers at boot, and a read takes one pad word, as in a native movie of versions 1 to 3 (port/oracle/native_movie.py).
   A replay hides the variable (host_getenv). */
/* A port mask of the launcher: a whole decimal number, or 0x and hex digits, of at most 0xF. Else -1, also for
   trailing text and for a value that a wider parse would wrap into range. */
static int parsePortMask(const char *value) {
    unsigned base = 10, mask = 0;
    const char *p = value;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        base = 16;
        p += 2;
    }
    if (*p == '\0') {
        return -1;
    }
    for (; *p != '\0'; p++) {
        int digit = *p >= '0' && *p <= '9'                ? *p - '0'
                    : base == 16 && *p >= 'a' && *p <= 'f' ? *p - 'a' + 10
                    : base == 16 && *p >= 'A' && *p <= 'F' ? *p - 'A' + 10
                                                           : -1;
        if (digit < 0) {
            return -1;
        }
        mask = mask * base + (unsigned)digit;
        if (mask > 0xF) {
            return -1;
        }
    }
    return (int)mask;
}

static unsigned livePadMask(void);

/* Rumble Paks in free play: PORT_LIVE_PAKS is the launcher's pak mask, a bit for each port whose
   controller can rumble at boot, inside the boot mask. That port's controller has a Rumble Pak while it answers: a
   port whose pad word is PORT_LIVE_PAD_ABSENT has no controller and no pak. The launcher stores the mask in the native
   movie (version 7), so a replay has the same paks, and the pak state of each read follows from the recorded words.
   A strict replay hides the variable (host_getenv), as the reference emulator has no pak (see above). */
static unsigned gPaks;   /* the pak mask, set at osContInit */
static u8 gAbsent;       /* bit i: port i + 1 did not answer the last read */
static u8 gMotors;       /* bit i: the motor of port i + 1 runs */
static u8 gPakProbe[MAXCONTROLLERS]; /* the last byte written at 0x400 (0x8000), which osMotorInit reads back */

static unsigned livePakMask(unsigned pads) {
    const char *value = host_getenv("PORT_LIVE_PAKS");
    int mask;
    if (value == NULL) {
        return 0;
    }
    mask = parsePortMask(value);
    if (mask <= 0 || ((unsigned)mask & ~pads)) { /* the launcher leaves the variable out for no pak */
        port_fatal("PORT_LIVE_PAKS: the pak mask %s must have a port and be inside the boot mask 0x%X", value, pads);
    }
    return (unsigned)mask;
}

static int pakPresent(int channel) {
    return channel >= 0 && channel < MAXCONTROLLERS && (gPaks >> channel & 1) && !(gAbsent >> channel & 1);
}

static unsigned livePadMask(void) {
    const char *value = host_getenv("PORT_LIVE_PADS");
    int mask;
    if (value == NULL) {
        return 0;
    }
    mask = parsePortMask(value);
    if (mask < 0 || !(mask & 1)) {
        port_fatal("PORT_LIVE_PADS: the boot mask %s must have port 1 and at most ports 1 to 4", value);
    }
    return (unsigned)mask;
}

s32 osContInit(OSMesgQueue *mq, u8 *bitpattern, OSContStatus *data) {
    int i;
    u8 errors[MAXCONTROLLERS] = {0, CONT_NO_RESPONSE_ERROR, CONT_NO_RESPONSE_ERROR, CONT_NO_RESPONSE_ERROR};
    /* as the game's own copy osContInit2 does (conker/src/game/Os/ContInit/continit.c): the queue of the timer that
       save_pollEepromWrite polls */
    osCreateMesgQueue(&__osEepromTimerQ, &__osEepromTimerMsg, 1);
    (void)mq; /* the SDK waits on mq for its own SI events; they do not stay in the queue */
    /* The original's input plugin keeps the same ports present for the whole session, so the error bytes of its first
       read are its boot answer (port/oracle/play_movie.py, check_boot_answer, checks every read of a reference). */
    int replay = port_oracleBootPads(errors);
    unsigned live = replay ? 0 : livePadMask();
    for (i = 0; live && i < MAXCONTROLLERS; i++) {
        errors[i] = live >> i & 1 ? 0 : CONT_NO_RESPONSE_ERROR;
    }
    gPaks = live ? livePakMask(live) : 0;
    if (!live && !replay && host_getenv("PORT_LIVE_PAKS")) {
        port_fatal("PORT_LIVE_PAKS: a pak mask needs the boot mask PORT_LIVE_PADS");
    }
    gAbsent = 0;
    gMotors = 0;
    *bitpattern = 0;
    for (i = 0; i < MAXCONTROLLERS; i++) {
        if (errors[i] != 0 && errors[i] != CONT_NO_RESPONSE_ERROR) {
            port_fatal("oracle: controller %d: error byte 0x%02X in the first PADS record is not a boot answer", i,
                       errors[i]);
        }
        data[i].type = errors[i] == 0 ? CONT_TYPE_NORMAL : 0;
        data[i].status = errors[i] == 0 && (gPaks >> i & 1) ? CONT_CARD_ON : 0;
        data[i].errno = errors[i];
        if (errors[i] == 0) {
            *bitpattern |= 1 << i;
        }
    }
    if (replay) {
        port_log("oracle: controllers at boot (the first PADS record): port mask 0x%X", *bitpattern);
    } else if (live) {
        port_log("live controllers at boot: port mask 0x%X", *bitpattern);
        if (gPaks) {
            port_log("live Rumble Paks at boot: port mask 0x%X", gPaks);
        }
    }
    return 0;
}

s32 osContStartReadData(OSMesgQueue *mq) {
    (void)mq;
    port_postEvent(OS_EVENT_SI);
    return 0;
}

/* The later controller read in free play (port/include/port/os.h, port_latePadAt). The wait is a host
   sleep of the calling game thread: no other game thread runs, no event is posted and the count does not move, so the
   game does the same work in the same order (ADR 0007). Only the moment at which the launcher samples the controller
   moves, and a recording keeps the pad that the game got. A retrace that falls due during the wait runs when the game
   thread next blocks, as after any slow host call, so the wait leaves time for that retrace's work too: it ends
   PORT_LATE_PAD_MARGIN plus the longest work of the last PORT_LATE_PAD_FRAMES reads before the task retrace, and a read
   whose work never let the loop rest on time stops the waits for that window. Strict and oracle replays never wait:
   they take their pads from the recording, and host_getenv hides the PORT_LIVE_ and PORT_REALTIME names there. A
   launcher replay in real time (--replay) does wait, as free play does: the wait changes no pad and no game work, so
   the replay still matches. CONKER_LATE_PAD=0 turns the wait off (the launchers pass CONKER_ names to the game, not
   PORT_ ones). If 3 reads within 300 reads (10 s) wake more than the margin after their time, the wait turns itself off
   for the session (a coarse host timer or a loaded machine), and the log says so (port_latePadStrike). It sees only the
   wake: a delay in the launcher's answer after the wake does not count. */
static void latePadWait(void) {
    static u32 readRetrace;  /* the next retrace at the previous live read */
    static u64 sampled;      /* the host time of the previous live read */
    static u64 busy[PORT_LATE_PAD_FRAMES]; /* the game's work after the last reads (os.h), oldest first */
    static int on = -1, read;
    static PortLatePadStrikes strikes;
    static u32 reads;
    /* The retraces from the previous read to its graphics task (sp.c), or 0: no read, or no task before this read. */
    unsigned ahead = read && !port_spTaskWanted ? port_latePadAhead(readRetrace, port_spTaskRetrace) : 0;
    u64 most = 0;
    unsigned i;
    if (on < 0) {
        const char *setting = host_getenv("CONKER_LATE_PAD");
        on = port_retraceDueNanoseconds(0) != 0 && !(setting && setting[0] == '0');
        port_log("later controller read: %s", on ? "on" : "off");
        for (i = 0; i < PORT_LATE_PAD_FRAMES; i++) {
            busy[i] = PORT_LATE_PAD_MAX; /* unknown: no wait until the reads measured a full window */
        }
    }
    for (i = 0; i + 1 < PORT_LATE_PAD_FRAMES; i++) {
        busy[i] = busy[i + 1];
        most = busy[i] > most ? busy[i] : most;
    }
    /* The previous read's work lasted until the loop first had nothing to run on time; if it never had, it is unknown
       (a late frame or a slow machine), and the read does not wait for a window. */
    busy[i] = !read || port_spIdleWanted || port_spIdleAt - sampled >= PORT_LATE_PAD_MAX ? PORT_LATE_PAD_MAX
                                                                                          : port_spIdleAt - sampled;
    most = busy[i] > most ? busy[i] : most;
    reads++;
    if (on && ahead) {
        unsigned long long at = port_latePadAt(port_retraceDueNanoseconds(ahead - 1), most, host_nanoseconds());
        if (at) {
            host_sleepUntil(at);
            if (port_latePadStrike(&strikes, reads, at, host_nanoseconds())) {
                on = 0;
                port_log("later controller read: off, 3 reads in 300 woke more than %llu ms late",
                         PORT_LATE_PAD_MARGIN / 1000000);
            }
        }
    }
    readRetrace = port_spNextRetrace;
    sampled = host_nanoseconds();
    port_spTaskWanted = port_spIdleWanted = read = 1;
}

void osContGetReadData(OSContPad *data) {
    int i;
    if (port_oraclePads(data)) {
        return;
    }
    for (i = 0; i < MAXCONTROLLERS; i++) {
        data[i].button = 0;
        data[i].stick_x = 0;
        data[i].stick_y = 0;
        data[i].errno = i == 0 ? 0 : CONT_NO_RESPONSE_ERROR;
    }
    const char *live = host_getenv("PORT_LIVE_PAD_FD");
    if (live) {
        u32 words[MAXCONTROLLERS];
        /* one word per port with a boot mask, else port 1's alone */
        unsigned ports = livePadMask() ? MAXCONTROLLERS : 1, port;
        u8 request = 1;
        int fd = (int)port_parseUnsigned(live);
        latePadWait();
        unsigned long long asked = host_nanoseconds();
        /* With PORT_LIVE_CAMERA_TURNS, a byte with the cameras that the C buttons turn goes first. Its upper half is always
           0xC0, so the launcher knows a game program that does not send it. */
        if (host_getenv("PORT_LIVE_CAMERA_TURNS")) {
            const u8 turns = (u8)(0xC0 | port_cameraTurns());
            if (host_fileWrite(fd, &turns, 1) != 1) {
                port_fatal("live controller disconnected");
            }
        }
        /* With paks, the motors go next: bit i for port i + 1's (the launcher rumbles that controller in live play,
           and reads the byte and leaves it in a replay). */
        if (gPaks && host_fileWrite(fd, &gMotors, 1) != 1) {
            port_fatal("live controller disconnected");
        }
        if (host_getenv("PORT_LIVE_MOVIE")) {
            struct {
                s32 level, spawn, frontend, cutscene;
                f32 x, y, z;
            } state = {level, gCheckpointSpawn, gFrontEndState, gCutsceneStates[0],
                       movement_obj[0].xpos, movement_obj[0].ypos, movement_obj[0].zpos};
            /* Version 6: the state, then the device byte changes since the last read (port/src/platform/sp.c): a 16-bit
               count and the 32-bit AI buffer ordinals. */
            static u8 message[sizeof(state) + 2 + 4 * PORT_DEVICE_CHANGES_MAX];
            unsigned size = sizeof(state);
            memcpy(message, &state, sizeof(state));
            if (port_liveDeviceMovie()) {
                unsigned count;
                const u32 *changes = port_liveDeviceChanges(&count);
                u16 count16 = (u16)count;
                memcpy(message + size, &count16, 2);
                memcpy(message + size + 2, changes, 4 * count);
                size += 2 + 4 * count;
            }
            if (host_fileWrite(fd, message, size) != (int)size)
                port_fatal("movie state disconnected");
            if (host_fileRead(fd, &request, 1) != 1)
                port_fatal("movie stop command disconnected");
            if (request == 0) {
                movieEeprom(fd);
                host_exit(0);
            }
            if (request == 3 && port_liveDeviceMovie()) {
                /* A replay: the recording's changes until the next read, then the pad. */
                static u32 changes[PORT_DEVICE_CHANGES_MAX];
                u16 count;
                if (host_fileRead(fd, &count, 2) != 2 || count > PORT_DEVICE_CHANGES_MAX ||
                    host_fileRead(fd, changes, 4u * count) != (int)(4u * count))
                    port_fatal("movie device changes disconnected");
                port_liveDeviceAnswer(0, changes, count);
            } else if (request == 1) {
                if (port_liveDeviceMovie()) port_liveDeviceAnswer(1, NULL, 0);
            } else {
                port_fatal("invalid movie command");
            }
        } else if (host_fileWrite(fd, &request, 1) != 1) {
            port_fatal("live controller disconnected");
        }
        if (host_fileRead(fd, words, 4 * ports) != (int)(4 * ports))
            port_fatal("live controller disconnected");
        port_stall(asked, "game", "pad-exchange"); /* the launcher answers each field (port/tools/play) */
        for (port = 0; port < ports; port++) {
            u8 gone = words[port] == PORT_LIVE_PAD_ABSENT;
            port_livePad(&data[port], words[port]);
            if (gone) {
                gMotors &= ~(1 << port); /* the pak went with the controller */
            }
            if ((gAbsent >> port & 1) != gone) {
                gAbsent ^= 1 << port;
                if (ports == 1) {
                    port_log("live controller %s", gone ? "absent: channel 0 does not answer" : "present again");
                } else {
                    port_log("live controller %u %s", port + 1,
                             gone ? "absent: its channel does not answer" : "present again");
                }
            }
        }
        u32 word = words[0];
        static unsigned poll;
        if (host_getenv("PORT_LIVE_STATE") && (poll % 10 == 0 || (word && word != PORT_LIVE_PAD_ABSENT))) {
            /* The game sets gConnectedPads after this call, so the mask describes the previous read. */
            port_log("pad=%u buttons=%04x stick=%d,%d level=%d frontend=%u task=%d cutscene=%u player=%.3f,%.3f,%.3f connected=%02x",
                     poll, data[0].button, data[0].stick_x, data[0].stick_y, level, gFrontEndState,
                     gCurrentTaskId, gCutsceneStates[0], (double)movement_obj[0].xpos,
                     (double)movement_obj[0].ypos, (double)movement_obj[0].zpos, gConnectedPads);
            if (ports > 1) {
                port_log("pad=%u ports 2-4: %08x %08x %08x", poll, (unsigned)words[1], (unsigned)words[2],
                         (unsigned)words[3]);
            }
        }
        poll++;
    }
}

/* The pak's RAM: the SDK's prototypes (conker/src/libultra/io/controller.h, which the platform does not include). */
s32 __osContRamRead(OSMesgQueue *mq, int channel, u16 address, u8 *buffer);
s32 __osContRamWrite(OSMesgQueue *mq, int channel, u16 address, u8 *buffer, int force);

/* A Rumble Pak (with a pak mask): a block write at 0x400 (pak address 0x8000) sets the byte that a block read there
   gives back. osMotorInit writes 0x80 and wants 0x80 back. A write at 0x600 (0xC000) runs the motor while its bytes
   are not 0. Other addresses take writes and read as 0. */
#define PAK_PROBE 0x400
#define PAK_MOTOR 0x600

static void pakWrite(int channel, u16 address, const u8 *data) {
    if (address == PAK_PROBE) {
        gPakProbe[channel] = data[BLOCKSIZE - 1];
    } else if (address == PAK_MOTOR) {
        gMotors = (u8)(data[BLOCKSIZE - 1] ? gMotors | 1 << channel : gMotors & ~(1 << channel));
    }
}

static void pakRead(int channel, u16 address, u8 *data) {
    int i;
    for (i = 0; i < BLOCKSIZE; i++) {
        data[i] = address == PAK_PROBE ? gPakProbe[channel] : 0;
    }
}

s32 __osContRamRead(OSMesgQueue *mq, int channel, u16 address, u8 *buffer) {
    (void)mq;
    if (pakPresent(channel)) {
        pakRead(channel, address, buffer);
        return 0;
    }
    return PFS_ERR_NOPACK;
}

s32 __osContRamWrite(OSMesgQueue *mq, int channel, u16 address, u8 *buffer, int force) {
    (void)mq;
    if (pakPresent(channel)) {
        pakWrite(channel, address, buffer);
        return 0;
    }
    if (force != 1 && address < 7 && address != 0) { /* the SDK writes nothing below PFS_LABEL_AREA (7) */
        return 0;
    }
    return PFS_ERR_NOPACK;
}

/* osPfsInit, written from its manual page: a Rumble Pak has no file system, so the ID check fails with
   PFS_ERR_ID_FATAL, which padinit.c takes as a sign of a Rumble Pak. Without a pak: PFS_ERR_NOPACK. padinit.c calls it
   only for a controller with CONT_CARD_ON, so without a pak mask the game never calls it. */
s32 osPfsInit(OSMesgQueue *queue, OSPfs *pfs, int channel) {
    pfs->queue = queue;
    pfs->channel = channel;
    pfs->status = 0;
    return pakPresent(channel) ? PFS_ERR_ID_FATAL : PFS_ERR_NOPACK;
}

/* The pak's CRCs (the SDK's crc.c, conker/src/libultra/io/crc.c, which the platform does not build): 5 bits over the
   11 bits of a block address (polynomial 0x15), and 8 bits over the 32 bytes of a block (polynomial 0x85). The game's
   _MakeMotorData puts the address CRC in its frames, and osMotorStart and osMotorStop check the data CRC of the
   answer (0xEB for 32 bytes of 1, 0 for 32 bytes of 0). */
u8 __osContAddressCrc(u16 addr);
u8 __osContDataCrc(u8 *data);

u8 __osContAddressCrc(u16 addr) {
    unsigned crc = 0, i;
    for (i = 0; i < 16; i++) {
        unsigned top = crc & 0x10;
        crc = (crc << 1 & 0xFF) | ((addr & 0x400) != 0);
        addr = (u16)(addr << 1);
        if (top) {
            crc ^= 0x15;
        }
    }
    return (u8)(crc & 0x1F);
}

u8 __osContDataCrc(u8 *data) {
    unsigned crc = 0, i, bit;
    for (i = 0; i <= BLOCKSIZE; i++) {
        for (bit = 8; bit-- > 0;) {
            unsigned top = crc & 0x80;
            crc = (crc << 1 & 0xFF) | (i < BLOCKSIZE && (data[i] >> bit & 1));
            if (top) {
                crc ^= 0x85;
            }
        }
    }
    return (u8)crc;
}

/* The SDK's frame for the answers of the pak calls (contpfs.c): osMotorStart and osMotorStop DMA the PIF's frame back
   into it. OSPifRam of controller.h: 15 words of frame and the pifstatus word. */
typedef struct {
    u32 ramarray[15];
    u32 pifstatus;
} OSPifRam;
OSPifRam __osPfsPifRam;

/*
 * The SI and the PIF, for the EEPROM. The game has its own copies of the SDK's EEPROM calls (conker/src/game/Os/Eeprom*:
 * osEepromProbe, osEepromRead, osEepromWrite, __osEepStatus and the long read). They pack a PIF frame of 64 bytes
 * (OSPifRam) with byte stores, start an SI DMA to the PIF and wait for the SI event, then start a DMA back and wait
 * again. Written from the libultra manual pages of osEepromProbe, osEepromRead and osEepromWrite, and from the frame
 * that the game's code packs and reads: for each channel, a byte 0 skips the channel, 0xFF is padding and 0xFE ends
 * the frame; else the bytes are tx, rx, tx command bytes and rx result bytes. The top two bits of rx are the error
 * bits, which the game reads (CHNL_ERR). Channel 4 is the EEPROM; channels 0 to 3 have no device here.
 *
 * The EEPROM is a 16K EEPROM (the US game's): 256 blocks of 8 bytes, blank at the start (every byte
 * 0xFF), as each oracle run starts (port/oracle/README.md, "The EEPROM"). Commands: 0x00 status and 0xFF reset (result:
 * the type 0x00 0xC0, which __osEepStatus reads as CONT_EEPROM | CONT_EEP16K, and status 0), 0x04 read a block, 0x05
 * write a block (result: 0). Movie mode imports the starting image and exports it at the next pad boundary. In ordinary
 * play the launcher keeps the save: it gives the starting image, and the game sends each written block to it.
 */
#define EEP_CHANNEL 4

static u8 gEeprom[256 * 8];
static u8 gPifFrame[64];
static int gEepromReady;

static void initEeprom(void) {
    if (gEepromReady) return;
    const char *path = host_getenv("PORT_ORACLE_REPLAY")
        ? host_getenv("PORT_ORACLE_EEPROM")
        : host_getenv("PORT_LIVE_EEPROM");
    if (path) {
        int fd = host_fileOpen(path, 0);
        u8 extra;
        if (fd < 0 || host_fileRead(fd, gEeprom, sizeof(gEeprom)) != sizeof(gEeprom) ||
            host_fileRead(fd, &extra, 1) != 0)
            port_fatal("invalid 2,048-byte EEPROM image: %s", path);
        host_fileClose(fd);
    } else {
        for (unsigned i = 0; i < sizeof(gEeprom); i++) gEeprom[i] = 0xFF;
    }
    gEepromReady = 1;
}

int port_eepromExport(const char *path) {
    int fd, written;
    initEeprom();
    fd = host_fileCreateNew(path); /* never an existing file: not the output, the recording, the seed or a link */
    if (fd < 0) return -1;
    written = host_fileWrite(fd, gEeprom, sizeof(gEeprom));
    host_fileClose(fd);
    return written == sizeof(gEeprom) ? 0 : -1;
}

static void movieEeprom(int fd) {
    initEeprom();
    if (host_fileWrite(fd, gEeprom, sizeof(gEeprom)) != sizeof(gEeprom))
        port_fatal("could not export movie EEPROM");
}

/* The number of a written block and its 8 bytes, for the launcher, which owns the player's save file
   (tools/player_save.py). Nothing comes back, so the game waits for no disk. A replay hides the PORT_LIVE_ names. */
static void sendBlock(const u8 message[9]) {
    const char *save = host_getenv("PORT_LIVE_SAVE_FD");
    if (save && host_fileWrite((int)port_parseUnsigned(save), message, 9) != 9)
        port_fatal("the launcher does not take the save");
}

static void eepCommand(const u8 *cmd, unsigned tx, u8 *res, unsigned rx) {
    unsigned i;
    initEeprom();
    switch (cmd[0]) {
    case 0x00:
    case 0xFF:
        if (rx >= 3) {
            res[0] = 0x00;
            res[1] = 0xC0;
            res[2] = 0x00;
            return;
        }
        break;
    case 0x04:
        if (tx >= 2 && rx >= 8) {
            for (i = 0; i < 8; i++) {
                res[i] = gEeprom[cmd[1] * 8 + i];
            }
            port_oracleEepromRead(cmd[1], res); /* osEepromRead has only this caller: the long read */
            return;
        }
        break;
    case 0x05:
        if (tx >= 10 && rx >= 1) {
            for (i = 0; i < 8; i++) {
                gEeprom[cmd[1] * 8 + i] = cmd[2 + i];
            }
            sendBlock(&cmd[1]);
            res[0] = 0;
            return;
        }
        break;
    default:
        break;
    }
    port_fatal("check: EEPROM: command 0x%02X with %u bytes out and %u back is not modelled", cmd[0], tx, rx);
}

/* A command to a controller with a Rumble Pak (with a pak mask): status (0x00, 0xFF) gives a standard controller with
   a pak; a block write (0x03) and a block read (0x02) reach the pak and answer with the data CRC. The address is the
   u16 of the game's PakReply in host order, a block number shifted left by 5 above its CRC. Any other command does
   not answer. */
static void pakCommand(int channel, u8 *rxByte, const u8 *cmd, unsigned tx, u8 *res, unsigned rx) {
    union {
        u8 bytes[2];
        u16 value;
    } field;
    u16 address;
    if ((cmd[0] == 0x00 || cmd[0] == 0xFF) && tx == 1 && rx == 3) {
        res[0] = 0x05, res[1] = 0x00, res[2] = CONT_CARD_ON;
        return;
    }
    if ((cmd[0] == 0x02 || cmd[0] == 0x03) && tx >= 3) {
        field.bytes[0] = cmd[1], field.bytes[1] = cmd[2];
        address = field.value >> 5;
        if (cmd[0] == 0x03 && tx == 3 + BLOCKSIZE && rx == 1) {
            pakWrite(channel, address, &cmd[3]);
            res[0] = __osContDataCrc((u8 *)&cmd[3]);
            return;
        }
        if (cmd[0] == 0x02 && tx == 3 && rx == BLOCKSIZE + 1) {
            pakRead(channel, address, res);
            res[BLOCKSIZE] = __osContDataCrc(res);
            return;
        }
    }
    *rxByte |= 0x80;
}

/* The game's motor frame, and the place of its unset byte in gPifFrame, or 0 for any other frame. _MakeMotorData
   (conker/src/init/Cont/MotorInit/motorinit.c) writes one 0 for each port before the controller's, then a PakReply and
   the end mark 0xFE. The PakReply has 39 bytes with a u16 inside, so the game copies it as a struct of 40 bytes. The last
   one is what the compiler left there: a 0 of the frame in a Clang Release build, a byte of the stack on the N64 and in
   other builds (GCC Release). Every byte up to the end mark but that one is compared, before a command changes the
   frame. The bytes after the end mark do not count, as in the PIF. */
static unsigned motorUnsetByte(void) {
    union {
        u16 value;
        u8 bytes[2]; /* in host order, as the PakReply has it */
    } address;
    u8 head[6] = {0xFF, 3 + BLOCKSIZE, 1, 0x03, 0, 0};
    const u8 *reply;
    unsigned port = 0, i;
    while (port < MAXCONTROLLERS && gPifFrame[port] == 0) {
        port++;
    }
    if (port == MAXCONTROLLERS) {
        return 0;
    }
    reply = &gPifFrame[port];
    address.value = (u16)(PAK_MOTOR << 5 | __osContAddressCrc(PAK_MOTOR));
    head[4] = address.bytes[0], head[5] = address.bytes[1];
    if (memcmp(reply, head, sizeof(head)) != 0 || reply[6] > 1) { /* 32 bytes of 1 start the motor, 32 of 0 stop it */
        return 0;
    }
    for (i = 1; i < BLOCKSIZE; i++) {
        if (reply[6 + i] != reply[6]) {
            return 0;
        }
    }
    return reply[38] == 0xFF && reply[40] == 0xFE ? port + 39 : 0;
}

/* Runs the commands of the frame, as the PIF does when the game's frame reaches it. The PIF ends the frame at a command
   that does not fit in its RAM and leaves that command out (n64brew.dev, PIF-NUS). Here such a command stops the
   program, because it is a sign of a fault, but for the unset byte of the game's motor frame: a command of that byte has
   62 result bytes (the low 6 bits of the 0xFE after it), so it never fits. */
static void pifRun(void) {
    unsigned i = 0, channel = 0, unset = motorUnsetByte();
    while (i < 63) {
        unsigned tx = gPifFrame[i], rx;
        if (tx == 0xFE) {
            break;
        }
        if (tx == 0xFF) {
            i++;
            continue;
        }
        if (tx == 0) {
            channel++;
            i++;
            continue;
        }
        rx = gPifFrame[i + 1] & 0x3F;
        if (i + 2 + tx + rx > 63) {
            if (i == unset && i != 0) {
                break;
            }
            port_fatal("check: PIF: the command at byte %u runs past the frame", i);
        }
        if (channel == EEP_CHANNEL) {
            eepCommand(&gPifFrame[i + 2], tx, &gPifFrame[i + 2 + tx], rx);
        } else if (pakPresent((int)channel)) {
            pakCommand((int)channel, &gPifFrame[i + 1], &gPifFrame[i + 2], tx, &gPifFrame[i + 2 + tx], rx);
        } else {
            gPifFrame[i + 1] |= 0x80; /* no device answers on this channel */
        }
        i += 2 + tx + rx;
        channel++;
    }
}

void __osSiGetAccess(void);
void __osSiRelAccess(void);

void __osSiGetAccess(void) {
    /* one game thread runs at a time (ADR 0007), so the SI needs no lock */
}

void __osSiRelAccess(void) {
}

/* OS_WRITE (1) sends the game's frame to the PIF, which runs it; OS_READ (0) copies the PIF's frame back. Each DMA
   ends at once with the SI event, as osContStartReadData does. The 64 bytes are the frame's bytes in order, so the
   pifstatus word is not read. */
s32 __osSiRawStartDma(s32 direction, void *dramAddr) {
    u8 *ram = dramAddr;
    unsigned i;
    if (direction == OS_WRITE) {
        for (i = 0; i < sizeof(gPifFrame); i++) {
            gPifFrame[i] = ram[i];
        }
        pifRun();
    } else {
        for (i = 0; i < sizeof(gPifFrame); i++) {
            ram[i] = gPifFrame[i];
        }
    }
    port_postEvent(OS_EVENT_SI);
    return 0;
}

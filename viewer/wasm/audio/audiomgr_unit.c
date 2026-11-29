/*
 * Compiles init/Audio/AudioMgr/audiomgr.c unchanged, with the three things it takes from the hardware and
 * the linker replaced before its text is read, and adds the audio thread's step.
 *
 * A wrapper unit (this file #includes the .c) rather than a patch: the decompiled source stays untouched
 * and the functions below can see its static variables.
 */
#include <ultra64.h>

/* IO_READ(AI_LEN_REG) is a load from 0xA4500004. The AI is modeled in platform.c. */
u32 platform_ioRead(u32 addr);
#undef IO_READ
#define IO_READ(addr) platform_ioRead(addr)

/* On the console these are linker symbols 0xD0 bytes apart (undefined_syms.us.txt); the audio microcode
 * text follows rspboot. Here both are in gUcodeImage (game.c), filled from the ROM by the host. */
extern u8 gUcodeImage[];
#define rspbootTextStart ((long long int *)gUcodeImage)
#define rspbootTextEnd ((long long int *)(gUcodeImage + 0xD0))

/*
 * audiomgr.c defines the bank loader's state as five separate static variables and reads them as one
 * struct, `#define BANK_STATE (*(BankState *)&gBankListsReady)`: on the console they are adjacent in .bss.
 * No other compiler has to lay them out that way (clang drops the two that are never named). Each name
 * becomes `(*pointer)` here, which is valid both where the file defines the variable (it then declares the
 * pointer) and where it uses it, and the pointers are bound to the fields of one real BankState below.
 *
 * COUPLING: these five names and BANK_STATE are audiomgr.c's. If one of them is renamed there, the matching
 * #define here does nothing, audiomgr.c gets a separate variable again, and the bank lists go wrong at run
 * time with no build error. Three guards make such a rename fail instead:
 *   1. BANK_STATE_NAMES_CHECK below: each pointer must have been declared by audiomgr.c (through its
 *      #define) before this file defines it; a renamed variable leaves it undeclared, a compile error;
 *   2. scripts/build-wasm.sh greps audiomgr.c for the BANK_STATE definition and the five declarations;
 *   3. audiomgr_selfCheck (exported as ae_selfCheck; test/rsp.test.ts, which runs without a ROM, so in CI
 *      too) checks at run time that BANK_STATE still is the struct the names point into.
 * See tools/RENAMING.md, "The viewer's audio engine names game symbols".
 */
#define gBankListsReady (*sBankListsReady)
#define gLoadedBanks (*sLoadedBanks)
#define gFreeBanks (*sFreeBanks)
#define gDmaBanks (*sDmaBanks)
#define gReleaseBanks (*sReleaseBanks)

#include "init/Audio/AudioMgr/audiomgr.c"

#ifndef BANK_STATE
#error "audiomgr.c no longer defines BANK_STATE: revisit the bank state aliasing in audiomgr_unit.c"
#endif

/* Guard 1. Uses each pointer before this file defines it, so the only declaration in scope is the one
 * that audiomgr.c made through the #define above. */
static void *BANK_STATE_NAMES_CHECK(void) {
    return (void *)((u32)&sBankListsReady | (u32)&sLoadedBanks | (u32)&sFreeBanks | (u32)&sDmaBanks |
                    (u32)&sReleaseBanks);
}

static BankState sBankState;
static u8 *sBankListsReady = &sBankState.initialized;
static struct BankRecord **sLoadedBanks = &sBankState.loadedList;
static struct BankRecord **sFreeBanks = &sBankState.freeList;
static struct BankRecord **sDmaBanks = &sBankState.pendingList;
static struct BankRecord **sReleaseBanks = &sBankState.releaseList;

/* Guard 3. Returns 0 when BANK_STATE is the struct that the five names point into. (A renamed variable
 * cannot be seen from here: this file would still spell the old name. Guards 1 and 2 catch that.) */
s32 audiomgr_selfCheck(void) {
    (void)BANK_STATE_NAMES_CHECK;
    return (void *)&BANK_STATE != (void *)&sBankState || (void *)&gReleaseBanks != (void *)&BANK_STATE.releaseList;
}

static AudioInfo *sLastInfo = NULL;
static s32 sFirstFrame = TRUE;

/*
 * One step of the audio thread: what audio_threadMain does for the OS_SC_RETRACE_MSG of every second
 * field. Returns what audio_handleFrame returned.
 * src: init/Audio/AudioMgr/audiomgr.c:audio_threadMain
 */
s32 audiomgr_threadStep(void) {
    AudioMsg *msg = NULL;
    s32 sent;

    sent = audio_handleFrame(gAudioMgr.audioInfo[gAudioFrameCount % 3], sLastInfo);
    if (sent != 0) {
        if (!sFirstFrame) {
            /* wait for the previous frame's task */
            osRecvMesg(&gAudioDoneQueue, (OSMesg *)&msg, OS_MESG_BLOCK);
            sLastInfo = msg->done.info;
        }
        sFirstFrame = FALSE;
    }
    return sent;
}

/* The mode of the bank load that is in flight into `buffer` (0: a sound, 1: an instrument), or -1 when
 * `buffer` is not a bank buffer (a sample DMA). Called by osPiStartDma (platform.c). */
s32 audiomgr_pendingBankMode(void *buffer) {
    BankRecord *record;

    for (record = BANK_STATE.pendingList; record != NULL; record = record->next) {
        if (record->buffer == buffer) {
            return record->mode;
        }
    }
    return -1;
}

/* Counts for the statistics export. */
s32 audiomgr_loadedBanks(void) {
    BankRecord *record;
    s32 n = 0;

    for (record = BANK_STATE.loadedList; record != NULL; record = record->next) {
        n++;
    }
    return n;
}

u32 audiomgr_frameSamples(void) {
    return gFrameSamples;
}

#include "n_synthInternals.h"
#include "version.h"
#include "conker/boot.h"

static s32 __n_nextSampleTime(ALPlayer **client);

/* Not referenced in this build. In the October 2000 debug prototype, __n_allocParam and _n_freeParam count the
 * ALParam updates in use in the first word, and n_alSynNew stores the limit (c->maxUpdates) in the second. */
static s32 D_800428D0;
static s32 D_800428D4;

#ifdef NATIVE_PORT /* port: phase 6, runtime layout (question 34). Use the types that consume each allocation. */
typedef N_ALMainBus MainBus;
typedef N_PVoice PVoiceArr;
typedef ALStartParamAlt UpdElem; /* The largest update includes the wave pointer. */

_Static_assert(sizeof(N_ALGlobals) == (sizeof(void *) == 8 ? 0xA0 : 0x5C), "audio manager storage");
_Static_assert(sizeof(void *) == 8 || (sizeof(AuxBus) == 0x44 && sizeof(LowPass) == 0x38 &&
               sizeof(MainBus) == 0x14 && sizeof(PVoiceArr) == 0xD0 && sizeof(UpdElem) == 0x24),
               "original 32-bit audio heap strides");
_Static_assert(sizeof(AuxBus) == sizeof(N_ALAuxBus), "aux bus stride");
_Static_assert(__builtin_offsetof(AuxBus, unk1C) == __builtin_offsetof(N_ALAuxBus, sources), "effect lookup");
_Static_assert(__builtin_offsetof(AuxBus, effects) == __builtin_offsetof(N_ALAuxBus, fx), "effect allocation");
_Static_assert(__builtin_offsetof(AuxBus, lowPass) == __builtin_offsetof(N_ALAuxBus, fx_array[7]), "low-pass lookup");
_Static_assert(sizeof(UpdElem) >= sizeof(ALParam) && sizeof(UpdElem) >= sizeof(N_ALFreeParam), "update size");
#else
typedef struct {
    u8    pad0[0x4];
    s32   unk4;     /* 0x04 */
    u8    pad8[0xC];
} MainBus;          /* 0x14 */

typedef struct {
    u8    pad0[0x10];
    s32   unk10;    /* 0x10 */
    u8    pad14[0xBC];
} PVoiceArr;        /* 0xD0 */

typedef struct UpdElem_s {
    struct UpdElem_s *unk0;
    u8    pad4[0x20];
} UpdElem;          /* 0x24 */
#endif

typedef struct {
    void    *unk0;  /* 0x00 */
    ALLink   unk4;  /* 0x04 */
    ALLink   unkC;  /* 0x0C */
    ALLink   unk14; /* 0x14 */
    s32      unk1C; /* 0x1C */
    s32      unk20; /* 0x20 */
    /* port: keep the native widths of the driver callbacks and heap pointer */
#ifdef NATIVE_PORT /* port: phase 6, runtime layout (question 33) */
    ALDMANew unk24;
    BankLoadProc (*unk28)(void);
    void (*unk2C)(void *);
    void (*unk30)(void *);
    void (*unk34)(void *);
    s32      unk38;
    ALHeap  *unk3C;
#else
    s32      unk24; /* 0x24 */
    s32      unk28; /* 0x28 */
    s32      unk2C; /* 0x2C */
    s32      unk30; /* 0x30 */
    s32      unk34; /* 0x34 */
    s32      unk38; /* 0x38 */
    s32      unk3C; /* 0x3C */
#endif
    void    *unk40; /* 0x40 */
    MainBus *unk44; /* 0x44 */
    AuxBus  *unk48; /* 0x48 */
    s32      unk4C; /* 0x4C */
    s32      unk50; /* 0x50 */
    s32      unk54; /* 0x54 */
    s32      unk58; /* 0x58 */
} SynN;

typedef struct {
    u8    pad0[0x4];
    s32   unk4;     /* 0x04 */
    s32   unk8;     /* 0x08 */
    s32   unkC;     /* 0x0C */
    /* port: keep the native widths of the driver callbacks and heap pointer */
#ifdef NATIVE_PORT /* port: phase 6, runtime layout (question 33) */
    ALDMANew unk10;
    BankLoadProc (*unk14)(void);
    void (*unk18)(void *);
    void (*unk1C)(void *);
    void (*unk20)(void *);
    s32      unk24;
    ALHeap  *unk28;
#else
    s32   unk10;    /* 0x10 */
    s32   unk14;    /* 0x14 */
    s32   unk18;    /* 0x18 */
    s32   unk1C;    /* 0x1C */
    s32   unk20;    /* 0x20 */
    s32   unk24;    /* 0x24 */
    s32   unk28;    /* 0x28 */
#endif
    s32   unk2C;    /* 0x2C */
    u8    unk30[1]; /* 0x30 */
} SynConfig;

#define SYN ((SynN *)n_syn)
#define CFG ((SynConfig *)c)

void n_alSynNew(ALSynConfig *c) {
    s32 i;
    s32 j;
    PVoiceArr *pvoice;
    PVoiceArr *pvoiceBase;
    /* port: the driver and configuration views share the native heap pointer */
#ifdef NATIVE_PORT /* port: phase 6, runtime layout (question 33) */
    ALHeap *heap;
#else
    s32 heap;
#endif
    UpdElem *updBase;
    UpdElem *upd;
    ALLink *link;
    ALLink *to;

    heap = CFG->unk28;
    SYN->unk0 = 0;
    SYN->unk4C = CFG->unk4;
    SYN->unk20 = 0;
    SYN->unk1C = 0;
    SYN->unk54 = CFG->unk2C;
    SYN->unk58 = 0xB8;
    SYN->unk24 = CFG->unk10;
    SYN->unk28 = CFG->unk14;
    SYN->unk2C = CFG->unk18;
    SYN->unk30 = CFG->unk1C;
    SYN->unk34 = CFG->unk20;
    SYN->unk38 = CFG->unk24;
    if (CFG->unkC >= 3) {
        SYN->unk50 = 2;
    } else if (CFG->unkC <= 0) {
        SYN->unk50 = 1;
    } else {
        SYN->unk50 = CFG->unkC;
    }
#ifdef NATIVE_PORT /* port: phase 6, heap (question 34). Allocate both buses at the native stride. */
    SYN->unk48 = alHeapDBAlloc(0, 0, heap, SYN->unk50, sizeof(AuxBus));
#else
    SYN->unk48 = alHeapDBAlloc(0, 0, (ALHeap *)heap, SYN->unk50, 0x44);
#endif
    for (i = 0; i < SYN->unk50; i++) {
        SYN->unk48[i].sources = 0;
        SYN->unk48[i].unk18 = 0;
        if (CFG->unk30[i]) {
#ifdef NATIVE_PORT /* port: phase 6, runtime layout (question 34). Keep the full effect pointer. */
            SYN->unk48[i].unk1C = n_alSynAllocFX(i, c, heap);
#else
            SYN->unk48[i].unk1C = (s32)n_alSynAllocFX(i, c, (ALHeap *)heap);
#endif
        } else {
            SYN->unk48[i].unk1C = 0;
        }
#ifdef NATIVE_PORT /* port: phase 6, heap (question 34). The filter holds two state pointers. */
        SYN->unk48[i].lowPass = alHeapDBAlloc(0, 0, heap, 1, sizeof(LowPass));
#else
        SYN->unk48[i].lowPass = alHeapDBAlloc(0, 0, (ALHeap *)heap, 1, 0x38);
#endif
        SYN->unk48[i].lowPass->fgain = 0;
        SYN->unk48[i].lowPass->fstate[0] = alHeapDBAlloc(0, 0, (ALHeap *)heap, 1, 8);
        SYN->unk48[i].lowPass->fstate[1] = alHeapDBAlloc(0, 0, (ALHeap *)heap, 1, 8);
    }
#ifdef NATIVE_PORT /* port: phase 6, heap (question 34). Store the main bus handler at its native offset. */
    SYN->unk44 = alHeapDBAlloc(0, 0, heap, 1, sizeof(MainBus));
    SYN->unk44->filter.handler = (N_ALCmdHandler)n_alFxPull;
#else
    SYN->unk44 = alHeapDBAlloc(0, 0, (ALHeap *)heap, 1, 0x14);
    SYN->unk44->unk4 = (s32)n_alFxPull;
#endif
    SYN->unk4.next = 0;
    SYN->unk4.prev = 0;
    SYN->unk14.next = 0;
    SYN->unk14.prev = 0;
    SYN->unkC.next = 0;
    SYN->unkC.prev = 0;
#ifdef NATIVE_PORT /* port: phase 6, heap (question 34). Match the stride used by alN_PVoiceNew. */
    pvoiceBase = alHeapDBAlloc(0, 0, heap, CFG->unk4, sizeof(PVoiceArr));
#else
    pvoiceBase = alHeapDBAlloc(0, 0, (ALHeap *)heap, CFG->unk4, 0xD0);
#endif
    for (i = 0; i < CFG->unk4; i++) {
        pvoice = &pvoiceBase[i];
        link = (ALLink *)pvoice;
        to = &SYN->unk4;
        link->next = to->next;
        link->prev = to;
        if (to->next) to->next->prev = link;
        to->next = link;
#ifdef NATIVE_PORT /* port: phase 6, runtime layout (question 34). The voice follows two native links. */
        pvoice->vvoice = 0;
#else
        pvoice->unk10 = 0;
#endif
        alN_PVoiceNew((N_PVoice *)pvoice, (ALDMANew)SYN->unk24, (ALHeap *)heap);
    }
    for (j = 0; j < SYN->unk50; j++) {
        SYN->unk48[j].sources = 0;
        SYN->unk48[j].unk18 = 0;
    }
#ifdef NATIVE_PORT /* port: phase 6, heap (question 34). Reserve the full start update in every slot. */
    updBase = alHeapDBAlloc(0, 0, heap, CFG->unk8, sizeof(UpdElem));
#else
    updBase = alHeapDBAlloc(0, 0, (ALHeap *)heap, CFG->unk8, 0x24);
#endif
    SYN->unk40 = 0;
    for (i = 0; i < CFG->unk8; i++) {
        upd = &updBase[i];
#ifdef NATIVE_PORT /* port: phase 6, runtime layout (question 34). Link updates through their common first field. */
        upd->next = SYN->unk40;
#else
        upd->unk0 = SYN->unk40;
#endif
        SYN->unk40 = upd;
    }
#if VERSION == VERSION_DEBUG
    D_800428D4 = CFG->unk8;
#endif
    SYN->unk3C = heap;
}

Acmd *n_alAudioFrame(Acmd *cmdList, s32 *cmdLen, s16 *outBuf, s32 outLen) {
    ALPlayer *client;
    Cmd *cmdp;
    s32 sp34;
    s16 *outp;
    Cmd *cmd0;
    Cmd *cmd1;

    cmdp = (Cmd *)cmdList;
    outp = outBuf;
    if (n_syn->head == 0) {
        *cmdLen = 0;
        return cmdList;
    }
    while ((n_syn->paramSamples = __n_nextSampleTime(&client)),
           ((u32)(n_syn->paramSamples - n_syn->curSamples) < (u32)outLen)) {
        n_syn->paramSamples = n_syn->paramSamples & ~0xF;
        client->samplesLeft += _n_timeToSamplesNoRound(client->handler(client));
    }
    n_syn->paramSamples = n_syn->paramSamples & ~0xF;
    while (outLen > 0) {
        sp34 = (n_syn->maxOutSamples < outLen) ? n_syn->maxOutSamples : outLen;
        cmdp = (Cmd *)n_alMainBusPull(n_syn->curSamples, (Acmd *)cmdp);
        cmd0 = cmdp++;
        cmd0->w0 = 0xD000000;
        cmd1 = cmdp++;
        cmd1->w0 = 0x62E0000;
        cmd1->w1 = (u32)outp;
        outLen = outLen - sp34;
        outp += sp34 * 2;
        n_syn->curSamples = n_syn->curSamples + sp34;
    }
    *cmdLen = ((u8 *)cmdp - (u8 *)cmdList) >> 3;
    _n_collectPVoices();
    return (Acmd *)cmdp;
}

ALParam *__n_allocParam(void) {
    ALParam *update = 0;

    if (n_syn->paramList) {
        update = n_syn->paramList;
        n_syn->paramList = n_syn->paramList->next;
        update->next = 0;
#if VERSION == VERSION_DEBUG
        D_800428D0++;
        if (D_800428D0 > D_800428D4) {
            D_800428D4 = D_800428D0;
            boot_debugTrap();
        }
#endif
    }
    return update;
}


void _n_freeParam(ALParam *param)
{
  param->next = n_syn->paramList;
  n_syn->paramList = param;
#if VERSION == VERSION_DEBUG
  D_800428D0--;
#endif
}

void _n_collectPVoices(void)
{
    N_PVoice *pvoice;
    ALLink *element;
    ALLink *ln;
    ALLink *to;
    ALLink *element2;

    while ((pvoice = (N_PVoice *)n_syn->pLameList.next) != 0) {
        element = (ALLink *)pvoice;
        if (element->next)
            element->next->prev = element->prev;
        if (element->prev)
            element->prev->next = element->next;

        ln = (ALLink *)pvoice;
        to = &n_syn->pFreeList;
        ln->next = to->next;
        ln->prev = to;
        if (to->next)
            to->next->prev = ln;
        to->next = ln;

        element2 = &pvoice->busLink;
        if (element2->next)
            element2->next->prev = element2->prev;
        if (element2->prev)
            element2->prev->next = element2->next;

        pvoice->busLink.next = 0;
        pvoice->busLink.prev = 0;
    }
}

void _n_freePVoice(N_PVoice *pvoice)
{
    ALLink *element;
    ALLink *ln;
    ALLink *to;

    element = (ALLink *)pvoice;
    if (element->next)
        element->next->prev = element->prev;
    if (element->prev)
        element->prev->next = element->next;

    ln = (ALLink *)pvoice;
    to = &n_syn->pLameList;
    ln->next = to->next;
    ln->prev = to;
    if (to->next)
        to->next->prev = ln;
    to->next = ln;
}

s32 _n_timeToSamplesNoRound(s32 micros) {
    f32 tmp = (((f32) micros * (f32) n_syn->outputRate) / 1000000.0f) + 0.5f;
    return (s32) tmp;
}

s32 _n_timeToSamples( s32 micros)
{
  return _n_timeToSamplesNoRound( micros) & ~0xf;
}

static s32 __n_nextSampleTime(ALPlayer **client)
{
    u32 delta = 0x7fffffff;     /* max delta for s32 */
    ALPlayer *cl;

    *client = 0;

    for (cl = n_syn->head; cl != 0; cl = cl->next) {
        if ((u32)(cl->samplesLeft - n_syn->curSamples) < delta) {
            *client = cl;
            delta = cl->samplesLeft - n_syn->curSamples;
        }
    }

    return (*client)->samplesLeft;
}


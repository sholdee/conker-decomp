#include <os_internal.h>
#include "version.h"
#include <ultraerror.h>
#include "n_synthInternals.h"

typedef struct {
    u8      pad0[0x14];
    ALLink  link;       /* 0x14 */
    u8      pad1C[0x28];
} AuxBusElem;           /* size 0x44 */

s32 n_alSynAllocVoice(N_ALVoice *voice, ALVoiceConfig *vc) {
    N_PVoice *pvoice = 0;
    ALParam *update;
    s32 stolen;

    voice->priority   = vc->priority;
    voice->unityPitch = vc->unityPitch;
    voice->table      = 0;
    voice->fxBus      = vc->fxBus;
    voice->state      = AL_STOPPED;
    voice->pvoice     = 0;
    voice->unk14      = vc->unk8;

    stolen = _allocatePVoice(&pvoice, vc->priority);

    if (pvoice != 0) {
        if (stolen != 0) {
            pvoice->offset = 0x228;
            pvoice->vvoice->pvoice = 0;
            pvoice->vvoice = voice;
            voice->pvoice = pvoice;

            update = __n_allocParam();
            if (update) {
                update->delta      = n_syn->paramSamples;
                update->type       = AL_FILTER_SET_VOLUME;
                update->data.i     = 0;
                update->moredata.i = 0x170;
                n_alEnvmixerParam(voice->pvoice, AL_FILTER_ADD_UPDATE, update);
            } else {
            }
            update = __n_allocParam();
            if (update) {
                update->delta = n_syn->paramSamples + pvoice->offset;
                update->type  = AL_FILTER_STOP_VOICE;
                update->next  = 0;
                n_alEnvmixerParam(voice->pvoice, AL_FILTER_ADD_UPDATE, update);
            } else {
            }
        } else {
            ALLink *element;
            ALLink *ln;
            ALLink *to;

            pvoice->offset = 0;
            pvoice->vvoice = voice;
            voice->pvoice = pvoice;

            element = &pvoice->busLink;
            if (element->next) element->next->prev = element->prev;
            if (element->prev) element->prev->next = element->next;

            ln = &pvoice->busLink;
#ifdef NATIVE_PORT /* port: phase 6, runtime layout (question 34). The source link starts at the native bus head. */
            to = (ALLink *)&((AuxBus *)n_syn->auxBus)[vc->fxBus].sources;
#else
            to = &((AuxBusElem *)n_syn->auxBus)[vc->fxBus].link;
#endif
            ln->next = to->next;
            ln->prev = to;
            if (to->next) to->next->prev = ln;
            to->next = ln;

#if VERSION >= VERSION_US
            pvoice->dc_table = 0;
#endif
        }
    }
    return (pvoice != 0);
}

s32 _allocatePVoice(N_PVoice **pvoice, s16 priority) {
    N_PVoice *pv;
    N_PVoice *v;
    s32 stolen = 0;

    if ((pv = (N_PVoice *)n_syn->pLameList.next) != 0) {
        ALLink *element;
        ALLink *ln;
        ALLink *to;
        *pvoice = pv;
        element = (ALLink *)pv;
        if (element->next) element->next->prev = element->prev;
        if (element->prev) element->prev->next = element->next;
        ln = (ALLink *)pv;
        to = &n_syn->pAllocList;
        ln->next = to->next;
        ln->prev = to;
        if (to->next) to->next->prev = ln;
        to->next = ln;
    } else if ((pv = (N_PVoice *)n_syn->pFreeList.next) != 0) {
        ALLink *element;
        ALLink *ln;
        ALLink *to;
        *pvoice = pv;
        element = (ALLink *)pv;
        if (element->next) element->next->prev = element->prev;
        if (element->prev) element->prev->next = element->next;
        ln = (ALLink *)pv;
        to = &n_syn->pAllocList;
        ln->next = to->next;
        ln->prev = to;
        if (to->next) to->next->prev = ln;
        to->next = ln;
    } else {
        for (pv = (N_PVoice *)n_syn->pAllocList.next; pv != 0; pv = (N_PVoice *)pv->node.next) {
            v = pv;
            if (priority >= v->vvoice->priority && v->offset == 0) {
                *pvoice = v;
                priority = v->vvoice->priority;
                stolen = 1;
            }
        }
    }
    return stolen;
}

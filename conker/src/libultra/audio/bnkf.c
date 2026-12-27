#include <ultra64.h>
#include <n_libaudio.h>
#include <os_internal.h>
#include <ultraerror.h>
#include "version.h"

#if VERSION == VERSION_DEBUG
extern u8 D_debug_800AB9C0; /* in the .bss of game/Face/ScriptedExpression/scriptedexpression.c */
#endif

void alSeqFileNew(ALSeqFile *arg0, u8 *base) {
    s32 offset = (s32)base;
    s32 i;

    for (i = 0; i < arg0->seqCount; i++)
    {
        arg0->seqArray[i].offset += offset;
    }
}

/* Rare's alBnkfNew takes a third argument. */
void alBnkfNew(ALBankFile *file, u8 *table, s32 romBase) {
    s32 offset = (s32)file;
    s32 woffset = (s32)table;
    s32 sp1C = romBase;

    s32 i;

    ALFailIf(file->revision != AL_BANK_VERSION, ERR_ALBNKFNEW);

    for (i = 0; i < file->bankCount; i++) {
        /* port: relocate each bank slot with 32-bit address arithmetic */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
        file->bankArray[i] += (u32)offset;
#else
        file->bankArray[i] = (ALBank *)((u8 *)file->bankArray[i] + offset);
#endif
        if (file->bankArray[i] != 0) {
            /* port: read the address from the four-byte bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
            _bnkfPatchBank((ALBank *)(size_t)file->bankArray[i], offset, woffset, sp1C);
#else
            _bnkfPatchBank(file->bankArray[i], offset, woffset, sp1C);
#endif
        }
    }
}

/* Conker's _bnkfPatchBank: relocates the percussion and instrument 0 by the bank file offset, the other
 * instruments by the wave table offset. */
void _bnkfPatchBank(ALBank *bank, s32 offset, s32 table, s32 romBase) {
    s32 i;
    s32 tmp;

    if (bank->flags != 0) {
        return;
    }

    bank->flags = 1;

    if (bank->percussion != NULL) {
        /* port: relocate each bank slot with 32-bit address arithmetic */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
        bank->percussion += (u32)offset;
        audio_patchPercussionSound((ALInstrument *)(size_t)bank->percussion, romBase);
#else
        bank->percussion = (ALInstrument *)((u8 *)bank->percussion + offset);
        audio_patchPercussionSound(bank->percussion, romBase);
#endif
    }

    for (i = 0; i < bank->instCount; i ++) {
        if (bank->instArray[i] != NULL) {
            if (i == 0) {
                /* port: relocate each bank slot with 32-bit address arithmetic */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                bank->instArray[i] += (u32)offset;
                audio_patchInstSounds((ALInstrument *)(size_t)bank->instArray[i], romBase);
#else
                bank->instArray[i] = (ALInstrument *)((u8 *)bank->instArray[i] + offset);
                audio_patchInstSounds(bank->instArray[i], romBase);
#endif
            } else {
                tmp = (romBase & -8) << 5;
                /* port: relocate each bank slot with 32-bit address arithmetic */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                bank->instArray[i] += (u32)tmp;
#else
                bank->instArray[i] = (ALInstrument *)((u8 *)bank->instArray[i] + tmp);
#endif
            }
        }
    }
}

/* Relocates the first sound of a percussion instrument. */
void audio_patchPercussionSound(ALInstrument *inst, s32 romBase) {
    if (inst->flags) {
        return;
    }
    inst->flags = 1;
    romBase = (0xFFFFFFF8 & romBase) << 5;
    /* port: relocate each bank slot with 32-bit address arithmetic */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
    inst->soundArray[0] += (u32)romBase;
#else
    inst->soundArray[0] = (ALSound *)((u8 *)inst->soundArray[0] + romBase);
#endif
}

/* Relocates every sound of an instrument. */
void audio_patchInstSounds(ALInstrument *inst, s32 romBase) {
    s32 i;

    if (inst->flags != 0) {
        return;
    }
    inst->flags = 1;

    romBase = (romBase & -8) << 5;

    for (i = 0; i < inst->soundCount; i++)
    {
        /* port: relocate each bank slot with 32-bit address arithmetic */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
        inst->soundArray[i] += (u32)romBase;
#else
        inst->soundArray[i] = (ALSound *)((u8 *)inst->soundArray[i] + romBase);
#endif
    }
}

/* _bnkfPatchSound: relocates a sound's envelope, key map and wave table, then the wave table itself. */
void _bnkfPatchSound(ALSound *sound, s32 offset, s32 table) {
    if (sound->flags) {
        return;
    }
    sound->flags = 1;
    /* port: relocate each bank slot with 32-bit address arithmetic */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
    sound->envelope += (u32)offset;
    sound->keyMap += (u32)offset;
    sound->wavetable += (u32)offset;
    _bnkfPatchWaveTable((WaveTable *)(size_t)sound->wavetable, offset, table);
#else
    sound->envelope = (ALEnvelope *)((u8 *)sound->envelope + offset);
    sound->keyMap = (ALKeyMap *)((u8 *)sound->keyMap + offset);
    sound->wavetable = (ALWaveTable *)((u8 *)sound->wavetable + offset);
    _bnkfPatchWaveTable((WaveTable *)sound->wavetable, offset, table);
#endif
}

/* _bnkfPatchWaveTable: relocates the wave data by `table` and the loop and ADPCM book by `offset`. */
void _bnkfPatchWaveTable(WaveTable *wave, s32 offset, s32 table) {
    wave->flags = 1;
    wave->base += table;
    if (wave->type == AL_ADPCM_WAVE) {
        /* port: relocate each bank slot with 32-bit address arithmetic */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
        wave->book += (u32)offset;
#else
        wave->book = (ALADPCMBook *)((u8 *)wave->book + offset);
#endif
        if (wave->loop != NULL) {
            /* port: relocate each bank slot with 32-bit address arithmetic */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
            wave->loop += (u32)offset;
#else
            wave->loop = (u8 *)wave->loop + offset;
#endif
        }
#if VERSION == VERSION_DEBUG
        if ((wave->unk14 != 0) && (D_debug_800AB9C0 == 0)) {
            wave->unk14 += offset;
        } else {
            wave->unk14 = 0;
        }
#else
        wave->unk14 = 0;
#endif
    } else if ((wave->type == AL_RAW16_WAVE) && (wave->loop != NULL)) {
        /* port: relocate each bank slot with 32-bit address arithmetic */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
        wave->loop += (u32)offset;
#else
        wave->loop = (u8 *)wave->loop + offset;
#endif
    }
}

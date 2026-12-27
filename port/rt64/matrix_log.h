#pragma once
#include <stdio.h>
#include "side_list.h"

/* Both receivers read the same frozen records. */
static inline void logMatrices(uint32_t task, const ConkerSideList *side) {
    static const char *const sources[] = {
        "unknown", "projection", "view", "sky", "identity", "world", "actor",
        "attachment", "effect", "shadow", "hud", "trail", "reflection"
    };
    static const char *const reasons[] = {
        "resolved", "fixed", "screen", "saved", "no-submission", "no-range",
        "alignment", "binding", "part", "ambiguous", "lifetime"
    };
    const ConkerSubmission *s = &side->submission;
    for (uint32_t i = 0; i < side->matrixCount; ++i) {
        const ConkerMatrix *m = &side->matrices[i];
        const ConkerRange *r = m->range < 0 ? NULL : &side->ranges[m->range];
        fprintf(stderr, "matrix task=%u submission=%llu slot=%d level=%d view=%d index=%u "
            "pc=%08x operand=%08x address=%08x seg1=%08x seg3=%08x list=%08x source=%s reason=%s "
            "owner=%d lifetime=%llu matrixLifetime=%llu model=%d lod=%d part=%d bone=%d piece=%d effectList=%d effectType=%d\n",
            task, (unsigned long long)s->number, s->slot, s->level, m->command.view,
            m->command.index, m->command.pc, m->operand, m->address, m->segment1, m->segment3, m->list,
            sources[m->source], reasons[m->reason], r ? r->owner : -1,
            (unsigned long long)(r ? r->lifetime : 0), (unsigned long long)(r ? r->matrixLifetime : 0),
            r ? r->model : -1,
            r ? r->lod : -1, m->part, m->bone, r ? r->piece : -1,
            r ? r->effectList : -1, r ? r->effectType : -1);
    }
}

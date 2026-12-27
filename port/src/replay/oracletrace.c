/*
 * The port's versions of the trace code's state functions that state.us.tsv names (port/oracle/oracle.c).
 * Each computes the same value from the same game state.
 */
#include <ultra64.h>
#include "structs.h"

extern Actor movement_obj[26];

/* The actor slots in use: a nonzero type. */
s32 dyn_orLiveActors(void) {
    s32 i, n = 0;
    for (i = 0; i < 26; i++) {
        if (movement_obj[i].type != 0) {
            n++;
        }
    }
    return n;
}

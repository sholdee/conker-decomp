#include <ultra64.h>

#include "conker/effect.h"

void effect_clearHomingEffects(void) {
#ifdef NATIVE_PORT /* port: phase 6, literal size (question 49): an array of 8 pointers */
    bzero(&gHomingEffects, sizeof(gHomingEffects));
#else
    bzero(&gHomingEffects, 32); // bzero
#endif
}

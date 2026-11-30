#include <ultra64.h>

#include "conker/boot.h"


void func_100038C0(s32 arg0, s32 arg1, s32 arg2, s32 arg3) {
    s32 dummy;
    if (dummy) {} // matching: the test of the unset local is the body; removing it changes the code
}

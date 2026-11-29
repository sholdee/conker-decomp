/*
 * Upstream ultralib's src/os/sethwinterrupt.c at e24c836796 with one project edit: the pre-2.0J
 * __osHwIntTable has s32 handlers, not "struct s32". Upstream's form gives IDO warning 709 at the
 * store, over tools/warnings_max.txt; the bytes are the same either way.
 */
#include "PR/os_internal.h"

// A stack frame was added to hardware interrupt handlers in 2.0J
#if BUILD_VERSION >= VERSION_J

struct __osHwInt {
    s32 (*handler)(void);
    void* stackEnd;
};

extern struct __osHwInt __osHwIntTable[];

void __osSetHWIntrRoutine(OSHWIntr interrupt, s32 (*handler)(void), void* stackEnd) {
    register u32 saveMask = __osDisableInt();

    __osHwIntTable[interrupt].handler = handler;
    __osHwIntTable[interrupt].stackEnd = stackEnd;
    __osRestoreInt(saveMask);
}

#else

extern s32 (*__osHwIntTable[])(void);

void __osSetHWIntrRoutine(OSHWIntr interrupt, s32 (*handler)(void)) {
    register u32 saveMask = __osDisableInt();

    __osHwIntTable[interrupt] = handler;
    __osRestoreInt(saveMask);
}

#endif

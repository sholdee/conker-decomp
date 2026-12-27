/* Start like the Windows game, then create another thread after the first switch. Each game thread runs on a stack in
   the host range at 0x40000000, as on Linux.

   With no argument the threads check their locals. The other arguments test one stop each: "below", "justbelow" (a low
   end one byte under 0x10000000), "above" and "invalid" give checkStackRange bounds that it must refuse, "boundary"
   gives the widest bounds that it allows and then runs as with no argument. These cases write 0x10000000 themselves,
   not LOW_ID_END, so a wrong change of LOW_ID_END fails one of them. "taken" reserves the start of the host range
   first, "fault0" and "fault1" write to address 0x10 on thread 0 or 1, and "overflow0" and "overflow1" overflow the
   stack of thread 0 or 1.
   A stop passes only with the expected reason (port_onStop); the faults also need onFault's message (CMakeLists.txt).
   Each thread also leaves three frames with longjmp, as script_exitTask does (scriptinterp.c): on Windows, longjmp
   unwinds the frames, and the unwinder accepts only frames inside the TEB's stack bounds.
   A thread checks its bounds again after it created another thread, because Windows can move the StackLimit of a thread
   that protects a page with PAGE_GUARD (host_win32.c). Wine does not, so only real Windows can fail this check. It then
   ends with status 0x80000001 and no text, because the message itself needs a correct StackLimit. */
#include "port/host.h"
#include <setjmp.h>
#include <stdint.h>
#include <string.h>
#include <windows.h>

#include "../src/platform/host_win32.c"

static const char *gExpect; /* the start of the stop reason that passes */
static int gFaultThread = -1, gOverflowThread = -1;

void port_onStop(const char *why) {
    int expected = gExpect != NULL && strncmp(why, gExpect, strlen(gExpect)) == 0;
    if (expected) {
        port_log("test_host_stack: stopped as expected");
    }
    host_exit(expected ? 0 : 1);
}

static int recurse(volatile char *previous, int depth) {
    volatile char frame[4096];
    frame[0] = previous != NULL ? previous[0] : 1;
    if (depth == INT32_MAX) {
        return frame[0];
    }
    return recurse(frame, depth + 1) + frame[1];
}

static jmp_buf *gJump;

static void jumpBack(int depth) {
    volatile char frame[64];
    frame[0] = (char)depth;
    if (depth == 0) {
        longjmp(*gJump, 1);
    }
    jumpBack(depth - 1);
    port_fatal("test_host_stack: frame %d of the longjmp returned", frame[0]);
}

static void checkLocal(int id) {
    uintptr_t here = (uintptr_t)&id;
    jmp_buf jump;
    if (here > UINT32_MAX) {
        port_fatal("test_host_stack: a local on thread %d is above 4 GB", id);
    }
    /* The game reads a word below 0x10000000 as an asset id (spritedraw.c), and flamethrower_drawJet stores the
       address of a local in such a word. So a game stack must be in the host range at 0x40000000, as on Linux.
       */
    if (here < PORT_HOST_LOW_BASE || here >= (uintptr_t)PORT_HOST_LOW_BASE + PORT_HOST_LOW_SIZE) {
        port_fatal("test_host_stack: a local on thread %d is at 0x%llX, outside the host range at 0x%08X", id,
                   (unsigned long long)here, (unsigned)PORT_HOST_LOW_BASE);
    }
    /* It is on the thread's own stack, above the overflow room, and the TEB names that stack. */
    if (here < gStack[id].low + STACK_GUARD + STACK_ROOM || here >= gStack[id].top ||
        (uintptr_t)((NT_TIB *)NtCurrentTeb())->StackBase != gStack[id].top ||
        (uintptr_t)((NT_TIB *)NtCurrentTeb())->StackLimit != gStack[id].low + STACK_GUARD + STACK_ROOM ||
        (uintptr_t)*deallocationStack() != gStack[id].low) {
        port_fatal("test_host_stack: a local on thread %d at 0x%llX is not on its stack [0x%llX, 0x%llX)", id,
                   (unsigned long long)here, (unsigned long long)gStack[id].low, (unsigned long long)gStack[id].top);
    }
    gJump = &jump;
    if (setjmp(jump) == 0) {
        jumpBack(3);
        port_fatal("test_host_stack: jumpBack returned on thread %d", id);
    }
    if (id == gFaultThread) {
        *(volatile int *)(uintptr_t)0x10 = 1;
        port_fatal("test_host_stack: the write to 0x10 did not fault");
    }
    if (id == gOverflowThread) {
        recurse(NULL, 0);
        port_fatal("test_host_stack: the recursion returned");
    }
}

static void later(void *arg) {
    int id = *(int *)arg;
    checkLocal(id);
    host_threadSwitch(id, 0);
}

static void first(void *arg) {
    int id = *(int *)arg;
    int next;
    checkLocal(id);
    next = host_threadCreate(later, &next);
    checkLocal(id); /* the new thread's stack did not change this thread's bounds */
    host_threadSwitch(id, next);
}

static void start(void) {
    int id;
    checkLocal(0);
    host_threadsInit();
    id = host_threadCreate(first, &id);
    checkLocal(0);
    host_threadSwitch(0, id);
}

int main(int argc, char **argv) {
    const char *mode = argc == 2 ? argv[1] : "";
    if (argc > 2) return 1;
    host_installFaultHandler();
    if (strcmp(mode, "below") == 0) {
        gExpect = "host thread 5: stack [0x780000, 0xF80000) is below 0x10000000.";
        checkStackRange(5, 0x00780000u, 0x00F80000u, 0x00F7FF00u);
        return 1;
    }
    if (strcmp(mode, "above") == 0) {
        gExpect = "host thread 1: stack [0xFFFF0000, 0x100000001) extends above 4 GB.";
        checkStackRange(1, 0xFFFF0000u, 0x100000001ull, 0xFFFFFF00u);
        return 1;
    }
    if (strcmp(mode, "invalid") == 0) {
        gExpect = "host thread 1: invalid stack bounds [0x40000000, 0x40800000) for a local at 0x50000000";
        checkStackRange(1, 0x40000000u, 0x40800000u, 0x50000000u);
        return 1;
    }
    if (strcmp(mode, "justbelow") == 0) {
        gExpect = "host thread 1: stack [0xFFFFFFF, 0x100000000) is below 0x10000000.";
        checkStackRange(1, 0x0FFFFFFFu, 0x100000000ull, 0xFFFFFFF0u);
        return 1;
    }
    if (strcmp(mode, "boundary") == 0) {
        checkStackRange(1, 0x10000000u, 0x100000000ull, 0xFFFFFFF0u);
    } else if (strcmp(mode, "taken") == 0) {
        if (VirtualAlloc((void *)(uintptr_t)PORT_HOST_LOW_BASE, 0x10000, MEM_RESERVE, PAGE_NOACCESS) == NULL) return 1;
        gExpect = "cannot map the host memory below 4 GB at 0x40000000";
    } else if (strcmp(mode, "fault0") == 0 || strcmp(mode, "fault1") == 0) {
        gFaultThread = mode[5] - '0';
        gExpect = "a fault";
    } else if (strcmp(mode, "overflow0") == 0 || strcmp(mode, "overflow1") == 0) {
        gOverflowThread = mode[8] - '0';
        gExpect = "a stack overflow";
    } else if (mode[0] != 0) {
        return 1;
    }
    host_runOnLowStack(start);
    if (gExpect != NULL) return 1;
    port_log("done");
    return 0;
}

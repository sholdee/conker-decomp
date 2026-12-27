/*
 * The host side of the platform layer on Windows: the Win32 form of port/include/port/host.h, in place of
 * port/src/platform/host.c, which is the POSIX form. It uses the C library and Win32, and no game header (ADR 0010).
 *
 * The functions that use no platform call (port_log, port_fatal, port_format and the others) are copies
 * of host.c's. host.c stays as it is so that the Linux builds stay byte-identical; a later change can move the
 * shared part into one file.
 *
 * Not yet on Windows:
 * - PORT_DUMP (the memory dump of valuecheck.py) and the backtrace at a fault.
 *
 * The 64-bit build runs each game thread on a stack in the host range at 0x40000000, as on Linux:
 * see host_runOnLowStack below.
 */
#include "port/host.h"
#include "port/memory.h"
#ifdef PORT_ROM_TABLES
#include "port/romtables.h"
#endif
#include "stale.h"

#include <windows.h>
#include <pathcch.h>
#include <winternl.h>

#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <wchar.h>

/* The table of the data stubs (port/tools/genstubs.py writes it). Weak, so a test can link without it. */
extern const unsigned port_dataStubCount __attribute__((weak));
extern const char *const port_dataStubNames[] __attribute__((weak));

void port_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fputs("conker: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

void port_onStop(const char *why) __attribute__((weak));

static void stopping(const char *why) {
    static int once;
    if (!once) {
        once = 1;
        port_staleRelease(); /* the output reads the game's memory */
        if (port_onStop != NULL) {
            port_onStop(why);
        }
        if (getenv("PORT_DUMP") != NULL) {
            fputs("conker: PORT_DUMP is not done on Windows yet; no dump written\n", stderr);
        }
    }
}

/* abort's status. abort and _exit stop the other threads and then unload the DLLs, and a graphics driver can wait there
   for a lock of a stopped thread. */
static _Noreturn void terminate(void) {
    fflush(stderr);
    TerminateProcess(GetCurrentProcess(), 3);
    abort();
}

void port_fatal(const char *fmt, ...) {
    va_list ap;
    char msg[256];
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    fprintf(stderr, "conker: %s\n", msg);
    stopping(msg);
    terminate();
}

void port_trapStub(const char *name) {
    char msg[160];
    fprintf(stderr, "conker: trap stub: %s\n", name);
    snprintf(msg, sizeof(msg), "trap stub %s", name);
    stopping(msg);
    terminate();
}

int port_format(char *dst, unsigned size, const char *fmt, ...) {
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(dst, size, fmt, ap);
    va_end(ap);
    return n;
}

/* The ranges that host_mapFixed mapped, for the fault handler's message. */
static struct {
    unsigned addr, size;
    const char *what;
} gMaps[8];
static unsigned gMapCount;

/* Windows maps KUSER_SHARED_DATA at 0x7FFE0000 in every process, inside the 256 MB that main.c asks for the data
   stubs (0x70000000 to 0x80000000). So the trap range takes only the slots of the stubs that exist, rounded up to
   Windows' 64 KiB allocation granularity. An access to a free address above it faults all the same. */
static unsigned trapRangeSize(unsigned size) {
    unsigned need;
    if (&port_dataStubCount == NULL) {
        return 0x10000u;
    }
    need = (port_dataStubCount * PORT_TRAP_SLOT + 0xFFFFu) & ~0xFFFFu;
    if (need == 0) {
        need = 0x10000u;
    }
    return need < size ? need : size;
}

void host_mapFixed(unsigned addr, unsigned size, int prot, const char *what) {
    DWORD p = prot == 0 ? PAGE_NOACCESS : prot == 1 ? PAGE_READONLY : PAGE_READWRITE;
    DWORD type = prot == 0 ? MEM_RESERVE : MEM_RESERVE | MEM_COMMIT;
    void *want = (void *)(uintptr_t)addr;
    void *got;
    if (addr == PORT_TRAP_BASE) {
        size = trapRangeSize(size);
    }
    /* The play program takes every range before the graphics driver loads. The later call of the range's user then
       finds it mapped. */
    for (unsigned i = 0; i < gMapCount; i++) {
        if (gMaps[i].addr == addr && gMaps[i].size == size) return;
    }
    got = VirtualAlloc(want, size, type, p);
    if (got != want) {
#ifdef PORT_ROM_TABLES
        /* The main of romtables.c maps the ranges before the loader: some runs can still be zero (ADR 0025). */
        port_romTablesFail("cannot map %s at 0x%08X (0x%X bytes): Windows error %lu", what, addr, size,
                           (unsigned long)GetLastError());
#else
        port_fatal("cannot map %s at 0x%08X (0x%X bytes): Windows error %lu", what, addr, size,
                   (unsigned long)GetLastError());
#endif
    }
    if (gMapCount < sizeof(gMaps) / sizeof(gMaps[0])) {
        gMaps[gMapCount].addr = addr;
        gMaps[gMapCount].size = size;
        gMaps[gMapCount].what = what;
        gMapCount++;
    }
}

int host_noAccess(void *at, unsigned size) {
    DWORD before;
    return VirtualProtect(at, size, PAGE_NOACCESS, &before) != 0;
}

#ifdef PORT_64BIT
/* The 64-bit build: host_alloc takes memory from a fixed range below 4 GB (PORT_HOST_LOW_BASE), mapped at the first
   use, as in host.c. Nothing in the range is freed: each block has its size before it, for host_resize. */
static unsigned gLowUsed;

static void *lowTake(unsigned bytes) {
    unsigned need = (bytes + 15u) & ~15u;
    unsigned char *p;
    if (gLowUsed == 0) {
        host_mapFixed(PORT_HOST_LOW_BASE, PORT_HOST_LOW_SIZE, 3, "the host memory below 4 GB");
    }
    if (need < bytes || need > PORT_HOST_LOW_SIZE - gLowUsed) {
        port_fatal("out of host memory below 4 GB (%u bytes, 0x%X of 0x%X used)", bytes, gLowUsed,
                   PORT_HOST_LOW_SIZE);
    }
    p = (unsigned char *)(uintptr_t)(PORT_HOST_LOW_BASE + gLowUsed);
    gLowUsed += need;
    return p;
}

void *host_alloc(unsigned bytes) {
    unsigned *p = lowTake(bytes + 16u);
    p[0] = bytes;
    return p + 4;
}

void *host_resize(void *ptr, unsigned bytes) {
    unsigned *p = host_alloc(bytes);
    if (ptr != NULL) {
        unsigned old = ((unsigned *)ptr)[-4];
        memcpy(p, ptr, old < bytes ? old : bytes);
    }
    return p;
}

unsigned host_lowUsed(void) {
    return gLowUsed;
}

void *host_bufAlloc(unsigned bytes) {
    void *p = calloc(1, bytes);
    if (p == NULL) {
        port_fatal("out of memory (%u bytes)", bytes);
    }
    return p;
}

void *host_bufResize(void *ptr, unsigned bytes) {
    void *p = realloc(ptr, bytes);
    if (p == NULL) {
        port_fatal("out of memory (%u bytes)", bytes);
    }
    return p;
}
#else
void *host_alloc(unsigned bytes) {
    void *p = calloc(1, bytes);
    if (p == NULL) {
        port_fatal("out of memory (%u bytes)", bytes);
    }
    return p;
}

void *host_resize(void *ptr, unsigned bytes) {
    void *p = realloc(ptr, bytes);
    if (p == NULL) {
        port_fatal("out of memory (%u bytes)", bytes);
    }
    return p;
}
#endif

/* Writes a message with WriteFile only: the filter runs after a fault. */
static void say(const char *s) {
    DWORD done;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), s, (DWORD)strlen(s), &done, NULL);
}

static void hex(char *dst, unsigned v) {
    int i;
    for (i = 7; i >= 0; i--, v >>= 4) {
        dst[i] = "0123456789ABCDEF"[v & 0xF];
    }
    dst[8] = 0;
}

/* The filter of an exception that nothing handled: it names the data stub or the mapped range of a faulting
   address, as host.c's signal handler does, then the program ends. */
static LONG WINAPI onFault(EXCEPTION_POINTERS *e) {
    const EXCEPTION_RECORD *r = e->ExceptionRecord;
    uint64_t at = (uint64_t)r->ExceptionInformation[1];
    unsigned addr = (unsigned)at;
    char buf[16];
    unsigned i;
    if (r->ExceptionCode == EXCEPTION_STACK_OVERFLOW) {
        say("conker: stack overflow\n");
        stopping("a stack overflow");
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (r->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || r->NumberParameters < 2) {
        say("conker: exception 0x");
        hex(buf, (unsigned)r->ExceptionCode);
        say(buf);
        say(" (instruction 0x");
        hex(buf, (unsigned)((uint64_t)(uintptr_t)r->ExceptionAddress >> 32));
        say(buf);
        hex(buf, (unsigned)(uintptr_t)r->ExceptionAddress);
        say(buf);
        say(")\n");
        stopping("an exception");
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (at >> 32 == 0 && addr >= PORT_TRAP_BASE && &port_dataStubCount != NULL &&
        addr < PORT_TRAP_BASE + port_dataStubCount * PORT_TRAP_SLOT) {
        say("conker: trap stub (data): ");
        say(port_dataStubNames[(addr - PORT_TRAP_BASE) / PORT_TRAP_SLOT]);
        say(" at 0x");
        hex(buf, addr);
        say(buf);
        say("\n");
        stopping("a data trap stub");
        return EXCEPTION_CONTINUE_SEARCH;
    }
    say(r->ExceptionInformation[0] == 1 ? "conker: segmentation fault (write) at 0x"
                                        : "conker: segmentation fault at 0x");
    if (at >> 32 != 0) {
        hex(buf, (unsigned)(at >> 32));
        say(buf);
    }
    hex(buf, addr);
    say(buf);
    for (i = 0; i < gMapCount; i++) {
        if (at >> 32 == 0 && addr - gMaps[i].addr < gMaps[i].size) {
            say(" (in ");
            say(gMaps[i].what);
            say(")");
        }
    }
    say(" (instruction 0x");
    hex(buf, (unsigned)((uint64_t)e->ContextRecord->Rip >> 32));
    say(buf);
    hex(buf, (unsigned)e->ContextRecord->Rip);
    say(buf);
    say(")\n");
    stopping("a fault"); /* the oracle's output and the checks, written before the program ends */
    return EXCEPTION_CONTINUE_SEARCH;
}

/* The base that the link asked for (CMakeLists.txt, the Windows link options). The link turns off DYNAMIC_BASE, so
   ASLR does not move the image. The image still has a .reloc directory, so Windows can load it at another base if
   that range is taken; the check stops by name then. */
extern IMAGE_DOS_HEADER __ImageBase;

static int gLogMemMap;

/* Walk once before the fixed mappings, so the log shows what occupied a range even if the mapping fails. The play
   program installs the handler again after the renderer starts, and the second walk shows what the driver took. */
static void logMemoryMap(void) {
    static int again;
    SYSTEM_INFO info;
    uintptr_t address = 0;
    GetSystemInfo(&info);
    port_log("memmap %s", again++ ? "with the renderer" : "at start");
    port_log("memmap image base=0x%llX", (unsigned long long)(uintptr_t)&__ImageBase);
    while (address <= (uintptr_t)info.lpMaximumApplicationAddress) {
        MEMORY_BASIC_INFORMATION region;
        if (!VirtualQuery((const void *)address, &region, sizeof(region))) {
            port_log("memmap VirtualQuery failed at 0x%llX (Windows error %lu)",
                     (unsigned long long)address, (unsigned long)GetLastError());
            break;
        }
        /* Free pages have no type. Only committed pages have a current protection. */
        port_log("memmap region base=0x%llX size=0x%llX state=0x%lX protect=0x%lX type=0x%lX",
                 (unsigned long long)(uintptr_t)region.BaseAddress, (unsigned long long)region.RegionSize,
                 region.State, region.State == MEM_COMMIT ? region.Protect : 0ul,
                 region.State == MEM_FREE ? 0ul : region.Type);
        uintptr_t next = (uintptr_t)region.BaseAddress + region.RegionSize;
        if (next <= address) break;
        address = next;
    }
}

void host_installFaultHandler(void) {
    /* No dialog box at a fault or at abort: the oracle and the tests run without a desktop. */
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    SetUnhandledExceptionFilter(onFault);
    const char *map = getenv("PORT_MEMMAP");
    gLogMemMap = map != NULL && strcmp(map, "1") == 0;
    if (gLogMemMap) logMemoryMap();
#ifdef PORT_IMAGE_BASE
    if ((uintptr_t)&__ImageBase != (uintptr_t)PORT_IMAGE_BASE) {
        port_fatal("the program is loaded at 0x%llX, not at its link address 0x%llX",
                   (unsigned long long)(uintptr_t)&__ImageBase, (unsigned long long)PORT_IMAGE_BASE);
    }
#endif
}

/* Host threads, one at a time. Each has a semaphore; a switch releases the next thread's and waits on its own. */
#define MAX_HOST_THREADS 32
#define HOST_STACK (8u << 20) /* as host.c */
static HANDLE gSem[MAX_HOST_THREADS];
static struct {
    void (*entry)(void *);
    void *arg;
} gStart[MAX_HOST_THREADS];
static int gThreadCount;

/* As host.c: MXCSR FTZ (bit 15) and DAZ (bit 6), set or cleared explicitly (ADR 0010). */
void host_setFloatModes(void) {
    unsigned csr;
    __asm__ volatile("stmxcsr %0" : "=m"(csr));
#ifdef PORT_FLUSH_DENORMALS
    csr |= (1u << 15) | (1u << 6);
#else
    csr &= ~((1u << 15) | (1u << 6));
#endif
    __asm__ volatile("ldmxcsr %0" : : "m"(csr));
}

/* Waits for a thread, semaphore or timer, and stops by name if the wait fails. */
static void waitFor(HANDLE h, const char *what) {
    if (WaitForSingleObject(h, INFINITE) != WAIT_OBJECT_0) {
        port_fatal("waiting for %s failed: Windows error %lu", what, (unsigned long)GetLastError());
    }
}

static HANDLE newSemaphore(void) {
    HANDLE h = CreateSemaphoreW(NULL, 0, 1, NULL);
    if (h == NULL) {
        port_fatal("CreateSemaphore failed: Windows error %lu", (unsigned long)GetLastError());
    }
    return h;
}

/* Free play can stop while the game waits for the menu to answer a pad read.
   Only this listener reads the quit pipe. Movies stop at a pad boundary instead.
   TerminateProcess stands in for the launcher's SIGTERM on Linux. ExitProcess stops the render thread first, which
   can hold a lock that the graphics driver needs at its unload. */
static DWORD WINAPI waitForQuit(void *arg) {
    char command[4];
    int fd = (int)(intptr_t)arg;
    if (host_fileRead(fd, command, sizeof(command)) == sizeof(command) && !memcmp(command, "quit", 4))
        TerminateProcess(GetCurrentProcess(), 0);
    return 1;
}

void host_threadsInit(void) {
    gSem[0] = newSemaphore();
    gThreadCount = 1;
    host_setFloatModes();
    const char *quit = host_getenv("PORT_LIVE_QUIT_FD");
    if (quit) {
        HANDLE thread = CreateThread(NULL, 0, waitForQuit, (void *)(intptr_t)port_parseUnsigned(quit), 0, NULL);
        if (!thread) port_fatal("cannot start the quit listener: Windows error %lu", GetLastError());
        CloseHandle(thread);
    }
}

#ifdef PORT_64BIT
/* The game threads' stacks. The game keeps addresses of locals in 32-bit words, and it reads a
   word below 0x10000000 as an asset id, not as an address (sprite_setSharedTexture and sprite_loadTexture of
   spritedraw.c, mathutil.c, modelload.c). flamethrower_drawJet stores the address of a local desc in such a word.
   CreateThread puts stacks below 0x10000000 under Wine and on real Windows (0x00780000 in a check), and cog
   then stopped at STATE 52,903. So each game thread runs on a stack from the host range at 0x40000000
   (PORT_HOST_LOW_BASE), as setLowStack of host.c gives it on Linux. Windows cannot create a thread on a stack that the
   caller chose. So the thread starts on the stack that CreateThread chose, sets the TEB's stack bounds to the new stack
   and moves onto it (hostStackRun). Nothing falls back to a stack that Windows chose: the host range is mapped at its
   fixed address or the program stops by name (host_mapFixed), and checkLowStack stops by name on a stack below
   0x10000000 or above 4 GB.

   The layout of one stack, from its low end, takes the bytes of host.c's stack, guard page and alternate signal
   stack, so the range holds the same number of stacks:
   - STACK_GUARD: no access, as host.c's guard page. The TEB's DeallocationStack points here.
   - STACK_ROOM: the room in which an overflow is reported, as host.c's alternate signal stack. Its top page is a
     Windows guard page. SetThreadStackGuarantee asks for STACK_GUARANTEE, a little less than the room, so the
     guaranteed bytes and the guard pages fit between the guard page and DeallocationStack. A touch of the guard page
     moves it down a page at a time, as on a stack that Windows made, until the guaranteed bytes are left. Then Windows
     raises EXCEPTION_STACK_OVERFLOW, and onFault names it.
     The thread that owns the stack makes this page, while it still runs on the stack that Windows chose (threadMain).
     When a thread whose StackLimit is in the same mapping protects a higher page with PAGE_GUARD, Windows moves the
     StackLimit of that thread to the end of the page. All game stacks are in one mapping. So a game thread that made
     the guard page for a new thread had the limit of the new stack. The next call into the C library with a large frame
     then touched that guard page, and the game ended with exception 0x80000001. Wine does not move StackLimit.
   - HOST_STACK: the game's stack. The TEB's StackLimit is its low end and StackBase its top. */
#define STACK_GUARD 0x1000u
#define STACK_ROOM 0x40000u /* as ALT_STACK of host.c */
#define STACK_GUARANTEE (STACK_ROOM - 0x4000u)
#define LOW_ID_END 0x10000000u /* the game reads a word below this as an asset id */
#define OS_STACK 0x100000u /* the stack that CreateThread chooses, used only until the move */

static void (*gGameEntry)(void);
static struct {
    uintptr_t low, top; /* the low end of the guard page, and the top of the game's stack */
} gStack[MAX_HOST_THREADS];

/* DeallocationStack, the low end of the stack's reserved range, is the TEB field just before TlsSlots in the x64 TEB
   (and in Wine's). Windows reports an overflow against it, and Wine's fault handler tests a stack pointer against it. */
_Static_assert(offsetof(TEB, TlsSlots) == 0x1480, "the 64-bit TEB layout");
static void **deallocationStack(void) {
    return (void **)((char *)NtCurrentTeb() + offsetof(TEB, TlsSlots)) - 1;
}

/* The creating thread takes the stack of thread id, before CreateThread. Only one thread takes host memory at a time:
   the main thread before thread 0 starts, then the thread that the game's scheduler lets run. So lowTake needs no
   lock. */
static void takeStack(int id) {
    unsigned char *low;
    DWORD before;
    gLowUsed = (gLowUsed + 0xFFFu) & ~0xFFFu; /* VirtualProtect takes whole pages */
    low = lowTake(STACK_GUARD + STACK_ROOM + HOST_STACK);
    if (!VirtualProtect(low, STACK_GUARD, PAGE_NOACCESS, &before)) {
        port_fatal("host thread %d: cannot protect the low end of its stack at 0x%llX: Windows error %lu", id,
                   (unsigned long long)(uintptr_t)low, (unsigned long)GetLastError());
    }
    gStack[id].low = (uintptr_t)low;
    gStack[id].top = (uintptr_t)low + STACK_GUARD + STACK_ROOM + HOST_STACK;
}

/* The checks of a game thread's stack [low, high), with the address of a local. Each failure stops by name. */
static void checkStackRange(int id, uintptr_t low, uintptr_t high, uintptr_t here) {
    if (low == 0 || low > here || here >= high) {
        port_fatal("host thread %d: invalid stack bounds [0x%llX, 0x%llX) for a local at 0x%llX", id,
                   (unsigned long long)low, (unsigned long long)high, (unsigned long long)here);
    }
    if (low < LOW_ID_END) {
        port_fatal("host thread %d: stack [0x%llX, 0x%llX) is below 0x10000000. The game reads a word below 0x10000000 "
                   "as an asset id, so its stacks must be in the host range at 0x%08X. Please report this.",
                   id, (unsigned long long)low, (unsigned long long)high, (unsigned)PORT_HOST_LOW_BASE);
    }
    if (high > 0x100000000ull) {
        port_fatal("host thread %d: stack [0x%llX, 0x%llX) extends above 4 GB. The game keeps addresses of locals in "
                   "32-bit words.", id, (unsigned long long)low, (unsigned long long)high);
    }
}

/* Runs on the game's stack, before any game code. It reads the bounds from the TEB, so it also checks the move. */
static void checkLowStack(int id) {
    char here;
    uintptr_t low = (uintptr_t)*deallocationStack();
    uintptr_t high = (uintptr_t)((NT_TIB *)NtCurrentTeb())->StackBase;
    if (gLogMemMap) {
        port_log("memmap stack thread=%d low=0x%llX high=0x%llX", id, (unsigned long long)low, (unsigned long long)high);
    }
    checkStackRange(id, low, high, (uintptr_t)&here);
}

/* hostStackRun(top, fn, arg) calls fn(arg) on the stack that ends at top (16-byte aligned), and returns on the
   caller's stack when fn returns. The frame at the top of the new stack is a machine frame (.seh_pushframe) that holds
   the caller's return address and stack pointer, so the Windows unwinder can step from the new stack back to the old
   one. Its handler, hostStackHandler, is the end of the exception search on the new stack. hostStackRun returns with
   a ret from the caller's return-address slot, not with a jump. Each call then has its ret, as the hardware shadow
   stack of Windows (CET) requires: a jump leaves the return address of hostStackRun on the shadow stack, and the
   next ret of the caller faults. */
void hostStackRun(uintptr_t top, void (*fn)(void *), void *arg);
__asm__(".text\n"
        ".def hostStackRun; .scl 2; .type 32; .endef\n"
        ".globl hostStackRun\n"
        ".p2align 4\n"
        ".seh_proc hostStackRun\n"
        "hostStackRun:\n"
        "    movq (%rsp), %rax\n"
        "    movq %rax, -48(%rcx)\n" /* the machine frame: RIP, CS, EFLAGS, RSP and SS */
        "    movq $0, -40(%rcx)\n"
        "    movq $0, -32(%rcx)\n"
        "    leaq 8(%rsp), %rax\n"
        "    movq %rax, -24(%rcx)\n"
        "    movq $0, -16(%rcx)\n"
        "    leaq -48(%rcx), %rsp\n"
        "    .seh_pushframe\n"
        "    subq $32, %rsp\n" /* the callee's home space */
        "    .seh_stackalloc 32\n"
        "    .seh_endprologue\n"
        "    movq %r8, %rcx\n"
        "    callq *%rdx\n"
        "    movq 56(%rsp), %rsp\n" /* the caller's stack pointer after the return, from the machine frame */
        "    subq $8, %rsp\n"       /* the caller's return address is still in its slot */
        "    retq\n"
        "    .seh_handler hostStackHandler, @except\n"
        "    .seh_endproc\n");

/* An exception that no frame of the game's stack handled. On the stack that CreateThread chose, the thread's start
   would call UnhandledExceptionFilter and end the process with the exception code; that frame is on the old stack,
   outside the TEB's bounds, so the search stops here and does the same. The filter calls onFault. */
__attribute__((used)) static EXCEPTION_DISPOSITION hostStackHandler(EXCEPTION_RECORD *record, void *frame,
                                                                     CONTEXT *context, void *dispatch) {
    EXCEPTION_POINTERS pointers = {record, context};
    (void)frame, (void)dispatch;
    if (record->ExceptionFlags & (EXCEPTION_UNWINDING | EXCEPTION_EXIT_UNWIND)) {
        return ExceptionContinueSearch;
    }
    switch (UnhandledExceptionFilter(&pointers)) {
    case EXCEPTION_CONTINUE_EXECUTION:
        return ExceptionContinueExecution;
    case EXCEPTION_CONTINUE_SEARCH:
        return ExceptionContinueSearch; /* a debugger takes the second chance */
    default:
        fflush(stderr);
        TerminateProcess(GetCurrentProcess(), record->ExceptionCode);
        return ExceptionContinueSearch;
    }
}
#endif

/* Thread 0 and every thread created later run this before they can run game code. In the 64-bit build it runs on
   the game's stack (threadMain): it keeps the overflow room there, then checks the stack. */
static void hostThread(void *p) {
    int id = (int)(intptr_t)p;
#ifdef PORT_64BIT
    ULONG room = STACK_GUARANTEE;
    if (!SetThreadStackGuarantee(&room)) {
        port_fatal("host thread %d: SetThreadStackGuarantee failed: Windows error %lu", id,
                   (unsigned long)GetLastError());
    }
    checkLowStack(id);
    if (id == 0) {
        gGameEntry();
        return;
    }
#endif
    host_setFloatModes();
    waitFor(gSem[id], "a host thread's first switch");
    gStart[id].entry(gStart[id].arg);
    port_fatal("a host thread's entry returned");
}

static DWORD WINAPI threadMain(void *p) {
#ifdef PORT_64BIT
    int id = (int)(intptr_t)p;
    NT_TIB *tib = (NT_TIB *)NtCurrentTeb();
    void **deallocation = deallocationStack();
    void *base = tib->StackBase, *limit = tib->StackLimit, *reserved = *deallocation;
    unsigned char *guard = (unsigned char *)gStack[id].low + STACK_GUARD + STACK_ROOM - 0x1000u;
    DWORD before;
    if (!VirtualProtect(guard, 0x1000u, PAGE_READWRITE | PAGE_GUARD, &before)) {
        port_fatal("host thread %d: cannot protect the guard page of its stack at 0x%llX: Windows error %lu", id,
                   (unsigned long long)(uintptr_t)guard, (unsigned long)GetLastError());
    }
    tib->StackBase = (void *)gStack[id].top;
    tib->StackLimit = (void *)(gStack[id].low + STACK_GUARD + STACK_ROOM);
    *deallocation = (void *)gStack[id].low;
    hostStackRun(gStack[id].top, hostThread, p);
    /* Only thread 0 returns. Its exit frees the stack that CreateThread chose, so the TEB names that stack again. */
    tib->StackBase = base;
    tib->StackLimit = limit;
    *deallocation = reserved;
#else
    hostThread(p);
#endif
    return 0;
}

static HANDLE createGameThread(int id) {
#ifdef PORT_64BIT
    HANDLE thread = CreateThread(NULL, OS_STACK, threadMain, (void *)(intptr_t)id, STACK_SIZE_PARAM_IS_A_RESERVATION,
                                 NULL);
#else
    HANDLE thread = CreateThread(NULL, HOST_STACK, threadMain, (void *)(intptr_t)id,
                                 STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
#endif
    if (thread == NULL) {
        port_fatal("CreateThread failed: Windows error %lu", (unsigned long)GetLastError());
    }
    return thread;
}

#ifdef PORT_64BIT
void host_runOnLowStack(void (*entry)(void)) {
    gGameEntry = entry;
    takeStack(0);
    HANDLE thread = createGameThread(0);
    waitFor(thread, "the game's start thread");
    CloseHandle(thread);
}
#endif

int host_threadCreate(void (*entry)(void *), void *arg) {
    int id = gThreadCount++;
    if (id >= MAX_HOST_THREADS) {
        port_fatal("too many threads");
    }
    gSem[id] = newSemaphore();
    gStart[id].entry = entry;
    gStart[id].arg = arg;
#ifdef PORT_64BIT
    takeStack(id);
#endif
    CloseHandle(createGameThread(id)); /* detached */
    return id;
}

void host_threadSwitch(int from, int to) {
    if (from == to) {
        return;
    }
    if (!ReleaseSemaphore(gSem[to], 1, NULL)) {
        port_fatal("host thread switch %d to %d: ReleaseSemaphore failed: Windows error %lu", from, to,
                   (unsigned long)GetLastError());
    }
    waitFor(gSem[from], "a host thread switch");
}

/* The Windows launcher does not set PORT_STALL_FD (port/include/port/host.h). */
void port_stallStart(void) {
}

void port_stall(unsigned long long start, const char *thread, const char *call) {
    (void)start, (void)thread, (void)call;
}

void port_stallField(void) {
}

unsigned long long host_nanoseconds(void) {
    static LARGE_INTEGER freq;
    LARGE_INTEGER now;
    unsigned long long f, c;
    if (freq.QuadPart == 0) {
        QueryPerformanceFrequency(&freq);
    }
    QueryPerformanceCounter(&now);
    f = (unsigned long long)freq.QuadPart;
    c = (unsigned long long)now.QuadPart;
    return c / f * 1000000000ull + c % f * 1000000000ull / f;
}

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

void host_sleepUntil(unsigned long long ns) {
    static HANDLE timer;
    static int tried;
    unsigned long long now = host_nanoseconds();
    LARGE_INTEGER due;
    if (ns <= now) {
        return;
    }
    if (!tried) {
        tried = 1;
        timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    }
    if (timer != NULL) {
        due.QuadPart = -(LONGLONG)((ns - now + 99) / 100); /* relative, in 100 ns units */
        if (SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE)) {
            waitFor(timer, "the sleep timer");
            return;
        }
    }
    Sleep((DWORD)((ns - now + 999999) / 1000000));
}

unsigned host_readFileTo(const char *path, unsigned addr, unsigned max) {
    FILE *f = fopen(path, "rb");
    size_t n;
    if (f == NULL) {
        port_fatal("cannot open %s: %s", path, strerror(errno));
    }
    n = fread((void *)(uintptr_t)addr, 1, max, f);
    fclose(f);
    return (unsigned)n;
}

void host_exit(int code) {
    fflush(stderr);
    _exit(code);
}

unsigned long port_parseUnsigned(const char *s) {
    return strtoul(s, NULL, 0);
}

/* tools/oschannel.py passes decimal HANDLEs, which are wider than unsigned
   long on Win64. The CRT takes ownership once, even on repeated pad polls.
   Game threads run one at a time and keep these channels until exit. */
typedef struct { char text[16]; } LiveDescriptor;

static const char *liveDescriptor(LiveDescriptor *out, const char *name, const char *value, int messages) {
    if (!value) return NULL;
    if (*out->text) return out->text;
    char *end;
    errno = 0;
    unsigned long long number = strtoull(value, &end, 10);
    if (*value < '0' || *value > '9' || *end || !number || errno == ERANGE || number > UINTPTR_MAX)
        port_fatal("invalid pipe handle in %s", name);
    HANDLE pipe = (HANDLE)(uintptr_t)number;
    DWORD flags;
    if (!GetNamedPipeInfo(pipe, &flags, NULL, NULL, NULL))
        port_fatal("cannot query %s: Windows error %lu", name, GetLastError());
    if (!!(flags & PIPE_TYPE_MESSAGE) != messages)
        port_fatal("wrong pipe type for %s", name);
    if (messages) {
        DWORD mode = PIPE_READMODE_MESSAGE | PIPE_NOWAIT;
        if (!SetNamedPipeHandleState(pipe, &mode, NULL, NULL))
            port_fatal("cannot set %s to nonblocking message mode: Windows error %lu", name, GetLastError());
    }
    int fd = _open_osfhandle((intptr_t)pipe, _O_BINARY | _O_RDWR);
    if (fd < 0) port_fatal("cannot open %s: %s", name, strerror(errno));
    snprintf(out->text, sizeof(out->text), "%d", fd);
    return out->text;
}

/* Keep the launcher's exact path even if the profile name cannot be
   represented in the CRT code page. cont.c passes it back to host_fileOpen. */
static wchar_t liveSeedWide[32768];
static char liveSeed[3 * 32768];

const char *host_getenv(const char *name) {
    static LiveDescriptor pad, video, audio, quit, save, mix;
    int av = getenv("PORT_ORACLE_AV_OUT") != NULL;

    /* Keep the export value separate so that looking up another variable cannot overwrite it. */
    if (strcmp(name, "PORT_ORACLE_EEPROM_OUT") == 0) {
        enum { capacity = 32768 }; /* Windows environment value plus the terminator */
        static wchar_t wide[capacity];
        static char utf8[3 * capacity]; /* at most three bytes per UTF-16 code unit */
        SetLastError(ERROR_SUCCESS);
        DWORD length = GetEnvironmentVariableW(L"PORT_ORACLE_EEPROM_OUT", wide, capacity);
        if (length == 0) {
            DWORD error = GetLastError();
            if (error == ERROR_SUCCESS) return "";
            if (error != ERROR_ENVVAR_NOT_FOUND) port_log("cannot read PORT_ORACLE_EEPROM_OUT (Windows error %lu)", error);
            return NULL;
        }
        if (length >= capacity ||
            !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1, utf8, sizeof(utf8), NULL, NULL)) {
            port_log("cannot convert PORT_ORACLE_EEPROM_OUT to UTF-8");
            return NULL;
        }
        return utf8;
    }

    /* Recorded runs use the software path and never connect to live device bridges. */
    if ((strncmp(name, "PORT_LIVE_", sizeof("PORT_LIVE_") - 1) == 0 ||
         strcmp(name, "PORT_REALTIME") == 0) &&
        (av || getenv("PORT_ORACLE_REPLAY") != NULL)) {
        return NULL;
    }
    if (av && (strcmp(name, "PORT_PICTURE") == 0 || strcmp(name, "PORT_AUDIO_MIXER") == 0)) {
        return "1";
    }
    if (!strcmp(name, "PORT_LIVE_PAD_FD"))
        return liveDescriptor(&pad, name, getenv("PORT_LIVE_PAD_FD"), 0);
    if (!strcmp(name, "PORT_LIVE_VIDEO_FD"))
        return liveDescriptor(&video, name, getenv("PORT_LIVE_VIDEO_FD"), 0);
    if (!strcmp(name, "PORT_LIVE_AUDIO_FD"))
        return liveDescriptor(&audio, name, getenv("PORT_LIVE_AUDIO_FD"), 1);
    if (!strcmp(name, "PORT_LIVE_QUIT_FD"))
        return liveDescriptor(&quit, name, getenv("PORT_LIVE_QUIT_FD"), 0);
    if (!strcmp(name, "PORT_LIVE_SAVE_FD"))
        return liveDescriptor(&save, name, getenv("PORT_LIVE_SAVE_FD"), 0);
    if (!strcmp(name, "PORT_LIVE_MIX_FD"))
        return liveDescriptor(&mix, name, getenv("PORT_LIVE_MIX_FD"), 1);
    /* Windows has no pipe presenter for RT64. Do not use the
       launcher's HANDLE as a CRT descriptor. */
    if ((!strcmp(name, "PORT_LIVE_RDP_FD") || !strcmp(name, "PORT_RT64_REPLAY_FD") ||
         !strcmp(name, "PORT_RT64_COMPARE_FD")) && getenv(name))
        port_fatal("%s: the RT64 pipe is not available on Windows", name);
    if (!strcmp(name, "PORT_LIVE_EEPROM")) {
        SetLastError(ERROR_SUCCESS);
        DWORD length = GetEnvironmentVariableW(L"PORT_LIVE_EEPROM", liveSeedWide, 32768);
        if (!length && GetLastError() == ERROR_ENVVAR_NOT_FOUND) return NULL;
        if (!length || length >= 32768 ||
            !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, liveSeedWide, -1, liveSeed, sizeof(liveSeed), NULL, NULL))
            port_fatal("invalid PORT_LIVE_EEPROM path");
        return liveSeed;
    }
    return getenv(name);
}

/* The launcher resolves and locks the file, but only the launcher may have
   long paths enabled. GetFullPathNameW itself can have a MAX_PATH limit,
   so use it only for relative names. Leave explicit device paths alone. */
static int openLiveSeed(void) {
    static WCHAR full[PATHCCH_MAX_CCH + 6];
    WCHAR *path = liveSeedWide;
    if (!wcsncmp(path, L"\\\\?\\", 4) || !wcsncmp(path, L"\\\\.\\", 4))
        return _wopen(path, _O_RDONLY | _O_BINARY);

    /* Leave space for the prefix. UNC replaces two leading slashes with
       eight characters. PathCch handles dots but not forward slashes. */
    WCHAR *absolute = full + 6;
    for (WCHAR *p = path; *p; p++)
        if (*p == L'/') *p = L'\\';
    if (!wcsncmp(path, L"\\\\", 2) || (path[1] == L':' && path[2] == L'\\')) {
        if (FAILED(PathCchCanonicalizeEx(absolute, PATHCCH_MAX_CCH, path, PATHCCH_ALLOW_LONG_PATHS)))
            return -1;
    } else {
        DWORD length = GetFullPathNameW(path, PATHCCH_MAX_CCH, absolute, NULL);
        if (!length || length >= PATHCCH_MAX_CCH) return -1;
    }
    /* PathCch can already supply the prefix for long paths. */
    if (!wcsncmp(absolute, L"\\\\?\\", 4)) return _wopen(absolute, _O_RDONLY | _O_BINARY);
    if (!wcsncmp(absolute, L"\\\\", 2)) {
        absolute -= 6;
        wmemcpy(absolute, L"\\\\?\\UNC\\", 8);
    } else {
        absolute -= 4;
        wmemcpy(absolute, L"\\\\?\\", 4);
    }
    return _wopen(absolute, _O_RDONLY | _O_BINARY);
}

/* Binary mode: the text mode of the C library would change the bytes of the oracle's files. */
int host_fileOpen(const char *path, int write) {
    if (!write && path == liveSeed) return openLiveSeed();
    return write ? _open(path, _O_WRONLY | _O_CREAT | _O_TRUNC | _O_BINARY, _S_IREAD | _S_IWRITE)
                 : _open(path, _O_RDONLY | _O_BINARY);
}

int host_fileCreateNew(const char *path) {
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
    wchar_t *wide;
    HANDLE file;
    int fd;
    if (count == 0) {
        errno = EILSEQ;
        return -1;
    }
    wide = malloc((size_t)count * sizeof(*wide));
    if (wide == NULL) {
        return -1;
    }
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, count)) {
        free(wide);
        errno = EILSEQ;
        return -1;
    }
    /* Refuse the name itself, even if it is a link whose target does not exist. */
    file = CreateFileW(wide, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        free(wide);
        switch (error) {
        case ERROR_FILE_EXISTS:
        case ERROR_ALREADY_EXISTS:
            errno = EEXIST;
            break;
        case ERROR_PATH_NOT_FOUND:
        case ERROR_FILE_NOT_FOUND:
            errno = ENOENT;
            break;
        case ERROR_ACCESS_DENIED:
        case ERROR_SHARING_VIOLATION:
            errno = EACCES;
            break;
        case ERROR_DISK_FULL:
            errno = ENOSPC;
            break;
        default:
            errno = EIO;
        }
        return -1;
    }
    free(wide);
    /* On success the descriptor owns the handle and host_fileClose closes it. */
    fd = _open_osfhandle((intptr_t)file, _O_WRONLY | _O_BINARY);
    if (fd < 0) {
        CloseHandle(file);
    }
    return fd;
}

int host_fileRead(int fd, void *dst, unsigned size) {
    unsigned done = 0;
    while (done < size) {
        int n = _read(fd, (char *)dst + done, size - done);
        if (n <= 0) {
            return (int)done;
        }
        done += (unsigned)n;
    }
    return (int)done;
}

int host_fileWrite(int fd, const void *src, unsigned size) {
    return _write(fd, src, size);
}

void host_fileClose(int fd) {
    _close(fd);
}

/* The game submits one AI DMA at a time (sp.c). One message holds the
   little-endian rate followed by the original big-endian stereo samples. */
int host_liveAudio(int fd, unsigned rate, const void *samples, unsigned bytes, int deviceAhead) {
    static unsigned char packet[sizeof(rate) + 0x40000];
    HANDLE pipe = (HANDLE)_get_osfhandle(fd);
    unsigned char ahead;
    DWORD n;
    while (ReadFile(pipe, &ahead, 1, &n, NULL)) {
        if (!n) return 0;
        deviceAhead = ahead != 0;
    }
    if (GetLastError() != ERROR_NO_DATA) return 0;

    /* PIPE_NOWAIT on a message pipe writes all or nothing. Never retry
       a full pipe or send the rest of a packet as a second message. */
    if (bytes > sizeof(packet) - sizeof(rate)) port_fatal("live audio DMA too large: %u", bytes);
    memcpy(packet, &rate, sizeof(rate));
    memcpy(packet + sizeof(rate), samples, bytes);
    if (!WriteFile(pipe, packet, sizeof(rate) + bytes, &n, NULL) && GetLastError() == ERROR_BROKEN_PIPE)
        return 0;
    return deviceAhead;
}

/* The volume channel is a message pipe in nonblocking mode (liveDescriptor). Read the next message. A message longer
   than the buffer reads as ERROR_MORE_DATA: keep its first bytes and drop its rest. An empty message is skipped. */
int host_liveMix(int fd, char *text, unsigned size) {
    HANDLE pipe = (HANDLE)_get_osfhandle(fd);
    char rest[64];
    DWORD n;
    BOOL read;
    int empty = 0;
    while ((read = ReadFile(pipe, text, size, &n, NULL)) && n == 0 && ++empty < 64) {
        /* an empty message: the next one */
    }
    if (read) return (int)n;
    if (GetLastError() == ERROR_NO_DATA) return 0;
    if (GetLastError() != ERROR_MORE_DATA) return -1;
    while (!ReadFile(pipe, rest, sizeof(rest), &n, NULL)) {
        if (GetLastError() != ERROR_MORE_DATA) return -1;
    }
    return (int)size;
}

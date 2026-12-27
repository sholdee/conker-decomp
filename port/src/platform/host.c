/*
 * The host side of the platform layer (port/include/port/host.h). It uses the C library and POSIX, and no game
 * header, so it is built without -malign-double (ADR 0010).
 */
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include "port/host.h"
#include "port/memory.h"
#include "stale.h"

#include <errno.h>
#include <execinfo.h>
#include <ucontext.h>
#include <fcntl.h>
#include <inttypes.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <poll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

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

/* The sanitizers' stack trace, in the Debug build. */
extern void __sanitizer_print_stack_trace(void) __attribute__((weak));

static void stackTrace(void) {
    if (__sanitizer_print_stack_trace != NULL) {
        __sanitizer_print_stack_trace();
    }
}

void port_onStop(const char *why) __attribute__((weak));

/*
 * PORT_DUMP=FILE: at the stop, write the game's memory for port/tools/valuecheck.py. The file is "PDMP", then
 * for each readable mapping from the N64 RAM (0x80000000) up to the end of the program's data: its address,
 * its size (two u32) and its bytes, in host order. It holds game data: keep it in build/, never commit it.
 */
extern char _end[];

#if PORT_H
/* The program image, for rule R3 of the rewrite's high mode (port/tools/idorewrite.py --high-pointers): a pointer
   result of a game's indirect call inside this range keeps its 64 bits, and any other gets PORT_H + its low 32 bits.
   On Linux the linker gives the range. The macOS build reads it from the main image's header. */
extern char __executable_start[];
const char *const port_imageStart = __executable_start;
const char *const port_imageEnd = _end;
#endif

/* A plain copy that the address sanitizer does not check: the dump also reads the redzones of globals. */
__attribute__((no_sanitize("address"))) static void rawCopy(unsigned char *dst, const volatile unsigned char *src,
                                                          size_t n) {
    size_t i;
    for (i = 0; i < n; i++) {
        dst[i] = src[i];
    }
}

static void dumpMemory(void) {
    static unsigned char chunk[0x10000];
    const char *path = getenv("PORT_DUMP");
    FILE *maps, *out;
    char line[256];
    if (path == NULL || (maps = fopen("/proc/self/maps", "r")) == NULL) {
        return;
    }
    out = fopen(path, "wb");
    if (out == NULL) {
        fclose(maps);
        return;
    }
    fwrite("PDMP", 1, 4, out);
    while (fgets(line, sizeof(line), maps) != NULL) {
        char perms[8];
#ifdef PORT_64BIT
        uintptr_t lo, hi;
        int fields = sscanf(line, "%" SCNxPTR "-%" SCNxPTR " %7s", &lo, &hi, perms);
#else
        /* Keep the i386 format string byte-identical. SCNxPTR there is "x". */
        unsigned long lo, hi;
        int fields = sscanf(line, "%lx-%lx %7s", &lo, &hi, perms);
#endif
        if (fields != 3 || perms[0] != 'r') {
            continue;
        }
        if (lo < PORT_H + PORT_RAM_BASE || lo >= (uintptr_t)_end) {
            continue;
        }
        if (hi > (uintptr_t)_end) {
            hi = (uintptr_t)_end;
        }
        {
            unsigned head[2];
            head[0] = (unsigned)lo;
            head[1] = (unsigned)(hi - lo);
            fwrite(head, 4, 2, out);
            for (; lo < hi; lo += sizeof(chunk)) {
                size_t n = hi - lo < sizeof(chunk) ? hi - lo : sizeof(chunk);
                rawCopy(chunk, (const volatile unsigned char *)(uintptr_t)lo, n);
                fwrite(chunk, 1, n, out);
            }
        }
    }
    fclose(out);
    fclose(maps);
}

static void stopping(const char *why) {
    static int once;
    if (!once) {
        once = 1;
        port_staleRelease(); /* the output and the dump read the game's memory */
        if (port_onStop != NULL) {
            port_onStop(why);
        }
        dumpMemory();
    }
}

void port_fatal(const char *fmt, ...) {
    va_list ap;
    char msg[256];
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    fprintf(stderr, "conker: %s\n", msg);
    stopping(msg);
    stackTrace();
    abort();
}

void port_trapStub(const char *name) {
    char msg[160];
    fprintf(stderr, "conker: trap stub: %s\n", name);
    snprintf(msg, sizeof(msg), "trap stub %s", name);
    stopping(msg);
    stackTrace();
    abort();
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

void host_mapFixed(unsigned addr, unsigned size, int prot, const char *what) {
    int p = prot == 0 ? PROT_NONE : prot == 1 ? PROT_READ : PROT_READ | PROT_WRITE;
    void *want = port_hostPtr(addr);
    void *got = mmap(want, size, p, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE | MAP_NORESERVE, -1, 0);
    if (got != want) {
        port_fatal("cannot map %s at 0x%08X (0x%X bytes): %s", what, addr, size,
                   got == MAP_FAILED ? strerror(errno) : "the kernel chose another address");
    }
    if (gMapCount < sizeof(gMaps) / sizeof(gMaps[0])) {
        gMaps[gMapCount].addr = addr;
        gMaps[gMapCount].size = size;
        gMaps[gMapCount].what = what;
        gMapCount++;
    }
}

#ifdef PORT_64BIT
/* The 64-bit build: host_alloc takes memory from a fixed range below 4 GB (PORT_HOST_LOW_BASE), mapped at the
   first use. Game code keeps the addresses of host_alloc memory in 32-bit words. malloc gives no address that is
   sure to fit one: its brk heap starts at a random place in the 1 GB above the brk floor (below), so it can grow
   past 4 GB, and on a thread other than the first it uses a per-thread arena near
   0x7F0000000000. So the raw malloc sites of the port and host_bufAlloc and host_bufResize (below) keep host-only
   buffers, whose addresses never go into a 32-bit word. Nothing in the range is freed: each block has its size
   before it, for host_resize. A buffer that grows many times must not live here: the oracle's output buffer of a
   long replay filled the range (at record 45,456), so it is a host_bufResize buffer.

   The fixed ranges (port/memory.h) must be free when host_mapFixed maps them, in every 64-bit build. Code that
   runs before main can allocate: the runtime of the undefined-behavior sanitizer calls malloc, and the brk heap
   then grows from where the kernel started it. So the program has a section at PORT_BRK_FLOOR, above every fixed
   range (CMakeLists.txt, PORT_LOW_LINK). The kernel starts the brk heap above the program's highest section, so
   the brk heap never reaches a fixed range. The other allocations of the C library and the sanitizer map near the
   top of the address space. */
__attribute__((section(".port_brk_floor"), used)) static char gBrkFloor[16];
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
    p = (unsigned char *)port_hostPtr(PORT_HOST_LOW_BASE + gLowUsed);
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

/* Writes a message with write(2) only: the handler runs in a signal. */
static void say(const char *s) {
    ssize_t r = write(2, s, strlen(s));
    (void)r;
}

static void hex(char *dst, unsigned v) {
    int i;
    for (i = 7; i >= 0; i--, v >>= 4) {
        dst[i] = "0123456789ABCDEF"[v & 0xF];
    }
    dst[8] = 0;
}

static struct sigaction gOldSegv, gOldBus;

#ifdef PORT_64BIT
/* The guard page of each low host stack (setLowStack), by host thread: 0 is the game's start (main), N the thread
   of host_threadCreate. */
#define MAX_GUARDS 33
static unsigned gGuard[MAX_GUARDS];
#endif

static void onFault(int sig, siginfo_t *info, void *uctx) {
    unsigned addr = (unsigned)(uintptr_t)info->si_addr;
    char buf[16];
    unsigned i;
#ifdef PORT_64BIT
    /* A stack overflow faults in the guard page. The handler runs on the thread's alternate signal stack. */
    for (i = 0; i < MAX_GUARDS; i++) {
        if (gGuard[i] != 0 && (uintptr_t)info->si_addr - PORT_H - gGuard[i] < 0x1000u) {
            say("conker: stack overflow on thread ");
            buf[0] = (char)('0' + i / 10);
            buf[1] = (char)('0' + i % 10);
            buf[2] = 0;
            say(i < 10 ? buf + 1 : buf);
            say(" (guard page at 0x");
            hex(buf, gGuard[i]);
            say(buf);
            say(")\n");
            stopping("a stack overflow");
            sigaction(sig, &gOldSegv, NULL);
            return;
        }
    }
#endif
    if (sig == SIGSEGV && port_staleFault(info->si_addr, uctx)) {
        return; /* stale picture memory: the trap handled it */
    }
#ifdef PORT_64BIT
    /* The 64-bit build: an address outside the 4 GB window (port/memory.h) is in no trap stub and in no fixed range.
       Give all 64 bits. */
    if (!port_inWindow(info->si_addr)) {
        say(sig == SIGSEGV ? "conker: segmentation fault at 0x" : "conker: bus error at 0x");
        hex(buf, (unsigned)((uintptr_t)info->si_addr >> 32));
        say(buf);
        hex(buf, addr);
        say(buf);
        goto instruction;
    }
#endif
    if (addr >= PORT_TRAP_BASE && &port_dataStubCount != NULL &&
        addr < PORT_TRAP_BASE + port_dataStubCount * PORT_TRAP_SLOT) {
        say("conker: trap stub (data): ");
        say(port_dataStubNames[(addr - PORT_TRAP_BASE) / PORT_TRAP_SLOT]);
        say(" at 0x");
        hex(buf, addr);
        say(buf);
        say("\n");
        stackTrace(); /* not async-signal-safe, but the program stops here anyway */
        abort();
    }
    say(sig == SIGSEGV ? "conker: segmentation fault at 0x" : "conker: bus error at 0x");
    hex(buf, addr);
    say(buf);
    for (i = 0; i < gMapCount; i++) {
        if (addr - gMaps[i].addr < gMaps[i].size) {
            say(" (in ");
            say(gMaps[i].what);
            say(")");
        }
    }
#ifdef PORT_64BIT
instruction:
    say(" (instruction 0x");
    hex(buf, (unsigned)((uintptr_t)((ucontext_t *)uctx)->uc_mcontext.gregs[REG_RIP] >> 32));
    say(buf);
    hex(buf, (unsigned)((ucontext_t *)uctx)->uc_mcontext.gregs[REG_RIP]);
#else
    say(" (instruction 0x");
    hex(buf, (unsigned)((ucontext_t *)uctx)->uc_mcontext.gregs[REG_EIP]);
#endif
    say(buf);
    say(")\n");
    {
        void *frames[32];
        int n = backtrace(frames, 32);
        backtrace_symbols_fd(frames, n, 2);
    }
    stopping("a fault"); /* the oracle's output and the checks, written before the program ends */
    /* The handler that was there before (the sanitizer's, or the default) reports the rest. */
    sigaction(sig, sig == SIGSEGV ? &gOldSegv : &gOldBus, NULL);
}

/* A sanitizer report is a stop too: the oracle writes its records and the ROM data check runs, as at a trap stub.
   The sanitizers call this before they end the program, in the Debug build. */
extern void __sanitizer_set_death_callback(void (*callback)(void)) __attribute__((weak));
static void onSanitizerReport(void) {
    stopping("sanitizer report");
}

void host_installFaultHandler(void) {
    struct sigaction sa;
    if (__sanitizer_set_death_callback != NULL) {
        __sanitizer_set_death_callback(onSanitizerReport);
    }
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = onFault;
#ifdef PORT_64BIT
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK; /* an overflowed stack has no room for the handler */
#else
    sa.sa_flags = SA_SIGINFO;
#endif
    sigaction(SIGSEGV, &sa, &gOldSegv);
    sigaction(SIGBUS, &sa, &gOldBus);
}

/* Host threads, one at a time. Each has a semaphore; a switch posts the next thread's and waits on its own. */
#define MAX_HOST_THREADS 32
#define HOST_STACK (8u << 20) /* game code at -O0 with the address sanitizer needs far more than the N64's */
static sem_t gSem[MAX_HOST_THREADS];
static struct {
    void (*entry)(void *);
    void *arg;
    int id;
} gStart[MAX_HOST_THREADS];
static int gThreadCount;

/* MXCSR bit 15 is flush-to-zero (FTZ) and bit 6 is denormals-are-zero (DAZ). By default both are clear, so a tiny
   result is a denormal and a denormal operand keeps its value, as on the reference that made the recordings
   (ADR 0002). The build option PORT_FLUSH_DENORMALS sets both, which is close to the console's FS mode
   (ADR 0010). Both are set or cleared explicitly, so no inherited state changes the outcome. */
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

void host_threadsInit(void) {
    sem_init(&gSem[0], 0, 0);
    gThreadCount = 1;
    host_setFloatModes();
}

#ifdef PORT_64BIT
/* The 64-bit build: each host thread runs on a stack below 4 GB, because game code keeps the addresses of
   locals in 32-bit words. The lowest page of each stack has no access, so an overflow faults. */
static void setLowStack(pthread_attr_t *attr, int id) {
    unsigned char *stack;
    gLowUsed = (gLowUsed + 0xFFFu) & ~0xFFFu; /* mprotect takes whole pages */
    stack = lowTake(HOST_STACK + 0x1000u);
    if (mprotect(stack, 0x1000u, PROT_NONE) != 0) {
        port_fatal("cannot protect the guard page of a host stack: %s", strerror(errno));
    }
    gGuard[id] = (unsigned)(uintptr_t)stack;
    pthread_attr_setstack(attr, stack + 0x1000u, HOST_STACK);
}

/* Each host thread gets an alternate signal stack, so that the fault handler can run after an overflow. The
   creating thread takes the memory, because the new thread runs at once, beside it. */
#define ALT_STACK 0x40000u
static void *gAlt[MAX_HOST_THREADS];

static void setAltStack(void *mem) {
    stack_t ss;
    ss.ss_sp = mem;
    ss.ss_size = ALT_STACK;
    ss.ss_flags = 0;
    if (sigaltstack(&ss, NULL) != 0) {
        port_fatal("cannot set the alternate signal stack: %s", strerror(errno));
    }
}

/* p is the address of the entry pointer: ISO C converts no function pointer to an object pointer. */
static void *runLow(void *p) {
    setAltStack(gAlt[0]);
    (*(void (**)(void))p)();
    return NULL;
}

void host_runOnLowStack(void (*entry)(void)) {
    pthread_attr_t attr;
    pthread_t thread;
    pthread_attr_init(&attr);
    setLowStack(&attr, 0);
    gAlt[0] = lowTake(ALT_STACK);
    if (pthread_create(&thread, &attr, runLow, &entry) != 0) {
        port_fatal("pthread_create failed");
    }
    pthread_attr_destroy(&attr);
    pthread_join(thread, NULL);
}
#endif

static void *threadMain(void *p) {
    int id = (int)(intptr_t)p;
#ifdef PORT_64BIT
    setAltStack(gAlt[id]);
#endif
    host_setFloatModes();
    while (sem_wait(&gSem[id]) != 0) {
    }
    gStart[id].entry(gStart[id].arg);
    port_fatal("a host thread's entry returned");
}

int host_threadCreate(void (*entry)(void *), void *arg) {
    pthread_attr_t attr;
    pthread_t thread;
    int id = gThreadCount++;
    if (id >= MAX_HOST_THREADS) {
        port_fatal("too many threads");
    }
    sem_init(&gSem[id], 0, 0);
    gStart[id].entry = entry;
    gStart[id].arg = arg;
    pthread_attr_init(&attr);
#ifdef PORT_64BIT
    setLowStack(&attr, id);
    gAlt[id] = lowTake(ALT_STACK);
#else
    pthread_attr_setstacksize(&attr, HOST_STACK);
#endif
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&thread, &attr, threadMain, (void *)(intptr_t)id) != 0) {
        port_fatal("pthread_create failed");
    }
    pthread_attr_destroy(&attr);
    return id;
}

void host_threadSwitch(int from, int to) {
    if (from == to) {
        return;
    }
    sem_post(&gSem[to]);
    while (sem_wait(&gSem[from]) != 0) {
    }
}

unsigned long long host_nanoseconds(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000000000ull + (unsigned long long)ts.tv_nsec;
}

static int gStallFd = -1;
static long gStallFaults; /* major faults at the start of this field */

static long majorFaults(void) {
    struct rusage usage;
    return getrusage(RUSAGE_SELF, &usage) == 0 ? usage.ru_majflt : 0;
}

void port_stallStart(void) {
    const char *name = getenv("PORT_STALL_FD");
    gStallFd = name != NULL ? (int)port_parseUnsigned(name) : -1;
    gStallFaults = majorFaults();
}

/* One write for each line: the game's threads, the renderer and the launcher share the file (O_APPEND). */
static void stallWrite(const char *line, int size) {
    static const char full[] = "stall log full thread=game\n";
    struct stat file;
    if (size <= 0 || (unsigned)size >= 192) {
        return;
    }
    if (fstat(gStallFd, &file) == 0 && file.st_size >= PORT_STALL_MAX) {
        line = full;
        size = (int)sizeof(full) - 1;
    }
    if (write(gStallFd, line, (size_t)size) != size || line == full) {
        gStallFd = -1; /* a full or failed log ends the log, not the game */
    }
}

void port_stall(unsigned long long start, const char *thread, const char *call) {
    unsigned long long end;
    char line[192];
    if (gStallFd < 0) {
        return;
    }
    end = host_nanoseconds();
    if (end - start < PORT_STALL_NS) {
        return;
    }
    stallWrite(line, snprintf(line, sizeof(line), "stall t=%.3f ms=%.1f thread=%s call=%s faults=%ld\n", end / 1e9,
                              (end - start) / 1e6, thread, call, majorFaults() - gStallFaults));
}

void port_stallField(void) {
    char line[192];
    long faults;
    if (gStallFd < 0) {
        return;
    }
    faults = majorFaults();
    if (faults > gStallFaults) {
        stallWrite(line, snprintf(line, sizeof(line), "faults t=%.3f thread=game count=%ld\n",
                                  host_nanoseconds() / 1e9, faults - gStallFaults));
    }
    gStallFaults = faults;
}

void host_sleepUntil(unsigned long long ns) {
    struct timespec ts;
    if (ns <= host_nanoseconds()) {
        return;
    }
    /* An absolute deadline on host_nanoseconds' clock: a signal that ends the sleep early (EINTR) does not move it,
       and the time that its handler takes does not add to the sleep. */
    ts.tv_sec = (time_t)(ns / 1000000000ull);
    ts.tv_nsec = (long)(ns % 1000000000ull);
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) {
    }
}

unsigned host_readFileTo(const char *path, unsigned addr, unsigned max) {
    FILE *f = fopen(path, "rb");
    size_t n;
    if (f == NULL) {
        port_fatal("cannot open %s: %s", path, strerror(errno));
    }
    n = fread(port_hostPtr(addr), 1, max, f);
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

const char *host_getenv(const char *name) {
    int av = getenv("PORT_ORACLE_AV_OUT") != NULL;

    /* Recorded runs use the software path and never connect to live device bridges. */
    if ((strncmp(name, "PORT_LIVE_", sizeof("PORT_LIVE_") - 1) == 0 ||
         strcmp(name, "PORT_REALTIME") == 0) &&
        (av || getenv("PORT_ORACLE_REPLAY") != NULL)) {
        return NULL;
    }
    if (av && (strcmp(name, "PORT_PICTURE") == 0 || strcmp(name, "PORT_AUDIO_MIXER") == 0)) {
        return "1";
    }
    return getenv(name);
}

int host_fileOpen(const char *path, int write) {
    return write ? open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644) : open(path, O_RDONLY);
}

int host_fileCreateNew(const char *path) {
    int flags = O_WRONLY | O_CREAT | O_EXCL; /* with O_CREAT, O_EXCL fails on any existing name, links included */
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    return open(path, flags, 0644);
}

int host_fileRead(int fd, void *dst, unsigned size) {
    unsigned done = 0;
    while (done < size) {
        ssize_t n = read(fd, (char *)dst + done, size - done);
        if (n <= 0) {
            return (int)done;
        }
        done += (unsigned)n;
    }
    return (int)done;
}

int host_fileWrite(int fd, const void *src, unsigned size) {
    return (int)write(fd, src, size);
}

void host_fileClose(int fd) {
    close(fd);
}

/* One packet is one AI DMA. A slow or closed device may drop a packet,
   but cannot delay the scheduler or deliver part of a stereo frame. */
int host_liveAudio(int fd, unsigned rate, const void *samples, unsigned bytes, int deviceAhead) {
    struct iovec parts[] = {{&rate, sizeof(rate)}, {(void *)samples, bytes}};
    struct msghdr msg = {.msg_iov = parts, .msg_iovlen = 2};
    unsigned char ahead;
    ssize_t received;
    while ((received = recv(fd, &ahead, 1, MSG_DONTWAIT)) == 1)
        deviceAhead = ahead != 0;
    (void)sendmsg(fd, &msg, MSG_DONTWAIT | MSG_NOSIGNAL);
    return received == 0 ? 0 : deviceAhead;
}

/* One message is one change of the volumes (SOCK_SEQPACKET). Never wait. */
int host_liveMix(int fd, char *text, unsigned size) {
    /* recv gives 0 for an empty message and at the end of the channel. After a hang-up, the messages that wait still
       come first, and then the end gives 0 at every read. A sender that ends only its own direction (shutdown) is the
       same end, but poll gives no POLLHUP for it, only POLLRDHUP. So a 0 is the end only after one of the two with no
       bytes left (FIONREAD counts the bytes of all waiting messages of a SEQPACKET socket): what waits then is empty
       messages. */
    for (;;) {
        ssize_t received = recv(fd, text, size, MSG_DONTWAIT | MSG_TRUNC);
        if (received < 0) return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? 0 : -1;
        if (received > 0) return (size_t)received > size ? (int)size : (int)received;
        struct pollfd end = {.fd = fd, .events = POLLIN | POLLRDHUP};
        int waiting = 0;
        if (poll(&end, 1, 0) == 1 && (end.revents & (POLLHUP | POLLRDHUP)) &&
            (ioctl(fd, FIONREAD, &waiting) != 0 || waiting == 0))
            return -1;
    }
}

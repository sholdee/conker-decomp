/*
 * The host side of the platform layer (port/src/platform/host.c): threads, memory maps, the clock, files and messages.
 * It has scalar types only. The platform's game side (port/src/platform/os.c and the others) sees game structs with
 * -malign-double, and must not include host-library headers (ADR 0010), so it reaches the host through this
 * header. No game file includes it.
 */
#ifndef PORT_HOST_H
#define PORT_HOST_H

/* Messages. port_fatal prints "conker: " and the message, then aborts. */
void port_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void port_fatal(const char *fmt, ...) __attribute__((format(printf, 1, 2), noreturn));
/* A trap stub (port/tools/genstubs.py) calls this. It prints the name and aborts. */
void port_trapStub(const char *name) __attribute__((noreturn));
/* Formats into a buffer, as snprintf does. */
int port_format(char *dst, unsigned size, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

/* Maps size bytes at the fixed address addr. prot: 0 no access, 1 read, 3 read and write. Fails if anything
   is mapped there already. */
void host_mapFixed(unsigned addr, unsigned size, int prot, const char *what);
/* Zeroed memory of the host, outside the program image (ADR 0012: the image holds only the game's data).
   Stops the program if there is none. */
void *host_alloc(unsigned bytes);
/* Allocates or grows host storage without clearing the new bytes. */
void *host_resize(void *ptr, unsigned bytes);
/* The same for a host-only buffer: one whose address stays in port code and never goes into a 32-bit word (the
   oracle's recordings, the picture's coverage bits, the live video buffers). host_bufAlloc gives zeroed memory, and
   host_bufResize grows it without clearing the new bytes. Both stop the program if there is none. The 64-bit build
   takes them from the C library, at any address, and a resize gives the old block back. At 32 bits every address
   fits a word, so they are host_alloc and host_resize. */
#ifdef PORT_64BIT
void *host_bufAlloc(unsigned bytes);
void *host_bufResize(void *ptr, unsigned bytes);
#else
#define host_bufAlloc host_alloc
#define host_bufResize host_resize
#endif
#ifdef PORT_64BIT
/* The 64-bit build: runs entry on a new host thread whose stack is below 4 GB, and waits for it. main runs the
   game this way, so host thread 0 has a low stack too. host_lowUsed gives the bytes of low host memory in use. */
void host_runOnLowStack(void (*entry)(void));
unsigned host_lowUsed(void);
#endif
/* Installs the fault handler that names the data stub or the mapped range of a faulting address. */
void host_installFaultHandler(void);
#ifdef _WIN32
/* Makes whole pages of mapped memory fault on every access. Returns 0 if it fails. */
int host_noAccess(void *at, unsigned size);
#endif

/* Threads that run one at a time (ADR 0007). Host thread 0 is the thread that called host_threadsInit: the
   platform's event loop. host_threadCreate makes a host thread that waits until a switch reaches it, then
   calls entry(arg). host_threadSwitch(from, to) lets `to` run and blocks `from` until a switch reaches it
   again. Each host thread sets the float modes of ADR 0010 before it runs game code. */
void host_threadsInit(void);
int host_threadCreate(void (*entry)(void *), void *arg);
void host_threadSwitch(int from, int to);
/* Sets the float modes: denormals kept, as on the reference, or flushed with PORT_FLUSH_DENORMALS. */
void host_setFloatModes(void);

/* The host clock, in nanoseconds from an arbitrary start, and a sleep until such a time. */
unsigned long long host_nanoseconds(void);
void host_sleepUntil(unsigned long long ns);

/* Long waits of a played session. If PORT_STALL_FD names an open file (port/tools/play
   sets it to stalls.log in the session folder of each recorded session), a wait that
   began at START (host_nanoseconds) and took PORT_STALL_NS or more writes one line there:
       stall t=SECONDS ms=MILLISECONDS thread=THREAD call=CALL faults=MAJOR
   t is the host clock at the end of the wait (the clock of the launcher's time.monotonic), and faults is the
   process's count of major page faults since the start of the field. A field in which that count rose writes
       faults t=SECONDS thread=game count=MAJOR
   at its end (port_stallField, at each retrace). A shorter wait, or a run without the variable, writes nothing.
   Each line is one write. When the file holds PORT_STALL_MAX bytes, the game writes one last line "stall log full"
   and then nothing. A failed write ends the log, never the game. port_stallStart reads the variable once, at the
   start. The Windows host writes nothing: its launcher does not set the variable. */
#define PORT_STALL_NS 50000000ull
#define PORT_STALL_MAX 1000000
void port_stallStart(void);
void port_stall(unsigned long long start, const char *thread, const char *call);
void port_stallField(void);

/* Reads the whole file at path into memory that host_mapFixed mapped at addr (at most max bytes). Returns
   its size. */
unsigned host_readFileTo(const char *path, unsigned addr, unsigned max);
/* An environment variable, or 0. */
const char *host_getenv(const char *name);

/* Ends the program with an exit code. */
void host_exit(int code) __attribute__((noreturn));
/* An unsigned number in decimal or 0x hexadecimal. */
unsigned long port_parseUnsigned(const char *s);
/* Called by port_fatal and port_trapStub before they abort, with the reason (the platform's oracle writes its
   output). Weak: a test can link without it. */
void port_onStop(const char *why);

/* Files for the oracle: open for reading or writing, read or write 32-bit words, close. */
int host_fileOpen(const char *path, int write);
/* Creates a new file for writing and returns its descriptor, or -1 if anything already exists at path (a file, a
   link to a file, a dangling link or a folder): the call never opens, follows or truncates an existing name. */
int host_fileCreateNew(const char *path);
int host_fileRead(int fd, void *dst, unsigned size);
int host_fileWrite(int fd, const void *src, unsigned size);
void host_fileClose(int fd);
int host_liveAudio(int fd, unsigned rate, const void *samples, unsigned bytes, int deviceAhead);
/* The volume channel of the shadow mix (PORT_LIVE_MIX_FD, src/audio/mixshadow.c). Reads the next message that waits, without
   waiting, into text. The result is its length, 0 if no message waits, or -1 if the launcher closed the channel. A
   message longer than size gives its first size bytes, and the rest of it is dropped. An empty message is skipped. */
int host_liveMix(int fd, char *text, unsigned size);

#endif

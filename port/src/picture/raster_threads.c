/* Host threads that draw the rows of one triangle. See raster_threads.h.

   The pool threads touch only what the job gives them: the images and the job's own state. They never run game
   code, and a picture task opens every page of the stale-memory trap before it draws (port_staleSuspend), so no
   pool thread can fault on a page that the trap closed. */
#include "raster_threads.h"
#include <stdint.h>

#ifdef _WIN32
#include <windows.h>
typedef CONDITION_VARIABLE Cond;
static SRWLOCK gLock = SRWLOCK_INIT;
static Cond gWake = CONDITION_VARIABLE_INIT, gDone = CONDITION_VARIABLE_INIT;
static void lock(void) { AcquireSRWLockExclusive(&gLock); }
static void unlock(void) { ReleaseSRWLockExclusive(&gLock); }
static void waitOn(Cond *cond) { SleepConditionVariableSRW(cond, &gLock, INFINITE, 0); }
static void wakeAll(Cond *cond) { WakeAllConditionVariable(cond); }
static void wakeOne(Cond *cond) { WakeConditionVariable(cond); }
#else
#include <pthread.h>
typedef pthread_cond_t Cond;
static pthread_mutex_t gLock = PTHREAD_MUTEX_INITIALIZER;
static Cond gWake = PTHREAD_COND_INITIALIZER, gDone = PTHREAD_COND_INITIALIZER;
static void lock(void) { pthread_mutex_lock(&gLock); }
static void unlock(void) { pthread_mutex_unlock(&gLock); }
static void waitOn(Cond *cond) { pthread_cond_wait(cond, &gLock); }
static void wakeAll(Cond *cond) { pthread_cond_broadcast(cond); }
static void wakeOne(Cond *cond) { pthread_cond_signal(cond); }
#endif

/* A short pause in a wait loop. It changes no result. */
static inline void pause(void) {
#if defined(__x86_64__) || defined(__i386__)
    __builtin_ia32_pause();
#else
    __asm__ __volatile__("" ::: "memory");
#endif
}

/* How long a thread waits by polling before it sleeps, in pauses: some tens of microseconds. Triangles follow each
   other within microseconds, and a sleeping thread takes longer than that to wake (a recording with 4 threads and no
   polling took 2.3 times as long as with 1). */
enum { SPIN_PAUSES = 4000 };
/* Rows that one claim takes: neighbouring rows stay on one thread. */
enum { CHUNK = 4 };

/* The job of the current generation. The fields change only under the lock, after every row of the generation
   before is finished. claim holds the generation in its high half and the next unclaimed row in its low half, so a
   thread that still holds an older generation can claim no row of a newer one. claim, finished and published
   have cache lines of their own. */
static struct {
    int tried;
    unsigned threads; /* pool threads that run */
    uint32_t generation;
    PortRowJob job;
    void *context;
    unsigned rows, active;
    _Alignas(64) uint64_t claim;
    _Alignas(64) unsigned finished;
    _Alignas(64) uint32_t published; /* the generation, for the threads that poll */
} gPool;

/* Claims and draws rows of generation until none is left. */
static void drawClaimed(unsigned worker, uint32_t generation, PortRowJob job, void *context, unsigned rows) {
    for (;;) {
        uint64_t claim = __atomic_load_n(&gPool.claim, __ATOMIC_ACQUIRE);
        if ((uint32_t)(claim >> 32) != generation || (uint32_t)claim >= rows) return;
        unsigned first = (unsigned)(uint32_t)claim, end = rows - first > CHUNK ? first + CHUNK : rows;
        if (!__atomic_compare_exchange_n(&gPool.claim, &claim, claim + (end - first), 0, __ATOMIC_ACQ_REL,
                                         __ATOMIC_ACQUIRE))
            continue;
        job(context, worker, first, end);
        if (__atomic_add_fetch(&gPool.finished, end - first, __ATOMIC_ACQ_REL) == rows) {
            lock();
            wakeOne(&gDone);
            unlock();
        }
    }
}

static void workerLoop(unsigned worker) {
    uint32_t seen = 0;
    for (;;) {
        for (unsigned spin = 0;
             spin < SPIN_PAUSES && __atomic_load_n(&gPool.published, __ATOMIC_ACQUIRE) == seen; spin++)
            pause();
        lock();
        while (gPool.generation == seen) waitOn(&gWake);
        seen = gPool.generation;
        PortRowJob job = gPool.job;
        void *context = gPool.context;
        unsigned rows = gPool.rows, active = gPool.active;
        unlock();
        if (worker < active) drawClaimed(worker, seen, job, context, rows);
    }
}

#ifdef _WIN32
static DWORD WINAPI workerMain(LPVOID arg) {
    workerLoop((unsigned)(uintptr_t)arg);
    return 0;
}
static int startWorker(unsigned worker) {
    HANDLE thread = CreateThread(NULL, 0, workerMain, (LPVOID)(uintptr_t)worker, 0, NULL);
    if (thread == NULL) return 0;
    CloseHandle(thread);
    return 1;
}
#else
static void *workerMain(void *arg) {
    workerLoop((unsigned)(uintptr_t)arg);
    return NULL;
}
static int startWorker(unsigned worker) {
    pthread_t thread;
    pthread_attr_t attr;
    if (pthread_attr_init(&attr) != 0) return 0;
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    int started = pthread_create(&thread, &attr, workerMain, (void *)(uintptr_t)worker) == 0;
    pthread_attr_destroy(&attr);
    return started;
}
#endif

unsigned port_rasterPoolThreads(void) {
    return gPool.threads;
}

unsigned long port_rasterPoolJobs(void) {
    return gPool.generation;
}

void port_rasterRows(PortRowJob job, void *context, unsigned rows, unsigned threads) {
    if (threads > PORT_RASTER_MAX_THREADS) threads = PORT_RASTER_MAX_THREADS;
    if (threads > 1 && !gPool.tried) {
        gPool.tried = 1;
        while (gPool.threads + 1 < threads && startWorker(gPool.threads + 1)) gPool.threads++;
    }
    if (gPool.threads == 0 || threads < 2 || rows < 2) {
        job(context, 0, 0, rows);
        return;
    }
    lock();
    uint32_t generation = ++gPool.generation;
    gPool.job = job;
    gPool.context = context;
    gPool.rows = rows;
    gPool.active = threads;
    __atomic_store_n(&gPool.finished, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&gPool.claim, (uint64_t)generation << 32, __ATOMIC_RELEASE);
    __atomic_store_n(&gPool.published, generation, __ATOMIC_RELEASE);
    wakeAll(&gWake);
    unlock();
    drawClaimed(0, generation, job, context, rows);
    /* The other threads finish the rows that they claimed. */
    for (unsigned spin = 0;
         spin < SPIN_PAUSES && __atomic_load_n(&gPool.finished, __ATOMIC_ACQUIRE) < rows; spin++)
        pause();
    if (__atomic_load_n(&gPool.finished, __ATOMIC_ACQUIRE) < rows) {
        lock();
        while (__atomic_load_n(&gPool.finished, __ATOMIC_ACQUIRE) < rows) waitOn(&gDone);
        unlock();
    }
}

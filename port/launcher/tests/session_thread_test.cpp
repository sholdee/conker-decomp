// The session's owner of the signals (launcher/session_signals.h) when its thread cannot start: failed() says so, and a
// signal goes where it went before. Linux: to the handler before, or it ends the process. Windows: no session is left
// behind. After that a new session starts as usual (before the repair, the handlers stayed without a thread,
// and a later SIGTERM was lost).
#include "launcher/session_signals.h"

#include <cerrno>
#include <cstdio>
#include <optional>
#include <system_error>

#ifdef _WIN32
#include <process.h>
#include <windows.h>
#else
#include <csignal>
#include <fcntl.h>
#include <pthread.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using launcher::signals::Session;

namespace {
int failures = 0;

void expect(bool good, const char *what) {
    std::printf("%s %s\n", good ? "ok  " : "FAIL", what);
    std::fflush(stdout);
    if (!good) failures++;
}
}  // namespace

#ifdef _WIN32
namespace {
bool noThreads = false;

}  // namespace

// In place of _beginthreadex, which std::thread calls: the linker takes the pointer below, not the C library's.
extern "C" uintptr_t __cdecl test_beginthreadex(void *security, unsigned stack, _beginthreadex_proc_type start,
                                                void *argument, unsigned flags, unsigned *id) {
    if (noThreads) {
        errno = EAGAIN;
        return 0;
    }
    DWORD number = 0;
    const HANDLE thread = CreateThread(static_cast<SECURITY_ATTRIBUTES *>(security), stack,
                                       reinterpret_cast<LPTHREAD_START_ROUTINE>(reinterpret_cast<void *>(start)),
                                       argument, flags, &number);
    if (id) *id = number;
    return reinterpret_cast<uintptr_t>(thread);
}
extern "C" decltype(&test_beginthreadex) __imp__beginthreadex = test_beginthreadex;

static void no_threads(bool on) { noThreads = on; }
#else
// No thread starts with a stack that is larger than the address space: pthread_create gives EAGAIN.
static void no_threads(bool on) {
    static std::size_t usual = 0;
    pthread_attr_t attributes;
    pthread_getattr_default_np(&attributes);
    if (!usual) pthread_attr_getstacksize(&attributes, &usual);
    pthread_attr_setstacksize(&attributes, on ? std::size_t(1) << 60 : usual);
    pthread_setattr_default_np(&attributes);
    pthread_attr_destroy(&attributes);
}

namespace {
volatile sig_atomic_t gCounted = 0;
void counting(int) { gCounted = gCounted + 1; }

// The lowest free file number: it grows if a pipe stays open.
int free_number() {
    const int fd = ::open("/dev/null", O_RDONLY);
    ::close(fd);
    return fd;
}

// A session without its thread, then SIGTERM. The status of the child.
int end_by_default() {
    const pid_t child = ::fork();
    if (child == 0) {
        ::signal(SIGTERM, SIG_DFL);
        std::optional<Session> session;
        try {
            session.emplace();
        } catch (const std::system_error &) {
        }
        ::raise(SIGTERM);
        ::_exit(3);
    }
    int status = 0;
    ::waitpid(child, &status, 0);
    return status;
}
}  // namespace
#endif

int main() {
#ifndef _WIN32
    ::signal(SIGTERM, counting);
    const int number = free_number();
#endif
    no_threads(true);
#ifndef _WIN32
    // Before this process has a session of its own, which the child would copy.
    const int status = end_by_default();
    expect(WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM, "no thread: SIGTERM ends the process as before");
#endif
    {
        std::optional<Session> session;
        bool threw = false;
        try {
            session.emplace();
        } catch (const std::system_error &) {
            threw = true;
        }
        expect(!threw && session->failed(), "no thread: the session failed");
#ifndef _WIN32
        ::raise(SIGTERM);
        expect(gCounted == 1, "no thread: the handler before gets SIGTERM");
        expect(free_number() == number, "no thread: the pipe is closed");
#else
        // The launcher of another process has such a window too.
        DWORD owner = 0;
        for (HWND window = nullptr; owner != GetCurrentProcessId() &&
             (window = FindWindowExW(nullptr, window, launcher::signals::SESSION_WINDOW, nullptr));)
            GetWindowThreadProcessId(window, &owner);
        expect(owner != GetCurrentProcessId(), "no thread: no window");
#endif
    }
    no_threads(false);
    {
        Session session;
        expect(!session.failed(), "a new session after it has its thread");
#ifndef _WIN32
        ::raise(SIGTERM);
#endif
    }
#ifndef _WIN32
    expect(gCounted == 2, "the new session gives SIGTERM to the handler before");
#endif
    return failures ? 1 : 0;
}

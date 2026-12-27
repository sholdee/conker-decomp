// The end of an RT64 session, also after an error.
#pragma once
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <thread>
#include <unistd.h>
#ifdef _WIN32
#include <windows.h>
#endif

namespace RT64::Conker {
    // The launcher shows the reason to the player. The ready channel takes E and the text (tools/play, PlayWindow).
    inline void tellLauncher(const char *reason) {
        const char *channel = getenv("CONKER_READY_FD");
        if (!channel) return;
        char message[512];
        snprintf(message, sizeof message, "E%s", reason);
        // Nothing is left to do after a failed write: the same text goes to the terminal.
#ifdef _WIN32
        // The number is a handle. The descriptor of launcherFD owns it, so use the handle itself here.
        DWORD written;
        WriteFile(reinterpret_cast<HANDLE>(strtoull(channel, nullptr, 10)), message, DWORD(strlen(message)), &written,
                  nullptr);
#else
        signal(SIGPIPE, SIG_IGN); // The launcher can be gone.
        if (write(atoi(channel), message, strlen(message)) < 0) return;
#endif
    }

    // The launcher prints this exit status. 2 means an error, not a crash. _exit runs
    // no destructors or exit handlers, because other threads still use the objects.
    [[noreturn]] inline void stop(const char *reason) {
        // After a lost device several threads fail at almost the same time. The first one ends the game.
        static std::atomic_flag stopping = ATOMIC_FLAG_INIT;
        while (stopping.test_and_set()) std::this_thread::sleep_for(std::chrono::seconds(1));
        // The launcher first: if the terminal is gone, or full and nobody reads it, the next lines do not come back.
        tellLauncher(reason);
        fprintf(stderr, "RT64 preview: %s\n", reason);
        fflush(stderr); // Windows can buffer it.
#ifdef _WIN32
        // _exit would stop the other threads and then unload the graphics driver, which can wait for one of them.
        TerminateProcess(GetCurrentProcess(), 2);
#endif
        _exit(2);
    }

    // Use only while an exception is active.
    [[noreturn]] inline void stopOnError() {
        try {
            throw;
        } catch (const std::exception &e) {
            stop(e.what());
        } catch (...) {
            stop("unknown error");
        }
    }

    // An exception on a thread of RT64 never reaches session. Without this
    // handler it ends the process with an abort and no "RT64 preview" line.
    inline void reportThreadErrors() {
        std::set_terminate([] {
            if (std::current_exception()) stopOnError();
            stop("unexpected end of a thread");
        });
    }

    // RT64's Application can be destroyed only after end(). Otherwise it frees
    // the Vulkan instance before its render targets, and the Vulkan loader
    // aborts. Report an error here, before the exception leaves app's scope.
    template<class App, class Body> void session(App &app, Body body) {
        try {
            body();
            app.end();
        } catch (...) {
            stopOnError();
        }
    }
}

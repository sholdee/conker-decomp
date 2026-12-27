// CPU cases for the end of a session: the player must see the reason of an error.
#pragma once
#include "../../session.h"
#include <csignal>
#include <cstdlib>
#include <functional>
#include <new>
#include <stdexcept>
#include <string>
#include <thread>
#ifdef _WIN32
// Windows has no fork. end_cases.h tests the end there, and windows_gpu.cpp a failed start.
namespace RT64::Conker {
    inline void probeSession() {}
}
#else
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/wait.h>

namespace RT64::Conker {
    // RT64's Application also aborts when an exception destroys it before end().
    struct FakeApplication {
        bool ended = false;
        void end() { ended = true; }
        ~FakeApplication() { if (!ended) abort(); }
    };

    // Run body in a child. Return what it printed, then its exit status, or minus the signal.
    // An end that runs the exit handlers adds a mark.
    inline std::string endOf(const std::function<void()> &body) {
        int fds[2];
        if (pipe(fds)) throw std::runtime_error("session test pipe");
        fflush(nullptr);
        const pid_t child = fork();
        if (child < 0) throw std::runtime_error("session test fork");
        if (!child) {
            const rlimit none{0, 0};
            setrlimit(RLIMIT_CORE, &none);
            signal(SIGABRT, SIG_DFL);
            alarm(30);
            dup2(fds[1], STDERR_FILENO);
            atexit([] { fprintf(stderr, "exit handlers\n"); });
            body();
            _exit(0);
        }
        close(fds[1]);
        std::string text;
        char buffer[256];
        for (ssize_t n; (n = read(fds[0], buffer, sizeof buffer)) > 0;) text.append(buffer, n);
        close(fds[0]);
        int status = 0;
        waitpid(child, &status, 0);
        return text + std::to_string(WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status));
    }

    inline void probeSession() {
        auto check = [](const std::function<void()> &body, const std::string &expected, const char *name) {
            const std::string actual = endOf(body);
            if (actual != expected) throw std::runtime_error(std::string("session, ") + name + ": " + actual);
        };
        auto failing = [](auto error) {
            return [error] {
                // The same scopes as run() in inproc.cpp.
                try {
                    FakeApplication app;
                    session(app, [&] { throw error; });
                } catch (...) {
                    stopOnError();
                }
            };
        };
        check(failing(std::runtime_error("broken")), "RT64 preview: broken\n2", "error");
        check(failing(std::bad_alloc()), "RT64 preview: std::bad_alloc\n2", "allocation");
        check(failing(1), "RT64 preview: unknown error\n2", "other exception");
        check([] {
            reportThreadErrors();
            std::thread([] { throw std::runtime_error("broken thread"); }).join();
        }, "RT64 preview: broken thread\n2", "thread");
        check([] {
            struct Failing {
                void end() { throw std::runtime_error("broken end"); }
                ~Failing() { abort(); }
            } app;
            session(app, [] {});
        }, "RT64 preview: broken end\n2", "error in end");
        check([] {
            FakeApplication app;
            session(app, [] {});
            if (!app.ended) _exit(1);
        }, "0", "normal end");
        // The launcher gets the reason once, also if two threads fail together.
        int ready[2];
        if (pipe(ready)) throw std::runtime_error("session test pipe");
        const std::string fd = std::to_string(ready[1]);
        check([&] {
            setenv("CONKER_READY_FD", fd.c_str(), 1);
            reportThreadErrors();
            std::atomic<int> started{0};
            auto fail = [&] {
                started++;
                while (started < 2) {}
                throw std::runtime_error("broken device");
            };
            std::thread one(fail), two(fail);
            one.join();
            two.join();
        }, "RT64 preview: broken device\n2", "two threads");
        close(ready[1]);
        char told[64] = {};
        const ssize_t size = read(ready[0], told, sizeof told - 1);
        close(ready[0]);
        if (size < 0 || strcmp(told, "Ebroken device")) throw std::runtime_error(std::string("session, reason: ") + told);
        check([&] {
            setenv("CONKER_READY_FD", "1000000", 1); // not open
            stop("no launcher");
        }, "RT64 preview: no launcher\n2", "closed channel");
        int gone[2];
        if (pipe(gone)) throw std::runtime_error("session test pipe");
        close(gone[0]);
        check([&] {
            setenv("CONKER_READY_FD", std::to_string(gone[1]).c_str(), 1);
            stop("launcher gone");
        }, "RT64 preview: launcher gone\n2", "launcher gone");
        close(gone[1]);
        // The terminal is gone, or nothing reads it and it is full: the launcher still gets the reason.
        auto terminal = [&](bool full, const std::string &expected, const char *name) {
            int channel[2], output[2];
            if (pipe(channel) || pipe(output)) throw std::runtime_error("session test pipe");
            if (!full) close(output[0]);
            check([&] {
                setenv("CONKER_READY_FD", std::to_string(channel[1]).c_str(), 1);
                if (full) {
                    fcntl(output[1], F_SETFL, O_NONBLOCK);
                    while (write(output[1], "x", 1) == 1) {}
                    fcntl(output[1], F_SETFL, 0);
                }
                dup2(output[1], STDERR_FILENO);
                alarm(1);
                stop("broken card");
            }, expected, name);
            close(channel[1]);
            char reason[64] = {};
            if (read(channel[0], reason, sizeof reason - 1) < 0 || strcmp(reason, "Ebroken card"))
                throw std::runtime_error(std::string("session, ") + name + ", reason: " + reason);
            if (full) close(output[0]);
            for (int fd : {channel[0], output[1]}) close(fd);
        };
        terminal(false, "2", "no terminal");
        terminal(true, "-14", "full terminal"); // The launcher ends a game that stays (ERROR_GRACE in tools/play).
    }
}
#endif

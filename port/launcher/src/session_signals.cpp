#include "launcher/session_signals.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <future>
#include <iterator>
#include <mutex>
#include <optional>
#include <system_error>
#include <thread>

#ifndef _WIN32
#include <csignal>
#include <fcntl.h>
#include <pthread.h>
#include <unistd.h>
#else
#include <windows.h>
#endif

namespace launcher::signals {

namespace {
std::atomic<bool> gSignalled{false};
static_assert(std::atomic<bool>::is_always_lock_free);

// Play's steps (pad(), answered()).
std::mutex gPlay;
std::condition_variable gPlayChange;
bool gPlayStopped = false;  // the signal thread stopped play: no more pads
bool gPadOut = false;       // the game did not answer the last pad yet

using Clock = std::chrono::steady_clock;

// The end of the steps 1 and 2 for a signal that comes now: one time limit for both.
Clock::time_point end_deadline() {
    return Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(END_WAIT_SECONDS));
}

// A step of the recording on a thread of its own. It can hang with the recording's drive, or in a lock that another
// thread holds during such a call. The end waits for it until the limit and then goes on. The thread owns its copy of
// the step, and with it everything that the step uses. Without a thread there is no step: the save comes first.
std::future<void> start(const std::function<void(double)> &step, Clock::time_point deadline) {
    if (!step) return {};
    const double left = std::max(0.0, std::chrono::duration<double>(deadline - Clock::now()).count());
    const auto done = std::make_shared<std::promise<void>>();
    std::future<void> ended = done->get_future();
    try {
        std::thread([step, left, done] {
            try {
                step(left);
            } catch (...) {
            }
            done->set_value();
        }).detach();
    } catch (const std::system_error &) {
        done->set_value();
    }
    return ended;
}

// The steps of set_journal().
struct Recording {
    std::function<void(double)> drain, space;
};

// The steps 1 and 2 of the end. Step 1: no pad after this one, and the game's answer to the last pad. Step 2: the
// journal's rows, in the time that is left. The recording's space for the save comes back meanwhile, from the start on.
void stop_and_drain(Clock::time_point deadline, const Recording &recording, bool stop) {
    const std::future<void> space = start(recording.space, deadline);
    if (stop) {
        // The deadline does not limit this lock. pad() holds it only while it sends one small message, and the next pad
        // comes only after the game's answer, so the game's socket always has room and the send does not wait.
        std::unique_lock<std::mutex> hold(gPlay);
        gPlayStopped = true;
        gPlayChange.wait_until(hold, deadline, [] { return !gPadOut; });
    }
    const std::future<void> drain = start(recording.drain, deadline);
    for (const auto *step : {&drain, &space})
        if (step->valid()) step->wait_until(deadline);
}

#ifndef _WIN32
constexpr int SIGNALS[] = {SIGTERM, SIGHUP};
// The pipe's end for the handler, or -1.
std::atomic<int> gWrite{-1};
static_assert(std::atomic<int>::is_always_lock_free);
// The handlers that use the pipe now: the session waits for them before it closes the pipe, whose number could
// otherwise go to another file.
std::atomic<int> gBusy{0};
// The signals that came and that the signal thread has not taken yet, one flag for each of SIGNALS. The pipe only
// wakes the thread, and its write end does not block: a full pipe, while the thread runs a step and the signals come
// on the thread itself, drops the byte, and the flag stays.
std::atomic<bool> gPending[std::size(SIGNALS)];
// The handlers before the session's. The session sets them before its handler goes in, and only the handler reads
// them, after the session's end started (gWrite is -1).
struct sigaction gBefore[std::size(SIGNALS)];

// Gives a signal to a handler before the session's: on the signal thread, or in the session's handler at the end.
void call(const struct sigaction &handler, int number) {
    if (handler.sa_flags & SA_SIGINFO) {
        siginfo_t info{};
        info.si_signo = number;
        info.si_code = SI_USER;
        info.si_pid = ::getpid();
        handler.sa_sigaction(number, &info, nullptr);
    } else if (handler.sa_handler != SIG_DFL && handler.sa_handler != SIG_IGN) {
        handler.sa_handler(number);
    }
}

bool is_default(const struct sigaction &handler) {
    return !(handler.sa_flags & SA_SIGINFO) && handler.sa_handler == SIG_DFL;
}

void caught(int number) {
    const int saved = errno;
    gBusy++;
    std::size_t i = 0;
    while (SIGNALS[i] != number) i++;
    const int fd = gWrite.load();
    if (fd < 0) {
        // The session ends, and its thread takes no more signals: the handler before gets this one here, as if the
        // session's handler were not there. Its end has nothing left to write: play, the journal and the save ended.
        if (is_default(gBefore[i])) {
            ::signal(number, SIG_DFL);
            ::raise(number);  // when this handler returns
        } else {
            call(gBefore[i], number);
        }
    } else {
        gSignalled = true;
        gPending[i] = true;
        const unsigned char byte = static_cast<unsigned char>(number);
        if (::write(fd, &byte, 1) < 0) {
        }
    }
    gBusy--;
    errno = saved;
}

// Puts the session's handler on SIGNALS[i] after the handler there now: previous. An ignored signal stays ignored.
bool take(std::size_t i, struct sigaction &previous) {
    struct sigaction current {};
    if (sigaction(SIGNALS[i], nullptr, &current) != 0) return false;
    if (!(current.sa_flags & SA_SIGINFO) && current.sa_handler == SIG_IGN) return false;
    struct sigaction mine {};
    mine.sa_handler = caught;
    sigemptyset(&mine.sa_mask);
    return sigaction(SIGNALS[i], &mine, &previous) == 0;
}

#endif
}  // namespace

struct Session::State {
    std::mutex mutex;  // the steps, and the handlers before
    Recording recording;
    std::function<void()> save;
    bool failed = true;
#ifndef _WIN32
    struct sigaction previous[std::size(SIGNALS)] {};
    bool caught[std::size(SIGNALS)] = {};
    int read = -1, write = -1;
    std::thread thread;

    void watch() {
        // raise() below gives the signal to this thread, so it must not be blocked here.
        sigset_t ours;
        sigemptyset(&ours);
        for (int number : SIGNALS) sigaddset(&ours, number);
        pthread_sigmask(SIG_UNBLOCK, &ours, nullptr);
        for (;;) {
            unsigned char byte;
            ssize_t got;
            do {
                got = ::read(read, &byte, 1);
            } while (got < 0 && errno == EINTR);
            // Also at the session's end: a signal that came before it still gets its steps.
            // Signals that come while the steps of another one run belong to the same end: a logout can send SIGTERM and
            // SIGHUP. They share the time limit of the first.
            std::optional<Clock::time_point> deadline;
            for (bool more = true; more;) {
                more = false;
                for (std::size_t i = 0; i < std::size(SIGNALS); i++) {
                    if (!gPending[i].exchange(false)) continue;
                    if (!deadline) deadline = end_deadline();
                    handle(i, *deadline);
                    more = true;
                }
            }
            if (got != 1) return;  // the session ends
        }
    }

    // One signal: the steps, then its end or the handler before.
    void handle(std::size_t i, Clock::time_point deadline) {
        const int number = SIGNALS[i];
        {
            std::lock_guard<std::mutex> hold(mutex);
            const bool end = is_default(previous[i]);
            stop_and_drain(deadline, recording, end);
            if (end) {
                test_note("test end save");
                if (save) save();
                // The default end: here, on this thread. The handlers before may be back already.
                struct sigaction end {};
                end.sa_handler = SIG_DFL;
                sigemptyset(&end.sa_mask);
                sigaction(number, &end, nullptr);
                ::raise(number);
                return;  // not reached
            }
            // A handler that returns. While the session lasts, its handler stays, so the next signal gets the steps
            // too. At its end the handler before is back already, and it gets the signal that came before.
            call(previous[i], number);
        }
    }
#else
    // The session that gets the end. A step holds owner, so the session and what it closes wait for the end then.
    static std::mutex owner;
    static State *current;
    std::promise<HWND> made;
    HWND window = nullptr;
    std::thread thread;  // the window's

    // The steps, then the end. It returns only if there is no session.
    static void end() {
        const Clock::time_point deadline = end_deadline();
        std::lock_guard<std::mutex> own(owner);
        if (!current) return;
        gSignalled = true;
        std::lock_guard<std::mutex> hold(current->mutex);
        stop_and_drain(deadline, current->recording, true);
        test_note("test end save");
        if (current->save) current->save();
        // The status of the default handler. The start role takes it for a stop, not for a crash (launcher/crash.h).
        TerminateProcess(GetCurrentProcess(), DWORD(STATUS_CONTROL_C_EXIT));
        Sleep(INFINITE);
    }

    // On a thread that Windows makes for the event. Windows can hold its lock of the handler list meanwhile, so no
    // step may call SetConsoleCtrlHandler, or wait for a thread that does (save/player_save.cpp).
    static BOOL WINAPI on_console(DWORD event) {
        if (event != CTRL_C_EVENT) end();
        return FALSE;  // Ctrl+C: proc::Interrupts
    }

    static constexpr UINT SESSION_ENDS = WM_APP;  // from ~Session

    static LRESULT CALLBACK on_message(HWND window, UINT message, WPARAM w, LPARAM l) {
        if (message == WM_ENDSESSION) {
            if (w) end();  // FALSE: another program stopped the logoff
            return 0;
        }
        if (message == WM_CLOSE) return 0;  // from another program: the session goes on and still needs the window
        if (message == SESSION_ENDS) {
            DestroyWindow(window);
            return 0;
        }
        if (message == WM_DESTROY) PostQuitMessage(0);
        return DefWindowProcW(window, message, w, l);  // WM_QUERYENDSESSION: TRUE
    }

    void watch() {
        WNDCLASSW type{};
        type.lpfnWndProc = on_message;
        type.hInstance = GetModuleHandleW(nullptr);
        type.lpszClassName = SESSION_WINDOW;
        RegisterClassW(&type);  // it fails if the class is there from an earlier session
        // A top-level window that nobody sees: a message-only window gets no WM_ENDSESSION.
        const HWND own = CreateWindowExW(0, SESSION_WINDOW, L"Sloprano 64", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                                         type.hInstance, nullptr);
        made.set_value(own);
        MSG message;
        while (own && GetMessageW(&message, nullptr, 0, 0) > 0) DispatchMessageW(&message);
    }
#endif
};

#ifdef _WIN32
std::mutex Session::State::owner;
Session::State *Session::State::current = nullptr;
#endif

Session::Session() : state_(std::make_unique<State>()) {
#ifndef _WIN32
    State &s = *state_;
    int pipe[2];
    if (gWrite.load() >= 0 || ::pipe(pipe) != 0) return;
    for (int fd : pipe) ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    ::fcntl(pipe[1], F_SETFL, ::fcntl(pipe[1], F_GETFL) | O_NONBLOCK);
    s.read = pipe[0];
    s.write = pipe[1];
    gSignalled = false;
    for (auto &pending : gPending) pending = false;
    {
        std::lock_guard<std::mutex> hold(gPlay);
        gPlayStopped = gPadOut = false;
    }
    // The thread first: without it no handler goes in, and a signal goes where it went before.
    try {
        s.thread = std::thread([&s] { s.watch(); });
    } catch (const std::system_error &) {
        ::close(s.read);
        ::close(s.write);
        return;  // failed()
    }
    gWrite = s.write;
    s.failed = false;
    {
        std::lock_guard<std::mutex> hold(s.mutex);
        for (std::size_t i = 0; i < std::size(SIGNALS); i++) {
            s.caught[i] = take(i, s.previous[i]);
            gBefore[i] = s.previous[i];
        }
    }
#else
    State &s = *state_;
    {
        std::lock_guard<std::mutex> own(State::owner);
        if (State::current) return;
        gSignalled = false;
        std::lock_guard<std::mutex> hold(gPlay);
        gPlayStopped = gPadOut = false;
    }
    // One registration for the whole run (on_console). Without a session it changes nothing.
    static const BOOL registered = SetConsoleCtrlHandler(State::on_console, TRUE);
    (void)registered;
    // At a logoff Windows asks the launcher before the game and the start role, which have the default level 0x280.
    SetProcessShutdownParameters(0x300, 0);
    try {
        s.thread = std::thread([&s] { s.watch(); });
    } catch (const std::system_error &) {
        return;  // failed(): no thread, so no window
    }
    s.window = s.made.get_future().get();
    s.failed = false;
    // Last: an end before this finds no session, and no State that a failed start removed.
    std::lock_guard<std::mutex> own(State::owner);
    State::current = &s;
#endif
}

Session::~Session() {
#ifndef _WIN32
    State &s = *state_;
    if (s.failed) return;
    {
        std::lock_guard<std::mutex> hold(s.mutex);
        for (std::size_t i = 0; i < std::size(SIGNALS); i++) {
            struct sigaction current {};
            if (s.caught[i] && sigaction(SIGNALS[i], nullptr, &current) == 0 && !(current.sa_flags & SA_SIGINFO) &&
                current.sa_handler == caught)
                sigaction(SIGNALS[i], &s.previous[i], nullptr);
            s.caught[i] = false;
        }
    }
    gWrite = -1;  // from now on the session's handler gives a signal to the handler before itself
    while (gBusy.load()) std::this_thread::yield();  // a handler that took the number before
    ::close(s.write);  // the signal thread handles the signals that came, then reads the end
    if (s.thread.joinable()) s.thread.join();
    ::close(s.read);
#else
    State &s = *state_;
    if (s.failed) return;
    {
        std::lock_guard<std::mutex> own(State::owner);
        State::current = nullptr;
    }
    if (s.window) PostMessageW(s.window, State::SESSION_ENDS, 0, 0);
    s.thread.join();
#endif
}

bool Session::failed() const { return state_->failed; }

void Session::set_journal(std::function<void(double)> drain, std::function<void(double)> space) {
    Recording steps{std::move(drain), std::move(space)};
    std::lock_guard<std::mutex> hold(state_->mutex);
    std::swap(state_->recording, steps);  // the old steps, and what they own, go after the lock
}

void Session::set_save(std::function<void()> last_write) {
    std::lock_guard<std::mutex> hold(state_->mutex);
    state_->save = std::move(last_write);
}

void Session::between_steps(const std::function<void()> &change) {
    std::lock_guard<std::mutex> hold(state_->mutex);
    change();
}

bool signalled() { return gSignalled.load(); }

void pad(const std::function<void()> &send) {
    std::unique_lock<std::mutex> hold(gPlay);  // also during the send: the end then knows whether the game got this pad
    // The signal ends the launcher on the signal thread. Until then the game gets nothing more.
    while (gPlayStopped) gPlayChange.wait(hold);
    send();
    gPadOut = true;
}

void answered() {
    std::lock_guard<std::mutex> hold(gPlay);
    gPadOut = false;
    gPlayChange.notify_all();
}

namespace {
// Set before any thread starts, then only read.
std::string gTestStep;
int gTestSignal = 0;
long long gTestWaitMs = 0;
long long gTestStallMs = 0;
std::atomic<bool> gTestStepDone{false};
}  // namespace

void set_test_step(const std::string &step, int number, long long milliseconds) {
    gTestStep = step;
    gTestSignal = number;
    gTestWaitMs = milliseconds;
}

void set_test_save_stall(long long milliseconds) { gTestStallMs = milliseconds; }

bool test_step_chosen() { return !gTestStep.empty(); }

void test_note(const char *text) {
    if (gTestStep.empty()) return;
    std::fprintf(stderr, "%s\n", text);
    std::fflush(stderr);
}

long long test_save_stall() { return gTestStallMs; }

void test_step(const char *name) {
    if (gTestStep.empty() || gTestStep != name || gTestStepDone.exchange(true)) return;
    std::fprintf(stderr, "test step %s\n", name);
    std::fflush(stderr);
#ifndef _WIN32
    ::kill(::getpid(), gTestSignal);
#else
    if (gTestSignal == TEST_CONSOLE_CLOSE) {
        // As Windows does it: a new thread of the process runs CtrlRoutine, which calls the handlers.
        const auto routine = GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "CtrlRoutine");
        const auto start = reinterpret_cast<LPTHREAD_START_ROUTINE>(reinterpret_cast<void *>(routine));
        void *const event = reinterpret_cast<void *>(static_cast<std::uintptr_t>(CTRL_CLOSE_EVENT));
        const HANDLE thread = start ? CreateThread(nullptr, 0, start, event, 0, nullptr) : nullptr;
        if (thread) CloseHandle(thread);
    } else {
        for (HWND window = nullptr; (window = FindWindowExW(nullptr, window, SESSION_WINDOW, nullptr));) {
            DWORD owner = 0;
            GetWindowThreadProcessId(window, &owner);
            if (owner != GetCurrentProcessId()) continue;
            DWORD_PTR agreed = 0;
            if (SendMessageTimeoutW(window, WM_QUERYENDSESSION, 0, ENDSESSION_LOGOFF, SMTO_NORMAL, 5000, &agreed) &&
                agreed)
                SendNotifyMessageW(window, WM_ENDSESSION, TRUE, ENDSESSION_LOGOFF);
            break;
        }
    }
#endif
    std::this_thread::sleep_for(std::chrono::milliseconds(gTestWaitMs));
}

}  // namespace launcher::signals

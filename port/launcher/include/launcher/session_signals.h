// The end of a session of play that the system asks for. Linux and the Mac: SIGTERM and SIGHUP come when the terminal
// closes or the desktop session ends. Windows: the console closes, or the user logs off or shuts down. SIGINT and
// Ctrl+C stay with proc::Interrupts.
#pragma once

#include <functional>
#include <memory>
#include <string>

namespace launcher::signals {

// The one owner of SIGTERM and SIGHUP for a session of play. Play makes it before the player's save, the journal and
// the controllers, and it goes after the last of them is closed (play/play.cpp run()). Its handler sets a flag
// (signalled()) and wakes its signal thread. At each signal that thread, in this fixed order:
//   1. if the handler before the session's is the default, which ends the launcher: stops play. Play sends the game
//      no pad after this (pad()), and the thread waits until the game answered the last pad (answered()), so that
//      the game sent all blocks of its save for the pads that it got;
//   2. writes the journal's rows that wait (the step of set_journal()).
//   The steps 1 and 2 share one time limit, END_WAIT_SECONDS from the signal: the journal's step gets what is left.
//   A second signal that comes while the steps of the first run gets no new limit. The journal's
//   row of the last answer is in its queue before step 1 ends. Meanwhile, from the start of step
//   1 on, the recording gives its space back for the save, if the disk is full. The two steps of
//   the recording run on a helper thread each, because they can hang with the recording's drive:
//   the signal thread itself makes no call on that drive, takes no lock that is held during one,
//   waits for both until the limit, and then goes on to step 3 whatever happened;
//   3. if the launcher ends: waits for the save's last write (the step of set_save()), which then has the game's
//      blocks up to its last pad, then ends the launcher with the signal's default end;
//   4. else gives the signal to the handler before, which returns (SDL's marks a quit), and play goes on.
// The steps run under one mutex: set_journal() and set_save() wait while the signal thread is in a step, so a closed
// save never gets a step, and a closed journal gets none that starts later. Only a journal's step that hangs past the
// limit can still run then. A signal that came before the handlers go back still gets its steps, and then its end or
// the handler before, also when it comes at the session's end. An ignored signal stays
// ignored.
//
// Windows has the same steps 1 to 3 under the same mutex, on the thread that brings the end, and then the end with the
// status of the default handler, 0xC000013A. There are two ways to bring it:
//   - The close of the console (CTRL_CLOSE_EVENT), and Ctrl+Break, which always ended the launcher: a console handler.
//   - A logoff, a restart or a shutdown: WM_ENDSESSION to a hidden window. A program with user32 or gdi32, as SDL has
//     them, gets no CTRL_LOGOFF_EVENT and no CTRL_SHUTDOWN_EVENT (Microsoft's page of SetConsoleCtrlHandler). This is
//     also the way for the launcher that a player starts with a double click, whose console has no window.
// Windows gives the program 5 seconds for each of them and then ends it. So the steps 1 and 2 have a shorter limit
// there (END_WAIT_SECONDS), which leaves time for the save. The close of a console
// goes to the game too, and can end it first. At a logoff the launcher comes before the game
// (SetProcessShutdownParameters).
class Session {
public:
    Session();
    ~Session();
    Session(const Session &) = delete;
    Session &operator=(const Session &) = delete;
    // The session cannot take the signals: there is no pipe for its signal thread, no thread, or another session has
    // them. A signal then ends the launcher at once, so the journal must write each row before its
    // boundary returns. On Windows a missing window is no failure: only a logoff or a shutdown then ends the launcher
    // at once.
    bool failed() const;
    // The steps at a signal. An empty function removes the step. The recording's two steps get the seconds that are
    // left of END_WAIT_SECONDS. space starts at the signal, before the wait for the game and the journal. Both run on
    // threads that can outlive the limit, set_journal(nullptr) and the session, so a step that can take longer must
    // own what it uses.
    void set_journal(std::function<void(double seconds)> drain, std::function<void(double seconds)> space = nullptr);
    void set_save(std::function<void()> last_write);
    // Runs `change` while no step runs. Play gives the recording's SIGINT handler back through it: the save's last
    // write at a signal puts its own Ctrl+C handler in place while it waits for a slow disk, and nothing may put
    // another one over it before that step ends.
    void between_steps(const std::function<void()> &change);

private:
    struct State;
    std::unique_ptr<State> state_;
};

// Play's steps (play/launch.cpp): each message to the game that makes it run on, a pad or the end of the movie,
// goes through pad(). After the signal thread stopped play, pad() sends nothing and never returns: the signal ends
// the launcher. answered() comes when the game's answer to the last message arrived (its state, or its last save).
// Without a session they only send.
void pad(const std::function<void()> &send);
void answered();
// The most time that the end gives the steps 1 and 2 together, from the signal: the game's answer to the last pad (a
// game that does not answer sends no more blocks of its save either) and the journal's rows. The save's last write
// comes after it, without this limit. The rows that still wait then are lost.
#ifdef _WIN32
constexpr double END_WAIT_SECONDS = 3;  // Windows ends the launcher after 5 s, and the save comes next
#else
constexpr double END_WAIT_SECONDS = 10;
#endif

// A signal came to the session's handler. The journal reads it at each boundary: from then on each row is written
// before its boundary returns, without a wait for the signal thread. The handler sets it (a lock-free atomic).
bool signalled();

#ifdef _WIN32
// The class of the session's hidden window.
inline constexpr const wchar_t *SESSION_WINDOW = L"Sloprano64Session";
// The signals of set_test_step() on Windows: the console closes, or the user logs off.
constexpr int TEST_CONSOLE_CLOSE = 1, TEST_LOGOFF = 2;
#endif

// For the tests only (the SLOPRANO64_TEST line "signal-at STEP SIGNAL MS"): at the step of play named STEP, the
// launcher sends itself SIGNAL, writes "test step STEP" to stderr and then waits MS milliseconds, as a slow step that
// a signal reaches. Only the first time that the step comes. Call it before any thread starts.
void set_test_step(const std::string &step, int number, long long milliseconds);
// Whether a test chose a step.
bool test_step_chosen();
// For the tests only (the line "save-stall MS"): each rename of the player's save waits MS milliseconds, as a slow
// disk. Call it before any thread starts.
void set_test_save_stall(long long milliseconds);
long long test_save_stall();
// A step of play (play/play.cpp, launch.cpp, movie_loop.cpp). It does nothing unless a test chose this step.
void test_step(const char *name);
// For the tests only: if a test chose a step, writes `text` as a line to stderr (the session's end: "test end save"
// before the save's last write).
void test_note(const char *text);

}  // namespace launcher::signals

// Processes and channels of the native launcher, so that a package needs no Python: the C++ form
// of port/tools/oschannel.py and of the process parts of port/tools/play. The game, conker-play, the presenter and the
// sound helper read the same channels, the same variables and the same bytes as with Python play.
//
// Linux: socket pairs (SOCK_STREAM, or SOCK_SEQPACKET for message channels), pipes, the sealed memfd of a movie's
// starting EEPROM, fds passed by number (pass_fds), a new process group for a recording.
// Windows: named pipes \\.\pipe\sloprano64-<32 hex> (byte or message mode), handles passed by number in a
// STARTUPINFO handle list, CREATE_NEW_PROCESS_GROUP, and one Job object with KILL_ON_JOB_CLOSE that the launcher
// joins before its first child.
// Both: stop (quit or terminate, then kill), the grace periods of play, the exit statuses, the ready handshake of the
// RT64 game and the watch of its window.
//
// Statuses are Python's Popen.returncode: the exit code, or minus the signal number on Linux. On Windows the exit
// code is the unsigned DWORD (a crash is 3221225477, 0xC0000005).
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace launcher::proc {

#ifdef _WIN32
using Native = void *;  // a HANDLE
#else
using Native = int;  // a file descriptor
#endif
using Status = long long;

// Python's TimeoutError of a channel with a timeout (socket.settimeout, or the Windows pipe emulation of
// oschannel.py). A timeout of 0 gives Python's BlockingIOError, which is the same here.
// what() is str() of Python's error: "timed out" of a socket on Linux, and "" on Windows, where oschannel.py raises
// TimeoutError without a text.
struct ChannelTimeout : std::runtime_error {
#ifdef _WIN32
    ChannelTimeout() : std::runtime_error("") {}
#else
    ChannelTimeout() : std::runtime_error("timed out") {}
#endif
};

// Python's ConnectionResetError of a socket (Linux only: a Windows pipe gives the end of the channel instead).
struct ConnectionReset : std::system_error {
    ConnectionReset() : std::system_error(std::make_error_code(std::errc::connection_reset)) {}
};

// Python's OSError of a failed start, with Python's text (osErrorText).
struct OsError : std::system_error {
    OsError(int code, std::string text) : std::system_error(code, std::system_category()), text_(std::move(text)) {}
    const char *what() const noexcept override { return text_.c_str(); }

private:
    std::string text_;
};

// Python's subprocess.TimeoutExpired.
struct TimeoutExpired : std::runtime_error {
    explicit TimeoutExpired(const std::string &what) : std::runtime_error(what) {}
};

// The second Ctrl+C of a recording, or the first of any other run: Python's KeyboardInterrupt (play exits 130).
struct Interrupted : std::runtime_error {
    Interrupted() : std::runtime_error("interrupted") {}
};

// The grace periods and timeouts of play, front_control.py and oschannel.py, in seconds. Tests make them shorter.
struct Graces {
    double movieClose = 5.0;    // play MOVIE_CLOSE_GRACE
    double gameEnd = 5.0;       // play GAME_END_GRACE
    double error = 5.0;         // play ERROR_GRACE: the game reported an error and must end
    double presenterEnd = 30.0; // play PRESENTER_END_GRACE
    double stopWait = 5.0;      // oschannel.stop: wait after quit or terminate
    double killWait = 5.0;      // oschannel.stop: wait after kill
    double ready = 30.0;        // play start_vulkan: the first byte of CONKER_READY_FD
    double reason = 1.0;        // play read_reason
    double helper = 5.0;        // front_control.py: presenter --settings and --set
    double audioEnd = 2.0;      // play: the sound helper after its stream closed
    double poll = 0.25;         // play: the pad channel's timeout between polls
};
const Graces &defaultGraces();

// One end of a channel that the launcher owns. Move only. It closes at destruction.
class Channel {
public:
    Channel() = default;
    explicit Channel(Native native, bool messages = false, bool socket = false);
    Channel(Channel &&other) noexcept;
    Channel &operator=(Channel &&other) noexcept;
    Channel(const Channel &) = delete;
    Channel &operator=(const Channel &) = delete;
    ~Channel();

    bool valid() const;
    Native native() const { return native_; }
    // The decimal value for a *_FD variable (oschannel.number).
    std::string number() const;
    void close();
    Native release();

    // nullopt blocks. 0 does not wait: Python's setblocking(False), so a sendAll to a full channel throws OsError
    // ("[Errno 11] ..." on Linux, "short pipe write" on Windows). Otherwise recv waits at most so many seconds, and so
    // does sendAll on Linux, on a socket or a pipe. A Windows sendAll then waits as long as it needs, as oschannel's
    // _Pipe.sendall does. Every wait of recv, readable and sendAll throws Interrupted for a pending Ctrl+C on the
    // owning thread (Interrupts), also before it returns, and a blocking sendAll looks after each partial write.
    // A timed sendAll on a Linux pipe sets O_NONBLOCK on the open file description for the time of the call. A child
    // that holds the same description would see it too, so use a timed send only on an end that no child holds.
    // On Windows, the first sendAll after a change to 0 fails if the other end has an earlier message unread. So give a
    // channel its 0 before its first send, and keep it.
    void setTimeout(std::optional<double> seconds) { timeout_ = seconds; }
    std::optional<double> timeout() const { return timeout_; }
    // True if a recv would not wait: data, or the end of the channel (oschannel.readable).
    bool readable(double seconds) const;
    // Up to size bytes. 0 is the end of the channel, also after a reset or a broken pipe. On a message channel one
    // call returns one message. Throws ChannelTimeout, or std::system_error (on Windows also for a message larger
    // than size, as oschannel.py does). A socket reset throws ConnectionReset, as Python's recv does.
    std::size_t recv(void *data, std::size_t size);
    std::string recv(std::size_t size);
    // All bytes. False if the other end is gone (BrokenPipeError and ConnectionResetError of play).
    bool sendAll(const void *data, std::size_t size);
    bool sendAll(const std::string &data) { return sendAll(data.data(), data.size()); }

private:
    Native native_ =
#ifdef _WIN32
        nullptr;
#else
        -1;
#endif
    bool messages_ = false;
    bool socket_ = false;
    std::optional<double> timeout_;
#ifdef _WIN32
    bool nowait_ = false;  // the pipe's mode, PIPE_NOWAIT or PIPE_WAIT, since the last sendAll
#endif
};

// oschannel.socket_pair. Stream: SOCK_STREAM or a byte pipe of 65536 bytes. Messages: SOCK_SEQPACKET or a message
// pipe of 65536 bytes. Audio: SOCK_SEQPACKET with SO_SNDBUF 16384 on b, or a message pipe of AUDIO_MESSAGE bytes.
// On Windows a is the named pipe's server end and b its client end. play gives b to the child, except for the
// recording title channel (the child gets a) and the sound helper's stdin (a).
enum class ChannelKind { Stream, Messages, Audio };
struct ChannelPair {
    Channel a, b;
};
ChannelPair socketPair(ChannelKind kind = ChannelKind::Stream);
// The rate word and the largest AI DMA (src/platform/host_win32.c).
constexpr std::size_t AUDIO_MESSAGE = 4 + 0x40000;

// oschannel.video_pipe. Windows: a byte pipe of 1 MiB (reader a, writer b). Linux with a movie: an os.pipe.
// Linux free play: nullopt, and the presenter starts with Stdin::Pipe; its stdin writer is the game's stream.
std::optional<ChannelPair> videoPipe(bool movie);

// The environment of a child, in the order of the launcher's own. On Windows the names are upper case, as in
// Python's os.environ, and a lookup ignores case.
class Environment {
public:
    static Environment current();
    std::optional<std::string> get(const std::string &name) const;
    void set(const std::string &name, const std::string &value);
    void setDefault(const std::string &name, const std::string &value);
    void erase(const std::string &name);
    bool contains(const std::string &name) const { return get(name).has_value(); }
    const std::vector<std::pair<std::string, std::string>> &entries() const { return entries_; }

private:
    std::vector<std::pair<std::string, std::string>> entries_;
};
// play launch(): the launcher's environment without PORT_* and without CONKER_RECORDING_FD, CONKER_READY_FD and
// CONKER_FRONT_FD, which belong to one child each.
Environment baseEnvironment(const Environment &from);
// oschannel.prepare_environment: GIO_USE_VFS=local (Linux), SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS=1 and on Windows the
// three XInput-only hints, each only if not set, in the launcher's own environment so that every child inherits them.
// Linux also ignores SIGPIPE in the launcher, as Python does at its start; children get the default back.
void prepareEnvironment();

struct StartOptions {
    std::vector<std::string> command;  // UTF-8. The first word is the program.
    Environment env = Environment::current();
    std::vector<Native> inherit;       // channels that the child gets by number (start_child's handles)
    enum class Stdin { Inherit, Handle, Pipe, Null } stdinMode = Stdin::Inherit;
    Native stdinHandle{};              // for Stdin::Handle
    bool captureStdout = false;        // Child::stdoutReader
    bool captureStderr = false;        // Child::stderrReader (separate)
    bool stderrToStdout = false;       // with captureStdout: stderr into the same pipe (start.py)
    bool newGroup = false;             // Linux: process_group=0 (oschannel.group of a recording)
    bool noWindow = false;             // Windows: CREATE_NO_WINDOW (start.py's helper runs)
};
// oschannel.group: on Windows join the launcher's Job (once) and start in a new process group. On Linux only a
// recording starts its children in a new process group, so that a terminal Ctrl+C reaches only the launcher.
void applyGroup(StartOptions &options, bool recording);
// Windows: create the Job with KILL_ON_JOB_CLOSE and put the launcher in it, once. Linux: nothing.
void joinLauncherJob();

class Child {
public:
    // Python's Popen. Throws std::system_error if the program cannot start (Python's OSError), so a missing game
    // is an error at the start and never a status 127.
    static Child start(const StartOptions &options);
    Child();
    Child(Child &&) noexcept;
    Child &operator=(Child &&) noexcept;
    ~Child();

    bool valid() const;
    long long pid() const;
    // The status, or nullopt while the child runs.
    std::optional<Status> poll();
    // Throws TimeoutExpired after timeout seconds. nullopt waits without a limit. Throws Interrupted on Ctrl+C.
    Status wait(std::optional<double> timeout = std::nullopt);
    std::optional<Status> returncode() const { return status_; }
    void terminate();  // SIGTERM, or TerminateProcess with exit code 1
    void kill();       // SIGKILL, or the same TerminateProcess
    Channel &stdinWriter() { return stdin_; }
    Channel &stdoutReader() { return stdout_; }
    Channel &stderrReader() { return stderr_; }

private:
    struct Handle;
    std::unique_ptr<Handle> handle_;
    std::optional<Status> status_;
    Channel stdin_, stdout_, stderr_;
};

// oschannel.stop: end a child. A child that has ended is true at once. Otherwise send "quit" on the quit channel
// (Windows free play) or terminate, and wait; after graces.stopWait kill it and wait graces.killWait. False if it
// still exists after the kill, for example because it hangs in a driver. A broken quit channel is ignored.
bool stop(Child *child, Channel *quit = nullptr, const Graces &graces = defaultGraces());
// oschannel.game_status: on Linux SIGTERM after a window close is 0.
Status gameStatus(Status status, bool windowClosed);
// oschannel.successful: 0, or on Linux SIGPIPE.
bool successful(Status status);

// subprocess.run with a timeout and captured stdout (front_control.py and start.py). stderr follows
// options.captureStderr and options.stderrToStdout: inherited by default, as check_output leaves it. A piped stdin is
// closed at once, as communicate() without input does. On a timeout, Ctrl+C or another error the child is killed and
// waited for, then the error (TimeoutExpired, Interrupted, ...) goes on.
struct RunResult {
    Status status;
    std::string out, err;
};
RunResult run(StartOptions options, double timeout);

// oschannel.quit_channel: on Windows free play without a movie, the game's PORT_LIVE_QUIT_FD. Returns the launcher's
// end. On Linux nothing (an invalid channel): the launcher's SIGTERM stops the game.
Channel quitChannel(Environment &env, std::vector<Native> &handles, std::vector<Channel> &keep);

// The starting EEPROM of a movie (oschannel.starting_image). Linux: a sealed memfd with the seed, passed to the game
// as /proc/self/fd/N. Windows: start.eep of the session folder, opened so that nobody can write or replace it until
// the game exits, and compared with the seed.
struct StartingImage {
    Channel keep;      // the memfd or the lock. Keep it until the game exits.
    std::string path;  // PORT_LIVE_EEPROM
};
StartingImage startingImage(const std::string &directory, const std::string &seed, std::vector<Native> &handles);

// Ctrl+C. A recording asks for a stop with the first and interrupts with the second (play recording_interrupts).
// Without one the first interrupts. Linux: SIGINT. Windows: CTRL_C_EVENT of the console.
// Only the thread that made the Interrupts gets Interrupted, from check() and from the waits, as only Python's main
// thread gets KeyboardInterrupt. The waits of other threads (a drain thread, a save writer) ignore the flag and leave
// it for that thread. An Interrupts made inside another one gives back the outer one's handler and state when it ends.
class Interrupts {
public:
    explicit Interrupts(bool recording);
    ~Interrupts();
    Interrupts(const Interrupts &) = delete;
    Interrupts &operator=(const Interrupts &) = delete;
    static bool stopRequested();
    static bool interrupted();
    static void check();   // on the owning thread: throws Interrupted once for each interrupting Ctrl+C
    static void deliver(); // what one Ctrl+C does (tests)

private:
    struct Saved;  // the state and the handler before this one
    std::unique_ptr<Saved> saved_;
};

// --- The RT64 game: its start and its window (play start_vulkan, read_reason, start_play and PlayWindow). ---

constexpr std::size_t MAX_REASON = 511;  // port/rt64/session.h
// The launcher's text when a child survives its kill (play NOT_ENDED).
extern const char *const NOT_ENDED;

// Valid UTF-8 (RFC 3629, Unicode table 3-7) stays. Each maximal part of an invalid sequence becomes one U+FFFD: the
// practice that chapter 3.9 of the Unicode Standard describes.
std::string decodeReplace(const std::string &bytes);
// The rest of the ready channel after E, at most MAX_REASON bytes in graces.reason seconds.
std::string readReason(Channel &ready, const Graces &graces = defaultGraces());

// An error of the start, with the text that play shows (Python's str(OSError)).
struct StartError : std::runtime_error {
    explicit StartError(const std::string &what) : std::runtime_error(what) {}
};
// play failed_start: stop a game that did not start. Returns the text to raise: the error, or the error and
// NOT_ENDED if the game survives.
std::string failedStart(Child &game, const std::string &error, const Graces &graces = defaultGraces());
// play start_vulkan: start the game with CONKER_READY_FD set to b of a Stream pair and wait for "1". "E" and a reason,
// the end of the channel or the timeout throw StartError after the game was stopped. Any other error, Ctrl+C too, also
// stops the game before it goes on. a stays with the caller as the window channel.
Child startVulkan(StartOptions options, ChannelPair &ready, const Graces &graces = defaultGraces());
// The view after "1" when the command has --widescreen: two little-endian int32, width and height of the aspect.
std::pair<std::int32_t, std::int32_t> readView(Channel &ready, Child &game, const Graces &graces = defaultGraces());

// play PlayWindow: the game sends Q when the player closes the window, and E and a reason before it ends with an
// error. poll() is the game's status, or 0 once the window closed, and throws GameEnded if the game reported an error
// and did not end within graces.error.
struct GameEnded : std::runtime_error {
    explicit GameEnded(const std::string &what) : std::runtime_error(what) {}
};
class PlayWindow {
public:
    PlayWindow(Child &game, Channel &channel, const Graces &graces = defaultGraces());
    void listen();
    std::optional<Status> poll();
    Status wait(std::optional<double> timeout = std::nullopt) { return game_.wait(timeout); }
    bool closed() const { return closed_; }
    const std::string &reason() const { return reason_; }

private:
    Child &game_;
    Channel &channel_;
    Graces graces_;
    std::string received_;
    bool closed_ = false;
    std::string reason_;
    std::optional<double> deadline_;
};

// The monotonic clock of the waits, in seconds.
double monotonic();

// The Windows command line of a list of arguments, by Microsoft's rule for splitting it ("Parsing C command-line
// arguments"). Portable, so that every build tests it. An argument stands in quotes only if it is empty or holds a space
// or a tab.
std::string list2cmdline(const std::vector<std::string> &arguments);
// Python's str(OSError) of a failed start: "[Errno 2] No such file or directory: 'PATH'" on Linux,
// "[WinError 2] TEXT" on Windows.
std::string osErrorText(int code, const std::string &filename);

}  // namespace launcher::proc

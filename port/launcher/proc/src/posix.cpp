// Linux (and other POSIX systems) form of the process layer (proc.h): socket pairs, pipes, the sealed memfd, fork and
// exec with the fds passed by number, as Python's subprocess.Popen with pass_fds and close_fds does.
#include "launcher/proc.h"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#ifdef __linux__
#include <linux/memfd.h>
#endif

extern char **environ;

namespace launcher::proc {

namespace {

[[noreturn]] void fail(const char *what) { throw std::system_error(errno, std::system_category(), what); }

int milliseconds(double seconds) {
    if (seconds < 0) return -1;
    double ms = seconds * 1000.0;
    return ms > 2e9 ? 2000000000 : static_cast<int>(ms + 0.999);  // never round a short wait down to no wait
}

// poll for one event, retrying after a signal with the time left. Every wait, with a limit or without, looks at the
// Ctrl+C flags at least every 100 ms and before it returns: the signal can reach another thread of the launcher, and a
// pending Ctrl+C throws Interrupted, as Python raises KeyboardInterrupt at its next step.
bool waitFor(int fd, short events, double seconds) {
    double end = seconds < 0 ? 0 : monotonic() + seconds;
    for (;;) {
        pollfd p{fd, events, 0};
        int left = seconds < 0 ? 100 : std::min(100, milliseconds(std::max(0.0, end - monotonic())));
        int n = ::poll(&p, 1, left);
        if (n < 0 && errno != EINTR) fail("poll");
        Interrupts::check();
        if (n > 0) return true;
        if (n == 0 && seconds >= 0 && monotonic() >= end) return false;
    }
}

// A pipe has no send timeout of its own: with a timeout, sendAll makes the launcher's end nonblocking for the time of
// the call, as a socket with a timeout is.
struct NonBlocking {
    int fd, flags;
    NonBlocking(int fd, bool on) : fd(on ? fd : -1), flags(on ? fcntl(fd, F_GETFL) : -1) {
        if (this->fd >= 0 && flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }
    ~NonBlocking() {
        if (fd >= 0 && flags >= 0) fcntl(fd, F_SETFL, flags);
    }
};

std::string pyRepr(const std::string &text) {
    char quote = text.find('\'') != std::string::npos && text.find('"') == std::string::npos ? '"' : '\'';
    std::string out(1, quote);
    for (unsigned char c : text) {
        if (c == '\\' || c == static_cast<unsigned char>(quote)) {
            out += '\\';
            out += char(c);
        } else if (c == '\t') {
            out += "\\t";
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else if (c < 0x20 || c == 0x7F) {
            static const char hex[] = "0123456789abcdef";
            out += "\\x";
            out += hex[c >> 4];
            out += hex[c & 15];
        } else {
            out += char(c);
        }
    }
    return out + quote;
}

extern "C" void onInterrupt(int) { Interrupts::deliver(); }

}  // namespace

std::string osErrorText(int code, const std::string &filename) {
    std::string text = "[Errno " + std::to_string(code) + "] " + std::strerror(code);
    return filename.empty() ? text : text + ": " + pyRepr(filename);
}

// Each Interrupts installs the handler and keeps the one before it, so that an inner one gives back the outer's.
// Python installs its KeyboardInterrupt handler at its start only over the default. So a SIGINT that the launcher
// inherited as ignored (a shell that starts it in the background without job control) stays ignored, except while a
// recording asks for its stop: play's recording_interrupts sets its own handler over the ignore.
void *installInterruptHandler(bool recording) {
    auto *previous = new struct sigaction;
    sigaction(SIGINT, nullptr, previous);
    if (!recording && previous->sa_handler == SIG_IGN && !(previous->sa_flags & SA_SIGINFO)) return previous;
    struct sigaction action {};
    action.sa_handler = onInterrupt;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0;  // no SA_RESTART: a wait returns EINTR and checks the flags
    sigaction(SIGINT, &action, nullptr);
    return previous;
}

void restoreInterruptHandler(void *previous) {
    auto *action = static_cast<struct sigaction *>(previous);
    sigaction(SIGINT, action, nullptr);
    delete action;
}

// --- Channel ---

Channel::Channel(Native native, bool messages, bool socket) : native_(native), messages_(messages), socket_(socket) {}

Channel::Channel(Channel &&other) noexcept
    : native_(other.native_), messages_(other.messages_), socket_(other.socket_), timeout_(other.timeout_) {
    other.native_ = -1;
}

Channel &Channel::operator=(Channel &&other) noexcept {
    if (this != &other) {
        close();
        native_ = other.native_;
        messages_ = other.messages_;
        socket_ = other.socket_;
        timeout_ = other.timeout_;
        other.native_ = -1;
    }
    return *this;
}

Channel::~Channel() { close(); }

bool Channel::valid() const { return native_ >= 0; }

std::string Channel::number() const { return std::to_string(native_); }

void Channel::close() {
    if (native_ >= 0) ::close(native_);
    native_ = -1;
}

Native Channel::release() {
    Native native = native_;
    native_ = -1;
    return native;
}

bool Channel::readable(double seconds) const { return waitFor(native_, POLLIN, seconds); }

std::size_t Channel::recv(void *data, std::size_t size) {
    for (;;) {
        // Without a timeout too, so that the wait looks at the Ctrl+C flags (waitFor).
        if (!readable(timeout_ ? *timeout_ : -1.0)) throw ChannelTimeout();
        ssize_t n = socket_ ? ::recv(native_, data, size, 0) : ::read(native_, data, size);
        if (n >= 0) return static_cast<std::size_t>(n);
        if (errno == ECONNRESET) throw ConnectionReset();
        if (errno != EINTR) fail("recv");
        Interrupts::check();
    }
}

// Python's sendall. With a timeout, a send never blocks (MSG_DONTWAIT on a socket, O_NONBLOCK on a pipe): it sends
// what fits, and waits for room until the deadline. A timeout of 0 is setblocking(False), and a full channel then gives
// BlockingIOError.
bool Channel::sendAll(const void *data, std::size_t size) {
    const char *p = static_cast<const char *>(data);
    bool timed = timeout_.has_value();
    double end = timed ? monotonic() + *timeout_ : 0;
    NonBlocking pipe(native_, timed && !socket_);
    do {
        ssize_t n = socket_ ? ::send(native_, p, size, MSG_NOSIGNAL | (timed ? MSG_DONTWAIT : 0))
                            : ::write(native_, p, size);
        if (n < 0) {
            if (errno == EPIPE || errno == ECONNRESET) return false;
            if (timed && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                if (*timeout_ <= 0) throw OsError(EAGAIN, osErrorText(EAGAIN, ""));
                if (!waitFor(native_, POLLOUT, std::max(0.0, end - monotonic()))) throw ChannelTimeout();
                continue;
            }
            if (errno != EINTR) fail("send");
            Interrupts::check();
            continue;
        }
        p += n;
        size -= static_cast<std::size_t>(n);
        if (size) Interrupts::check();  // after a partial write, as CPython's sendall checks for signals
    } while (size);
    return true;
}

ChannelPair socketPair(ChannelKind kind) {
    bool messages = kind != ChannelKind::Stream;
    int fds[2];
    if (socketpair(AF_UNIX, (messages ? SOCK_SEQPACKET : SOCK_STREAM) | SOCK_CLOEXEC, 0, fds)) fail("socketpair");
    ChannelPair pair{Channel(fds[0], messages, true), Channel(fds[1], messages, true)};
    if (kind == ChannelKind::Audio) {
        int size = 16384;
        if (setsockopt(fds[1], SOL_SOCKET, SO_SNDBUF, &size, sizeof(size))) fail("setsockopt");
    }
    return pair;
}

std::optional<ChannelPair> videoPipe(bool movie) {
    if (!movie) return std::nullopt;
    int fds[2];
    if (pipe2(fds, O_CLOEXEC)) fail("pipe");
    return ChannelPair{Channel(fds[0]), Channel(fds[1])};
}

// --- Environment ---

Environment Environment::current() {
    Environment env;
    for (char **entry = environ; entry && *entry; entry++) {
        const char *equal = std::strchr(*entry, '=');
        if (!equal || equal == *entry) continue;
        std::string name(*entry, static_cast<std::size_t>(equal - *entry));
        if (!env.contains(name)) env.entries_.emplace_back(name, equal + 1);  // the first of two wins, as in Python
    }
    return env;
}

void prepareEnvironment() {
#ifdef __linux__
    setenv("GIO_USE_VFS", "local", 0);
#endif
    setenv("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1", 0);
    std::signal(SIGPIPE, SIG_IGN);
}

void joinLauncherJob() {}

// --- Child ---

struct Child::Handle {
    pid_t pid;
};

Child::Child() = default;
Child::Child(Child &&) noexcept = default;
Child &Child::operator=(Child &&) noexcept = default;

Child::~Child() {
    if (handle_ && !status_) poll();  // collect a child that has ended; a running one stays running
}

bool Child::valid() const { return static_cast<bool>(handle_); }
long long Child::pid() const { return handle_ ? handle_->pid : -1; }

namespace {

Status decode(int status) { return WIFSIGNALED(status) ? -WTERMSIG(status) : WEXITSTATUS(status); }

void closeRange(int first, unsigned last) {
#ifdef SYS_close_range
    if (syscall(SYS_close_range, static_cast<unsigned>(first), last, 0u) == 0) return;
#endif
    struct rlimit limit;
    unsigned top = getrlimit(RLIMIT_NOFILE, &limit) == 0 && limit.rlim_cur != RLIM_INFINITY
                       ? static_cast<unsigned>(std::min<rlim_t>(limit.rlim_cur, 1u << 20))
                       : 1u << 16;
    for (unsigned fd = static_cast<unsigned>(first); fd < top && fd <= last; fd++) ::close(static_cast<int>(fd));
}

std::vector<std::string> pathList(const Environment &env) {
    std::string path = env.get("PATH").value_or("/bin:/usr/bin");  // os.defpath
    std::vector<std::string> dirs;
    std::size_t start = 0;
    for (;;) {
        std::size_t colon = path.find(':', start);
        dirs.push_back(path.substr(start, colon - start));
        if (colon == std::string::npos) break;
        start = colon + 1;
    }
    return dirs;
}

}  // namespace

Child Child::start(const StartOptions &options) {
    if (options.command.empty()) throw std::invalid_argument("empty command");
    // Everything the child needs is made before fork: between fork and exec it makes only async-signal-safe calls.
    std::vector<std::string> programs;
    const std::string &name = options.command[0];
    if (name.find('/') != std::string::npos) {
        programs.push_back(name);
    } else {
        for (const std::string &dir : pathList(options.env)) programs.push_back((dir.empty() ? "." : dir) + "/" + name);
    }
    std::vector<char *> argv;
    for (const std::string &word : options.command) argv.push_back(const_cast<char *>(word.c_str()));
    argv.push_back(nullptr);
    std::vector<std::string> pairs;
    for (const auto &[key, value] : options.env.entries()) pairs.push_back(key + "=" + value);
    std::vector<char *> envp;
    for (std::string &pair : pairs) envp.push_back(pair.data());
    envp.push_back(nullptr);

    Child child;
    Channel stdinRead, stdoutWrite, stderrWrite, null;
    int in = -1, out = -1, err = -1;
    int fds[2];
    switch (options.stdinMode) {
    case StartOptions::Stdin::Inherit:
        break;
    case StartOptions::Stdin::Handle:
        in = options.stdinHandle;
        break;
    case StartOptions::Stdin::Pipe:
        if (pipe2(fds, O_CLOEXEC)) fail("pipe");
        stdinRead = Channel(fds[0]);
        child.stdin_ = Channel(fds[1]);
        in = fds[0];
        break;
    case StartOptions::Stdin::Null:
        null = Channel(::open("/dev/null", O_RDONLY | O_CLOEXEC));
        if (!null.valid()) fail("/dev/null");
        in = null.native();
        break;
    }
    if (options.captureStdout) {
        if (pipe2(fds, O_CLOEXEC)) fail("pipe");
        child.stdout_ = Channel(fds[0]);
        stdoutWrite = Channel(fds[1]);
        out = fds[1];
        if (options.stderrToStdout) err = fds[1];
    }
    if (options.captureStderr) {
        if (pipe2(fds, O_CLOEXEC)) fail("pipe");
        child.stderr_ = Channel(fds[0]);
        stderrWrite = Channel(fds[1]);
        err = fds[1];
    }
    int errors[2];
    if (pipe2(errors, O_CLOEXEC)) fail("pipe");
    Channel errorRead(errors[0]), errorWrite(errors[1]);
    std::vector<int> keep(options.inherit.begin(), options.inherit.end());
    keep.push_back(errors[1]);
    std::sort(keep.begin(), keep.end());
    keep.erase(std::unique(keep.begin(), keep.end()), keep.end());

    pid_t pid = fork();
    if (pid < 0) fail("fork");
    if (pid == 0) {
        int stage = 0;
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, nullptr);
        // restore_signals: Python ignores these in the launcher, the child gets the default.
        struct sigaction dfl {};
        dfl.sa_handler = SIG_DFL;
        sigaction(SIGPIPE, &dfl, nullptr);
        sigaction(SIGXFSZ, &dfl, nullptr);
        // A source of a standard stream that is itself 0, 1 or 2 moves above 2 first, so that no dup2 below
        // overwrites another source (Python's _posixsubprocess does the same with dup).
        if (in > 0 && in <= 2 && (in = fcntl(in, F_DUPFD_CLOEXEC, 3)) < 0) goto failed;
        if (out >= 0 && out != 1 && out <= 2 && (out = fcntl(out, F_DUPFD_CLOEXEC, 3)) < 0) goto failed;
        if (err >= 0 && err < 2 && (err = fcntl(err, F_DUPFD_CLOEXEC, 3)) < 0) goto failed;
        if ((in >= 0 && in != 0 && dup2(in, 0) < 0) || (out >= 0 && out != 1 && dup2(out, 1) < 0) ||
            (err >= 0 && err != 2 && dup2(err, 2) < 0))
            goto failed;
        // A standard stream that is already in place loses its close-on-exec flag.
        if (in == 0) fcntl(0, F_SETFD, 0);
        if (out == 1) fcntl(1, F_SETFD, 0);
        if (err == 2) fcntl(2, F_SETFD, 0);
        stage = 1;
        if (options.newGroup && setpgid(0, 0) < 0) goto failed;
        {
            int next = 3;
            for (int fd : keep) {
                if (fd > next) closeRange(next, static_cast<unsigned>(fd - 1));
                if (fd >= next) next = fd + 1;
            }
            closeRange(next, ~0u);
            for (int fd : keep)
                if (fd != errors[1] && fcntl(fd, F_SETFD, 0) < 0) goto failed;  // 0 to 2 too, as pass_fds
        }
        stage = 2;
        {
            int first = 0;
            for (const std::string &program : programs) {
                execve(program.c_str(), argv.data(), envp.data());
                if (!first && errno != ENOENT && errno != ENOTDIR) first = errno;
            }
            if (first) errno = first;
        }
    failed:
        int report[2] = {errno, stage};
        ssize_t ignored = write(errors[1], report, sizeof(report));
        (void)ignored;
        _exit(255);
    }
    child.handle_ = std::make_unique<Handle>(Handle{pid});
    errorWrite.close();
    stdinRead.close();
    stdoutWrite.close();
    stderrWrite.close();
    int report[2];
    std::size_t got = 0;
    while (got < sizeof(report)) {
        ssize_t n = read(errors[0], reinterpret_cast<char *>(report) + got, sizeof(report) - got);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        got += static_cast<std::size_t>(n);
    }
    if (got) {
        int status;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        child.handle_.reset();
        // Python names the program when exec failed, and nothing for an earlier step.
        throw OsError(report[0], osErrorText(report[0], report[1] == 2 ? name : std::string()));
    }
    return child;
}

std::optional<Status> Child::poll() {
    if (status_ || !handle_) return status_;
    int status;
    pid_t done = waitpid(handle_->pid, &status, WNOHANG);
    if (done == handle_->pid)
        status_ = decode(status);
    else if (done < 0 && errno == ECHILD)
        status_ = 0;  // as Python
    return status_;
}

Status Child::wait(std::optional<double> timeout) {
    if (poll()) return *status_;
    // Python's loop: sleep 0.5 ms, doubling up to 50 ms, until the end.
    // Without a limit the same loop looks at the Ctrl+C flags at least every 50 ms.
    double end = timeout ? monotonic() + *timeout : 0, delay = 0.0005;
    for (;;) {
        if (poll()) return *status_;
        Interrupts::check();  // also before a timeout
        double left = timeout ? end - monotonic() : 0.05;
        if (left <= 0) throw TimeoutExpired("timed out waiting for " + std::to_string(handle_->pid));
        delay = std::min({delay * 2, left, 0.05});
        struct timespec pause {
            static_cast<time_t>(delay), static_cast<long>((delay - static_cast<time_t>(delay)) * 1e9)
        };
        nanosleep(&pause, nullptr);
    }
}

void Child::terminate() {
    if (handle_ && !poll()) ::kill(handle_->pid, SIGTERM);
}

void Child::kill() {
    if (handle_ && !poll()) ::kill(handle_->pid, SIGKILL);
}

// --- Movies and quit ---

Channel quitChannel(Environment &, std::vector<Native> &, std::vector<Channel> &) { return Channel(); }

StartingImage startingImage(const std::string &, const std::string &seed, std::vector<Native> &handles) {
#ifdef __linux__
    int fd = static_cast<int>(syscall(SYS_memfd_create, "conker-start-eeprom", MFD_CLOEXEC | MFD_ALLOW_SEALING));
    if (fd < 0) fail("memfd_create");
    Channel image(fd);
    const char *p = seed.data();
    std::size_t left = seed.size();
    while (left) {
        ssize_t n = write(fd, p, left);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) fail("write");
        p += n;
        left -= static_cast<std::size_t>(n);
    }
    if (fcntl(fd, F_ADD_SEALS, F_SEAL_WRITE | F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL)) fail("F_ADD_SEALS");
    handles.push_back(fd);
    return StartingImage{std::move(image), "/proc/self/fd/" + std::to_string(fd)};
#else
    (void)seed;
    (void)handles;
    throw std::runtime_error("the sealed starting image needs Linux");
#endif
}

}  // namespace launcher::proc

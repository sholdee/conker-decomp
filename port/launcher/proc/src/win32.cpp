// Windows form of the process layer (proc.h): named pipes, handles passed by number in a STARTUPINFO handle list,
// CREATE_NEW_PROCESS_GROUP and the launcher's Job object, as oschannel.py and Python's subprocess.Popen do.
#include "launcher/proc.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <random>

namespace launcher::proc {

namespace {

[[noreturn]] void fail(const char *what, DWORD error = GetLastError()) {
    throw std::system_error(static_cast<int>(error), std::system_category(), what);
}

std::wstring wide(const std::string &text) {
    if (text.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), n);
    return out;
}

std::string utf8(const wchar_t *text, std::size_t size) {
    if (!size) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, text, static_cast<int>(size), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, static_cast<int>(size), out.data(), n, nullptr, nullptr);
    return out;
}

bool endOfPipe(DWORD error) {
    return error == ERROR_BROKEN_PIPE || error == ERROR_NO_DATA || error == ERROR_PIPE_NOT_CONNECTED;
}

void pause(double seconds) { Sleep(static_cast<DWORD>(seconds * 1000.0 + 0.999)); }

BOOL WINAPI onControl(DWORD event) {
    if (event != CTRL_C_EVENT) return FALSE;
    Interrupts::deliver();
    return TRUE;
}

}  // namespace

std::string osErrorText(int code, const std::string &filename) {
    wchar_t *buffer = nullptr;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                             nullptr, static_cast<DWORD>(code), MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                             reinterpret_cast<wchar_t *>(&buffer), 0, nullptr);
    // Python removes the line end and the full stop.
    while (n && (buffer[n - 1] <= L' ' || buffer[n - 1] == L'.')) n--;
    std::string text = "[WinError " + std::to_string(code) + "] " + utf8(buffer ? buffer : L"", n);
    if (buffer) LocalFree(buffer);
    return filename.empty() ? text : text + ": '" + filename + "'";
}

// One registration for all nested Interrupts: a second one would call onControl twice for one Ctrl+C.
int gHandlerCount = 0;

void *installInterruptHandler(bool) {
    if (gHandlerCount++ == 0) SetConsoleCtrlHandler(onControl, TRUE);
    return nullptr;
}

void restoreInterruptHandler(void *) {
    if (--gHandlerCount == 0) SetConsoleCtrlHandler(onControl, FALSE);
}

// --- Channel ---

Channel::Channel(Native native, bool messages, bool socket) : native_(native), messages_(messages), socket_(socket) {}

Channel::Channel(Channel &&other) noexcept
    : native_(other.native_), messages_(other.messages_), socket_(other.socket_), timeout_(other.timeout_),
      nowait_(other.nowait_) {
    other.native_ = nullptr;
}

Channel &Channel::operator=(Channel &&other) noexcept {
    if (this != &other) {
        close();
        native_ = other.native_;
        messages_ = other.messages_;
        socket_ = other.socket_;
        timeout_ = other.timeout_;
        nowait_ = other.nowait_;
        other.native_ = nullptr;
    }
    return *this;
}

Channel::~Channel() { close(); }

bool Channel::valid() const { return native_ != nullptr && native_ != INVALID_HANDLE_VALUE; }

std::string Channel::number() const { return std::to_string(reinterpret_cast<std::uintptr_t>(native_)); }

void Channel::close() {
    if (valid()) CloseHandle(native_);
    native_ = nullptr;
}

Native Channel::release() {
    Native native = native_;
    native_ = nullptr;
    return native;
}

// oschannel.readable: PeekNamedPipe every millisecond. The end of the pipe counts as readable.
bool Channel::readable(double seconds) const {
    double end = monotonic() + seconds;
    for (;;) {
        DWORD available = 0;
        bool ended = false;
        if (!PeekNamedPipe(native_, nullptr, 0, nullptr, &available, nullptr)) {
            DWORD error = GetLastError();
            if (!endOfPipe(error)) fail("PeekNamedPipe", error);
            ended = true;
        }
        Interrupts::check();  // also before a return: Python raises KeyboardInterrupt at its next step
        if (available || ended) return true;
        double left = seconds < 0 ? 1.0 : end - monotonic();
        if (left <= 0) return false;
        pause(std::min(0.001, left));
    }
}

std::size_t Channel::recv(void *data, std::size_t size) {
    // Without a timeout, wait in the same loop, so that Ctrl+C is seen; ReadFile then does not wait.
    if (!readable(timeout_ ? *timeout_ : -1.0)) throw ChannelTimeout();
    DWORD n = 0;
    if (!ReadFile(native_, data, static_cast<DWORD>(size), &n, nullptr)) {
        DWORD error = GetLastError();
        if (endOfPipe(error)) return 0;
        fail("ReadFile", error);  // also ERROR_MORE_DATA: a message larger than size
    }
    return n;
}

// oschannel's _Pipe.sendall. A timeout of 0 is setblocking(False): the write does not wait (PIPE_NOWAIT), and a full
// pipe gives a short write. Other timeouts wait, as Python's sendall does on a pipe. The pipe keeps its mode between
// sends: Windows refuses the change to PIPE_NOWAIT while a sent message is unread (ERROR_PIPE_BUSY). Wine allows it.
bool Channel::sendAll(const void *data, std::size_t size) {
    bool nowait = timeout_ && *timeout_ <= 0;
    if (nowait != nowait_) {
        DWORD mode = (messages_ ? PIPE_READMODE_MESSAGE : PIPE_READMODE_BYTE) | (nowait ? PIPE_NOWAIT : PIPE_WAIT);
        if (!SetNamedPipeHandleState(native_, &mode, nullptr, nullptr)) fail("SetNamedPipeHandleState");
        nowait_ = nowait;
    }
    DWORD n = 0;
    if (!WriteFile(native_, data, static_cast<DWORD>(size), &n, nullptr)) {
        DWORD error = GetLastError();
        if (endOfPipe(error)) return false;
        fail("WriteFile", error);
    }
    if (n != size) throw OsError(ERROR_NO_DATA, "short pipe write");  // Python's BlockingIOError("short pipe write")
    return true;
}

namespace {

// oschannel._pipes: one instance of a local named pipe, its server end a and its client end b.
ChannelPair pipes(bool messages, DWORD size) {
    static std::random_device random;
    char hex[33];
    for (int i = 0; i < 4; i++) std::snprintf(hex + 8 * i, 9, "%08x", static_cast<unsigned>(random()));
    std::wstring name = L"\\\\.\\pipe\\sloprano64-" + wide(hex);
    DWORD mode = (messages ? PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE : 0) | PIPE_REJECT_REMOTE_CLIENTS;
    HANDLE server = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE, mode, 1, size,
                                     size, 0, nullptr);
    if (server == INVALID_HANDLE_VALUE) fail("CreateNamedPipe");
    Channel a(server, messages);
    HANDLE client = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (client == INVALID_HANDLE_VALUE) fail("CreateFile");
    Channel b(client, messages);
    if (messages) {
        DWORD read = PIPE_READMODE_MESSAGE;  // the client starts in byte read mode
        if (!SetNamedPipeHandleState(client, &read, nullptr, nullptr)) fail("SetNamedPipeHandleState");
    }
    return ChannelPair{std::move(a), std::move(b)};
}

}  // namespace

ChannelPair socketPair(ChannelKind kind) {
    if (kind == ChannelKind::Audio) return pipes(true, static_cast<DWORD>(AUDIO_MESSAGE));
    return pipes(kind == ChannelKind::Messages, 65536);
}

std::optional<ChannelPair> videoPipe(bool) { return pipes(false, 1 << 20); }

// --- Environment ---

Environment Environment::current() {
    Environment env;
    wchar_t *block = GetEnvironmentStringsW();
    for (const wchar_t *entry = block; entry && *entry; entry += wcslen(entry) + 1) {
        if (*entry == L'=') continue;  // the hidden drive folders, which os.environ leaves out
        const wchar_t *equal = wcschr(entry, L'=');
        if (!equal) continue;
        std::string name = utf8(entry, static_cast<std::size_t>(equal - entry));
        if (!env.contains(name)) env.set(name, utf8(equal + 1, wcslen(equal + 1)));
    }
    if (block) FreeEnvironmentStringsW(block);
    return env;
}

void prepareEnvironment() {
    static const wchar_t *const defaults[][2] = {
        {L"SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", L"1"},
        // The presenter's controller hints: Xbox-compatible controllers through XInput only.
        {L"SDL_DIRECTINPUT_ENABLED", L"0"},
        {L"SDL_JOYSTICK_WGI", L"0"},
        {L"SDL_JOYSTICK_RAWINPUT", L"0"},
    };
    for (const auto &entry : defaults)
        if (!GetEnvironmentVariableW(entry[0], nullptr, 0) && GetLastError() == ERROR_ENVVAR_NOT_FOUND)
            SetEnvironmentVariableW(entry[0], entry[1]);
}

void joinLauncherJob() {
    // Join before the first child, even the settings child. Each child then joins at its creation, with no gap in
    // which a crash of the launcher can leave it running. The launcher owns the only handle; Windows closes it at the
    // launcher's exit, and KILL_ON_JOB_CLOSE ends every child.
    static HANDLE job = [] {
        HANDLE created = CreateJobObjectW(nullptr, nullptr);
        if (!created) fail("CreateJobObject");
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(created, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) ||
            !AssignProcessToJobObject(created, GetCurrentProcess())) {
            DWORD error = GetLastError();
            CloseHandle(created);
            fail("job", error);
        }
        return created;
    }();
    (void)job;
}

// --- Child ---

struct Child::Handle {
    HANDLE process;
    DWORD pid;
    ~Handle() { CloseHandle(process); }
};

Child::Child() = default;
Child::Child(Child &&) noexcept = default;
Child &Child::operator=(Child &&) noexcept = default;
Child::~Child() = default;

bool Child::valid() const { return static_cast<bool>(handle_); }
long long Child::pid() const { return handle_ ? handle_->pid : -1; }

namespace {

// A duplicate that the child inherits (Popen._make_inheritable).
HANDLE inheritable(HANDLE handle) {
    HANDLE copy;
    if (!DuplicateHandle(GetCurrentProcess(), handle, GetCurrentProcess(), &copy, 0, TRUE, DUPLICATE_SAME_ACCESS))
        fail("DuplicateHandle");
    return copy;
}

// Popen's substitute for a missing standard handle: a pipe whose other end is closed.
HANDLE standard(DWORD which, bool input) {
    HANDLE handle = GetStdHandle(which);
    if (handle && handle != INVALID_HANDLE_VALUE) return inheritable(handle);
    HANDLE read, write;
    if (!CreatePipe(&read, &write, nullptr, 0)) fail("CreatePipe");
    CloseHandle(input ? write : read);
    HANDLE kept = input ? read : write;
    HANDLE copy = inheritable(kept);
    CloseHandle(kept);
    return copy;
}

struct Closer {
    std::vector<HANDLE> handles;
    ~Closer() {
        for (HANDLE h : handles) CloseHandle(h);
    }
};

}  // namespace

Child Child::start(const StartOptions &options) {
    if (options.command.empty()) throw std::invalid_argument("empty command");
    Child child;
    Closer closer;  // the child's copies of its standard handles
    HANDLE in, out, err;
    HANDLE read, write;
    switch (options.stdinMode) {
    case StartOptions::Stdin::Inherit:
        in = standard(STD_INPUT_HANDLE, true);
        break;
    case StartOptions::Stdin::Handle:
        in = inheritable(options.stdinHandle);
        break;
    case StartOptions::Stdin::Pipe:
        if (!CreatePipe(&read, &write, nullptr, 0)) fail("CreatePipe");
        child.stdin_ = Channel(write);
        in = inheritable(read);
        CloseHandle(read);
        break;
    case StartOptions::Stdin::Null:
    default: {
        HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0,
                                 nullptr);
        if (nul == INVALID_HANDLE_VALUE) fail("NUL");
        in = inheritable(nul);
        CloseHandle(nul);
        break;
    }
    }
    closer.handles.push_back(in);
    if (options.captureStdout) {
        if (!CreatePipe(&read, &write, nullptr, 0)) fail("CreatePipe");
        child.stdout_ = Channel(read);
        out = inheritable(write);
        CloseHandle(write);
    } else {
        out = standard(STD_OUTPUT_HANDLE, false);
    }
    closer.handles.push_back(out);
    if (options.captureStdout && options.stderrToStdout) {
        err = out;
    } else if (options.captureStderr) {
        if (!CreatePipe(&read, &write, nullptr, 0)) fail("CreatePipe");
        child.stderr_ = Channel(read);
        err = inheritable(write);
        CloseHandle(write);
        closer.handles.push_back(err);
    } else {
        err = standard(STD_ERROR_HANDLE, false);
        closer.handles.push_back(err);
    }

    // The handle list: the channels and the standard handles, once each, without console pseudo handles
    // (Popen._filter_handle_list).
    std::vector<HANDLE> list;
    for (HANDLE h : options.inherit) list.push_back(h);
    list.push_back(in);
    list.push_back(out);
    list.push_back(err);
    std::vector<HANDLE> filtered;
    for (HANDLE h : list) {
        if ((reinterpret_cast<std::uintptr_t>(h) & 3) == 3 && GetFileType(h) == FILE_TYPE_CHAR) continue;
        if (std::find(filtered.begin(), filtered.end(), h) == filtered.end()) filtered.push_back(h);
    }

    STARTUPINFOEXW info{};
    info.StartupInfo.cb = sizeof(info);
    info.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    info.StartupInfo.hStdInput = in;
    info.StartupInfo.hStdOutput = out;
    info.StartupInfo.hStdError = err;
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<char> attributes(size);
    info.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
    if (!InitializeProcThreadAttributeList(info.lpAttributeList, 1, 0, &size)) fail("InitializeProcThreadAttributeList");
    struct Attributes {
        LPPROC_THREAD_ATTRIBUTE_LIST list;
        ~Attributes() { DeleteProcThreadAttributeList(list); }
    } attributeGuard{info.lpAttributeList};
    if (!filtered.empty() &&
        !UpdateProcThreadAttribute(info.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, filtered.data(),
                                   filtered.size() * sizeof(HANDLE), nullptr, nullptr))
        fail("UpdateProcThreadAttribute");

    std::wstring commandLine = wide(list2cmdline(options.command));
    // The environment block, sorted by name without case, as Windows expects it.
    auto entries = options.env.entries();
    std::stable_sort(entries.begin(), entries.end(), [](const auto &x, const auto &y) {
        return _stricmp(x.first.c_str(), y.first.c_str()) < 0;
    });
    std::wstring block;
    for (const auto &[key, value] : entries) {
        block += wide(key + "=" + value);
        block += L'\0';
    }
    if (block.empty()) block += L'\0';
    block += L'\0';

    // oschannel.inherit: only for this start, the listed channels may be inherited.
    std::vector<HANDLE> restore;
    for (HANDLE h : options.inherit) {
        DWORD flags = 0;
        if (GetHandleInformation(h, &flags) && !(flags & HANDLE_FLAG_INHERIT)) {
            if (!SetHandleInformation(h, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT)) fail("SetHandleInformation");
            restore.push_back(h);
        }
    }
    DWORD flags = EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT;
    if (options.newGroup) flags |= CREATE_NEW_PROCESS_GROUP;
    if (options.noWindow) flags |= CREATE_NO_WINDOW;
    PROCESS_INFORMATION process{};
    BOOL started = CreateProcessW(nullptr, commandLine.data(), nullptr, nullptr, filtered.empty() ? FALSE : TRUE, flags,
                                  block.data(), nullptr, &info.StartupInfo, &process);
    DWORD error = GetLastError();
    for (HANDLE h : restore) SetHandleInformation(h, HANDLE_FLAG_INHERIT, 0);
    if (!started) throw OsError(static_cast<int>(error), osErrorText(static_cast<int>(error), ""));
    CloseHandle(process.hThread);
    child.handle_.reset(new Handle{process.hProcess, process.dwProcessId});  // in place: a copy would close it
    return child;
}

std::optional<Status> Child::poll() {
    if (status_ || !handle_) return status_;
    if (WaitForSingleObject(handle_->process, 0) == WAIT_OBJECT_0) {
        DWORD code = 0;
        GetExitCodeProcess(handle_->process, &code);
        status_ = code;
    }
    return status_;
}

Status Child::wait(std::optional<double> timeout) {
    double end = timeout ? monotonic() + *timeout : 0;
    for (;;) {
        if (poll()) return *status_;
        Interrupts::check();  // also before a timeout
        double left = timeout ? end - monotonic() : 0.05;
        if (left <= 0) throw TimeoutExpired("timed out waiting for " + std::to_string(handle_->pid));
        WaitForSingleObject(handle_->process, static_cast<DWORD>(std::min(left, 0.05) * 1000.0 + 0.999));
    }
}

void Child::terminate() {
    if (!handle_ || poll()) return;
    if (!TerminateProcess(handle_->process, 1)) {
        DWORD error = GetLastError();
        DWORD code = 0;
        if (error != ERROR_ACCESS_DENIED || !GetExitCodeProcess(handle_->process, &code) || code == STILL_ACTIVE)
            fail("TerminateProcess", error);
        status_ = code;
    }
}

void Child::kill() { terminate(); }

// --- Movies and quit ---

Channel quitChannel(Environment &env, std::vector<Native> &handles, std::vector<Channel> &keep) {
    ChannelPair pair = socketPair(ChannelKind::Stream);
    handles.push_back(pair.b.native());
    env.set("PORT_LIVE_QUIT_FD", pair.b.number());
    keep.push_back(std::move(pair.b));
    return std::move(pair.a);
}

StartingImage startingImage(const std::string &directory, const std::string &seed, std::vector<Native> &) {
    std::wstring path = wide(directory) + L"\\start.eep";
    // Path.resolve(strict=True): the final path of the file, without the \\?\ prefix.
    HANDLE probe = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (probe == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        throw OsError(static_cast<int>(error), osErrorText(static_cast<int>(error), utf8(path.data(), path.size())));
    }
    std::wstring final(32768, L'\0');
    DWORD n = GetFinalPathNameByHandleW(probe, final.data(), static_cast<DWORD>(final.size()), VOLUME_NAME_DOS);
    CloseHandle(probe);
    if (!n || n >= final.size()) fail("GetFinalPathNameByHandle");
    final.resize(n);
    if (final.rfind(L"\\\\?\\UNC\\", 0) == 0)
        final = L"\\\\" + final.substr(8);
    else if (final.rfind(L"\\\\?\\", 0) == 0)
        final = final.substr(4);
    // FILE_SHARE_READ denies writes and replacement until the game exits.
    HANDLE lock = CreateFileW(final.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (lock == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        throw OsError(static_cast<int>(error), osErrorText(static_cast<int>(error), utf8(final.data(), final.size())));
    }
    Channel kept(lock);
    std::string bytes;
    char buffer[4096];
    DWORD got;
    while (ReadFile(lock, buffer, sizeof(buffer), &got, nullptr) && got) bytes.append(buffer, got);
    if (bytes != seed) throw std::runtime_error("start.eep differs from the native movie");
    return StartingImage{std::move(kept), utf8(final.data(), final.size())};
}

}  // namespace launcher::proc

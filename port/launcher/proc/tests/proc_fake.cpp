// The fake child of proc_test: small roles that read and write the launcher's channels as the game, conker-play, the
// presenter and the sound helper do (src/platform/host_win32.c liveDescriptor, port/rt64 CONKER_READY_FD). The first word
// is the role.
#include "launcher/proc.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#else
#include <csignal>
#include <dirent.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace proc = launcher::proc;

namespace {

using Native = proc::Native;

Native channel(const char *variable) {
    const char *value = std::getenv(variable);
    if (!value) {
        std::fprintf(stderr, "proc_fake: %s is not set\n", variable);
        std::exit(90);
    }
#ifdef _WIN32
    return reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(std::strtoull(value, nullptr, 10)));
#else
    return std::atoi(value);
#endif
}

long readSome(Native h, void *data, std::size_t size) {
#ifdef _WIN32
    DWORD n = 0;
    if (!ReadFile(h, data, static_cast<DWORD>(size), &n, nullptr)) return GetLastError() == ERROR_BROKEN_PIPE ? 0 : -1;
    return static_cast<long>(n);
#else
    return static_cast<long>(::read(h, data, size));
#endif
}

bool writeAll(Native h, const void *data, std::size_t size) {
#ifdef _WIN32
    DWORD n = 0;
    return WriteFile(h, data, static_cast<DWORD>(size), &n, nullptr) && n == size;
#else
    const char *p = static_cast<const char *>(data);
    while (size) {
        ssize_t n = ::write(h, p, size);
        if (n <= 0) return false;
        p += n;
        size -= static_cast<std::size_t>(n);
    }
    return true;
#endif
}

void sleepFor(double seconds) { std::this_thread::sleep_for(std::chrono::duration<double>(seconds)); }

void say(const std::string &line) {
    std::fputs((line + "\n").c_str(), stdout);
    std::fflush(stdout);
}

[[noreturn]] void crash() {
#ifdef _WIN32
    SetErrorMode(SEM_NOGPFAULTERRORBOX);  // no crash dialog, and under Wine no wait for a debugger
    RaiseException(EXCEPTION_ACCESS_VIOLATION, EXCEPTION_NONCONTINUABLE, 0, nullptr);
#else
    std::signal(SIGSEGV, SIG_DFL);
    raise(SIGSEGV);
#endif
    std::abort();
}

// The game's quit listener (host_win32.c waitForQuit): "quit" ends the process with status 0.
void quitListener(Native h) {
    char command[4];
    std::size_t got = 0;
    while (got < 4) {
        long n = readSome(h, command + got, 4 - got);
        if (n <= 0) return;
        got += static_cast<std::size_t>(n);
    }
    if (!std::memcmp(command, "quit", 4)) {
#ifdef _WIN32
        TerminateProcess(GetCurrentProcess(), 0);
#else
        _exit(0);
#endif
    }
}

}  // namespace

int main(int argc, char **argv) {
    if (argc < 2) return 99;
    std::string role = argv[1];
    auto arg = [&](int i) { return i < argc ? std::string(argv[i]) : std::string(); };

    if (role == "exit") return std::atoi(argv[2]);
    if (role == "args") {
#ifdef _WIN32
        // The command line as Windows gives it, split by the C runtime of the child (as the game's main gets it).
        int count;
        wchar_t **words = CommandLineToArgvW(GetCommandLineW(), &count);
        for (int i = 2; i < count; i++) {
            int n = WideCharToMultiByte(CP_UTF8, 0, words[i], -1, nullptr, 0, nullptr, nullptr);
            std::string text(static_cast<std::size_t>(n > 0 ? n - 1 : 0), '\0');
            WideCharToMultiByte(CP_UTF8, 0, words[i], -1, text.data(), n, nullptr, nullptr);
            say("[" + text + "]");
        }
        LocalFree(words);
#else
        for (int i = 2; i < argc; i++) say(std::string("[") + argv[i] + "]");
#endif
        return 0;
    }
    if (role == "env") {
        for (int i = 2; i < argc; i++) {
#ifdef _WIN32
            wchar_t name[256], value[4096];
            MultiByteToWideChar(CP_UTF8, 0, argv[i], -1, name, 256);
            DWORD n = GetEnvironmentVariableW(name, value, 4096);
            if (!n) {
                say(std::string(argv[i]) + " unset");
                continue;
            }
            char text[8192];
            WideCharToMultiByte(CP_UTF8, 0, value, -1, text, sizeof(text), nullptr, nullptr);
            say(std::string(argv[i]) + "=" + text);
#else
            const char *value = std::getenv(argv[i]);
            say(std::string(argv[i]) + (value ? std::string("=") + value : std::string(" unset")));
#endif
        }
        return 0;
    }
    if (role == "echo") {  // echo every read back until the end of the channel
        Native h = channel(argv[2]);
        static char buffer[1 << 19];
        for (;;) {
            long n = readSome(h, buffer, sizeof(buffer));
            if (n <= 0) return n < 0 ? 3 : 0;
            if (!writeAll(h, buffer, static_cast<std::size_t>(n))) return 4;
        }
    }
    if (role == "info") {  // the kind of a channel, as the game checks it
        Native h = channel(argv[2]);
#ifdef _WIN32
        DWORD flags = 0, out = 0, in = 0;
        if (!GetNamedPipeInfo(h, &flags, &out, &in, nullptr)) return 5;
        std::string line = std::string("type=") + (flags & PIPE_TYPE_MESSAGE ? "messages" : "stream") +
                           " out=" + std::to_string(out) + " in=" + std::to_string(in);
        if (arg(3) == "audio") {
            // The game's audio channel: nonblocking message mode, each message written whole or not at all.
            DWORD mode = PIPE_READMODE_MESSAGE | PIPE_NOWAIT;
            SetNamedPipeHandleState(h, &mode, nullptr, nullptr);
            std::string message(proc::AUDIO_MESSAGE, 'a');
            DWORD n = 0;
            bool whole = WriteFile(h, message.data(), static_cast<DWORD>(message.size()), &n, nullptr) &&
                         n == message.size();
            line += whole ? " audio=whole" : " audio=short" + std::to_string(n);
        }
        say(line);
#else
        int type = 0, buffer = 0;
        socklen_t size = sizeof(type);
        if (getsockopt(h, SOL_SOCKET, SO_TYPE, &type, &size)) return 5;
        size = sizeof(buffer);
        getsockopt(h, SOL_SOCKET, SO_SNDBUF, &buffer, &size);
        say(std::string("type=") + (type == SOCK_SEQPACKET ? "messages" : type == SOCK_STREAM ? "stream" : "other") +
            " sndbuf=" + std::to_string(buffer));
#endif
        return 0;
    }
    if (role == "sleep") {
        sleepFor(std::atof(argv[2]));
        return 0;
    }
    if (role == "ignoreterm") {
#ifndef _WIN32
        std::signal(SIGTERM, SIG_IGN);
#endif
        say("ready");
        sleepFor(std::atof(argv[2]));
        return 0;
    }
    if (role == "quit") {
        std::thread(quitListener, channel(argv[2])).detach();
        say("ready");
        sleepFor(60);
        return 7;
    }
    if (role == "crash") crash();
    if (role == "sigpipe") {  // write after the launcher closed its end: Linux ends the process with SIGPIPE
        Native h = channel(argv[2]);
        char byte;
        while (readSome(h, &byte, 1) > 0) {
        }
        for (int i = 0; i < 100; i++) writeAll(h, "x", 1);
        return 8;
    }
#ifndef _WIN32
    if (role == "fds") {  // the open descriptors, without the one of this listing
        DIR *dir = opendir("/proc/self/fd");
        int self = dirfd(dir);
        std::string line;
        std::vector<int> fds;
        while (dirent *entry = readdir(dir)) {
            if (entry->d_name[0] == '.') continue;
            int fd = std::atoi(entry->d_name);
            if (fd != self) fds.push_back(fd);
        }
        closedir(dir);
        std::sort(fds.begin(), fds.end());
        for (int fd : fds) line += (line.empty() ? "" : " ") + std::to_string(fd);
        say(line);
        return 0;
    }
    if (role == "group") {
        say("pgrp=" + std::to_string(getpgrp()) + " pid=" + std::to_string(getpid()));
        return 0;
    }
#endif
    if (role == "stdin") {  // count the bytes of stdin
        std::size_t total = 0;
        static char buffer[65536];
#ifdef _WIN32
        Native in = GetStdHandle(STD_INPUT_HANDLE);
#else
        Native in = 0;
#endif
        for (;;) {
            long n = readSome(in, buffer, sizeof(buffer));
            if (n <= 0) break;
            total += static_cast<std::size_t>(n);
        }
        say("stdin=" + std::to_string(total));
        return 0;
    }
    if (role == "stderr") {
        std::fputs((arg(2) + "\n").c_str(), stderr);
        std::fflush(stderr);
        return 0;
    }
    if (role == "image") {  // read the movie's starting EEPROM, then try to change it
        const char *path = std::getenv("PORT_LIVE_EEPROM");
        if (!path) return 10;
        std::string data;
#ifdef _WIN32
        wchar_t wide[32768];
        MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, 32768);
        HANDLE file = CreateFileW(wide, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0,
                                  nullptr);
        if (file == INVALID_HANDLE_VALUE) return 11;
        char buffer[4096];
        DWORD n;
        while (ReadFile(file, buffer, sizeof(buffer), &n, nullptr) && n) data.append(buffer, n);
        CloseHandle(file);
        HANDLE writer = CreateFileW(wide, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0,
                                    nullptr);
        bool refused = writer == INVALID_HANDLE_VALUE;
        if (!refused) CloseHandle(writer);
#else
        int fd = open(path, O_RDONLY);
        if (fd < 0) return 11;
        char buffer[4096];
        ssize_t n;
        while ((n = read(fd, buffer, sizeof(buffer))) > 0) data.append(buffer, static_cast<std::size_t>(n));
        close(fd);
        int writer = open(path, O_WRONLY);
        bool refused = writer < 0 || write(writer, "x", 1) != 1;
        if (writer >= 0) close(writer);
#endif
        unsigned sum = 0;
        for (unsigned char c : data) sum = sum * 31 + c;
        say("size=" + std::to_string(data.size()) + " sum=" + std::to_string(sum) +
            (refused ? " write=refused" : " write=allowed"));
        return 0;
    }
    if (role == "ready") {  // the RT64 game's start (CONKER_READY_FD)
        Native h = channel("CONKER_READY_FD");
        std::string how = arg(2);
        if (how == "one") {
            writeAll(h, "1", 1);
            sleepFor(60);
        } else if (how == "error") {
            std::string message = "E" + arg(3);
            writeAll(h, message.data(), message.size());
            return 2;
        } else if (how == "close") {
            return 0;
        } else if (how == "silent") {
            sleepFor(60);
        } else if (how == "view") {
            int w = std::atoi(argv[3]), hgt = std::atoi(argv[4]);
            unsigned char bytes[9] = {'1'};
            for (int i = 0; i < 4; i++) {
                bytes[1 + i] = static_cast<unsigned char>(static_cast<unsigned>(w) >> (8 * i));
                bytes[5 + i] = static_cast<unsigned char>(static_cast<unsigned>(hgt) >> (8 * i));
            }
            writeAll(h, bytes, 9);
            sleepFor(60);
        } else if (how == "closewindow") {  // the player closes the window: Q, then the game ends by itself later
            writeAll(h, "1", 1);
            sleepFor(0.2);
            writeAll(h, "Q", 1);
            sleepFor(60);
        } else if (how == "errorstay") {  // an error report, and the game hangs
            writeAll(h, "1", 1);
            sleepFor(0.2);
            std::string message = "E" + arg(3);
            writeAll(h, message.data(), message.size());
            sleepFor(60);
        }
        return 0;
    }
    if (role == "spawn-stderr") {  // a grandchild that inherits this process's stderr
        proc::StartOptions options;
        options.command = {argv[2], "stderr", arg(3)};
        proc::Child child = proc::Child::start(options);
        return static_cast<int>(child.wait(30));
    }
    if (role == "orphan") {  // start a grandchild with a pad channel, report it, then crash
        proc::joinLauncherJob();
        proc::ChannelPair pad = proc::socketPair();
        proc::StartOptions options;
#ifdef _WIN32
        options.command = {argv[2], "sleep", "60"};  // only the Job can end it
#else
        options.command = {argv[2], "echo", "PORT_LIVE_PAD_FD"};  // the end of its channel ends it
#endif
        options.env.set("PORT_LIVE_PAD_FD", pad.b.number());
        options.inherit = {pad.b.native()};
        proc::applyGroup(options, true);
        proc::Child child = proc::Child::start(options);
        pad.b.close();
        say("child=" + std::to_string(child.pid()));
        sleepFor(0.3);
        crash();
    }
    std::fprintf(stderr, "proc_fake: unknown role %s\n", role.c_str());
    return 99;
}

// The helper's loops over the launcher's channels (live_audio.play on Linux, live_audio.play_pipes on Windows).
#include "launcher/audio.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#endif

namespace launcher::audio {

namespace {

double monotonic() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

}  // namespace

#ifndef _WIN32

namespace {

// Python's text of an OSError from a socket call.
AudioError os_error(int error) {
    return AudioError("[Errno " + std::to_string(error) + "] " + std::strerror(error));
}

ssize_t receive(int fd, void *buffer, std::size_t size) {
    for (;;) {
        const ssize_t n = recv(fd, buffer, size, 0);
        if (n >= 0) return n;
        if (errno != EINTR) throw os_error(errno);
    }
}

// One packet of the game, or 0 at its end. A game that ends before it reads the last answer, by itself or by a crash,
// leaves ECONNRESET. The socket reports it once, before the packets that still wait: the next read gives them, then the
// end (live_audio.receive). Only the game's socket has this: the helper sends nothing to the menu.
std::size_t receive_packet(int fd, std::vector<std::uint8_t> &packet) {
    for (bool reset = false;;) {
        const ssize_t n = recv(fd, packet.data(), packet.size(), 0);
        if (n >= 0) return static_cast<std::size_t>(n);
        if (errno == EINTR) continue;
        if (errno != ECONNRESET) throw os_error(errno);
        if (reset) return 0;
        reset = true;
    }
}

}  // namespace

int run(AudioDevice &device, int game, int menu, std::FILE *log) {
    auto reply = [game](std::uint8_t byte) {
        for (;;) {
            if (send(game, &byte, 1, MSG_DONTWAIT | MSG_NOSIGNAL) == 1) return true;
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) return false;
            // ECONNRESET: the game ended and did not read the answer before this one.
            if (errno == EPIPE || errno == ECONNRESET) throw GameClosed();
            throw os_error(errno);
        }
    };
    Player player(device, reply, monotonic, log, muted_at_start());
    std::vector<std::uint8_t> packet(MESSAGE);
    int status = 0;
    std::string reason;
    try {
        for (;;) {
            // Control can arrive while the game waits for a controller reply.
            if (menu >= 0) {
                pollfd fds[2] = {{menu, POLLIN, 0}, {game, POLLIN, 0}};
                if (poll(fds, 2, -1) < 0) {
                    if (errno == EINTR) continue;
                    throw os_error(errno);
                }
                if (fds[0].revents) {
                    char message[COMMAND];
                    const ssize_t n = receive(menu, message, sizeof message);
                    if (n == 0) menu = -1;
                    player.command(n ? std::string(message, static_cast<std::size_t>(n)) : "resume");
                    continue;
                }
            }
            const std::size_t n = receive_packet(game, packet);
            if (n == 0) break;
            player.packet(packet.data(), n);
        }
    } catch (const GameClosed &) {
    } catch (const AudioError &error) {
        status = 1;
        reason = error.what();
    }
    player.close();
    if (status) std::fprintf(log, "Native audio disabled: %s\n", reason.c_str());
    return status;
}

#else

namespace {

// The text of Python's OSError for error. ctypes_route: Python raised it with ctypes.WinError, which strips only
// blanks and keeps the final dot (oschannel._Pipe.recv for ERROR_MORE_DATA). Otherwise _winapi raised it, and CPython
// also drops the trailing dots.
AudioError win_error(DWORD error, bool ctypes_route = false) {
    char text[512] = "";
    FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, error, 0, text, sizeof text,
                   nullptr);
    std::string message = text;
    while (!message.empty() &&
           (static_cast<unsigned char>(message.back()) <= ' ' || (!ctypes_route && message.back() == '.')))
        message.pop_back();
    return AudioError("[WinError " + std::to_string(error) + "] " + message);
}

// A read of one message. 0 at the end of the stream: Python's pipe reads ERROR_BROKEN_PIPE and ERROR_NO_DATA (both
// BrokenPipeError) as EOF. A message longer than size fails with ERROR_MORE_DATA, as in oschannel._Pipe.recv.
DWORD read_message(HANDLE pipe, void *buffer, DWORD size) {
    DWORD n = 0;
    if (ReadFile(pipe, buffer, size, &n, nullptr)) return n;
    const DWORD error = GetLastError();
    if (error == ERROR_BROKEN_PIPE || error == ERROR_NO_DATA) return 0;
    // _winapi.ReadFile returns ERROR_MORE_DATA as a status, and _Pipe.recv raises ctypes.WinError(status).
    throw win_error(error, error == ERROR_MORE_DATA);
}

struct Shared {
    CRITICAL_SECTION lock;
    Player *player;
    HANDLE menu;
    std::FILE *log;
};

// The menu thread uses only the menu pipe. A bad command or a failed read ends the helper with status 1, as on
// Linux. At the game's EOF the main thread returns without closing the menu pipe; process exit ends this read.
DWORD WINAPI menu_thread(void *argument) {
    Shared &shared = *static_cast<Shared *>(argument);
    try {
        for (;;) {
            char message[COMMAND];
            const DWORD n = read_message(shared.menu, message, sizeof message);
            EnterCriticalSection(&shared.lock);
            try {
                // EOF resumes a paused helper, as on Linux.
                shared.player->command(n ? std::string(message, n) : "resume");
            } catch (...) {
                LeaveCriticalSection(&shared.lock);
                throw;
            }
            LeaveCriticalSection(&shared.lock);
            if (!n) return 0;
        }
    } catch (const AudioError &error) {
        EnterCriticalSection(&shared.lock);
        // Exit before the main thread can use the closed player.
        shared.player->close();
        std::fprintf(shared.log, "Native audio disabled: %s\n", error.what());
        std::fflush(shared.log);
        ExitProcess(1);
    }
    return 0;
}

}  // namespace

int run(AudioDevice &device, void *game_handle, void *menu_handle, std::FILE *log) {
    HANDLE game = game_handle;
    // The launcher's pipes are synchronous. Windows runs synchronous I/O on one handle one call at a time, so a
    // write from another thread would wait while a read blocks. So only this thread uses the game's pipe: it reads
    // the packets and sends the "ahead" byte between reads. The game drains the replies before each packet, so the
    // one-byte write does not wait.
    auto reply = [game](std::uint8_t byte) {
        DWORD n = 0;
        if (WriteFile(game, &byte, 1, &n, nullptr)) return true;
        const DWORD error = GetLastError();
        if (error == ERROR_BROKEN_PIPE || error == ERROR_NO_DATA) throw GameClosed();
        throw win_error(error);
    };
    Player player(device, reply, monotonic, log, muted_at_start());
    // Never deleted: the menu thread may still wait on it when the process exits.
    Shared *shared = new Shared{{}, &player, menu_handle, log};
    InitializeCriticalSection(&shared->lock);
    if (menu_handle) {
        HANDLE thread = CreateThread(nullptr, 0, menu_thread, shared, 0, nullptr);
        if (!thread) {
            std::fprintf(log, "Native audio disabled: %s\n", win_error(GetLastError()).what());
            return 1;
        }
        CloseHandle(thread);
    }
    std::vector<std::uint8_t> packet(MESSAGE);
    int status = 0;
    std::string reason;
    try {
        for (;;) {
            const DWORD n = read_message(game, packet.data(), static_cast<DWORD>(packet.size()));
            if (!n) break;
            EnterCriticalSection(&shared->lock);
            try {
                player.packet(packet.data(), n);
            } catch (...) {
                LeaveCriticalSection(&shared->lock);
                throw;
            }
            LeaveCriticalSection(&shared->lock);
        }
    } catch (const GameClosed &) {
    } catch (const AudioError &error) {
        status = 1;
        reason = error.what();
    }
    // The lock stays held: a menu command that comes now must not reach the closed player before the process ends.
    EnterCriticalSection(&shared->lock);
    player.close();
    if (status) std::fprintf(log, "Native audio disabled: %s\n", reason.c_str());
    std::fflush(log);
    return status;
}

#endif

// sdl_audio.cpp's helper_main with any device: the menu channel of CONKER_FRONT_FD, then run.
int helper_main(AudioDevice &device) {
    const char *menu = std::getenv("CONKER_FRONT_FD");
    // live_audio.py reads the number with int() before SDL starts, and a bad one ends it with a ValueError.
    long long menu_number = -1;
    if (menu && !python_int(menu, menu_number)) {
        const std::string text = menu;
        const char quote = text.find('\'') != std::string::npos && text.find('"') == std::string::npos ? '"' : '\'';
        std::fprintf(stderr, "ValueError: invalid literal for int() with base 10: %c%s%c\n", quote, menu, quote);
        return 1;
    }
#ifdef _WIN32
    HANDLE menu_handle = menu ? reinterpret_cast<HANDLE>(static_cast<std::intptr_t>(menu_number)) : nullptr;
    return run(device, GetStdHandle(STD_INPUT_HANDLE), menu_handle, stderr);
#else
    return run(device, 0, menu ? static_cast<int>(menu_number) : -1, stderr);
#endif
}

}  // namespace launcher::audio

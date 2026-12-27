// The launcher's part of the menu channel, for the tests.
#pragma once

#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/socket.h>
#include <unistd.h>
#endif

#define REQUIRE(test) do { if (!(test)) throw std::runtime_error(#test); } while (0)

// The launcher's end of the channel (tools/oschannel.py, socket_pair). CONKER_FRONT_FD names the other end.
class Launcher {
#ifdef _WIN32
    HANDLE end, child;
    static inline int count = 0;
#else
    int end, child;
#endif
public:
    Launcher() {
#ifdef _WIN32
        auto name = L"\\\\.\\pipe\\game-menu-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(count++);
        DWORD mode = PIPE_READMODE_MESSAGE;
        end = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                               PIPE_TYPE_MESSAGE | mode, 1, 65536, 65536, 0, nullptr);
        REQUIRE(end != INVALID_HANDLE_VALUE);
        child = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        REQUIRE(child != INVALID_HANDLE_VALUE);
        REQUIRE(SetNamedPipeHandleState(child, &mode, nullptr, nullptr));
        REQUIRE(_putenv_s("CONKER_FRONT_FD", std::to_string(reinterpret_cast<uintptr_t>(child)).c_str()) == 0);
#else
        int pair[2];
        REQUIRE(socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair) == 0);
        end = pair[0];
        child = pair[1];
        REQUIRE(setenv("CONKER_FRONT_FD", std::to_string(child).c_str(), 1) == 0);
#endif
    }
    ~Launcher() {
        hangUp();
#ifdef _WIN32
        CloseHandle(child);
        _putenv_s("CONKER_FRONT_FD", "");
#else
        close(child);
        unsetenv("CONKER_FRONT_FD");
#endif
    }
    void hangUp() {
#ifdef _WIN32
        if (end) CloseHandle(end);
        end = nullptr;
#else
        if (end >= 0) close(end);
        end = -1;
#endif
    }
    void send(const std::string &message) {
#ifdef _WIN32
        DWORD n;
        REQUIRE(WriteFile(end, message.data(), DWORD(message.size()), &n, nullptr) && n == message.size());
#else
        REQUIRE(::send(end, message.data(), message.size(), 0) == ssize_t(message.size()));
#endif
    }
    // Whether the window closed its end. Read its messages first.
    bool ended() {
#ifdef _WIN32
        DWORD size = 0;
        return !PeekNamedPipe(end, nullptr, 0, nullptr, &size, nullptr) && GetLastError() == ERROR_BROKEN_PIPE;
#else
        char byte;
        return recv(end, &byte, 1, MSG_DONTWAIT) == 0;
#endif
    }
    // The next message, or nothing.
    std::string get() {
        char data[256]; // as the launcher reads
#ifdef _WIN32
        DWORD size = 0;
        REQUIRE(PeekNamedPipe(end, nullptr, 0, nullptr, &size, nullptr));
        if (!size) return "";
        REQUIRE(ReadFile(end, data, sizeof(data), &size, nullptr));
#else
        ssize_t size = recv(end, data, sizeof(data), MSG_DONTWAIT);
        if (size < 0) return "";
#endif
        return std::string(data, size);
    }
};

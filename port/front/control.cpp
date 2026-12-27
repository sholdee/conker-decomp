#include "control.h"

#include <cerrno>
#include <cstdlib>
#include <stdexcept>
#include <system_error>
#ifdef _WIN32
#include "win_pipe.h"
#else
#include <sys/socket.h>
#include <unistd.h>
#endif

Control::Control() {
#ifdef _WIN32
    pipe = launcherPipe("CONKER_FRONT_FD");
    if (!pipe) return;
    // A full pipe holds a normal write until the launcher reads. In this mode the write takes nothing instead. Set it
    // only once, before the first send: Windows refuses the change while a sent message is unread (ERROR_PIPE_BUSY).
    DWORD mode = PIPE_READMODE_MESSAGE | PIPE_NOWAIT;
    if (!SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr))
        throw std::system_error(GetLastError(), std::system_category(), "menu pipe");
#else
    if (const char *value = std::getenv("CONKER_FRONT_FD")) fd = std::stoi(value);
#endif
}

void Control::close() {
    if (!connected()) return;
#ifdef _WIN32
    CloseHandle(pipe);
    pipe = nullptr;
#else
    ::close(fd);
    fd = -1;
#endif
}

std::optional<std::string> Control::receive() {
    if (!connected()) return {};
    flush();
    char data[256]; // The longest message is "set video.texture_pack=" and a name of 128 bytes.
#ifdef _WIN32
    auto state = pipeState(pipe);
    if (state == PipeState::Idle) return {};
    if (state == PipeState::Closed) throw std::runtime_error("Launcher closed the menu pipe");
    DWORD size;
    if (!ReadFile(pipe, data, sizeof(data), &size, nullptr))
        throw std::system_error(GetLastError(), std::system_category(), "menu receive");
#else
    ssize_t size = recv(fd, data, sizeof(data), MSG_DONTWAIT);
    if (size < 0 && (errno == EAGAIN || errno == EINTR)) return {};
    if (size < 0) throw std::system_error(errno, std::generic_category(), "menu receive");
    if (!size) throw std::runtime_error("Launcher closed the menu socket");
#endif
    return std::string(data, size);
}

void Control::send(const std::string &message) {
    if (!connected()) return;
    flush();
    if (!waiting.empty() || !put(message)) waiting.push_back(message);
}

void Control::sendKey(const std::string &message) {
    if (!connected()) return;
    flush();
    if (waiting.empty() && put(message)) return;
    if (waiting.empty() || waiting.back() != "keys clear") waiting.push_back("keys clear");
}

void Control::flush() {
    while (!waiting.empty() && put(waiting.front())) waiting.pop_front();
}

bool Control::put(const std::string &message) const {
#ifdef _WIN32
    DWORD written = 0;
    if (!WriteFile(pipe, message.data(), message.size(), &written, nullptr))
        throw std::system_error(GetLastError(), std::system_category(), "menu send");
    if (written && written != message.size()) throw std::runtime_error("Incomplete menu message");
    return written != 0;
#else
    if (::send(fd, message.data(), message.size(), MSG_NOSIGNAL | MSG_DONTWAIT) >= 0) return true;
    if (errno == EAGAIN || errno == EWOULDBLOCK) return false;
    throw std::system_error(errno, std::generic_category(), "menu send");
#endif
}

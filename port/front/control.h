#pragma once

#include <deque>
#include <optional>
#include <string>

// One message per action. Only the launcher and the process that draws the menu share this channel (ADR 0022).
// The launcher reads nothing while the game hangs, and on Linux the channel has room for only about 280 messages. The
// caller is the window's thread, so no function here waits: a message without room goes with the next call.
class Control {
#ifdef _WIN32
    void *pipe;
#else
    int fd = -1;
#endif
    std::deque<std::string> waiting; // In their order, before every new message.
    bool put(const std::string &message) const; // False if the channel has no room.
    void flush();
public:
    Control();
#ifdef _WIN32
    bool connected() const { return pipe != nullptr; }
#else
    bool connected() const { return fd >= 0; }
#endif
    void close(); // After an error. The launcher then sees the end of the channel and does not wait for an answer.
    std::optional<std::string> receive(); // Nothing if no message waits.
    void send(const std::string &message);
    // A key or a mouse button (keys.h). Without room it is lost. The release of a key can be lost too, so "keys clear"
    // then follows: no key stays down for the game.
    void sendKey(const std::string &message);
};

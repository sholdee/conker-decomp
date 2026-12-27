// The sound helper's loop when the game ends before it reads the helper's last answer (Linux). The socket then reports
// ECONNRESET once: at the helper's next read, before the packets that still wait, or at its next answer. Both are the
// end of the game: the helper takes the packets that wait and ends with status 0. A fault of the device is still status
// 1. port/tests/test_live_audio.py has the same three cases for Python's helper. The device is a fake: no sound.
#include "launcher/audio.h"

#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include <sys/socket.h>
#include <unistd.h>

namespace {

constexpr std::uint32_t RATE = 22018;

class FakeDevice final : public launcher::audio::AudioDevice {
public:
    std::function<std::uint32_t()> waiting = [] { return 0u; };
    bool fault = false;
    int packets = 0;

    std::uint32_t open(int) override { return 1; }
    bool queue(std::uint32_t, const std::uint8_t *, std::size_t) override {
        packets++;
        return !fault;
    }
    std::uint32_t queued(std::uint32_t) override { return waiting(); }
    void pause(std::uint32_t, bool) override {}
    void clear(std::uint32_t) override {}
    void close(std::uint32_t) override {}
    std::string error() override { return "scripted failure"; }
};

// Three packets wait. unread: the game ends before the helper reads, and it did not read an answer.
bool check(const char *name, FakeDevice &device, const int (&ends)[2], bool unread, int status, int packets,
           const std::string &disabled) {
    std::vector<std::uint8_t> packet(8);
    for (int i = 0; i < 4; i++) packet[i] = static_cast<std::uint8_t>(RATE >> (8 * i));
    for (int i = 0; i < 3; i++)
        if (send(ends[1], packet.data(), packet.size(), 0) != 8) return false;
    if (unread) {
        if (send(ends[0], "\1", 1, 0) != 1) return false;
        close(ends[1]);
    }
    std::FILE *log = std::tmpfile();
    if (!log) return false;
    const int got = launcher::audio::run(device, ends[0], -1, log);
    close(ends[0]);
    std::rewind(log);
    std::string text, line;
    for (int c; (c = std::fgetc(log)) != EOF;) text += static_cast<char>(c);
    std::fclose(log);
    const std::size_t at = text.find("Native audio disabled: ");
    if (at != std::string::npos) line = text.substr(at, text.find('\n', at) - at);
    const bool good = got == status && device.packets == packets && line == disabled;
    std::printf("%s %s: status %d (%d), %d packets at the device (%d), \"%s\"\n", good ? "ok  " : "FAIL", name, got,
                status, device.packets, packets, line.c_str());
    return good;
}

}  // namespace

int main() {
    unsetenv("CONKER_AUDIO_MUTED");  // a muted helper opens no device
    bool good = true;
    int ends[2];
    {
        if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, ends) != 0) return 2;
        FakeDevice device;
        good &= check("a reset at the read", device, ends, true, 0, 3, "");
    }
    {
        if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, ends) != 0) return 2;
        FakeDevice device;
        int packet = 0;
        // The second packet gets the answer 1. The game ends before the answer 0 to the third one.
        device.waiting = [&packet, &ends]() -> std::uint32_t {
            if (++packet == 3) close(ends[1]);
            return packet == 2 ? RATE * 4 / 20 + 4 : 0;
        };
        good &= check("a reset at the answer", device, ends, false, 0, 2, "");
    }
    {
        if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, ends) != 0) return 2;
        FakeDevice device;
        device.fault = true;
        good &= check("a fault of the device after a reset", device, ends, true, 1, 1,
                      "Native audio disabled: scripted failure");
    }
    return good ? 0 : 1;
}

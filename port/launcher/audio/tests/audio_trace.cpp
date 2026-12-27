// The native half of the sound test: run script.txt through port/launcher/audio's Player with a scripted SDL queue and
// clock, and print each SDL call, reply, log line and error, as audio_reference.py prints Python's. With a second
// argument, compare the output with that file (Python's answers, written at build time) and fail at the first
// difference.
//
//     audio_trace SCRIPT [EXPECTED]
#include "launcher/audio.h"
#include "launcher/sha.h"

#include <cstdio>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace {

using namespace launcher::audio;

std::vector<std::string> out;

// The generator of audio_reference.samples.
std::vector<std::uint8_t> samples(std::size_t size, std::uint32_t seed) {
    std::vector<std::uint8_t> bytes(size);
    std::uint32_t state = seed;
    for (auto &byte : bytes) {
        state = state * 1103515245u + 12345u;
        byte = static_cast<std::uint8_t>(state >> 16);
    }
    return bytes;
}

// FakeSDL of audio_reference.py.
class FakeDevice final : public AudioDevice {
public:
    std::uint32_t next_id = 1;
    std::map<std::uint32_t, std::uint64_t> queued_bytes;
    bool fail_open = false, fail_queue = false;
    std::string last_error;

    std::uint32_t open(int rate) override {
        const DeviceSpec spec = device_spec(rate);
        char line[160];
        std::snprintf(line, sizeof line,
                      "open freq=%d format=0x%04x channels=%d samples=%d name=None capture=0 obtained=None changes=0",
                      spec.freq, spec.format, spec.channels, spec.samples);
        out.push_back(line);
        if (fail_open) {
            fail_open = false;
            last_error = "scripted failure";
            return 0;
        }
        const std::uint32_t id = next_id++;
        queued_bytes[id] = 0;
        out.push_back("opened " + std::to_string(id));
        return id;
    }
    bool queue(std::uint32_t device, const std::uint8_t *data, std::size_t size) override {
        out.push_back("queue " + std::to_string(device) + " " + std::to_string(size) + " " +
                      launcher::sha256_hex(std::string_view(reinterpret_cast<const char *>(data), size)));
        if (fail_queue) {
            fail_queue = false;
            last_error = "scripted failure";
            return false;
        }
        queued_bytes[device] += size;
        return true;
    }
    std::uint32_t queued(std::uint32_t device) override {
        auto found = queued_bytes.find(device);
        return found == queued_bytes.end() ? 0 : static_cast<std::uint32_t>(found->second);
    }
    void pause(std::uint32_t device, bool paused) override {
        out.push_back("pause " + std::to_string(device) + " " + (paused ? "1" : "0"));
    }
    void clear(std::uint32_t device) override {
        out.push_back("clear " + std::to_string(device));
        queued_bytes[device] = 0;
    }
    void close(std::uint32_t device) override {
        out.push_back("close " + std::to_string(device));
        queued_bytes.erase(device);
    }
    std::string error() override { return last_error; }
};

// The log file of the player: each new line since the last call becomes "log LINE".
void flush_log(std::FILE *log, long &done) {
    std::fflush(log);
    std::fseek(log, 0, SEEK_END);
    const long size = std::ftell(log);
    std::string text(static_cast<std::size_t>(size - done), '\0');
    std::fseek(log, done, SEEK_SET);
    if (!text.empty() && std::fread(&text[0], 1, text.size(), log) != text.size()) std::abort();
    std::fseek(log, 0, SEEK_END);
    done = size;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) out.push_back("log " + line);
}

void run(std::istream &script) {
    FakeDevice device;
    std::deque<std::string> replies;
    double now = 0;
    // A file of its own in the working folder: tmpfile() writes to the drive root on Windows.
    std::FILE *log = std::fopen("audio_trace.log", "w+b");
    if (!log) std::abort();
    auto reply = [&](std::uint8_t byte) {
        std::string result = "ok";
        if (!replies.empty()) {
            result = replies.front();
            replies.pop_front();
        }
        char hex[3];
        std::snprintf(hex, sizeof hex, "%02x", byte);
        out.push_back(std::string("reply ") + hex + " " + result);
        if (result == "closed") throw GameClosed();
        return result == "ok";
    };
    Player player(device, reply, [&now] { return now; }, log);
    long logged = 0;
    std::string line;
    while (std::getline(script, line)) {
        line = line.substr(0, line.find('#'));
        std::size_t begin = line.find_first_not_of(" \t\r\n\v\f");
        if (begin == std::string::npos) continue;
        std::size_t end = line.find_first_of(" \t\r\n\v\f", begin);
        const std::string op = line.substr(begin, end - begin);
        std::string rest;
        if (end != std::string::npos) {
            const std::size_t start = line.find_first_not_of(" \t\r\n\v\f", end);
            if (start != std::string::npos) rest = line.substr(start);
        }
        try {
            if (op == "clock") {
                now = std::strtod(rest.c_str(), nullptr);
            } else if (op == "drain") {
                const std::uint64_t bytes = std::stoull(rest);
                auto &queued = device.queued_bytes[player.device_id()];
                queued = queued > bytes ? queued - bytes : 0;
            } else if (op == "reply") {
                std::istringstream words(rest);
                std::string word;
                while (words >> word) replies.push_back(word);
            } else if (op == "failopen") {
                device.fail_open = true;
            } else if (op == "failqueue") {
                device.fail_queue = true;
            } else if (op == "packet") {
                std::istringstream words(rest);
                unsigned long rate, size, seed;
                words >> rate >> size >> seed;
                std::vector<std::uint8_t> message(4);
                for (int i = 0; i < 4; i++) message[i] = static_cast<std::uint8_t>(rate >> (8 * i));
                const auto body = samples(size, static_cast<std::uint32_t>(seed));
                message.insert(message.end(), body.begin(), body.end());
                player.packet(message.data(), message.size());
            } else if (op == "command") {
                player.command(rest);
            } else if (op == "close") {
                player.close();
            } else if (op == "state") {
                char text[320];
                std::snprintf(text, sizeof text,
                              "state packets=%lld short=%lld dropped=%lld peak=%llu first=%lld last=%lld "
                              "starved=%lld starved_ms=%lld ahead=%d volume=%d queued=%u muted=%d",
                              player.packets, player.short_packets, player.dropped,
                              static_cast<unsigned long long>(player.peak), player.first_drop, player.last_drop,
                              player.starved.count, player.starved.ms, player.device_ahead ? 1 : 0, player.volume,
                              device.queued(player.device_id()), player.muted ? 1 : 0);
                out.push_back(text);
            } else if (op == "volume") {
                std::vector<std::uint8_t> every;
                for (int sample = -32768; sample < 32768; sample++) {
                    every.push_back(static_cast<std::uint8_t>(static_cast<unsigned>(sample) >> 8));
                    every.push_back(static_cast<std::uint8_t>(sample));
                }
                std::vector<std::uint8_t> scaled;
                adjust_volume(every.data(), every.size(), std::atoi(rest.c_str()), scaled);
                out.push_back("volume " + rest + " " +
                              launcher::sha256_hex(
                                  std::string_view(reinterpret_cast<const char *>(scaled.data()), scaled.size())));
            } else {
                out.push_back("unknown script line " + op);
            }
        } catch (const GameClosed &) {
            out.push_back("closed");
        } catch (const AudioError &error) {
            out.push_back(std::string("error ") + error.what());
        }
        flush_log(log, logged);
    }
    std::fclose(log);
}

}  // namespace

int main(int argc, char **argv) {
    if (argc < 2 || argc > 3) {
        std::fprintf(stderr, "usage: audio_trace SCRIPT [EXPECTED]\n");
        return 2;
    }
    std::ifstream script(argv[1]);
    if (!script) {
        std::fprintf(stderr, "audio_trace: cannot read %s\n", argv[1]);
        return 2;
    }
    run(script);
    if (argc == 2) {
        for (const auto &line : out) std::printf("%s\n", line.c_str());
        return 0;
    }
    std::ifstream expected(argv[2]);
    if (!expected) {
        std::fprintf(stderr, "audio_trace: cannot read %s\n", argv[2]);
        return 2;
    }
    std::string want;
    std::size_t n = 0;
    while (std::getline(expected, want)) {
        if (!want.empty() && want.back() == '\r') want.pop_back();
        if (n >= out.size() || out[n] != want) {
            std::fprintf(stderr, "FAIL line %zu: native \"%s\", Python \"%s\"\n", n + 1,
                         n < out.size() ? out[n].c_str() : "(end)", want.c_str());
            return 1;
        }
        n++;
    }
    if (n != out.size()) {
        std::fprintf(stderr, "FAIL: native has %zu lines, Python %zu\n", out.size(), n);
        return 1;
    }
    std::printf("audio_trace: %zu lines equal to Python's\n", n);
    return 0;
}

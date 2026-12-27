// The sound of the native launcher: the role of port/tools/live_audio.py, the sound helper. The game
// sends each AI DMA as one message (src/platform/host.c, src/platform/host_win32.c host_liveAudio): the rate as a little-endian word,
// then the big-endian stereo samples. The helper queues them on an SDL audio device and answers one "ahead" byte when
// the device holds more than 50 ms, and another when it falls below 16.7 ms. It drops a packet that would fill the
// queue past 125 ms. The menu sends "keep", "drop", "resume" and "volume N". The numbers and texts are those of
// live_audio.py.
//
// This part has no SDL. AudioDevice holds the SDL calls (launcher/sdl_audio.h gives the real one), so that tests drive
// the same Player with a scripted queue and clock (port/launcher/audio/tests).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace launcher::audio {

// The largest message: the rate word and the largest AI DMA (oschannel.AUDIO_MESSAGE).
constexpr std::size_t MESSAGE = 4 + 0x40000;
// A menu message is read with this limit (control.recv(64)).
constexpr std::size_t COMMAND = 64;

// Python's OSError and ValueError of the helper: the helper ends with status 1.
struct AudioError : std::runtime_error {
    using std::runtime_error::runtime_error;
};
// The game closed its end while the helper sent a reply: the stream has ended (live_audio.GameClosed).
struct GameClosed : std::exception {};

// The device that the helper asks SDL for: the game's rate, AUDIO_S16MSB (the RSP's DMA bytes), stereo, 512 sample
// frames, with no allowed changes (SDL converts for the device).
struct DeviceSpec {
    int freq;
    unsigned format;
    int channels;
    int samples;
};
inline DeviceSpec device_spec(int rate) { return {rate, 0x9010, 2, 512}; }

// The SDL calls of live_audio.Player. A device id of 0 is none.
class AudioDevice {
public:
    virtual ~AudioDevice() = default;
    // SDL_OpenAudioDevice(NULL, 0, device_spec(rate), NULL, 0). 0 on failure.
    virtual std::uint32_t open(int rate) = 0;
    virtual bool queue(std::uint32_t device, const std::uint8_t *data, std::size_t size) = 0;  // false on failure
    virtual std::uint32_t queued(std::uint32_t device) = 0;
    virtual void pause(std::uint32_t device, bool paused) = 0;
    virtual void clear(std::uint32_t device) = 0;
    virtual void close(std::uint32_t device) = 0;
    virtual std::string error() = 0;
};

// live_audio.StarvedSound: an estimate of the silence that the device played before each packet arrived.
class StarvedSound {
public:
    void restart() { has_arrival_ = false; }
    void arrive(double now, std::uint32_t queued, int rate);
    void left(std::uint32_t queued) { last_queued_ = queued; }
    long long count = 0;
    long long ms = 0;

private:
    bool has_arrival_ = false;
    double last_arrival_ = 0;
    std::uint32_t last_queued_ = 0;
};

// live_audio.muted_at_start: the launcher starts the helper with CONKER_AUDIO_MUTED=1 when Sound is off.
bool muted_at_start();

// live_audio.adjust_volume: the packet's signed big-endian samples times volume / 100, truncated toward zero.
// Throws AudioError for an odd length when the volume is neither 0 nor 100 (Python's struct.error).
void adjust_volume(const std::uint8_t *data, std::size_t size, int volume, std::vector<std::uint8_t> &out);

// Python's int() of text: blanks around it, a sign, digits with single underscores between them. false where int()
// raises ValueError. A value beyond 10**15 stops growing: no caller needs more.
bool python_int(const std::string &text, long long &value);

// live_audio.Player: the device state of one helper run.
class Player {
public:
    // reply sends the one-byte "ahead" state. It returns false if the send must wait for the next buffer, and
    // throws GameClosed if the game is gone. clock gives seconds (time.monotonic). log gets the helper's lines.
    // muted: Sound off at the start (live_audio.muted_at_start).
    Player(AudioDevice &device, std::function<bool(std::uint8_t)> reply, std::function<double()> clock,
           std::FILE *log, bool muted = false);
    void command(const std::string &message);  // throws AudioError
    void packet(const std::uint8_t *data, std::size_t size);  // throws AudioError or GameClosed
    void close();
    std::uint32_t device_id() const { return id_; }

    // The counts of the closing line.
    long long packets = 0, short_packets = 0, dropped = 0, first_drop = 0, last_drop = 0;
    std::uint64_t peak = 0;
    StarvedSound starved;
    int volume = 100;
    bool device_ahead = false;
    // Sound off: the game's audio path runs, but no device opens and the packets go nowhere.
    bool muted = false;

private:
    enum class Pause { none, keep, drop };
    AudioDevice &device_;
    std::function<bool(std::uint8_t)> reply_;
    std::function<double()> clock_;
    std::FILE *log_;
    std::uint32_t id_ = 0;
    std::uint32_t rate_ = 0;
    Pause paused_ = Pause::none;
    std::vector<std::uint8_t> scaled_;
};

// The device of a launcher built without SDL: every open fails with "this launcher was built without SDL". A muted
// helper (Sound off) opens no device, so it runs there too.
class NoAudioDevice final : public AudioDevice {
public:
    std::uint32_t open(int) override { return 0; }
    bool queue(std::uint32_t, const std::uint8_t *, std::size_t) override { return false; }
    std::uint32_t queued(std::uint32_t) override { return 0; }
    void pause(std::uint32_t, bool) override {}
    void clear(std::uint32_t) override {}
    void close(std::uint32_t) override {}
    std::string error() override { return "this launcher was built without SDL"; }
};

// The sound helper's process with device (sdl_audio.h helper_main gives SDL's): CONKER_FRONT_FD, then run on the
// standard input. Returns the exit status.
int helper_main(AudioDevice &device);

// One run of the helper on the game's channel and the optional menu channel, as live_audio.py's main: Linux reads
// the SEQPACKET socket `game` and the socket `menu` (-1 for none) with poll; Windows reads the message pipes with one
// thread each and leaves the menu pipe open (live_audio.play_pipes). Returns the helper's exit status: 0 at the
// game's end, 1 with "Native audio disabled: REASON" in log after an error.
#ifdef _WIN32
int run(AudioDevice &device, void *game, void *menu, std::FILE *log);
#else
int run(AudioDevice &device, int game, int menu, std::FILE *log);
#endif

}  // namespace launcher::audio

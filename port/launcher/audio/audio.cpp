// See launcher/audio.h. Each part names the Python of port/tools/live_audio.py that it follows.
#include "launcher/audio.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

#ifdef __clang__
// The starved estimate must round the same double as Python: no fused multiply-add.
#pragma clang fp contract(off)
#endif

namespace launcher::audio {

void StarvedSound::arrive(double now, std::uint32_t queued, int rate) {
    if (queued == 0 && has_arrival_) {
        const long long bytes_per_second = static_cast<long long>(rate) * 4;
        if (bytes_per_second == 0) throw AudioError("float division by zero");
        // round() of Python: half to even, which nearbyint gives in the default rounding mode.
        const double seconds = now - last_arrival_ - static_cast<double>(last_queued_) / bytes_per_second;
        const long long silence = static_cast<long long>(std::nearbyint(seconds * 1000));
        if (silence >= 5) {
            count++;
            ms += silence;
        }
    }
    last_arrival_ = now;
    has_arrival_ = true;
}

void adjust_volume(const std::uint8_t *data, std::size_t size, int volume, std::vector<std::uint8_t> &out) {
    out.assign(data, data + size);
    if (volume == 100) return;
    if (volume == 0) {
        std::fill(out.begin(), out.end(), 0);
        return;
    }
    if (size % 2) throw AudioError("unpack requires a buffer of " + std::to_string(size / 2 * 2) + " bytes");
    for (std::size_t i = 0; i < size; i += 2) {
        const int sample = static_cast<std::int16_t>(data[i] << 8 | data[i + 1]);
        // int(sample * volume / 100): the exact quotient is never within 0.01 of the next integer, so the double
        // that Python truncates gives the same integer as C's division toward zero.
        const int scaled = sample * volume / 100;
        out[i] = static_cast<std::uint8_t>(static_cast<unsigned>(scaled) >> 8);
        out[i + 1] = static_cast<std::uint8_t>(scaled);
    }
}

Player::Player(AudioDevice &device, std::function<bool(std::uint8_t)> reply, std::function<double()> clock,
               std::FILE *log, bool muted)
    : muted(muted), device_(device), reply_(std::move(reply)), clock_(std::move(clock)), log_(log) {}

bool muted_at_start() {
    const char *value = std::getenv("CONKER_AUDIO_MUTED");
    return value && std::string(value) == "1";
}

bool python_int(const std::string &text, long long &value) {
    std::size_t begin = 0, end = text.size();
    auto blank = [](char c) { return c == ' ' || (c >= '\t' && c <= '\r'); };
    while (begin < end && blank(text[begin])) begin++;
    while (end > begin && blank(text[end - 1])) end--;
    bool negative = false;
    if (begin < end && (text[begin] == '+' || text[begin] == '-')) negative = text[begin++] == '-';
    if (begin == end || text[begin] == '_' || text[end - 1] == '_') return false;
    long long result = 0;
    for (std::size_t i = begin; i < end; i++) {
        if (text[i] == '_') {
            if (text[i - 1] == '_') return false;
            continue;
        }
        if (text[i] < '0' || text[i] > '9') return false;
        if (result < 1000000000000000) result = result * 10 + (text[i] - '0');
    }
    value = negative ? -result : result;
    return true;
}

void Player::command(const std::string &message) {
    if (message.rfind("volume ", 0) == 0) {
        long long value;
        if (!python_int(message.substr(7), value))
            throw AudioError("invalid literal for int() with base 10: b'" + message.substr(7) + "'");
        if (value < 0 || value > 100) throw AudioError("Volume outside 0 to 100");
        volume = static_cast<int>(value);
        return;
    }
    if (message == "mute" || message == "unmute") {
        // At once: a mute closes the device and its queue. An unmute opens one at the next packet.
        muted = message == "mute";
        if (muted && id_) {
            device_.close(id_);
            id_ = 0;
            rate_ = 0;
        }
        starved.restart();
        return;
    }
    if (message == "keep")
        paused_ = Pause::keep;
    else if (message == "drop")
        paused_ = Pause::drop;
    else if (message == "resume")
        paused_ = Pause::none;
    else
        throw AudioError("Unknown audio command");
    if (id_) {
        device_.pause(id_, paused_ != Pause::none);
        if (paused_ == Pause::drop) device_.clear(id_);
    }
    starved.restart();
}

void Player::packet(const std::uint8_t *data, std::size_t size) {
    if (paused_ == Pause::drop) return;
    if (size < 4) throw AudioError("unpack_from requires a buffer of at least 4 bytes");
    const std::uint32_t new_rate = data[0] | data[1] << 8 | data[2] << 16 | static_cast<std::uint32_t>(data[3]) << 24;
    if (muted) {
        // A device that never falls behind: the game makes no short DMA for it.
        packets++;
        short_packets += size - 4 == 552 * 4;
        if (device_ahead && reply_(0)) device_ahead = false;
        return;
    }
    if (new_rate != rate_) {
        if (id_) device_.close(id_);
        rate_ = new_rate;
        // AUDIO_S16MSB matches the RSP's DMA bytes. SDL converts for the device.
        id_ = device_.open(static_cast<int>(rate_));
        if (!id_) throw AudioError(device_.error());
        std::fprintf(log_, "Native audio: %u Hz signed 16-bit stereo\n", rate_);
        std::fflush(log_);
        device_.pause(id_, paused_ != Pause::none);
        starved.restart();
    }
    const std::uint64_t bytes_per_second = static_cast<std::uint64_t>(rate_) * 4;
    const std::size_t samples = size - 4;
    packets++;
    short_packets += samples == 552 * 4;
    const std::uint32_t queued = device_.queued(id_);
    starved.arrive(clock_(), queued, static_cast<int>(rate_));
    // SDL and the virtual VI use independent clocks. Request the game's short DMA while more than 50 ms already
    // waits at the device. Leave a full 33 ms DMA between entering and leaving this state.
    const bool ahead = queued > bytes_per_second / (device_ahead ? 60 : 20);
    if (ahead != device_ahead && reply_(ahead ? 1 : 0)) device_ahead = ahead;  // else retry at the next buffer
    if (queued + samples <= bytes_per_second / 8) {
        if (queued + samples > peak) peak = queued + samples;
        adjust_volume(data + 4, samples, volume, scaled_);
        if (!device_.queue(id_, scaled_.data(), samples)) throw AudioError(device_.error());
        starved.left(static_cast<std::uint32_t>(queued + samples));
    } else {
        starved.left(queued);
        dropped++;
        if (!first_drop) first_drop = packets;
        last_drop = packets;
    }
}

void Player::close() {
    if (packets) {
        std::fprintf(log_,
                     "Native audio: packets=%lld short=%lld dropped=%lld peak_queued_bytes=%llu "
                     "first_dropped_packet=%lld last_dropped_packet=%lld starved=%lld starved_ms=%lld\n",
                     packets, short_packets, dropped, static_cast<unsigned long long>(peak), first_drop, last_drop,
                     starved.count, starved.ms);
        std::fflush(log_);
        packets = 0;
    }
    if (id_) {
        device_.close(id_);
        id_ = 0;
    }
}

}  // namespace launcher::audio

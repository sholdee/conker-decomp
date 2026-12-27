// The SDL side of launcher/audio.h: SDL 2's audio queue as an AudioDevice, with SDL linked statically, and the
// helper role that tools/play starts today as live_audio.py.
#pragma once

#include "launcher/audio.h"

namespace launcher::audio {

class SdlAudioDevice final : public AudioDevice {
public:
    std::uint32_t open(int rate) override;
    bool queue(std::uint32_t device, const std::uint8_t *data, std::size_t size) override;
    std::uint32_t queued(std::uint32_t device) override;
    void pause(std::uint32_t device, bool paused) override;
    void clear(std::uint32_t device) override;
    void close(std::uint32_t device) override;
    std::string error() override;

private:
    bool started_ = false;  // SDL's audio started (at the first open)
};

// The sound helper's process, as `live_audio.py`: the game's channel is standard input (a SEQPACKET socket on Linux,
// a message pipe on Windows), and CONKER_FRONT_FD, if set, names the menu channel (a descriptor on Linux, a HANDLE
// value on Windows). Starts SDL's audio at the first device open. Returns the exit status: 0, or 1 with "Native audio disabled: REASON" on
// stderr. On Windows the process must exit right after it returns (the menu thread may still wait on its pipe).
int helper_main();

}  // namespace launcher::audio

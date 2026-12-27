// See launcher/sdl_audio.h.
#include "launcher/sdl_audio.h"

#include <SDL.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

namespace launcher::audio {

std::uint32_t SdlAudioDevice::open(int rate) {
    static_assert(AUDIO_S16MSB == 0x9010, "the helper's sample format");
    // live_audio.LazySDL and open_sdl: SDL_InitSubSystem(SDL_INIT_AUDIO) at the first open. A muted helper never
    // starts SDL's audio. A failure gives 0, and the Player reports SDL_GetError.
    if (!started_) {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return 0;
        started_ = true;
    }
    const DeviceSpec want = device_spec(rate);
    SDL_AudioSpec spec{};
    spec.freq = want.freq;
    spec.format = static_cast<SDL_AudioFormat>(want.format);
    spec.channels = static_cast<Uint8>(want.channels);
    spec.samples = static_cast<Uint16>(want.samples);
    return SDL_OpenAudioDevice(nullptr, 0, &spec, nullptr, 0);
}

bool SdlAudioDevice::queue(std::uint32_t device, const std::uint8_t *data, std::size_t size) {
    return SDL_QueueAudio(device, data, static_cast<Uint32>(size)) == 0;
}

std::uint32_t SdlAudioDevice::queued(std::uint32_t device) { return SDL_GetQueuedAudioSize(device); }

void SdlAudioDevice::pause(std::uint32_t device, bool paused) { SDL_PauseAudioDevice(device, paused ? 1 : 0); }

void SdlAudioDevice::clear(std::uint32_t device) { SDL_ClearQueuedAudio(device); }

void SdlAudioDevice::close(std::uint32_t device) { SDL_CloseAudioDevice(device); }

std::string SdlAudioDevice::error() { return SDL_GetError(); }

int helper_main() {
    SdlAudioDevice device;
    return helper_main(device);
}

}  // namespace launcher::audio

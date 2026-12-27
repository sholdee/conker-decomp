// See launcher/sdl_pad.h.
#include "launcher/sdl_pad.h"

#include <SDL.h>

#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace launcher {

namespace {

// os.environ.setdefault: a value that the environment already holds wins.
void set_default(const char *name, const char *value) {
    if (std::getenv(name)) return;
#ifdef _WIN32
    _putenv_s(name, value);
#else
    setenv(name, value, 0);
#endif
}

}  // namespace

void set_controller_hints() {
    // As oschannel.prepare_environment: in the environment, so that SDL here reads them as hints and the children
    // (the presenter, the game) inherit them.
    set_default("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");
#ifdef _WIN32
    // oschannel.XINPUT_ONLY: SDL2.dll is built without HIDAPI, so Xbox-compatible controllers come through XInput.
    set_default("SDL_DIRECTINPUT_ENABLED", "0");
    set_default("SDL_JOYSTICK_WGI", "0");
    set_default("SDL_JOYSTICK_RAWINPUT", "0");
#endif
}

void start_controllers() {
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0)
        throw std::runtime_error(std::string("could not initialize SDL controllers: ") + SDL_GetError());
}

void SdlPadApi::update() { SDL_GameControllerUpdate(); }

int SdlPadApi::count() { return SDL_NumJoysticks(); }

bool SdlPadApi::is_controller(int index) { return SDL_IsGameController(index) != SDL_FALSE; }

std::string SdlPadApi::name(int index) {
    const char *name = SDL_GameControllerNameForIndex(index);
    return name ? name : "";
}

std::string SdlPadApi::guid(int index) {
    const SDL_JoystickGUID guid = SDL_JoystickGetDeviceGUID(index);
    std::string text;
    for (unsigned char byte : guid.data) {
        char pair[3];
        std::snprintf(pair, sizeof pair, "%02x", byte);
        text += pair;
    }
    return text;
}

void *SdlPadApi::open(int index) { return SDL_GameControllerOpen(index); }

bool SdlPadApi::attached(void *handle) {
    return SDL_GameControllerGetAttached(static_cast<SDL_GameController *>(handle)) != SDL_FALSE;
}

bool SdlPadApi::button(void *handle, int button) {
    return SDL_GameControllerGetButton(static_cast<SDL_GameController *>(handle),
                                       static_cast<SDL_GameControllerButton>(button)) != 0;
}

int SdlPadApi::axis(void *handle, int axis) {
    return SDL_GameControllerGetAxis(static_cast<SDL_GameController *>(handle),
                                     static_cast<SDL_GameControllerAxis>(axis));
}

void SdlPadApi::close(void *handle) { SDL_GameControllerClose(static_cast<SDL_GameController *>(handle)); }

std::string SdlPadApi::error() { return SDL_GetError(); }

int SdlPadApi::instance(int index) { return SDL_JoystickGetDeviceInstanceID(index); }

int SdlPadApi::slot(int index) { return xinput_slot(SDL_JoystickPathForIndex(index)); }

int SdlPadApi::handle_instance(void *handle) {
    return SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(static_cast<SDL_GameController *>(handle)));
}

bool SdlPadApi::can_rumble(void *handle) {
    return SDL_GameControllerHasRumble(static_cast<SDL_GameController *>(handle)) == SDL_TRUE;
}

void SdlPadApi::rumble(void *handle, std::uint16_t low, std::uint16_t high, std::uint32_t ms) {
    SDL_GameControllerRumble(static_cast<SDL_GameController *>(handle), low, high, ms);
}

bool controller_removed() {
    SDL_Event event;
    while (SDL_PollEvent(&event))
        if (event.type == SDL_CONTROLLERDEVICEREMOVED) return true;
    return false;
}

void release_event(const SDL_Event &event, int device, HeldButtons &held) {
    // SDL_ControllerButtonEvent and SDL_ControllerAxisEvent share type, timestamp, which and the index byte.
    if (event.type == SDL_CONTROLLERBUTTONUP && event.cbutton.which == device)
        held.button_up(event.cbutton.button);
    else if (event.type == SDL_CONTROLLERAXISMOTION && event.caxis.which == device)
        held.axis_motion(event.caxis.axis, event.caxis.value);
}

bool escape_down() {
    const Uint8 *keys = SDL_GetKeyboardState(nullptr);
    return keys && keys[SDL_SCANCODE_ESCAPE];
}

}  // namespace launcher

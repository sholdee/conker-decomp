// The SDL side of launcher/pad.h: SDL 2's game controller calls as a PadApi, with SDL linked statically.
#pragma once

#include "launcher/pad.h"

#include <string>

union SDL_Event;

namespace launcher {

// The controller hints of tools/play (oschannel.prepare_environment): background controller events, and on Windows
// XInput only (no DirectInput, Windows.Gaming.Input or Raw Input). Like os.environ.setdefault they go into the
// environment, unless it already holds a value, so the children inherit them too. Call before start_controllers.
void set_controller_hints();

// SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER). Throws std::runtime_error with Xbox.__init__'s text on failure.
void start_controllers();

class SdlPadApi final : public PadApi {
public:
    void update() override;
    int count() override;
    bool is_controller(int index) override;
    std::string name(int index) override;
    std::string guid(int index) override;
    void *open(int index) override;
    bool attached(void *handle) override;
    bool button(void *handle, int button) override;
    int axis(void *handle, int axis) override;
    void close(void *handle) override;
    std::string error() override;
    int instance(int index) override;
    int slot(int index) override;
    int handle_instance(void *handle) override;
    bool can_rumble(void *handle) override;
    void rumble(void *handle, std::uint16_t low, std::uint16_t high, std::uint32_t ms) override;
};

// play.controller_removed: true if SDL's queue held an SDL_CONTROLLERDEVICEREMOVED event (also without an open
// handle). As in Python's loop, it reads the queue up to the first such event and leaves the events after it. With
// no such event it empties the queue.
bool controller_removed();

// MenuControl._release for one SDL event, for an SDL_AddEventWatch callback: a button release or a trigger or right
// stick motion of the device with instance id `device` lowers held. Other events change nothing.
void release_event(const SDL_Event &event, int device, HeldButtons &held);

// Xbox.escape: the Escape key is down in SDL's keyboard state.
bool escape_down();

}  // namespace launcher

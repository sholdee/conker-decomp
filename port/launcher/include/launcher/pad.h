// The controller of the native launcher: the fixed map sdl-xbox-n64-v1 from an Xbox-style SDL game
// controller to the N64 pad, the pad word of the game's live channel, the free-play reconnect and the mask of buttons
// held across the menu. It does what port/oracle/live_movie.py (map_pad, live_word, Xbox, ReconnectingPad) and
// port/tools/front_control.py (MenuControl.free_word and _release) do, with the same numbers and texts.
//
// This part has no SDL. The SDL calls sit behind PadApi, so that tests can drive the same code with a scripted set of
// controllers (port/launcher/input/tests). port/launcher/input/sdl_pad.cpp gives the PadApi of the real SDL.
#pragma once

#include "launcher/look.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace launcher {

class PadMap;  // launcher/controls.h

// The live channel's word for "channel 0 does not answer" (port/include/port/os.h, PORT_LIVE_PAD_ABSENT).
constexpr std::uint32_t ABSENT_WORD = 0xFFFFFFFFu;
// SDL's game controller button count and axis count (SDL_CONTROLLER_BUTTON_MAX is 21, only 0 to 14 are read).
constexpr int PAD_BUTTONS = 15;
constexpr int PAD_AXES = 6;

// The N64 button of each SDL game controller button, 0 for a button that the map leaves out (live_movie.BUTTONS).
std::uint16_t n64_button(int sdl_button);

struct N64Pad {
    std::uint16_t buttons = 0;
    int x = 0;  // -80 to 80
    int y = 0;  // -80 to 80, up is positive
    look::Stick look;  // the stick of the modern controls (read_pad). It is no part of the pad's word.
    bool operator==(const N64Pad &other) const {
        return buttons == other.buttons && x == other.x && y == other.y;
    }
};

// The stick that turns the view of the modern controls: SDL's right stick, or its left one if the player bound the N64
// stick to the right one. The dead zone of the player is a circle around the center, and the end of the axis gives 80.
look::Stick look_stick(const N64Pad &pad, const std::array<int, PAD_AXES> &axes, const PadMap *map);
// live_movie.map_pad: the pressed SDL buttons as a bit set (bit i for SDL button i) and the six SDL axes.
N64Pad map_pad(std::uint32_t pressed, const std::array<int, PAD_AXES> &axes);
// live_movie.live_word: buttons in the high half, then the signed X and Y bytes. Throws std::invalid_argument for
// buttons outside 0xff3f, as Python raises ValueError("noncanonical N64 buttons").
std::uint32_t live_word(const N64Pad &pad);
// front_control.invert_camera_x: the word with C left and C right in each other's place (camera
// inversion). Play does the same as its last step (look::finish), so the map above and the menu's held buttons stay
// sdl-xbox-n64-v1. ABSENT_WORD stays as it is.
std::uint32_t invert_camera_x(std::uint32_t word);

class PadApi;
// The pad of an open controller from SDL's state of the last update (no update of its own). It reads only the buttons
// that the map uses: with the fixed map (nullptr), the buttons of BUTTONS.
N64Pad read_pad(PadApi &api, void *handle, const PadMap *map);

// The selected controller went away (live_movie.ControllerDisconnected).
struct ControllerDisconnected : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// The SDL calls of live_movie.Xbox. An index is an SDL device index, a handle an open SDL_GameController.
class PadApi {
public:
    virtual ~PadApi() = default;
    virtual void update() = 0;  // SDL_GameControllerUpdate
    virtual int count() = 0;    // SDL_NumJoysticks
    virtual bool is_controller(int index) = 0;
    virtual std::string name(int index) = 0;  // SDL_GameControllerNameForIndex
    virtual std::string guid(int index) = 0;  // the 16 bytes of SDL_JoystickGetDeviceGUID in lowercase hex
    virtual void *open(int index) = 0;        // nullptr on failure
    virtual bool attached(void *handle) = 0;
    virtual bool button(void *handle, int button) = 0;
    virtual int axis(void *handle, int axis) = 0;
    virtual void close(void *handle) = 0;
    virtual std::string error() = 0;  // SDL_GetError
    // SDL_JoystickGetDeviceInstanceID: a number that SDL gives each connection of a device, larger for a later one.
    // The order of connection is the order of these numbers, except for the XInput controllers that are there when SDL
    // starts (PadPorts). The defaults serve a set that never changes.
    virtual int instance(int index) { return index; }
    // The XInput slot of the device, 0 to 3, or -1 for a device that is not an XInput one (xinput_slot).
    virtual int slot(int index) {
        (void)index;
        return -1;
    }
    // The instance of an open handle (SDL_JoystickInstanceID of its joystick).
    virtual int handle_instance(void *handle) { return handle ? 0 : -1; }
    // SDL_GameControllerHasRumble, and SDL_GameControllerRumble (strengths 0 to 65535, for `ms` milliseconds; 0 and 0
    // stop it). The defaults: a controller that cannot rumble.
    virtual bool can_rumble(void *handle) {
        (void)handle;
        return false;
    }
    virtual void rumble(void *handle, std::uint16_t low, std::uint16_t high, std::uint32_t ms) {
        (void)handle, (void)low, (void)high, (void)ms;
    }
};

// The XInput slot in SDL's path of a device (SDL_JoystickPathForIndex): "XInput#N", N from 0 to 3. -1 for any other path,
// or none (nullptr). The path holds the slot itself. SDL's player index does not always: SDL takes the number of a Steam
// controller before it, and another device can take the same index later.
int xinput_slot(const char *path);

// live_movie.Xbox without the SDL start (the launcher starts SDL's game controller part first).
class Xbox {
public:
    explicit Xbox(PadApi &api) : api_(api) {}
    // Index to name, for the attached devices that SDL maps as game controllers.
    std::map<int, std::string> controllers();
    // Open index, or with index -1 (Python's None) the only controller. Any other negative index is not in the list and
    // gets Python's refusal. Throws std::invalid_argument with Python's texts. With a chooser (PadPorts) and index -1,
    // several controllers are not refused: the chooser takes port 1's.
    std::string open(int index);
    // Open the controller with GUID preferred if attached, else the first game controller. False if none is. With a
    // chooser, the chooser picks among the attached controllers.
    bool reopen(const std::string &preferred, std::string *name);
    // The controls of port 1 (launcher/controls.h), or nullptr for the fixed map.
    const PadMap *map = nullptr;
    // PadPorts sets it: the device index for port 1 among `found` (index to name), or -1 for none.
    std::function<int(const std::map<int, std::string> &found, const std::string &preferred)> chooser;
    // Throws ControllerDisconnected.
    N64Pad sample();
    void close();
    void *handle() const { return handle_; }
    const std::string &guid() const { return guid_; }
    PadApi &api() { return api_; }

private:
    PadApi &api_;
    void *handle_ = nullptr;
    std::string guid_;
};

// live_movie.ReconnectingPad: in free play a detached controller does not end the game. Each read answers
// ABSENT_WORD until a controller attaches again. report gets the texts that Python prints to stderr.
class ReconnectingPad {
public:
    ReconnectingPad(Xbox &xbox, std::function<void(const std::string &)> report);
    std::uint32_t word();
    look::Stick look;  // of the pad of the last word()
    // The open menu (MenuControl::wait), after its SDL update: word() without the sample. A controller that detached is
    // closed and reported, and at a later call an absent port 1 takes a controller that attached, with the same
    // messages. So port 1 can leave and come back while the game waits, and the menu has its buttons again.
    void poll();
    bool absent = false;
    // True while a controller plays in port 2, 3 or 4 (PadPorts): then the message of a disconnection names port 1.
    std::function<bool()> others;

private:
    bool reattach();
    void lost();
    Xbox &xbox_;
    std::function<void(const std::string &)> report_;
    std::string guid_;
};

// Up to four controllers, one per port. Port 1 is the Xbox and its ReconnectingPad above, as in one-controller
// play. This class gives ports 2 to 4 and the rule that places each controller:
// - At the start, port 1 takes the controller connected first, and the others follow in the order of connection into
//   ports 2, 3 and 4. A fifth controller waits for a free port. The order of connection is the order of the SDL
//   instance numbers. The XInput controllers (Windows) that are there at the start are the exception: SDL finds them
//   all at once and numbers them from slot 3 down to slot 0 (SDL_XINPUT_JoystickDetect), and Windows fills the slots
//   in the order of connection. So these go by their slot, slot 0 first.
// - A controller that detaches leaves its port empty. The other players keep their ports: nothing moves up.
// - A controller that attaches takes the lowest empty port whose last controller had the same GUID (the same model
//   coming back). Else, while no port has a controller, it takes port 1 (a replaced controller). Else it takes the
//   lowest empty port that never had a controller, else the lowest empty port. A controller that is open on a port is
//   never taken by another port, and a controller that plays never moves.
// - Two controllers of the same model share a GUID, so if both leave and come back, they can change ports.
// The read of ports 2 to 4 calls no SDL_GameControllerUpdate of its own: it reads the state of port 1's update of the
// same read (Xbox.sample or reopen), so a scripted controller keeps its read numbers.
class PadPorts {
public:
    static constexpr int PORTS = 4;
    // report gets the messages ("Controller N attached: NAME", "Controller N disconnected. ...").
    PadPorts(Xbox &port1, std::function<void(const std::string &)> report);
    PadPorts(const PadPorts &) = delete;
    PadPorts &operator=(const PadPorts &) = delete;
    ~PadPorts();
    // The port of a controller with this GUID among the empty ports (bit i: port i + 1 is empty), -1 for none.
    int choose(const std::string &guid, unsigned empty) const;
    // At the start, after port 1 opened: the other attached controllers in order of connection.
    void open_others();
    // One read, after port 1's update: close the ports 2 to 4 whose controller detached, place controllers that
    // attached, and return the pad of each port 2 to 4 (nullopt: no controller).
    std::array<std::optional<N64Pad>, PORTS - 1> read();
    // Bit i for a port with an open controller, port 1 (bit 0) included.
    unsigned mask() const;
    // The open controller of port + 1 (0 to 3), else nullptr. Its pad is read_pad of the last update.
    void *handle(int port) const;
    // Bit i for a port whose open controller can rumble.
    unsigned rumble_mask() const;
    void close();
    // The controls of ports 2 to 4 (maps[1] to maps[3]), or nullptr for the fixed map. Port 1 uses its Xbox's map.
    std::array<const PadMap *, PORTS> maps{};

private:
    struct Slot {
        void *handle = nullptr;
        int instance = -1;
        std::string guid, last_guid;
    };
    void remember_port1();
    void drop_detached();  // closes the handles of ports 2 to 4 whose controllers went, before any port is chosen
    std::vector<std::pair<int, int>> unassigned();  // (place, index) of attached controllers on no port, in order
    void place(int index, int port);
    Xbox &port1_;
    std::function<void(const std::string &)> report_;
    // The place in the order of connection of each XInput controller of the start, by its instance number. The place of
    // any other controller is its instance number.
    std::map<int, int> places_;
    std::array<Slot, PORTS> slots_;  // slots_[0] mirrors port 1's Xbox (its instance and GUIDs)
};

// The motors of the game's Rumble Paks: the game sends a byte before each pad read, bit i for the
// motor of port i + 1 (port/src/platform/cont.c). In live play the controller of a port with a pak rumbles while its motor
// runs. A replay reads the byte and rumbles nothing.
class Motors {
public:
    // Strength of both rumble motors of the controller, and how long one call lasts. A running motor renews the call
    // at each read, so a game that stops reading (a held menu, a crash) stops the rumble within LEASE_MS.
    static constexpr std::uint16_t STRENGTH = 0xC000;
    static constexpr std::uint32_t LEASE_MS = 250;
    Motors(PadApi &api, PadPorts *ports, Xbox &port1, unsigned paks) : api_(api), ports_(ports), port1_(port1),
                                                                        paks_(paks) {}
    // The byte of a read. Rumbles the controllers whose motor runs, and stops those whose motor stopped.
    void apply(std::uint8_t motors);
    // Stops every rumble (the menu opens, play ends).
    void stop();

private:
    void *handle(int port) const;
    PadApi &api_;
    PadPorts *ports_;
    Xbox &port1_;
    unsigned paks_;
    std::uint8_t running_ = 0;
};

// The buttons held since the menu closed (front_control.MenuControl.held). The game does not see them until they
// are released, so that the press that closed the menu does nothing in the game.
class HeldButtons {
public:
    // At the menu's close: the buttons of a fresh sample. watching() is then true while any is held.
    void resume(std::uint16_t buttons);
    // The release handler (_release) for SDL_CONTROLLERBUTTONUP and SDL_CONTROLLERAXISMOTION of the open pad.
    void button_up(int sdl_button);
    void axis_motion(int axis, int value);
    // free_word: suppress only the held buttons, including Z and C mapped from axes.
    std::uint32_t free_word(std::uint32_t word);
    void clear() { held_ = 0; watching_ = false; }
    // The controls of port 1, or nullptr for the fixed map: which N64 buttons a release frees.
    const PadMap *map = nullptr;
    std::uint16_t held() const { return held_; }
    bool watching() const { return watching_; }

private:
    std::uint16_t held_ = 0;
    bool watching_ = false;
};

}  // namespace launcher

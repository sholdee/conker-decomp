// The test variable of the native launcher: SLOPRANO64_TEST names a script file. It takes the place
// of the edits that the package tests make to the Python files today (wine_test.py SETTINGS_PAD and MESSAGE_SPY).
// Players never set it. One line for each item, words separated by blanks, # starts a comment:
//
//     controller NAME            a scripted game controller in place of SDL's controllers (at PadApi). Up to four
//                                lines: the lines after one, up to the next, describe that controller. The order of
//                                the lines is the order in which they connected (their SDL instance numbers).
//     xinput-slot N              it is an XInput controller in slot N, 0 to 3 (without sdl-virtual)
//     guid HEX                   its GUID, 32 hex digits (default 03000000000000000000000000000000)
//     button B FROM COUNT        SDL game controller button B is down for reads FROM to FROM + COUNT - 1
//     axis A VALUE FROM COUNT    SDL axis A has VALUE for those reads (else 0); a later line wins
//     detach READ                the controller is gone from read READ on
//     attach READ                it is back from read READ on (a new connection: a new SDL instance number)
//     rumble                     it can rumble (SDL_GameControllerHasRumble)
//     rumble-log PATH            each rumble call of a controller goes to PATH, one line "NAME LOW HIGH MS" (with
//                                sdl-virtual: "NAME LOW HIGH", as SDL calls the virtual controller)
//     messages PATH              each message window text goes to PATH, followed by "\n\f\n", and no window opens
//     interrupt-at-message       Linux: after a message window text, a Ctrl+C (SIGINT) while that window is open
//     monitor                    the game's window remembers its monitor, as in real play (port/front/monitor.h)
//     journal-delay MS           a slow disk: each write call of the recording's journal waits MS milliseconds first
//                                (movie::set_test_write_delay)
//     journal-hold               the journal writes a row only while the launcher waits for it, so its queue always
//                                fills (movie::set_test_write_hold)
//     sdl-virtual                the controllers become SDL virtual game controllers, which the launcher reads
//                                through SDL as real ones: each update sets their buttons and axes first, and an
//                                attach or detach line attaches or detaches one. Only in a launcher built with an SDL
//                                that has virtual joysticks (the test tree of port/launcher/sdl/build.sh).
//     signal-at STEP SIGNAL MS   At the step STEP of play the launcher sends itself SIGNAL (SIGINT, SIGTERM or SIGHUP;
//                                Windows: CLOSE, the console closes, or LOGOFF, the messages to the session's window),
//                                then waits MS milliseconds (signals::set_test_step)
//     save-stall MS              a slow disk for the player's save: each rename of it waits MS milliseconds first
//                                (signals::set_test_save_stall)
//
// The read number counts SDL_GameControllerUpdate calls, from 0: one for each controller read (Xbox.sample and
// Xbox.reopen), one more in each pad exchange while a menu is open or waits (MenuControl.wait), and one after a
// failed open. port/launcher/play/tests/test_sdl.py gives Python play the same controller from the same script.
#pragma once

#include "launcher/play.h"

#include <deque>
#include <optional>
#include <string>
#include <vector>

namespace launcher::play {

struct TestScript {
    std::optional<fs::path> messages;
    bool interruptAtMessage = false;
    bool monitor = false;
    long long journalDelayMs = 0;
    bool journalHold = false;
    std::string signalStep;  // signal-at
    int signalNumber = 0;
    long long signalWaitMs = 0;
    long long saveStallMs = 0;
    struct Input {
        bool axis;
        int index, value;
        long long from, count;
    };
    struct Controller {
        std::string name;
        std::string guid = "03000000000000000000000000000000";
        std::vector<Input> inputs;
        std::vector<std::pair<long long, bool>> attached;  // (read, attached from it on), in file order
        bool rumble = false;
        int slot = -1;
    };
    std::optional<fs::path> rumbleLog;
    std::vector<Controller> controllers;
    bool sdlVirtual = false;
};

// The script that SLOPRANO64_TEST names, or nothing without the variable. Throws ValueError for a file that cannot be
// read or a line that is not one of the above.
std::optional<TestScript> loadTestScript();
TestScript parseTestScript(const std::string &text);

class ScriptPadApi final : public PadApi {
public:
    explicit ScriptPadApi(TestScript script) : script_(std::move(script)) {}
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
    // An SDL_CONTROLLERDEVICEREMOVED event since the last call.
    bool removed();

private:
    // Whether controller c is attached at this read, and how many times it attached again before it.
    bool present(std::size_t c) const;
    long long connection(std::size_t c) const;
    // The controller of an SDL device index: the index-th attached one. -1 for none.
    int controller(int index) const;
    long long read() const { return reads_ ? reads_ - 1 : 0; }
    TestScript script_;
    long long reads_ = 0;
    std::vector<bool> was_present_;
    std::deque<bool> events_;
};

}  // namespace launcher::play

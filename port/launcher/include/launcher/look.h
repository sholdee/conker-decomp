// The look input of the modern controls: the right stick of each port and the mouse of player 1. The RT64
// game reads one record after the pad words of each read while PORT_LIVE_LOOK is set (port/src/play/play_look.h). The
// launcher sets it only if a modern control is on. A native movie stores the input from version 8.
#pragma once

#include "launcher/json.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace launcher {
namespace look {

constexpr int REVISION = 21;  // PORT_LOOK_REVISION, the only one that this launcher replays
constexpr int CAMERA = 1, AIM = 2;
constexpr std::size_t RECORD_SIZE = 32, REPORT_SIZE = 28;
constexpr int PORTS = 4;
constexpr int STICK = 80, MOUSE = 32767, PERCENT_MIN = 10, PERCENT_MAX = 400;

// The right stick of a port after its dead zone, right and up positive, and the C buttons (the low four bits of the N64
// buttons) that only this stick presses.
struct Stick {
    int x = 0, y = 0;
    unsigned c = 0;
    // Only for finish(), in no record and no movie: C left and C right as far as the X axis of the stick presses them, and the
    // way that it goes (1 right, -1 left).
    unsigned side = 0;
    int way = 0;
    int pad = 0;  // the SDL instance of the controller (read_pad)
    bool operator==(const Stick &other) const { return x == other.x && y == other.y && c == other.c; }
};
using Sticks = std::array<Stick, PORTS>;
using Away = std::array<std::optional<int>, PORTS>;  // finish()
using Mouse = std::array<int, 2>;    // counts, right and down positive
// The speed of stick X for the free camera, of the stick in an aim, of mouse X, of mouse Y and of stick Y for the free camera.
// Negative: the other direction, in an aim only up and down.
using Percent = std::array<int, 5>;

struct Look {
    Sticks sticks{};
    Mouse mouse{};
    Percent percent{{100, 100, 100, 100, 100}};
};

// The modern controls of a movie or a session: the features (CAMERA and AIM) and the speeds at its start.
struct Start {
    int features = 0;
    Percent percent{{100, 100, 100, 100, 100}};
};

// PORT_LIVE_LOOK.
std::string environment(int features);
// The record of a read. window: the game takes the movement of its own window (live play, the mouse is then 0).
std::string record(const Look &look, bool window);
// The report of the game before the state of a read of a movie: the movement that the read before it used, then where
// player 1's camera is and looks.
struct Report {
    Mouse mouse{};
    json::Value view;  // six numbers, for the state of the movie
};
Report report(const std::string &raw);

// The last step of a read in play: C left and C right in the words, and the C buttons of the sticks as the game gets them.
// turns: the ports whose camera the two buttons turn now (bit i for port i + 1). Only there, the two change:
// - invert ("Invert camera left/right"): each takes the place of the other.
// - free_camera (the row is on): the game's own camera leads here, and the stick turns the view the way that it
//   goes, as in the free camera, also if the player bound the two buttons the other way round. The game turns the view to
//   the right with C left. With invert, the stick turns the view the other way. All other buttons and the keyboard keep
//   their own rule. If the two sources ask for both sides, the word has both, and the game then takes C right.
//   If they press the same side, the stick can have no C button of its own left. The game would take it for a stick at rest
//   and end the hold that began in the free camera (play_look.c, pads). So the C buttons of the stick then stay away
//   until it rests. away keeps this from one read to the next: for each port the controller (Stick::pad) whose stick it is.
//   Another controller in the port starts new. The caller clears away while the menu is open, because no read sees a rest
//   there. A stick that is still held then presses nothing after the menu (HeldButtons).
// The sticks get only C buttons that the word has (not one that is held since the menu) and that no other source presses:
// keyboard has the buttons of the keyboard of player 1. A port that does not answer has no stick.
void finish(Sticks &sticks, std::vector<std::uint32_t> &words, std::uint16_t keyboard, unsigned turns, bool invert,
            bool free_camera, Away &away);

// --- the movie, version 8 (native_movie.LOOK_VERSION) ---
json::Value start_value(const Start &start);  // "look" of the movie
Start start_of(const json::Value &value);     // of a checked movie
// The fifth entry of a sample: null without input, else x, y and c of each port and the mouse, and the five speeds after
// them if they changed at this read (settings).
json::Value entry(const Look &look, bool settings);
// The look input of a checked entry. percent is the speeds of the read before, and they stay without new ones.
Look look_of(const json::Value &entry, const Percent &percent);
// native_movie.check_look and check_look_entry. They throw FormatError with Python's text.
void check_start(const json::Value *value);
void check_entry(const json::Value &entry, const std::array<std::optional<std::int64_t>, PORTS> &buttons);

}  // namespace look
}  // namespace launcher

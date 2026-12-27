// The keyboard and the mouse buttons as player 1's controller.
//
// The game's window (the software presenter, or RT64 in the game's own window) sends each press and release on its
// menu channel while the menu is closed: "key CODE 1" or "key CODE 0" with the SDL scancode, "mouse BUTTON 1" or
// "mouse BUTTON 0" with the SDL mouse button, and "keys clear" when it loses the focus (front/keys.h). The launcher
// keeps the state of the keys here and reads it at each pad read. It clears it when the menu opens.
//
// The rule (KeyboardPad::combine):
// - The keyboard always belongs to port 1. It joins at the first press of a bound key or mouse button, and stays
//   joined until play ends.
// - Before it joins, port 1 is exactly the controller of port 1: the same words as without a keyboard.
// - If port 1 has no controller, the joined keyboard is port 1's controller: the game reads its pad, not an absent
//   port.
// - If port 1 has a controller, the keyboard is an extra source: the buttons of both count, and the stick is the
//   keyboard's while one of its stick keys is down, else the controller's.
// A recording stores the words that the game got, so a replay never reads the keyboard. Ordinary play records only
// when a controller is there at the start, as before; a keyboard alone plays without a recording. With an explicit
// --record, RT64 play has no menu channel, so it reads the controllers alone. In N64 mode the presenter always has
// its menu channel, so the keyboard plays there also with --record.
#pragma once

#include "launcher/pad.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace launcher {

// The inputs of an N64 controller that a key or a mouse button can press.
enum class N64Input { A, B, Z, Start, L, R, CUp, CDown, CLeft, CRight, DUp, DDown, DLeft, DRight,
                      StickUp, StickDown, StickLeft, StickRight };
constexpr int N64_INPUTS = 18;

struct KeyBinding {
    enum class Source { Key, Mouse };
    Source source;
    int code;  // the SDL scancode, or the SDL mouse button (1 left, 2 middle, 3 right, 4 and 5 the side buttons)
    N64Input input;
    bool operator==(const KeyBinding &other) const {
        return source == other.source && code == other.code && input == other.input;
    }
};

// The default PC layout. Keys by SDL scancode (USB usage numbers):
//   stick W A S D, A Space, B F, Z Left Shift, Start Enter, L Q, R E, C buttons the arrow keys, D-pad I K J L.
// No mouse button has a default; each can be bound.
const std::vector<KeyBinding> &default_key_bindings();

class KeyboardPad {
public:
    explicit KeyboardPad(std::vector<KeyBinding> bindings = default_key_bindings());
    // A message of the window: "key CODE 0|1", "mouse BUTTON 0|1" or "keys clear". False for any other message.
    // Throws std::invalid_argument for a key or mouse message with a malformed number.
    bool message(const std::string &text);
    void clear();  // every key and button up: the menu opened
    bool joined() const { return joined_; }
    // The pad of the bound keys and buttons that are down. The stick is full in each held direction, as a controller
    // at the edge (map_pad of an axis at 32767).
    N64Pad pad() const;
    // Port 1's live word: the controller's word (ABSENT_WORD: no controller) with the keyboard, by the rule above.
    std::uint32_t combine(std::uint32_t controller) const;
    const std::vector<KeyBinding> &bindings() const { return bindings_; }
    void bindings(std::vector<KeyBinding> bindings) { bindings_ = std::move(bindings); }  // a change of the controls

private:
    bool down(N64Input input) const;
    std::vector<KeyBinding> bindings_;
    std::vector<int> keys_, mice_;  // the scancodes and mouse buttons that are down
    bool joined_ = false;
};

}  // namespace launcher

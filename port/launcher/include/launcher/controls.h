// The controls of ordinary play: one binding set for each player, from the [player1] to [player4] rows of
// the settings file (port/front/options.h). Each N64 input of a player takes one input of its SDL game controller (a
// button, or one direction of an axis), and player 1 also takes one key or mouse button (launcher/keyboard.h). Each
// player has a dead zone for the stick.
//
// The defaults are the fixed map sdl-xbox-n64-v1 (map_pad) and the keyboard layout of keyboard.h. With the defaults,
// PadMap::map is map_pad itself. The launcher maps with the saved controls only in ordinary play and in play without
// a recording. --record, --replay and --recover keep the fixed map, and a replay sends the recorded words. A recording
// stores the words that the game read, so a change of the controls never changes a replay.
#pragma once

#include "launcher/keyboard.h"
#include "launcher/pad.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

struct Options;

namespace launcher {

// The N64 button of an input before the stick (N64Input A to DRight), as in the live word's high half.
std::uint16_t n64_bit(int input);

class PadMap {
public:
    PadMap();  // the fixed map
    // The source of each N64 input (an index in padSources), and the dead zone in SDL axis units.
    PadMap(const std::array<int, N64_INPUTS> &sources, int dead_zone);
    bool fixed() const { return fixed_; }
    // The pad of the pressed SDL buttons (bit i for button i) and the six axes. A button source presses its N64 button
    // when down. An axis direction presses it beyond 16384, as the right stick and the trigger of the fixed map. A
    // stick direction from an axis goes from 0 at the dead zone to 80 at the end of the axis, and from a button it is
    // 0 or 80. Opposite directions subtract.
    N64Pad map(std::uint32_t pressed, const std::array<int, PAD_AXES> &axes) const;
    // map without its shortcut: the rule above also for the defaults, where it gives map_pad (play_unit sweeps it).
    N64Pad rule(std::uint32_t pressed, const std::array<int, PAD_AXES> &axes) const;
    std::uint32_t buttons_read() const { return read_; }  // the SDL buttons that the map reads, bit i for button i
    std::uint16_t button_bits(int sdl_button) const;      // the N64 buttons that this SDL button presses
    std::uint16_t axis_bits(int axis) const;              // the N64 buttons that this SDL axis presses
    const std::array<int, N64_INPUTS> &sources() const { return sources_; }
    int dead_zone() const { return dead_zone_; }
    int axis_of(int input) const;  // the SDL axis of an N64 input, or -1

private:
    std::array<int, N64_INPUTS> sources_;
    int dead_zone_;
    std::uint32_t read_ = 0;
    bool fixed_ = true;
};

struct Controls {
    std::array<PadMap, 4> pads;                         // ports 1 to 4
    std::vector<KeyBinding> keys = default_key_bindings();  // player 1
    // The rows of the settings (Options::controls).
    static Controls from(const Options &options);
};

}  // namespace launcher

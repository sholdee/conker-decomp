// See launcher/controls.h.
#include "launcher/controls.h"

#include "options.h"

#include <algorithm>
#include <stdexcept>

namespace launcher {

namespace {

constexpr std::uint16_t BITS[] = {0x8000, 0x4000, 0x2000, 0x1000, 0x0020, 0x0010, 0x0008, 0x0004, 0x0002, 0x0001,
                                  0x0800, 0x0400, 0x0200, 0x0100};
constexpr int STICK = 14;  // N64Input::StickUp, then down, left, right

// The default source of each input in padSources, as in the table of port/front/options.cpp.
std::array<int, N64_INPUTS> default_sources() {
    std::array<int, N64_INPUTS> sources{};
    const Options options;
    for (int input = 0; input < N64_INPUTS; input++) sources[std::size_t(input)] = options.controls[std::size_t(padRow(0, input))];
    return sources;
}

}  // namespace

std::uint16_t n64_bit(int input) {
    return input >= 0 && input < STICK ? BITS[input] : 0;
}

PadMap::PadMap() : PadMap(default_sources(), 4096) {}

PadMap::PadMap(const std::array<int, N64_INPUTS> &sources, int dead_zone) : sources_(sources), dead_zone_(dead_zone) {
    if (dead_zone < 0 || dead_zone > 16384) throw std::invalid_argument("dead zone out of range");
    for (const int source : sources_) {
        if (source < 0 || std::size_t(source) >= padSources.size()) throw std::invalid_argument("unknown pad source");
        if (padSources[std::size_t(source)].button >= 0) read_ |= 1u << padSources[std::size_t(source)].button;
    }
    static const std::array<int, N64_INPUTS> standard = default_sources();
    fixed_ = sources_ == standard && dead_zone_ == 4096;
}

N64Pad PadMap::map(std::uint32_t pressed, const std::array<int, PAD_AXES> &axes) const {
    return fixed_ ? map_pad(pressed, axes) : rule(pressed, axes);
}

N64Pad PadMap::rule(std::uint32_t pressed, const std::array<int, PAD_AXES> &axes) const {
    // The signed value of a source in its own direction. -(-32768) is 32768, as in map_pad.
    auto along = [&](const PadSource &source) { return axes[std::size_t(source.axis)] * source.direction; };
    N64Pad pad;
    unsigned mask = 0;
    for (int input = 0; input < STICK; input++) {
        const PadSource &source = padSources[std::size_t(sources_[std::size_t(input)])];
        const bool down = source.button >= 0 ? (pressed >> source.button & 1) != 0
                                             : source.axis >= 0 && along(source) > 16384;
        if (down) mask |= BITS[input];
    }
    pad.buttons = static_cast<std::uint16_t>(mask);
    int value[4] = {};
    for (int i = 0; i < 4; i++) {
        const PadSource &source = padSources[std::size_t(sources_[std::size_t(STICK + i)])];
        if (source.button >= 0) {
            value[i] = (pressed >> source.button & 1) ? 80 : 0;
        } else if (source.axis >= 0) {
            const int peak = source.direction > 0 ? 32767 : 32768;
            const int beyond = along(source) - dead_zone_;
            value[i] = (beyond > 0 ? beyond : 0) * 80 / (peak - dead_zone_);
        }
    }
    pad.y = value[0] - value[1];
    pad.x = value[3] - value[2];
    return pad;
}

std::uint16_t PadMap::button_bits(int sdl_button) const {
    unsigned mask = 0;
    for (int input = 0; input < STICK; input++)
        if (padSources[std::size_t(sources_[std::size_t(input)])].button == sdl_button && sdl_button >= 0)
            mask |= BITS[input];
    return static_cast<std::uint16_t>(mask);
}

std::uint16_t PadMap::axis_bits(int axis) const {
    unsigned mask = 0;
    for (int input = 0; input < STICK; input++)
        if (padSources[std::size_t(sources_[std::size_t(input)])].axis == axis && axis >= 0) mask |= BITS[input];
    return static_cast<std::uint16_t>(mask);
}

int PadMap::axis_of(int input) const { return padSources[std::size_t(sources_[std::size_t(input)])].axis; }

Controls Controls::from(const Options &options) {
    Controls controls;
    for (int player = 0; player < PLAYERS; player++) {
        std::array<int, N64_INPUTS> sources{};
        for (int input = 0; input < N64_INPUTS; input++)
            sources[std::size_t(input)] = options.controls[std::size_t(padRow(player, input))];
        controls.pads[std::size_t(player)] =
            PadMap(sources, deadZoneUnits(options.controls[std::size_t(padRow(player, N64_INPUTS))]));
    }
    controls.keys.clear();
    for (int input = 0; input < N64_INPUTS; input++) {
        const KeySource &key = keySources[std::size_t(options.controls[std::size_t(keyRow(input))])];
        if (key.code < 0) continue;
        if (key.code >= MOUSE_CODE)
            controls.keys.push_back({KeyBinding::Source::Mouse, key.code - MOUSE_CODE, N64Input(input)});
        else
            controls.keys.push_back({KeyBinding::Source::Key, key.code, N64Input(input)});
    }
    return controls;
}

}  // namespace launcher

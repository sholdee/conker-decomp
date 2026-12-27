// See launcher/keyboard.h.
#include "launcher/keyboard.h"

#include <algorithm>
#include <sstream>
#include <stdexcept>

namespace launcher {

namespace {

// The N64 button bit of each input before the stick (port/include/port/os.h, the live word's high half).
constexpr std::uint16_t BITS[] = {0x8000, 0x4000, 0x2000, 0x1000, 0x0020, 0x0010, 0x0008, 0x0004, 0x0002, 0x0001,
                                  0x0800, 0x0400, 0x0200, 0x0100};

int number(const std::string &text) {
    std::size_t used = 0;
    int value = -1;
    try {
        value = std::stoi(text, &used);
    } catch (const std::exception &) {
        used = 0;
    }
    if (used != text.size() || text.empty() || value < 0 || value > 0xFFFF)
        throw std::invalid_argument("invalid key message number: " + text);
    return value;
}

void set(std::vector<int> &down, int code, bool on) {
    const auto at = std::find(down.begin(), down.end(), code);
    if (on && at == down.end()) down.push_back(code);
    if (!on && at != down.end()) down.erase(at);
}

}  // namespace

const std::vector<KeyBinding> &default_key_bindings() {
    using S = KeyBinding::Source;
    using I = N64Input;
    // SDL scancodes: letters A=4 .. Z=29, Return 40, Space 44, Right 79, Left 80, Down 81, Up 82, Left Shift 225.
    static const std::vector<KeyBinding> keys = {
        {S::Key, 26, I::StickUp},  {S::Key, 22, I::StickDown}, {S::Key, 4, I::StickLeft}, {S::Key, 7, I::StickRight},
        {S::Key, 44, I::A},        {S::Key, 9, I::B},          {S::Key, 225, I::Z},       {S::Key, 40, I::Start},
        {S::Key, 20, I::L},        {S::Key, 8, I::R},
        {S::Key, 82, I::CUp},      {S::Key, 81, I::CDown},     {S::Key, 80, I::CLeft},    {S::Key, 79, I::CRight},
        {S::Key, 12, I::DUp},      {S::Key, 14, I::DDown},     {S::Key, 13, I::DLeft},    {S::Key, 15, I::DRight},
    };
    return keys;
}

KeyboardPad::KeyboardPad(std::vector<KeyBinding> bindings) : bindings_(std::move(bindings)) {}

bool KeyboardPad::message(const std::string &text) {
    if (text == "keys clear") {
        clear();
        return true;
    }
    std::istringstream in(text);
    std::string kind, code, state, rest;
    if (!(in >> kind) || (kind != "key" && kind != "mouse")) return false;
    if (!(in >> code >> state) || (in >> rest) || (state != "0" && state != "1"))
        throw std::invalid_argument("invalid key message: " + text);
    const bool mouse = kind == "mouse", on = state == "1";
    const int value = number(code);
    set(mouse ? mice_ : keys_, value, on);
    if (on && !joined_)
        for (const KeyBinding &binding : bindings_)
            joined_ = joined_ || ((binding.source == KeyBinding::Source::Mouse) == mouse && binding.code == value);
    return true;
}

void KeyboardPad::clear() {
    keys_.clear();
    mice_.clear();
}

bool KeyboardPad::down(N64Input input) const {
    for (const KeyBinding &binding : bindings_) {
        if (binding.input != input) continue;
        const std::vector<int> &held = binding.source == KeyBinding::Source::Mouse ? mice_ : keys_;
        if (std::find(held.begin(), held.end(), binding.code) != held.end()) return true;
    }
    return false;
}

N64Pad KeyboardPad::pad() const {
    std::array<int, PAD_AXES> axes{};
    // The ends of SDL's axis, 32767 and -32768, give 80 and -80. Both directions: -1, inside the dead zone.
    axes[0] = (down(N64Input::StickRight) ? 32767 : 0) + (down(N64Input::StickLeft) ? -32768 : 0);
    axes[1] = (down(N64Input::StickDown) ? 32767 : 0) + (down(N64Input::StickUp) ? -32768 : 0);
    N64Pad pad = map_pad(0, axes);
    for (int i = 0; i < int(sizeof BITS / sizeof BITS[0]); i++)
        if (down(N64Input(i))) pad.buttons = std::uint16_t(pad.buttons | BITS[i]);
    return pad;
}

std::uint32_t KeyboardPad::combine(std::uint32_t controller) const {
    if (!joined_) return controller;
    const N64Pad keys = pad();
    if (controller == ABSENT_WORD) return live_word(keys);
    const bool stick = down(N64Input::StickUp) || down(N64Input::StickDown) || down(N64Input::StickLeft) ||
                       down(N64Input::StickRight);
    const std::uint32_t buttons = (controller >> 16 | keys.buttons) & 0xFFFF;
    const std::uint32_t xy = stick ? (std::uint32_t(keys.x) & 255u) << 8 | (std::uint32_t(keys.y) & 255u)
                                   : controller & 0xFFFF;
    return buttons << 16 | xy;
}

}  // namespace launcher

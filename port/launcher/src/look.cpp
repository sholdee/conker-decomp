// See launcher/look.h.
#include "launcher/look.h"

#include <algorithm>
#include <cstring>

namespace launcher {
namespace look {

namespace {

using json::Array;
using json::Value;

constexpr std::size_t INPUTS = 3 * PORTS + 2, SPEEDS = std::tuple_size<Percent>::value;

[[noreturn]] void fail(const std::string &text) { throw FormatError(text); }

void add16(std::string &out, int value) {
    out += char(value & 255);
    out += char(value >> 8 & 255);
}

bool good_percent(const Array &values, std::size_t from) {
    for (std::size_t i = from; i < from + SPEEDS; i++) {
        if (!values[i].is_int()) return false;
        const std::int64_t value = values[i].as_int();
        if (value < -PERCENT_MAX || value > PERCENT_MAX || (value > -PERCENT_MIN && value < PERCENT_MIN)) return false;
    }
    return true;
}

}  // namespace

std::string environment(int features) { return std::to_string(REVISION) + ":" + std::to_string(features); }

std::string record(const Look &look, bool window) {
    std::string out;
    for (const Stick &stick : look.sticks) {
        out += char(stick.x & 255);
        out += char(stick.y & 255);
        out += char(stick.c);
        out += '\0';
    }
    for (int count : look.mouse) add16(out, count);
    for (int percent : look.percent) add16(out, percent);
    add16(out, window);
    return out;
}

Report report(const std::string &raw) {
    Report out;
    for (std::size_t i = 0; i < 2; i++)
        out.mouse[i] = std::int16_t(std::uint16_t(std::uint8_t(raw[2 * i]) | std::uint8_t(raw[2 * i + 1]) << 8));
    Array view;
    for (std::size_t i = 0; i < 6; i++) {
        float value;  // every target is little-endian, as in movie::state_from_game
        std::memcpy(&value, raw.data() + 4 + 4 * i, 4);
        view.push_back(double(value));
    }
    out.view = Value(std::move(view));
    return out;
}

void finish(Sticks &sticks, std::vector<std::uint32_t> &words, std::uint16_t keyboard, unsigned turns, bool invert,
            bool free_camera, Away &away) {
    constexpr unsigned RIGHT = 1, LEFT = 2, SIDES = RIGHT | LEFT;
    const auto inverted = [](unsigned c) { return (c & RIGHT ? LEFT : 0u) | (c & LEFT ? RIGHT : 0u); };
    for (std::size_t port = 0; port < sticks.size(); port++) {
        Stick &stick = sticks[port];
        if (port >= words.size() || words[port] == 0xFFFFFFFFu) {
            stick = {};
            away[port].reset();
            continue;
        }
        const unsigned keys = port == 0 ? keyboard : 0u;
        stick.c &= words[port] >> 16;
        if (stick.c == 0 || away[port] != stick.pad) away[port].reset();
        if (away[port]) {
            words[port] &= ~((stick.c & ~keys) << 16);
            stick.c = 0;
        }
        const unsigned own = stick.c & SIDES;
        unsigned others = words[port] >> 16 & SIDES & (~own | keys);
        stick.c &= ~keys;
        if (!(turns >> port & 1)) continue;
        const unsigned across = free_camera ? own & stick.side : 0u;  // the X axis gave it, and the menu did not hold it back
        unsigned stick_sides = own & ~across;
        if (invert) {
            others = inverted(others);
            stick_sides = inverted(stick_sides);
        }
        if (across) stick_sides |= (stick.way > 0) != invert ? LEFT : RIGHT;
        words[port] = (words[port] & ~(SIDES << 16)) | (stick_sides | others) << 16;
        stick.c = (stick.c & ~SIDES) | (stick_sides & ~others);
        if (across && stick.c == 0) away[port] = stick.pad;
    }
}

Value start_value(const Start &start) {
    Array percent(start.percent.begin(), start.percent.end());
    return Value(json::Object{{"revision", REVISION}, {"features", start.features}, {"percent", std::move(percent)}});
}

Start start_of(const Value &value) {
    Start start;
    start.features = int(value.find("features")->as_int());
    for (std::size_t i = 0; i < SPEEDS; i++) start.percent[i] = int(value.find("percent")->as_array()[i].as_int());
    return start;
}

Value entry(const Look &look, bool settings) {
    Array values;
    for (const Stick &stick : look.sticks) {
        values.push_back(stick.x);
        values.push_back(stick.y);
        values.push_back(std::int64_t(stick.c));
    }
    for (int count : look.mouse) values.push_back(count);
    if (settings)
        for (int percent : look.percent) values.push_back(percent);
    else if (std::all_of(values.begin(), values.end(), [](const Value &v) { return v.as_int() == 0; }))
        return Value(nullptr);
    return Value(std::move(values));
}

Look look_of(const Value &entry, const Percent &percent) {
    Look look;
    look.percent = percent;
    if (entry.is_null()) return look;
    const Array &values = entry.as_array();
    for (std::size_t port = 0; port < look.sticks.size(); port++)
        look.sticks[port] = {int(values[3 * port].as_int()), int(values[3 * port + 1].as_int()),
                             unsigned(values[3 * port + 2].as_int())};
    for (std::size_t i = 0; i < 2; i++) look.mouse[i] = int(values[INPUTS - 2 + i].as_int());
    if (values.size() > INPUTS)
        for (std::size_t i = 0; i < SPEEDS; i++) look.percent[i] = int(values[INPUTS + i].as_int());
    return look;
}

void check_start(const Value *value) {
    const auto in = [](const Value *field, std::int64_t low, std::int64_t high) {
        return field && field->is_int() && field->as_int() >= low && field->as_int() <= high;
    };
    if (!value || !value->is_object() || value->as_object().size() != 3 ||
        !in(value->find("revision"), 1, INT64_MAX) || !in(value->find("features"), 1, CAMERA | AIM))
        fail("invalid native movie look");
    const Value *percent = value->find("percent");
    if (!percent || !percent->is_array()) fail("invalid native movie look");
    // The rules that turn the look input into a movement of the game are not the ones of the recording. This comes before
    // the speeds, because before revision 16 there were four of them.
    const std::int64_t revision = value->find("revision")->as_int();
    if (revision != REVISION)
        fail("this recording has revision " + std::to_string(revision) + " of the modern controls, and this version of " +
             "the game replays only revision " + std::to_string(REVISION));
    if (percent->as_array().size() != SPEEDS || !good_percent(percent->as_array(), 0)) fail("invalid native movie look");
}

void check_entry(const Value &entry, const std::array<std::optional<std::int64_t>, PORTS> &buttons) {
    if (entry.is_null()) return;
    bool good = entry.is_array() && (entry.as_array().size() == INPUTS || entry.as_array().size() == INPUTS + SPEEDS);
    if (good) {
        const Array &values = entry.as_array();
        bool any = values.size() > INPUTS;
        const auto in = [&](std::size_t i, std::int64_t limit) {
            if (!values[i].is_int() || values[i].as_int() < -limit || values[i].as_int() > limit) return false;
            any = any || values[i].as_int();
            return true;
        };
        for (std::size_t port = 0; good && port < buttons.size(); port++) {
            // The buttons that the stick made are in the pad word, and a port that does not answer has no stick.
            const std::int64_t word = buttons[port] ? *buttons[port] & 15 : 0, limit = buttons[port] ? STICK : 0;
            good = in(3 * port, limit) && in(3 * port + 1, limit) && in(3 * port + 2, 15) &&
                   values[3 * port + 2].as_int() >= 0 && !(values[3 * port + 2].as_int() & ~word);
        }
        good = good && in(INPUTS - 2, MOUSE) && in(INPUTS - 1, MOUSE);
        good = good && (values.size() == INPUTS || good_percent(values, INPUTS)) && any;
    }
    if (!good) fail("invalid native movie look sample");
}

}  // namespace look
}  // namespace launcher

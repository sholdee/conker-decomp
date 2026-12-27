// See launcher/pad.h. Each function names the Python that it follows.
#include "launcher/pad.h"

#include "launcher/controls.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace launcher {

namespace {

// live_movie.BUTTONS: A, B, Start, the shoulders and the D-pad.
constexpr std::uint16_t BUTTONS[PAD_BUTTONS] = {
    0x8000, 0x4000, 0, 0, 0, 0, 0x1000, 0, 0, 0x0020, 0x0010, 0x0800, 0x0400, 0x0200, 0x0100,
};

// The inner stick() of map_pad: dead zone 4096, then 0 to 80. Python's // on these non-negative values is C's /.
int stick(int axis) {
    const int peak = axis >= 0 ? 32767 : 32768;
    const int magnitude = std::abs(axis) - 4096;
    const int value = (magnitude > 0 ? magnitude : 0) * 80 / (peak - 4096);
    return axis >= 0 ? value : -value;
}

}  // namespace

std::uint16_t n64_button(int sdl_button) {
    return sdl_button >= 0 && sdl_button < PAD_BUTTONS ? BUTTONS[sdl_button] : 0;
}

N64Pad map_pad(std::uint32_t pressed, const std::array<int, PAD_AXES> &axes) {
    N64Pad pad;
    unsigned mask = 0;
    for (int i = 0; i < PAD_BUTTONS; i++)
        if (pressed >> i & 1) mask |= BUTTONS[i];
    if (axes[4] > 16384) mask |= 0x2000;  // left trigger: Z
    // Right stick: C right, C left, C down, C up. The values are ints, so -(-32768) is 32768 as in Python.
    const int c[4][2] = {{axes[2], 1}, {-axes[2], 2}, {axes[3], 4}, {-axes[3], 8}};
    for (const auto &[value, bit] : c)
        if (value > 16384) mask |= bit;
    pad.buttons = static_cast<std::uint16_t>(mask);
    pad.x = stick(axes[0]);
    pad.y = -stick(axes[1]);
    return pad;
}

std::uint32_t live_word(const N64Pad &pad) {
    if (pad.buttons & ~0xff3fu) throw std::invalid_argument("noncanonical N64 buttons");
    return static_cast<std::uint32_t>(pad.buttons) << 16 | (static_cast<unsigned>(pad.x) & 255u) << 8 |
           (static_cast<unsigned>(pad.y) & 255u);
}

std::uint32_t invert_camera_x(std::uint32_t word) {
    if (word == ABSENT_WORD) return word;
    constexpr std::uint32_t right = 0x0001u << 16, left = 0x0002u << 16;
    return (word & ~(right | left)) | (word & right) << 1 | (word & left) >> 1;
}

int xinput_slot(const char *path) {
    static const char prefix[] = "XInput#";
    constexpr std::size_t length = sizeof prefix - 1;
    if (!path || std::strncmp(path, prefix, length) != 0) return -1;
    const char digit = path[length];
    return digit >= '0' && digit <= '3' && !path[length + 1] ? digit - '0' : -1;
}

std::map<int, std::string> Xbox::controllers() {
    std::map<int, std::string> found;
    for (int i = 0, n = api_.count(); i < n; i++)
        if (api_.is_controller(i)) found.emplace(i, api_.name(i));
    return found;
}

std::string Xbox::open(int index) {
    const auto found = controllers();
    if (index == -1 && found.size() == 1) index = found.begin()->first;
    // Several controllers: port 1 takes the one that PadPorts chooses (the first connected).
    if (index == -1 && found.size() > 1 && chooser) index = chooser(found, "");
    if (found.empty())
        throw std::invalid_argument(
            "no SDL game controllers found. Connect the Xbox controller and run controllers again");
    if (!found.count(index))
        throw std::invalid_argument("select an SDL controller index shown by the controllers command");
    handle_ = api_.open(index);
    if (!handle_)
        throw std::invalid_argument("could not open SDL controller " + std::to_string(index) + ": " + api_.error());
    guid_ = api_.guid(index);
    return found.at(index);
}

bool Xbox::reopen(const std::string &preferred, std::string *name) {
    api_.update();  // also finds controllers that SDL has not seen yet
    const auto found = controllers();
    if (found.empty()) return false;
    int index = found.begin()->first;  // min(found)
    for (const auto &entry : found)
        if (api_.guid(entry.first) == preferred) {
            index = entry.first;
            break;
        }
    if (chooser) {
        // With other ports, never a controller of another port. Alone, the same choice as above.
        index = chooser(found, preferred);
        if (index < 0) return false;
    }
    void *handle = api_.open(index);
    if (!handle) return false;
    handle_ = handle;
    guid_ = api_.guid(index);
    if (name) *name = found.at(index);
    return true;
}

look::Stick look_stick(const N64Pad &pad, const std::array<int, PAD_AXES> &axes, const PadMap *map) {
    static const PadMap standard;
    const PadMap &controls = map ? *map : standard;
    int first = 2;
    for (int input = int(N64Input::StickUp); input < N64_INPUTS; input++)
        if (controls.axis_of(input) == 2 || controls.axis_of(input) == 3) first = 0;
    const double x = axes[std::size_t(first)] / 32767.0, y = -axes[std::size_t(first + 1)] / 32767.0;
    const double dead = controls.dead_zone() / 32767.0, length = std::sqrt(x * x + y * y);
    look::Stick stick;
    if (length > dead) {
        const double scale = std::min((length - dead) / (1 - dead), 1.0) * look::STICK / length;
        stick.x = int(std::lround(x * scale));
        stick.y = int(std::lround(y * scale));
    }
    stick.c = pad.buttons & 15u & (controls.axis_bits(first) | controls.axis_bits(first + 1));
    stick.side = pad.buttons & 3u & controls.axis_bits(first);
    if (stick.side) stick.way = x > 0 ? 1 : -1;
    return stick;
}

N64Pad read_pad(PadApi &api, void *handle, const PadMap *map) {
    std::uint32_t pressed = 0;
    for (int i = 0; i < PAD_BUTTONS; i++)
        if ((map ? map->buttons_read() >> i & 1 : BUTTONS[i] != 0) && api.button(handle, i)) pressed |= 1u << i;
    std::array<int, PAD_AXES> axes{};
    for (int i = 0; i < PAD_AXES; i++) axes[i] = api.axis(handle, i);
    N64Pad pad = map ? map->map(pressed, axes) : map_pad(pressed, axes);
    pad.look = look_stick(pad, axes, map);
    pad.look.pad = api.handle_instance(handle);
    return pad;
}

N64Pad Xbox::sample() {
    api_.update();
    if (!api_.attached(handle_)) throw ControllerDisconnected("the selected controller disconnected");
    return read_pad(api_, handle_, map);
}

void Xbox::close() {
    if (handle_) {
        api_.close(handle_);
        handle_ = nullptr;
    }
}

ReconnectingPad::ReconnectingPad(Xbox &xbox, std::function<void(const std::string &)> report)
    : xbox_(xbox), report_(std::move(report)), guid_(xbox.guid()) {}

bool ReconnectingPad::reattach() {
    std::string name;
    if (!xbox_.reopen(guid_, &name)) return false;
    absent = false;
    guid_ = xbox_.guid();
    report_("Controller 1 attached: " + name);
    return true;
}

void ReconnectingPad::lost() {
    xbox_.close();
    absent = true;
    // Alone, the words of Python play's ReconnectingPad (oracle/live_movie.py), which sdl_pad_compare checks.
    report_(others && others()
                ? "Controller 1 disconnected. The game reads no controller in port 1 until one attaches again."
                : "Controller 1 disconnected. The game reads no controller until one attaches again.");
}

std::uint32_t ReconnectingPad::word() {
    look = {};
    if (absent && !reattach()) return ABSENT_WORD;
    try {
        const N64Pad pad = xbox_.sample();
        look = pad.look;
        return live_word(pad);
    } catch (const ControllerDisconnected &) {
        lost();
        return ABSENT_WORD;
    }
}

void ReconnectingPad::poll() {
    if (absent) {
        reattach();  // Xbox::reopen updates SDL: an absent port 1 has no other update in the pause
        return;
    }
    if (!xbox_.api().attached(xbox_.handle())) lost();
}

PadPorts::PadPorts(Xbox &port1, std::function<void(const std::string &)> report)
    : port1_(port1), report_(std::move(report)) {
    // The XInput controllers of the start: the lowest slot takes the lowest of their instance numbers, and so on. So
    // they change places with each other only.
    PadApi &api = port1_.api();
    std::vector<std::pair<int, int>> slots;  // (slot, instance)
    std::vector<int> places;
    for (int index = 0, n = api.count(); index < n; index++) {
        if (!api.is_controller(index) || api.slot(index) < 0) continue;
        slots.emplace_back(api.slot(index), api.instance(index));
        places.push_back(api.instance(index));
    }
    std::sort(slots.begin(), slots.end());
    std::sort(places.begin(), places.end());
    for (std::size_t i = 0; i < slots.size(); i++) places_[slots[i].second] = places[i];
    port1_.chooser = [this](const std::map<int, std::string> &found, const std::string &preferred) {
        // Port 1 reads first in a frame: a controller of port 2 to 4 that went and came back since the last read
        // must see its port empty here, or port 1 would take it.
        remember_port1();
        drop_detached();
        const auto free = unassigned();
        // The controller that port 1 had, if it is back.
        for (const auto &[order, index] : free)
            if (!preferred.empty() && found.count(index) && port1_.api().guid(index) == preferred) return index;
        unsigned empty = 1;
        for (int port = 1; port < PORTS; port++)
            if (!slots_[std::size_t(port)].handle) empty |= 1u << port;
        for (const auto &[order, index] : free)
            if (found.count(index) && choose(port1_.api().guid(index), empty) == 0) return index;
        return -1;
    };
}

PadPorts::~PadPorts() {
    port1_.chooser = nullptr;
    close();
}

int PadPorts::choose(const std::string &guid, unsigned empty) const {
    auto last = [this](int port) -> const std::string & {
        return port ? slots_[std::size_t(port)].last_guid : port1_.guid();
    };
    // The port that the same model left. Else, with no controller on any port, port 1 (a replaced
    // controller). Else a port that never had a controller, else the first empty port.
    for (int port = 0; port < PORTS; port++)
        if (empty >> port & 1 && !last(port).empty() && last(port) == guid) return port;
    if (empty == (1u << PORTS) - 1) return 0;
    for (int port = 0; port < PORTS; port++)
        if (empty >> port & 1 && last(port).empty()) return port;
    for (int port = 0; port < PORTS; port++)
        if (empty >> port & 1) return port;
    return -1;
}

void PadPorts::remember_port1() {
    slots_[0].handle = port1_.handle();
    slots_[0].instance = port1_.handle() ? port1_.api().handle_instance(port1_.handle()) : -1;
}

std::vector<std::pair<int, int>> PadPorts::unassigned() {
    PadApi &api = port1_.api();
    std::vector<std::pair<int, int>> found;
    for (int index = 0, n = api.count(); index < n; index++) {
        if (!api.is_controller(index)) continue;
        const int instance = api.instance(index);
        bool open = false;
        for (const Slot &slot : slots_) open = open || (slot.handle && slot.instance == instance);
        const auto place = places_.find(instance);
        if (!open) found.emplace_back(place == places_.end() ? instance : place->second, index);
    }
    std::sort(found.begin(), found.end());
    return found;
}

void PadPorts::place(int index, int port) {
    PadApi &api = port1_.api();
    void *handle = api.open(index);
    if (!handle) return;  // it went away between the count and the open: a later read tries again
    Slot &slot = slots_[std::size_t(port)];
    slot.handle = handle;
    slot.instance = api.instance(index);
    slot.guid = slot.last_guid = api.guid(index);
    report_("Controller " + std::to_string(port + 1) + " attached: " + api.name(index));
}

void PadPorts::drop_detached() {
    PadApi &api = port1_.api();
    for (int port = 1; port < PORTS; port++) {
        Slot &slot = slots_[std::size_t(port)];
        if (slot.handle && !api.attached(slot.handle)) {
            api.close(slot.handle);
            slot.handle = nullptr;
            slot.instance = -1;
            report_("Controller " + std::to_string(port + 1) + " disconnected. The game reads no controller in port " +
                    std::to_string(port + 1) + " until one attaches again.");
        }
    }
}

void PadPorts::open_others() {
    remember_port1();
    drop_detached();
    for (const auto &[order, index] : unassigned()) {
        unsigned empty = 0;
        for (int port = 1; port < PORTS; port++)
            if (!slots_[std::size_t(port)].handle) empty |= 1u << port;
        const int port = choose(port1_.api().guid(index), empty);
        if (port < 0) break;
        place(index, port);
    }
}

std::array<std::optional<N64Pad>, PadPorts::PORTS - 1> PadPorts::read() {
    PadApi &api = port1_.api();
    remember_port1();
    drop_detached();
    for (const auto &[order, index] : unassigned()) {
        // An empty port 1 takes its controller at its own next read (ReconnectingPad).
        unsigned empty = port1_.handle() ? 0 : 1;
        for (int port = 1; port < PORTS; port++)
            if (!slots_[std::size_t(port)].handle) empty |= 1u << port;
        const int port = choose(api.guid(index), empty);
        if (port > 0) place(index, port);
    }
    std::array<std::optional<N64Pad>, PORTS - 1> pads;
    for (int port = 1; port < PORTS; port++)
        if (void *handle = slots_[std::size_t(port)].handle) pads[std::size_t(port - 1)] = read_pad(api, handle, maps[std::size_t(port)]);
    return pads;
}

void *PadPorts::handle(int port) const {
    if (port == 0) return port1_.handle();
    return port > 0 && port < PORTS ? slots_[std::size_t(port)].handle : nullptr;
}

unsigned PadPorts::mask() const {
    unsigned bits = port1_.handle() ? 1 : 0;
    for (int port = 1; port < PORTS; port++)
        if (slots_[std::size_t(port)].handle) bits |= 1u << port;
    return bits;
}

unsigned PadPorts::rumble_mask() const {
    unsigned bits = 0;
    for (int port = 0; port < PORTS; port++)
        if (void *h = handle(port); h && port1_.api().can_rumble(h)) bits |= 1u << port;
    return bits;
}

void *Motors::handle(int port) const { return ports_ ? ports_->handle(port) : port == 0 ? port1_.handle() : nullptr; }

void Motors::apply(std::uint8_t motors) {
    for (int port = 0; port < PadPorts::PORTS; port++) {
        if (!(paks_ >> port & 1)) continue;
        const bool on = motors >> port & 1, was = running_ >> port & 1;
        void *h = handle(port);
        if (h && on) {
            api_.rumble(h, STRENGTH, STRENGTH, LEASE_MS);
        } else if (h && was) {
            api_.rumble(h, 0, 0, 0);
        }
    }
    running_ = std::uint8_t(motors & paks_);
}

void Motors::stop() {
    for (int port = 0; port < PadPorts::PORTS; port++) {
        void *h = handle(port);
        if ((running_ >> port & 1) && h) api_.rumble(h, 0, 0, 0);
    }
    running_ = 0;
}

void PadPorts::close() {
    for (int port = 1; port < PORTS; port++) {
        Slot &slot = slots_[std::size_t(port)];
        if (slot.handle) port1_.api().close(slot.handle);
        slot.handle = nullptr;
        slot.instance = -1;
    }
}

void HeldButtons::resume(std::uint16_t buttons) {
    held_ = buttons;
    watching_ = held_ != 0;
}

void HeldButtons::button_up(int sdl_button) {
    held_ &= static_cast<std::uint16_t>(~(map ? map->button_bits(sdl_button) : n64_button(sdl_button)));
}

void HeldButtons::axis_motion(int axis, int value) {
    if (map) {
        const unsigned mask = map->axis_bits(axis);
        if (!mask || axis < 0 || axis >= PAD_AXES) return;
        std::array<int, PAD_AXES> axes{};
        axes[std::size_t(axis)] = value;
        held_ &= static_cast<std::uint16_t>(~mask | map->map(0, axes).buttons);
        return;
    }
    if (axis < 2 || axis > 4) return;
    std::array<int, PAD_AXES> axes{};
    axes[axis] = value;
    const unsigned mask = axis == 2 ? 0x03 : axis == 3 ? 0x0c : 0x2000;  // C horizontal, C vertical, Z
    held_ &= static_cast<std::uint16_t>(~mask | map_pad(0, axes).buttons);
}

std::uint32_t HeldButtons::free_word(std::uint32_t word) {
    held_ &= word != ABSENT_WORD ? static_cast<std::uint16_t>(word >> 16) : 0;
    if (!held_) watching_ = false;
    return word & ~(static_cast<std::uint32_t>(held_) << 16);
}

}  // namespace launcher

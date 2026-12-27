// The controller through real SDL: a script drives SDL's virtual game controller, and the native Xbox and
// ReconnectingPad read it. Each answer is one line, as tests/sdl_pad_compare.py prints for Python's Xbox and
// ReconnectingPad with a shared SDL. "expect TEXT" checks the line before it. The format is in virtual.txt.
//
//     sdl_pad_test SCRIPT            run, print the answers, fail at a wrong expect line
#include "launcher/sdl_pad.h"

#include <SDL.h>

#include <cstdio>
#include <fstream>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace launcher;

int main(int argc, char **argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: sdl_pad_test SCRIPT\n");
        return 2;
    }
    std::ifstream script(argv[1]);
    if (!script) {
        std::fprintf(stderr, "sdl_pad_test: cannot read %s\n", argv[1]);
        return 2;
    }
    set_controller_hints();
    try {
        start_controllers();
    } catch (const std::exception &error) {
        std::fprintf(stderr, "sdl_pad_test: %s\n", error.what());
        return 1;
    }
    SdlPadApi api;
    Xbox xbox(api);
    std::unique_ptr<ReconnectingPad> pad;
    // The virtual controllers in the order of their attach lines, and the one that the next lines set ("pad K").
    std::vector<SDL_Joystick *> virtual_pads;
    std::vector<int> virtual_instances;
    std::size_t current = 0;
    SDL_Joystick *virtual_pad = nullptr;
    std::unique_ptr<PadPorts> ports;
    std::string last;
    int failures = 0;
    auto say = [&last](const std::string &line) {
        last = line;
        std::printf("%s\n", line.c_str());
        std::fflush(stdout);
    };
    auto report = [&say](const std::string &message) { say("report " + message); };
    std::string line;
    int number = 0;
    while (std::getline(script, line)) {
        number++;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("expect ", 0) == 0) {
            if (last != line.substr(7)) {
                std::fprintf(stderr, "FAIL line %d: got \"%s\", want \"%s\"\n", number, last.c_str(),
                             line.substr(7).c_str());
                failures++;
            }
            continue;
        }
        line = line.substr(0, line.find('#'));
        std::istringstream in(line);
        std::string op;
        if (!(in >> op)) continue;
        if (op == "attach") {
            // As tools/play's VirtualPad: a game controller with 6 axes, 15 buttons and 1 hat. "attach PRODUCT" gives it
            // a USB vendor id and that product id, so that controllers of different products have different GUIDs (SDL
            // builds a virtual joystick's GUID from its name alone when the vendor id is 0).
            int product = 0;
            in >> product;
            int index;
            if (product > 0) {
                SDL_VirtualJoystickDesc desc{};
                desc.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
                desc.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
                desc.naxes = 6;
                desc.nbuttons = 15;
                desc.nhats = 1;
                desc.vendor_id = 0x1209;  // pid.codes, the vendor id of open hardware
                desc.product_id = static_cast<Uint16>(product);
                index = SDL_JoystickAttachVirtualEx(&desc);
            } else {
                index = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER, 6, 15, 1);
            }
            virtual_pad = index >= 0 ? SDL_JoystickOpen(index) : nullptr;
            virtual_pads.push_back(virtual_pad);
            virtual_instances.push_back(index >= 0 ? SDL_JoystickGetDeviceInstanceID(index) : -1);
            current = virtual_pads.size() - 1;
            say(virtual_pad ? "attached" : std::string("attach failed ") + SDL_GetError());
        } else if (op == "detach") {
            SDL_JoystickClose(virtual_pad);
            virtual_pad = virtual_pads[current] = nullptr;
            // The device index of the virtual joystick changes when an earlier one goes: find it by its instance.
            int index = -1;
            for (int i = 0; i < SDL_NumJoysticks(); i++)
                if (SDL_JoystickGetDeviceInstanceID(i) == virtual_instances[current]) index = i;
            say(SDL_JoystickDetachVirtual(index) == 0 ? "detached" : "detach failed");
        } else if (op == "pad") {
            // The virtual controller K (0: the first attach line) takes the next button, axis and detach lines.
            in >> current;
            virtual_pad = current < virtual_pads.size() ? virtual_pads[current] : nullptr;
        } else if (op == "ports") {
            // PadPorts (ports 2 to 4): "ports start" makes it and opens port 1 and the others as play does at the
            // start; "ports read" prints port 1's sample and each other port's pad; "ports mask".
            std::string what;
            in >> what;
            if (what == "start") {
                ports = std::make_unique<PadPorts>(xbox, report);
                try {
                    say("open " + xbox.open(-1));
                } catch (const std::invalid_argument &error) {
                    say(std::string("error ") + error.what());
                }
                ports->open_others();
            } else if (what == "read") {
                std::string text = "ports";
                char word[32];
                if (pad) {
                    std::snprintf(word, sizeof word, " %08x", pad->word());
                    text += word;
                } else {
                    try {
                        const N64Pad sample = xbox.sample();
                        std::snprintf(word, sizeof word, " %04x,%d,%d", sample.buttons, sample.x, sample.y);
                        text += word;
                    } catch (const ControllerDisconnected &) {
                        text += " -";
                    }
                }
                for (const auto &other : ports->read()) {
                    if (!other) {
                        text += " -";
                        continue;
                    }
                    std::snprintf(word, sizeof word, " %04x,%d,%d", other->buttons, other->x, other->y);
                    text += word;
                }
                say(text);
            } else if (what == "mask") {
                say("mask " + std::to_string(ports->mask()));
            }
        } else if (op == "button" || op == "axis") {
            int index, value;
            in >> index >> value;
            const int status = op == "button"
                                   ? SDL_JoystickSetVirtualButton(virtual_pad, index, static_cast<Uint8>(value))
                                   : SDL_JoystickSetVirtualAxis(virtual_pad, index, static_cast<Sint16>(value));
            if (status != 0) say(op + " failed");
        } else if (op == "update") {
            SDL_JoystickUpdate();
        } else if (op == "controllers") {
            std::string text = "controllers";
            for (const auto &[index, name] : xbox.controllers()) text += " " + std::to_string(index) + "=" + name;
            say(text);
        } else if (op == "open") {
            int index;
            in >> index;
            try {
                say("open " + xbox.open(index));
            } catch (const std::invalid_argument &error) {
                say(std::string("error ") + error.what());
            }
        } else if (op == "sample") {
            try {
                const N64Pad sample = xbox.sample();
                char text[64];
                std::snprintf(text, sizeof text, "sample %04x %d %d", sample.buttons, sample.x, sample.y);
                say(text);
            } catch (const ControllerDisconnected &error) {
                say(std::string("disconnected ") + error.what());
            }
        } else if (op == "free") {
            std::string state;
            in >> state;
            pad = std::make_unique<ReconnectingPad>(xbox, report);
            pad->absent = state == "absent";
        } else if (op == "word") {
            char text[64];
            const std::uint32_t word = pad->word();
            std::snprintf(text, sizeof text, "word %08x absent %d", word, pad->absent ? 1 : 0);
            say(text);
        } else if (op == "guids") {
            // How many different GUIDs the attached controllers have.
            std::set<std::string> guids;
            for (const auto &entry : xbox.controllers()) guids.insert(api.guid(entry.first));
            say("guids " + std::to_string(guids.size()));
        } else if (op == "removed") {
            say(controller_removed() ? "removed 1" : "removed 0");
        } else {
            std::fprintf(stderr, "sdl_pad_test: unknown line %d\n", number);
            return 2;
        }
    }
    ports.reset();
    xbox.close();
    for (SDL_Joystick *joystick : virtual_pads)
        if (joystick) SDL_JoystickClose(joystick);
    SDL_Quit();
    if (failures) return 1;
    std::fprintf(stderr, "sdl_pad_test: all expect lines hold\n");
    return 0;
}

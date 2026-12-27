// The native half of the controller test: run cases.txt through port/launcher/input and print one line for each
// answer, as pad_reference.py prints Python's. With a second argument, compare the output with that file (Python's
// answers, written at build time) and fail at the first difference.
//
//     pad_trace CASES [EXPECTED]
#include "launcher/pad.h"
#include "launcher/sha.h"

#include <array>
#include <cstdarg>
#include <cstdio>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace {

using namespace launcher;

const int EDGES[] = {-32768, -32767, -28673, -16385, -16384, -16383, -4097, -4096, -4095, -4094, -1, 0,
                     1,      4095,   4096,   4097,   4098,   16383,  16384,  16385, 28672, 32766, 32767};

std::string format(const char *pattern, ...) __attribute__((format(printf, 1, 2)));
std::string format(const char *pattern, ...) {
    char text[512];
    va_list args;
    va_start(args, pattern);
    std::vsnprintf(text, sizeof text, pattern, args);
    va_end(args);
    return text;
}

void add_word(Sha256 &digest, std::uint32_t word) {
    const std::uint8_t bytes[4] = {static_cast<std::uint8_t>(word), static_cast<std::uint8_t>(word >> 8),
                                   static_cast<std::uint8_t>(word >> 16), static_cast<std::uint8_t>(word >> 24)};
    digest.update(bytes, 4);
}

struct Device {
    std::string name, guid;
    bool controller = true, fail_open = false, present = true;
    std::uint32_t pressed = 0;
    std::array<int, PAD_AXES> axes{};
};

struct Handle {
    std::shared_ptr<Device> device;
    bool open = true;
};

// FakeSDL of pad_reference.py.
class FakePadApi final : public PadApi {
public:
    std::vector<std::shared_ptr<Device>> devices;
    std::vector<std::unique_ptr<Handle>> handles;
    std::string last_error = "no error";

    void update() override {}
    int count() override { return static_cast<int>(devices.size()); }
    bool is_controller(int i) override { return devices[i]->controller; }
    std::string name(int i) override { return devices[i]->name; }
    std::string guid(int i) override { return devices[i]->guid; }
    void *open(int i) override {
        if (devices[i]->fail_open) {
            devices[i]->fail_open = false;
            last_error = "scripted open failure";
            return nullptr;
        }
        handles.push_back(std::make_unique<Handle>(Handle{devices[i]}));
        return handles.back().get();
    }
    bool attached(void *handle) override {
        auto *h = static_cast<Handle *>(handle);
        return h && h->open && h->device->present;
    }
    bool button(void *handle, int button) override {
        return static_cast<Handle *>(handle)->device->pressed >> button & 1;
    }
    int axis(void *handle, int axis) override { return static_cast<Handle *>(handle)->device->axes[axis]; }
    void close(void *handle) override { static_cast<Handle *>(handle)->open = false; }
    std::string error() override { return last_error; }
};

std::string word_text(const N64Pad &pad) {
    try {
        return format("%08x", live_word(pad));
    } catch (const std::invalid_argument &error) {
        return std::string("error ") + error.what();
    }
}

std::array<int, PAD_AXES> read_axes(std::istringstream &in) {
    std::array<int, PAD_AXES> axes{};
    for (int &axis : axes) in >> axis;
    return axes;
}

std::string held_text(const HeldButtons &held) {
    return format("held %04x watching %d", held.held(), held.watching() ? 1 : 0);
}

std::vector<std::string> run(std::istream &cases) {
    std::vector<std::string> out;
    FakePadApi api;
    Xbox xbox(api);
    std::unique_ptr<ReconnectingPad> pad;
    HeldButtons held;
    auto report = [&out](const std::string &message) { out.push_back("report " + message); };
    std::string line;
    while (std::getline(cases, line)) {
        line = line.substr(0, line.find('#'));
        std::istringstream in(line);
        std::string op;
        if (!(in >> op)) continue;
        if (op == "map") {
            std::string pressed;
            in >> pressed;
            const N64Pad result = map_pad(std::stoul(pressed, nullptr, 16), read_axes(in));
            out.push_back(format("map %04x %d %d ", result.buttons, result.x, result.y) + word_text(result));
        } else if (op == "sweep") {
            int axis;
            in >> axis;
            Sha256 digest;
            for (int value = -32768; value < 32768; value++) {
                std::array<int, PAD_AXES> axes{};
                axes[axis] = value;
                add_word(digest, live_word(map_pad(0, axes)));
            }
            out.push_back(format("sweep %d ", axis) + digest.hexdigest());
        } else if (op == "grid") {
            int a, b;
            in >> a >> b;
            Sha256 digest;
            for (int x : EDGES)
                for (int y : EDGES) {
                    std::array<int, PAD_AXES> axes{};
                    axes[a] = x;
                    axes[b] = y;
                    add_word(digest, live_word(map_pad(0x7fff, axes)));
                }
            out.push_back(format("grid %d %d ", a, b) + digest.hexdigest());
        } else if (op == "buttons") {
            Sha256 digest;
            for (std::uint32_t bits = 0; bits < 1u << 15; bits++) add_word(digest, live_word(map_pad(bits, {})));
            out.push_back("buttons " + digest.hexdigest());
        } else if (op == "plug" || op == "plugjoy") {
            auto device = std::make_shared<Device>();
            in >> device->name >> device->guid;
            device->controller = op == "plug";
            api.devices.push_back(device);
        } else if (op == "unplug") {
            int index;
            in >> index;
            api.devices[index]->present = false;
            api.devices.erase(api.devices.begin() + index);
        } else if (op == "set") {
            int index;
            std::string pressed;
            in >> index >> pressed;
            api.devices[index]->pressed = std::stoul(pressed, nullptr, 16);
            api.devices[index]->axes = read_axes(in);
        } else if (op == "failopen") {
            int index;
            in >> index;
            api.devices[index]->fail_open = true;
        } else if (op == "controllers") {
            std::string text = "controllers ";
            bool first = true;
            for (const auto &[index, name] : xbox.controllers()) {
                text += (first ? "" : " ") + std::to_string(index) + "=" + name;
                first = false;
            }
            out.push_back(text);
        } else if (op == "open") {
            int index;
            in >> index;
            try {
                const std::string name = xbox.open(index);
                out.push_back("open " + name + " guid " + xbox.guid());
            } catch (const std::invalid_argument &error) {
                out.push_back(std::string("error ") + error.what());
            }
        } else if (op == "sample") {
            try {
                const N64Pad sample = xbox.sample();
                out.push_back(format("sample %04x %d %d", sample.buttons, sample.x, sample.y));
            } catch (const ControllerDisconnected &error) {
                out.push_back(std::string("disconnected ") + error.what());
            }
        } else if (op == "close") {
            xbox.close();
        } else if (op == "free") {
            std::string state;
            in >> state;
            pad = std::make_unique<ReconnectingPad>(xbox, report);
            pad->absent = state == "absent";
        } else if (op == "word") {
            const std::uint32_t word = pad->word();
            out.push_back(format("word %08x absent %d", word, pad->absent ? 1 : 0));
        } else if (op == "resume") {
            held.clear();
            held.resume(xbox.sample().buttons);
            out.push_back(held_text(held));
        } else if (op == "up") {
            int device, button;
            in >> device >> button;
            if (device == 0) held.button_up(button);
            out.push_back(held_text(held));
        } else if (op == "axis") {
            int device, axis, value;
            in >> device >> axis >> value;
            if (device == 0) held.axis_motion(axis, value);
            out.push_back(held_text(held));
        } else if (op == "freeword") {
            std::string word;
            in >> word;
            const std::uint32_t result = held.free_word(static_cast<std::uint32_t>(std::stoul(word, nullptr, 16)));
            out.push_back(format("freeword %08x ", result) + held_text(held));
        } else if (op == "invert") {
            std::string word;
            in >> word;
            out.push_back(format("invert %08x", invert_camera_x(static_cast<std::uint32_t>(std::stoul(word, nullptr, 16)))));
        } else if (op == "freeinvert") {
            std::string word;
            in >> word;
            const std::uint32_t result =
                invert_camera_x(held.free_word(static_cast<std::uint32_t>(std::stoul(word, nullptr, 16))));
            out.push_back(format("freeinvert %08x ", result) + held_text(held));
        } else {
            out.push_back("unknown case " + op);
        }
    }
    return out;
}

}  // namespace

int main(int argc, char **argv) {
    if (argc < 2 || argc > 3) {
        std::fprintf(stderr, "usage: pad_trace CASES [EXPECTED]\n");
        return 2;
    }
    std::ifstream cases(argv[1]);
    if (!cases) {
        std::fprintf(stderr, "pad_trace: cannot read %s\n", argv[1]);
        return 2;
    }
    const std::vector<std::string> out = run(cases);
    if (argc == 2) {
        for (const auto &line : out) std::printf("%s\n", line.c_str());
        return 0;
    }
    std::ifstream expected(argv[2]);
    if (!expected) {
        std::fprintf(stderr, "pad_trace: cannot read %s\n", argv[2]);
        return 2;
    }
    std::string want;
    std::size_t n = 0;
    while (std::getline(expected, want)) {
        if (!want.empty() && want.back() == '\r') want.pop_back();
        if (n >= out.size() || out[n] != want) {
            std::fprintf(stderr, "FAIL line %zu: native \"%s\", Python \"%s\"\n", n + 1,
                         n < out.size() ? out[n].c_str() : "(end)", want.c_str());
            return 1;
        }
        n++;
    }
    if (n != out.size()) {
        std::fprintf(stderr, "FAIL: native has %zu lines, Python %zu\n", out.size(), n);
        return 1;
    }
    std::printf("pad_trace: %zu lines equal to Python's\n", n);
    return 0;
}

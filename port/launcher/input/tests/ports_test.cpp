// The order in which PadPorts places controllers (launcher/pad.h), with a stand-in for SDL: it numbers the XInput
// controllers of the start from slot 3 down to slot 0 and puts each new device at index 0, as SDL 2.32.10 does on
// Windows (SDL_XINPUT_JoystickDetect, WINDOWS_AddJoystickDevice).
#include "launcher/pad.h"

#include <algorithm>
#include <cstdio>
#include <deque>
#include <string>
#include <vector>

using namespace launcher;

namespace {

int failures = 0;

void expect(const std::string &what, const std::string &got, const std::string &want) {
    if (got == want) return;
    std::fprintf(stderr, "FAIL %s: got \"%s\", want \"%s\"\n", what.c_str(), got.c_str(), want.c_str());
    failures++;
}

struct Device {
    std::string name;
    int slot;
    int instance = -1;
    bool attached = true;
};

class FakeSdl final : public PadApi {
public:
    // XInput controllers that are there when SDL starts, in any order of slots.
    void start(std::vector<int> slots) {
        std::sort(slots.rbegin(), slots.rend());
        for (int slot : slots) attach("slot " + std::to_string(slot), slot);
    }
    void attach(const std::string &name, int slot) {
        all_.push_back({name, slot, next_++, true});
        list_.push_front(&all_.back());
    }
    void detach(const std::string &name) {
        for (auto at = list_.begin(); at != list_.end(); ++at)
            if ((*at)->name == name) {
                (*at)->attached = false;
                list_.erase(at);
                return;
            }
    }
    void update() override {}
    int count() override { return int(list_.size()); }
    bool is_controller(int) override { return true; }
    std::string name(int i) override { return list_[std::size_t(i)]->name; }
    std::string guid(int i) override { return list_[std::size_t(i)]->slot < 0 ? list_[std::size_t(i)]->name : "xinput"; }
    void *open(int i) override { return list_[std::size_t(i)]; }
    bool attached(void *handle) override { return static_cast<Device *>(handle)->attached; }
    bool button(void *, int) override { return false; }
    int axis(void *, int) override { return 0; }
    void close(void *) override {}
    std::string error() override { return ""; }
    int instance(int i) override { return list_[std::size_t(i)]->instance; }
    int handle_instance(void *handle) override { return static_cast<Device *>(handle)->instance; }
    int slot(int i) override { return list_[std::size_t(i)]->slot; }

private:
    std::deque<Device> all_;  // a deque keeps the addresses
    std::deque<Device *> list_;
    int next_ = 0;
};

// Play's start and its reads (Launcher::launch and port_words).
struct Play {
    FakeSdl &sdl;
    Xbox xbox{sdl};
    PadPorts ports{xbox, [](const std::string &) {}};
    ReconnectingPad port1{xbox, [](const std::string &) {}};
    explicit Play(FakeSdl &api) : sdl(api) {
        if (!xbox.controllers().empty()) xbox.open(-1);
        port1.absent = !xbox.handle();
        if (xbox.handle()) ports.open_others();
    }
    void read() {
        port1.word();
        ports.read();
    }
    std::string text() {
        std::string out;
        for (int port = 0; port < PadPorts::PORTS; port++) {
            void *handle = ports.handle(port);
            out += (port ? ", " : "") + (handle ? static_cast<Device *>(handle)->name : std::string("-"));
        }
        return out;
    }
};

}  // namespace

int main() {
    for (const auto &[path, slot] : std::vector<std::pair<const char *, int>>{
             {"XInput#0", 0}, {"XInput#3", 3}, {"XInput#4", -1}, {"XInput#", -1}, {"XInput#12", -1}, {"/dev/input/event3", -1},
             {"", -1}, {nullptr, -1}})
        expect(std::string("the slot of path ") + (path ? path : "none"), std::to_string(xinput_slot(path)),
               std::to_string(slot));
    {
        FakeSdl sdl;
        sdl.start({0, 1});
        Play play(sdl);
        expect("two at the start", play.text(), "slot 0, slot 1, -, -");
        play.read();
        expect("two at the start, after a read", play.text(), "slot 0, slot 1, -, -");
    }
    {
        FakeSdl sdl;
        sdl.start({0, 1, 2, 3});
        Play play(sdl);
        expect("four at the start", play.text(), "slot 0, slot 1, slot 2, slot 3");
    }
    {
        // Later controllers keep the order of connection, also in a lower slot than one of the start.
        FakeSdl sdl;
        sdl.start({1, 2});
        Play play(sdl);
        expect("slots 1 and 2 at the start", play.text(), "slot 1, slot 2, -, -");
        sdl.attach("later slot 3", 3);
        sdl.attach("later slot 0", 0);
        play.read();
        expect("two later, slot 3 before slot 0", play.text(), "slot 1, slot 2, later slot 3, later slot 0");
    }
    {
        // The same model comes back to the port that it left.
        FakeSdl sdl;
        sdl.start({0, 1, 2});
        Play play(sdl);
        sdl.detach("slot 1");
        play.read();
        expect("slot 1 left", play.text(), "slot 0, -, slot 2, -");
        sdl.attach("again", 1);
        play.read();
        expect("slot 1 came back", play.text(), "slot 0, again, slot 2, -");
        sdl.detach("slot 0");
        play.read();
        expect("slot 0 left", play.text(), "-, again, slot 2, -");
        sdl.attach("first again", 0);
        play.read();
        expect("slot 0 came back", play.text(), "first again, again, slot 2, -");
    }
    {
        // No controller at the start: each one that connects goes by its instance number.
        FakeSdl sdl;
        Play play(sdl);
        sdl.attach("slot 1", 1);
        sdl.attach("slot 0", 0);
        play.read();
        expect("none at the start", play.text(), "slot 1, slot 0, -, -");
    }
    {
        // Linux and the Mac: no slots, so the instance numbers.
        FakeSdl sdl;
        sdl.attach("A", -1);
        sdl.attach("B", -1);
        sdl.attach("C", -1);
        Play play(sdl);
        expect("no slots", play.text(), "A, B, C, -");
    }
    {
        // A device of another driver keeps its place among the XInput ones, which change places with each other only.
        FakeSdl sdl;
        sdl.attach("slot 1", 1);
        sdl.attach("other", -1);
        sdl.attach("slot 0", 0);
        Play play(sdl);
        expect("another driver between", play.text(), "slot 0, other, slot 1, -");
    }
    if (failures) return 1;
    std::printf("ports_test: the order of controllers is correct\n");
    return 0;
}

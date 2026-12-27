// The native launcher's program. Its roles:
//
//     sloprano64 [OPTIONS]               the start role (launcher/start.h): what port/package/start.py does. The
//                                        package's start program and a player start it so. It finds the ROM, writes
//                                        the start log and runs the play role.
//     sloprano64 --play-role [OPTIONS]   the play role (launcher/play.h): what port/tools/play does in a package
//     sloprano64 --audio-helper          the sound helper that the play role starts (live_audio.py in Python play)
//
// Only the first word chooses a role, and the two markers are for the program itself and its tests.
//
// With LAUNCHER_SDL the controller and the sound use the static SDL 2 (port/launcher/sdl/build.sh). Without it, as in
// port/ci.sh's launcher step, the program has no controller and no sound: the tests then script the controller with
// SLOPRANO64_TEST and play without sound. Its sound helper runs only muted (Sound off).
#include "launcher/audio.h"
#include "launcher/movie.h"
#include "launcher/play.h"
#include "launcher/play_script.h"
#include "launcher/session_signals.h"
#include "launcher/start.h"

#ifdef LAUNCHER_SDL
#include "launcher/sdl_audio.h"
#include "launcher/sdl_pad.h"

#include <SDL.h>
#endif

#include <clocale>
#include <csignal>
#include <cstdio>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#else
#include <climits>
#include <unistd.h>
#endif

namespace {

namespace play = launcher::play;
namespace start = launcher::start;
namespace fs = std::filesystem;

constexpr const char *PLAY_ROLE = "--play-role";

// The message file of the test script: each text, then "\n\f\n" (tests/compare_play.py and wine_test.py read it).
bool writeMessage(const fs::path &file, const std::string &text) {
    std::ofstream out(file, std::ios::binary | std::ios::app);
    out << text << "\n\f\n";
    out.flush();
    return bool(out);
}

// The test script's controller, or none.
// The test script's controller, or none, and the file of its message texts. Python's copy of oschannel.show_message
// in the tests writes the same file (tests/compare_play.py). No window opens.
class ScriptPlatform final : public play::Platform {
public:
    explicit ScriptPlatform(play::TestScript script)
        : messages_(script.messages), interrupt_(script.interruptAtMessage), monitor_(script.monitor),
          api_(std::move(script)) {}
    launcher::PadApi &pads() override { return api_; }
    void startControllers() override {}
    bool controllerRemoved() override { return api_.removed(); }
    void flushMotion() override {}
    void watchReleases(std::vector<std::pair<int, launcher::HeldButtons *>>) override {}  // the script sends no events
    void stopWatching() override {}
    bool showMessage(const std::string &text) override {
        if (!messages_) return false;
        const bool written = writeMessage(*messages_, text);
#ifndef _WIN32
        // The script's interrupt-at-message: a Ctrl+C while the window is open (as tests/test_sdl.py does for Python).
        if (interrupt_) std::raise(SIGINT);
#else
        (void)interrupt_;  // Linux only: the tests send Ctrl+C on Linux only
#endif
        return written;
    }
    bool keepsMonitor() const override { return monitor_; }

private:
    std::optional<fs::path> messages_;
    bool interrupt_, monitor_;
    play::ScriptPadApi api_;
};

#ifdef LAUNCHER_SDL
class SdlPlatform : public play::Platform {
public:
    explicit SdlPlatform(launcher::PadApi &api) : api_(api) {}
    SdlPlatform() : owned_(std::make_unique<launcher::SdlPadApi>()), api_(*owned_) {}
    launcher::PadApi &pads() override { return api_; }
    void startControllers() override {
        launcher::set_controller_hints();
        try {
            launcher::start_controllers();
        } catch (const std::runtime_error &error) {
            throw play::ValueError(error.what());  // Xbox() raises ValueError
        }
    }
    bool controllerRemoved() override { return launcher::controller_removed(); }
    void flushMotion() override { SDL_FlushEvents(SDL_JOYAXISMOTION, SDL_CONTROLLERSENSORUPDATE); }
    void watchReleases(std::vector<std::pair<int, launcher::HeldButtons *>> ports) override {
        stopWatching();
        ports_ = std::move(ports);
        // SDL calls the watch before it tries to queue an event. Even a full queue cannot hide a release and a second
        // press between game reads.
        SDL_AddEventWatch(&SdlPlatform::release, this);
        watching_ = true;
    }
    void stopWatching() override {
        if (!watching_) return;
        SDL_DelEventWatch(&SdlPlatform::release, this);
        watching_ = false;
    }
    bool showMessage(const std::string &text) override {
        return SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Sloprano 64", text.c_str(), nullptr) == 0;
    }
    bool keepsMonitor() const override { return true; }

private:
    static int SDLCALL release(void *self, SDL_Event *event) {
        for (const auto &[device, held] : static_cast<SdlPlatform *>(self)->ports_)
            launcher::release_event(*event, device, *held);
        return 1;
    }
    std::unique_ptr<launcher::PadApi> owned_;
    launcher::PadApi &api_;
    bool watching_ = false;
    std::vector<std::pair<int, launcher::HeldButtons *>> ports_;  // the instance of each watched controller
};

#ifdef SDL_JOYSTICK_VIRTUAL
// The test script's "sdl-virtual": its controllers as SDL virtual game controllers (6 axes, 15 buttons, 1 hat, as
// sdl_pad_test.cpp attaches them). Before each SDL_GameControllerUpdate it attaches and detaches them by the script's
// read number and sets their buttons and axes, so the launcher reads them through SDL like real controllers: their
// instance numbers, their order of connection, the game controller map, and the removal events. The texts of the
// message windows go to the script's messages file. Only in a launcher linked with the test SDL.
class VirtualPadApi final : public launcher::PadApi {
public:
    explicit VirtualPadApi(play::TestScript script) : script_(std::move(script)) {
        joysticks_.resize(script_.controllers.size(), nullptr);
        instances_.resize(script_.controllers.size(), -1);
    }
    ~VirtualPadApi() override {
        for (std::size_t c = 0; c < joysticks_.size(); c++) set_attached(c, false);
    }
    // At the start, after SDL started: the controllers of read 0 attach in the order of the script.
    void start() { apply(0); }
    void update() override {
        apply(reads_++);
        sdl_.update();
    }
    int count() override { return sdl_.count(); }
    bool is_controller(int index) override { return sdl_.is_controller(index); }
    std::string name(int index) override { return sdl_.name(index); }
    std::string guid(int index) override { return sdl_.guid(index); }
    void *open(int index) override { return sdl_.open(index); }
    bool attached(void *handle) override { return sdl_.attached(handle); }
    bool button(void *handle, int button) override { return sdl_.button(handle, button); }
    int axis(void *handle, int axis) override { return sdl_.axis(handle, axis); }
    void close(void *handle) override { sdl_.close(handle); }
    std::string error() override { return sdl_.error(); }
    int instance(int index) override { return sdl_.instance(index); }
    int slot(int index) override { return sdl_.slot(index); }
    int handle_instance(void *handle) override { return sdl_.handle_instance(handle); }
    bool can_rumble(void *handle) override { return sdl_.can_rumble(handle); }
    void rumble(void *handle, std::uint16_t low, std::uint16_t high, std::uint32_t ms) override {
        sdl_.rumble(handle, low, high, ms);
    }
    const std::optional<fs::path> &messages() const { return script_.messages; }
    bool monitor() const { return script_.monitor; }

private:
    void set_attached(std::size_t c, bool on) {
        if (on == (joysticks_[c] != nullptr)) return;
        if (on) {
            // A controller with "rumble" has SDL's Rumble callback, which writes each call to the rumble log.
            SDL_VirtualJoystickDesc desc;
            SDL_zero(desc);
            desc.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
            desc.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
            desc.naxes = 6;
            desc.nbuttons = 15;
            desc.nhats = 1;
            if (script_.controllers[c].rumble) {
                rumbleLog() = script_.rumbleLog;
                desc.userdata = &script_.controllers[c];
                desc.Rumble = [](void *controller, Uint16 low, Uint16 high) {
                    if (rumbleLog())
                        std::ofstream(*rumbleLog(), std::ios::app | std::ios::binary)
                            << static_cast<play::TestScript::Controller *>(controller)->name << " " << low << " "
                            << high << "\n";
                    return 0;
                };
            }
            const int index = SDL_JoystickAttachVirtualEx(&desc);
            if (index < 0) throw play::ValueError(std::string("SLOPRANO64_TEST: no virtual joystick: ") + SDL_GetError());
            joysticks_[c] = SDL_JoystickOpen(index);
            instances_[c] = SDL_JoystickGetDeviceInstanceID(index);
            return;
        }
        SDL_JoystickClose(joysticks_[c]);
        joysticks_[c] = nullptr;
        for (int i = 0; i < SDL_NumJoysticks(); i++)
            if (SDL_JoystickGetDeviceInstanceID(i) == instances_[c]) SDL_JoystickDetachVirtual(i);
    }
    void apply(long long read) {
        for (std::size_t c = 0; c < script_.controllers.size(); c++) {
            const auto &controller = script_.controllers[c];
            bool on = true;
            for (const auto &[from, attached] : controller.attached)
                if (from <= read) on = attached;
            set_attached(c, on);
            if (!on) continue;
            for (int b = 0; b < 15; b++) {
                bool down = false;
                for (const auto &input : controller.inputs)
                    down = down || (!input.axis && input.index == b && input.from <= read && read < input.from + input.count);
                SDL_JoystickSetVirtualButton(joysticks_[c], b, down);
            }
            for (int a = 0; a < 6; a++) {
                int value = 0;
                for (const auto &input : controller.inputs)
                    if (input.axis && input.index == a && input.from <= read && read < input.from + input.count)
                        value = input.value;
                SDL_JoystickSetVirtualAxis(joysticks_[c], a, static_cast<Sint16>(value));
            }
        }
    }
    // The rumble log of SDL's callback, which gets only the controller.
    static std::optional<fs::path> &rumbleLog() {
        static std::optional<fs::path> path;
        return path;
    }
    play::TestScript script_;
    launcher::SdlPadApi sdl_;
    std::vector<SDL_Joystick *> joysticks_;
    std::vector<int> instances_;
    long long reads_ = 0;
};

class VirtualPlatform final : public SdlPlatform {
public:
    explicit VirtualPlatform(play::TestScript script) : SdlPlatform(api_), api_(std::move(script)) {}
    void startControllers() override {
        SdlPlatform::startControllers();
        api_.start();
    }
    bool showMessage(const std::string &text) override {
        return api_.messages() && writeMessage(*api_.messages(), text);
    }
    bool keepsMonitor() const override { return api_.monitor(); }

private:
    VirtualPadApi api_;
};
#endif
#endif

std::vector<std::string> utf8_arguments(int argc, char **argv) {
#ifdef _WIN32
    (void)argc, (void)argv;
    int count = 0;
    wchar_t **wide = CommandLineToArgvW(GetCommandLineW(), &count);
    std::vector<std::string> out;
    for (int i = 0; i < count; i++) out.push_back(fs::path(wide[i]).u8string());
    LocalFree(wide);
    return out;
#else
    return std::vector<std::string>(argv, argv + argc);
#endif
}

fs::path self_path() {
#ifdef _WIN32
    std::wstring buffer(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, buffer.data(), DWORD(buffer.size()));
    buffer.resize(n);
    return fs::path(buffer);
#else
    std::string buffer(PATH_MAX, '\0');
    const ssize_t n = readlink("/proc/self/exe", buffer.data(), buffer.size());
    buffer.resize(n > 0 ? std::size_t(n) : 0);
    return fs::path(buffer);
#endif
}

}  // namespace

int main(int argc, char **argv) {
    // The C locale, as Python's own texts: strerror in English and a point in numbers. A message window of SDL can
    // change the locale for its time, and restores it.
    std::setlocale(LC_ALL, "C");
    const std::vector<std::string> arguments = utf8_arguments(argc, argv);
    if (arguments.size() == 2 && arguments[1] == "--audio-helper") {
#ifdef LAUNCHER_SDL
        return launcher::audio::helper_main();
#else
        // A muted helper (Sound off) needs no device. The first open fails with the reason.
        launcher::audio::NoAudioDevice device;
        return launcher::audio::helper_main(device);
#endif
    }
    const fs::path self = self_path();
    std::optional<play::TestScript> script;
    try {
        script = play::loadTestScript();
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    if (arguments.size() < 2 || arguments[1] != PLAY_ROLE) {
        // The start role. It runs this program in the play role with start.py's arguments for play.
        start::Context context = start::Context::process();
        if (script) {
            // The test script's message file takes the windows, as in the play role. No window opens.
            const std::optional<fs::path> messages = script->messages;
            context.hooks.showMessage = [messages](const std::string &text) {
                return messages && writeMessage(*messages, text);
            };
        } else {
#ifdef LAUNCHER_SDL
            context.hooks.showMessage = [](const std::string &text) {
                return SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Sloprano 64", text.c_str(), nullptr) == 0;
            };
#endif
        }
        return start::main(start::arguments(argc, argv), {self.native(), fs::path(PLAY_ROLE).native()}, context);
    }
    std::unique_ptr<play::Platform> platform;
    if (script) launcher::movie::set_test_write_delay(script->journalDelayMs);
    if (script) launcher::movie::set_test_write_hold(script->journalHold);
    if (script && !script->signalStep.empty())
        launcher::signals::set_test_step(script->signalStep, script->signalNumber, script->signalWaitMs);
    if (script) launcher::signals::set_test_save_stall(script->saveStallMs);
#if defined(LAUNCHER_SDL) && defined(SDL_JOYSTICK_VIRTUAL)
    if (script && script->sdlVirtual) platform = std::make_unique<VirtualPlatform>(std::move(*script));
#endif
    if (script && script->sdlVirtual && !platform) {
        std::fputs("SLOPRANO64_TEST: sdl-virtual needs a launcher linked with an SDL that has virtual joysticks\n", stderr);
        return 1;
    }
    if (script && !platform) platform = std::make_unique<ScriptPlatform>(std::move(*script));
#ifdef LAUNCHER_SDL
    if (!platform) platform = std::make_unique<SdlPlatform>();
#else
    if (!platform) platform = std::make_unique<ScriptPlatform>(play::TestScript{});
#endif
    std::string name = self.stem().u8string();
    return play::main(std::vector<std::string>(arguments.begin() + 2, arguments.end()),
                      name.empty() ? "sloprano64" : name, play::programs(self), *platform);
}

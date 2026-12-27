// A smoke run of the process layer with the real programs: the free play path of port/tools/play for
//
//     play --rom ROM --frames N --fast --silent --trace --window --no-save
//
// in a checkout on Linux, with no controller. It starts conker-play and waits for its ready byte. If the game is
// ready, it sends the saved settings to the window's menu and watches the window. If RT64 cannot start (as with SDL's
// dummy video driver), it falls back to N64 mode as play does: the presenter with the pictures on its stdin, and the
// game. It answers each pad read with the absent controller word, and prints the launcher's lines that play prints on
// these paths. Compare its output with the same run of play.
//
//     proc_smoke PLAY PRESENTER NATIVE ROM FRAMES
//
// It is a test program only. The native launcher (port/launcher/play) takes the same steps with the player's options.
#include "launcher/proc.h"

#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

namespace proc = launcher::proc;

namespace {

struct Done {};  // the RT64 branch ended
constexpr std::uint32_t ABSENT_WORD = 0xFFFFFFFF;  // oracle/live_movie.py
const char *const VULKAN_HINT = " RT64 needs a graphics card with an up-to-date Vulkan driver.";

void say(const std::string &line) {
    std::fputs((line + "\n").c_str(), stderr);
    std::fflush(stderr);
}

int play(const std::string &playProgram, const std::string &presenter, const std::string &native,
         const std::string &rom, const std::string &frames) {
    proc::Interrupts interrupts(false);
    proc::prepareEnvironment();
    const proc::Graces &graces = proc::defaultGraces();
    say("No controller at startup. Connect a controller to join unrecorded play.");
    proc::Environment base = proc::baseEnvironment(proc::Environment::current());
    // SavedSettings: the presenter prints the settings; the defaults give interpolation at 60 frames per second.
    proc::StartOptions settings;
    settings.command = {presenter, "--settings"};
    settings.env = base;
    proc::RunResult saved = proc::run(settings, graces.helper);
    if (saved.status) throw std::runtime_error("presenter --settings failed");
    // SavedSettings.values: "section.key" and the value, in the file's order, without the [rom] section.
    std::vector<std::pair<std::string, std::string>> values;
    {
        std::string section;
        std::size_t start = 0;
        while (start < saved.out.size()) {
            std::size_t end = saved.out.find('\n', start);
            if (end == std::string::npos) end = saved.out.size();
            std::string line = saved.out.substr(start, end - start);
            start = end + 1;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.size() > 2 && line.front() == '[' && line.back() == ']') {
                section = line.substr(1, line.size() - 2);
                continue;
            }
            std::size_t equal = line.find(" = ");
            if (equal == std::string::npos || section == "rom") continue;
            values.emplace_back(section + "." + line.substr(0, equal), line.substr(equal + 3));
        }
    }
    proc::Environment renderEnv = base;
    renderEnv.set("CONKER_PLAY_MODE", "");
    renderEnv.set("CONKER_FULLSCREEN", "0");  // --window
    renderEnv.set("CONKER_LIVE_TRACE", "1");  // --trace

    proc::ChannelPair pad = proc::socketPair();
    proc::Environment env = base;
    env.set("PORT_LIVE_PAD_FD", pad.b.number());
    env.set("PORT_REALTIME", "0");  // --fast
    env.set("PORT_LIVE_MOVIE_VERSION", "3");
    env.set("PORT_LIVE_STATE", "1");
    env.set("PORT_ORACLE_FRAMES", frames);
    std::vector<proc::Native> fds = {pad.b.native()};
    std::vector<proc::Channel> keep;
    proc::Channel quit = proc::quitChannel(env, fds, keep);

    std::optional<proc::Child> game, renderer;
    std::optional<proc::ChannelPair> ready;
    proc::Channel menu;
    bool software = false;
    int status = 0;
    try {
        // RT64 play: the game owns its window.
        ready = proc::socketPair();
        proc::Environment playEnv = env;
        for (const auto &[key, value] : renderEnv.entries()) playEnv.set(key, value);
        playEnv.set("SDL_NO_SIGNAL_HANDLERS", "1");
        proc::ChannelPair view = proc::socketPair(proc::ChannelKind::Messages);
        playEnv.set("CONKER_FRONT_FD", view.b.number());
        proc::StartOptions start;
        start.command = {playProgram, rom, "--interpolation", "--frame-rate=60"};
        start.env = playEnv;
        start.inherit = fds;
        start.inherit.push_back(view.b.native());
        proc::applyGroup(start, false);
        try {
            game = proc::startVulkan(start, *ready, graces);
            menu = std::move(view.a);
        } catch (const proc::StartError &error) {
            say(std::string("RT64 cannot start (") + error.what() + ")." + VULKAN_HINT + " Starting in N64 mode.");
            software = true;
        } catch (const std::system_error &error) {
            // An OSError of the start itself, for example a missing program: play's fallback takes it too.
            std::string text = dynamic_cast<const proc::OsError *>(&error) ? error.what()
                                                                          : proc::osErrorText(error.code().value(), "");
            say("RT64 cannot start (" + text + ")." + VULKAN_HINT + " Starting in N64 mode.");
            software = true;
        }
        view.b.close();

        // Free play: each read gets the absent controller. watch() is the renderer's poll: the RT64 window or the
        // presenter.
        long polls = 0, pressed = 0;
        auto freePlay = [&](const std::function<std::optional<proc::Status>()> &watch) {
            pad.a.setTimeout(graces.poll);
            while (!watch()) {
                std::string request;
                try {
                    request = pad.a.recv(1);
                } catch (const proc::ChannelTimeout &) {
                    continue;
                } catch (const proc::ConnectionReset &) {
                    break;
                }
                if (request.empty()) break;
                if (request != "\x01") throw std::runtime_error("unexpected native poll");
                if (menu.readable(0)) throw std::runtime_error("the menu sent a message: " + menu.recv(64));
                std::uint32_t word = ABSENT_WORD;
                unsigned char bytes[4] = {static_cast<unsigned char>(word), static_cast<unsigned char>(word >> 8),
                                          static_cast<unsigned char>(word >> 16),
                                          static_cast<unsigned char>(word >> 24)};
                if (!pad.a.sendAll(bytes, 4)) break;
                polls++;
            }
            say("Native controller polls=" + std::to_string(polls) + " nonneutral=" + std::to_string(pressed));
        };

        if (!software) {
            // RT64 play: the menu in the game's window gets each saved value first (MenuControl with settings).
            bool told = false;
            for (const auto &[key, value] : values) {
                try {
                    if (!menu.sendAll("set " + key + "=" + value) && !told) {
                        say("Cannot send to the menu: [Errno 32] Broken pipe");
                        told = true;
                    }
                } catch (const std::system_error &error) {
                    if (!told) say(std::string("Cannot send to the menu: ") + error.what());
                    told = true;
                }
            }
            keep.clear();
            pad.b.close();
            proc::PlayWindow window(*game, ready->a, graces);
            freePlay([&] { return window.poll(); });
            bool windowClosed = window.poll().has_value() && !game->poll();
            if (windowClosed) proc::stop(&*game, quit.valid() ? &quit : nullptr);
            proc::Status gameStatus;
            try {
                gameStatus = proc::gameStatus(game->wait(graces.gameEnd), windowClosed);
            } catch (const proc::TimeoutExpired &) {
                throw std::runtime_error("The game did not end. The launcher stopped it.");
            }
            if (gameStatus) {
                say("rt64 presenter exited with status " + std::to_string(gameStatus) + ".");
                status = 1;
            }
            throw Done();
        }

        // N64 mode: the presenter with the pictures on its stdin, its own menu channel, then the game.
        proc::ChannelPair front = proc::socketPair(proc::ChannelKind::Messages);
        proc::StartOptions shown;
        shown.command = {presenter};
        shown.env = renderEnv;
        shown.env.set("CONKER_FRONT_FD", front.b.number());
        shown.inherit = {front.b.native()};
        shown.stdinMode = proc::StartOptions::Stdin::Pipe;
        proc::applyGroup(shown, false);
        renderer = proc::Child::start(shown);
        front.b.close();
        menu = std::move(front.a);
        proc::Channel &stream = renderer->stdinWriter();
        proc::StartOptions started;
        started.command = {native, rom};
        started.env = env;
        started.env.set("PORT_PICTURE", "1");
        started.env.set("PORT_LIVE_VIDEO_FD", stream.number());
        started.inherit = fds;
        started.inherit.push_back(stream.native());
        proc::applyGroup(started, false);
        game = proc::Child::start(started);
        stream.close();
        keep.clear();
        pad.b.close();

        freePlay([&] { return renderer->poll(); });
        proc::Status gameStatus;
        try {
            gameStatus = proc::gameStatus(game->wait(graces.gameEnd), false);
        } catch (const proc::TimeoutExpired &) {
            throw std::runtime_error("The game did not end. The launcher stopped it.");
        }
        proc::Status renderStatus;
        try {
            renderStatus = renderer->wait(graces.presenterEnd);
        } catch (const proc::TimeoutExpired &) {
            throw std::runtime_error("The presenter did not end after the game. The launcher stopped it.");
        }
        if (renderStatus) {
            say("software presenter exited with status " + std::to_string(renderStatus) +
                ". Check SDL video driver availability.");
            status = 1;
        } else if (!proc::successful(gameStatus)) {
            say("Native game exited with status " + std::to_string(gameStatus));
            status = 1;
        }
    } catch (const Done &) {
    } catch (const std::exception &error) {
        say(error.what());
        status = 1;
    }
    ready.reset();
    bool ended = proc::stop(game ? &*game : nullptr, quit.valid() ? &quit : nullptr);
    ended = proc::stop(renderer ? &*renderer : nullptr) && ended;
    if (!ended) say(std::string(proc::NOT_ENDED) + ".");
    return status;
}

}  // namespace

int main(int argc, char **argv) {
    if (argc != 6) {
        std::fprintf(stderr, "usage: proc_smoke PLAY PRESENTER NATIVE ROM FRAMES\n");
        return 2;
    }
    try {
        return play(argv[1], argv[2], argv[3], argv[4], argv[5]);
    } catch (const proc::Interrupted &) {
        return 130;
    }
}

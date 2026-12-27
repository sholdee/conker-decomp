#include "window.h"

#include "keys.h"
#include "../rt64/live_title.h"
#include "window_icon.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#ifdef _WIN32
#include "win_pipe.h"
#else
#include <poll.h>
#endif
#include <stdexcept>
#include <utility>

static void check(int result) {
    if (result < 0) throw std::runtime_error(SDL_GetError());
}

Window::Window(Settings settings, bool windowed)
    : settings(std::move(settings)), running(runningValues(getenv("CONKER_RUNNING_VALUES"))) {
    const char *mode = getenv("CONKER_PLAY_MODE");
#ifndef _WIN32
    const char *fd = getenv("CONKER_RECORDING_FD");
#endif
    recording = mode && strcmp(mode, "Recording") == 0;
    replay = mode && strcmp(mode, "Replay") == 0;
#ifdef _WIN32
    if (recording) recordingPipe = launcherPipe("CONKER_RECORDING_FD");
#else
    if (recording && fd) recordingFd = std::stoi(fd);
#endif

    Uint32 flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    if (this->settings.fullscreen && !windowed) flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    const int place = monitor.place();
    auto open = [&] { window.reset(SDL_CreateWindow(softwareWindowTitle(mode), place, place, 876, 648, flags)); };
    open();
    if (!window && (flags & SDL_WINDOW_FULLSCREEN)) {
        std::fprintf(stderr, "Warning: SDL did not open a fullscreen window (%s). The game starts in a normal window.\n",
                     SDL_GetError());
        flags &= ~SDL_WINDOW_FULLSCREEN_DESKTOP;
        open();
    }
    if (!window) throw std::runtime_error(SDL_GetError());
    monitor.pass(handle());
    setWindowIcon(handle());
    renderer.reset(SDL_CreateRenderer(handle(), -1, 0));
    if (!renderer) throw std::runtime_error(SDL_GetError());
    check(SDL_SetRenderDrawColor(renderer.get(), 0, 0, 0, 255));
}

bool Window::fullscreen() const {
    return SDL_GetWindowFlags(handle()) & SDL_WINDOW_FULLSCREEN;
}

bool Window::setFullscreen(bool on) {
    if (SDL_SetWindowFullscreen(handle(), on ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0) == 0) return true;
    // SDL then keeps the old state of the window.
    std::fprintf(stderr, "Warning: SDL refused to change fullscreen (%s). The window stays as it is.\n", SDL_GetError());
    return false;
}

void Window::toggleMenu() {
    if (recording) return;
    if (menu) {
        closeMenu();
        draw();
    } else {
        control.send("open");
        menu = std::make_unique<Menu>(handle(), renderer.get(), control, replay, page);
        nextDraw = {};
    }
}

void Window::closeMenu() {
    page = menu->page();
    menu.reset();
    control.send("close");
}

using Clock = std::chrono::steady_clock;
static constexpr auto interval = std::chrono::nanoseconds(1000000000 / 60);

Clock::time_point Window::deadline() const {
    return menu ? nextDraw : Clock::now() + std::chrono::milliseconds(16);
}

bool Window::events() {
    // The launcher closes this channel when a detach ends automatic recording.
#ifdef _WIN32
    if (recordingPipe && pipeState(recordingPipe) == PipeState::Closed) {
        SDL_SetWindowTitle(handle(), softwareWindowTitle(nullptr));
        recordingPipe = nullptr;
#else
    pollfd title{recordingFd, POLLIN, 0};
    if (recordingFd >= 0 && poll(&title, 1, 0) > 0) {
        SDL_SetWindowTitle(handle(), softwareWindowTitle(nullptr));
        recordingFd = -1;
#endif
        recording = false;
    }
    if (quit) return false;
    // The launcher's messages: "back" (one in each pass), and port 1's buttons for the open menu ("pad BITS", "held").
    // A "pad" can still come after the menu closed.
    while (auto message = control.receive()) {
        if (*message == "back") {
            toggleMenu();
            break;
        }
        if (*message != "held" && message->compare(0, 4, "pad ") != 0) throw std::runtime_error("Unknown menu command");
        if (menu) menu->launcher(*message);
    }
    // Replay has no launcher pad. A standalone presenter has no menu channel.
    bool localBack = replay || !control.connected();
    if (localBack && !recording && (!pad || !SDL_GameControllerGetAttached(pad.get()))) {
        pad.reset();
        for (int i = 0; !pad && i < SDL_NumJoysticks(); ++i) {
            if (SDL_IsGameController(i)) pad.reset(SDL_GameControllerOpen(i));
        }
    }
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_QUIT) return false;
        if (localBack && event.type == SDL_CONTROLLERBUTTONDOWN &&
            event.cbutton.button == SDL_CONTROLLER_BUTTON_BACK) {
            toggleMenu();
            continue;
        }
        if (event.type == SDL_WINDOWEVENT) {
            switch (event.window.event) {
            case SDL_WINDOWEVENT_CLOSE:
                return false;
            case SDL_WINDOWEVENT_FOCUS_LOST:
                if (!menu && settings.pauseOnFocusLoss) toggleMenu();
                break;
            case SDL_WINDOWEVENT_EXPOSED:
            case SDL_WINDOWEVENT_RESIZED:
            case SDL_WINDOWEVENT_SIZE_CHANGED:
                if (!menu) draw();
                break;
            }
        }
        if (event.type == SDL_KEYDOWN && !event.key.repeat) {
            const auto &key = event.key.keysym;
            if (key.scancode == SDL_SCANCODE_ESCAPE) {
                if (recording) return false;
                toggleMenu();
                continue;
            }
            bool enter = key.scancode == SDL_SCANCODE_RETURN || key.scancode == SDL_SCANCODE_KP_ENTER;
            if (!menu && (key.scancode == SDL_SCANCODE_F11 || (enter && (key.mod & KMOD_ALT))))
                setFullscreen(!fullscreen());
        }
        // Player 1's keyboard and mouse buttons go to the launcher while the menu is closed (front/keys.h).
        if (!menu && !replay && control.connected())
            if (auto message = keyMessage(event)) control.sendKey(*message);
        if (menu) menu->event(event);
    }
    monitor.pass(handle());
    if (menu && Clock::now() >= nextDraw) draw();
    return !quit;
}

Viewport Window::field(int w, int h, const Uint16 *pixels) {
    if (w != width || h != height || !pixels) texture.reset();
    width = w;
    height = h;
    if (pixels) {
        if (!texture) {
            texture.reset(SDL_CreateTexture(renderer.get(), SDL_PIXELFORMAT_RGBA5551,
                                            SDL_TEXTUREACCESS_STREAMING, w, h));
            if (!texture) throw std::runtime_error(SDL_GetError());
            // The low bit is coverage. A clear bit must not hide the color.
            check(SDL_SetTextureBlendMode(texture.get(), SDL_BLENDMODE_NONE));
        }
        check(SDL_UpdateTexture(texture.get(), nullptr, pixels, w * 2));
    }
    return draw();
}

Viewport Window::draw() {
    int w, h;
    check(SDL_GetRendererOutputSize(renderer.get(), &w, &h));
    double scale = std::min(double(w) / width, double(h) / height);
    if (settings.scaling && scale >= 1) scale = std::floor(scale);
    // Like Python round(), round halfway cases to the nearest even integer.
    int fw = std::lrint(width * scale), fh = std::lrint(height * scale);
    SDL_Rect fit{(w - fw) / 2, (h - fh) / 2, fw, fh};
    check(SDL_RenderClear(renderer.get()));
    if (texture) {
        check(SDL_SetTextureScaleMode(texture.get(), settings.filter ? SDL_ScaleModeLinear : SDL_ScaleModeNearest));
        check(SDL_RenderCopy(renderer.get(), texture.get(), nullptr, &fit));
    }
    if (menu) {
        auto now = Clock::now();
        if (now >= nextDraw) {
            nextDraw += interval;
            if (now >= nextDraw) nextDraw = now + interval;
        }
        bool full = fullscreen();
        auto action = menu->draw(settings, full, running);
        if (full != fullscreen() && setFullscreen(full)) {
            settings.change(&Settings::fullscreen, full);
            menu->save(settings);
        }
        if (action == Panel::Action::Resume) {
            closeMenu();
        } else if (action == Panel::Action::Quit) {
            monitor.keep(handle());
            control.send(replay ? "stop" : "quit");
            quit = true;
        }
    }
    SDL_RenderPresent(renderer.get());
    return {w, h, fit};
}

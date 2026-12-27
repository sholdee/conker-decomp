#pragma once

#include <SDL.h>
#include <chrono>
#include <memory>
#include "menu.h"
#include "monitor.h"

struct Viewport {
    int width, height;
    SDL_Rect fit;
};

// The caller owns SDL video. Keep the texture for expose and resize events.
class Window {
public:
    explicit Window(Settings settings, bool windowed = false);
    ~Window() { if (window) monitor.keep(handle()); }
    bool events();
    std::chrono::steady_clock::time_point deadline() const;
    Viewport field(int width, int height, const Uint16 *pixels);
    SDL_Window *handle() const { return window.get(); }

private:
    Viewport draw();
    void toggleMenu();
    void closeMenu();
    bool fullscreen() const;
    bool setFullscreen(bool on); // false if SDL refuses
    Settings settings;
    Control control;
    WindowMonitor monitor;
    std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window{nullptr, SDL_DestroyWindow};
    std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> renderer{nullptr, SDL_DestroyRenderer};
    std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)> texture{nullptr, SDL_DestroyTexture};
    int width = 292, height = 216;
    std::unique_ptr<SDL_GameController, decltype(&SDL_GameControllerClose)> pad{nullptr, SDL_GameControllerClose};
    std::unique_ptr<Menu> menu;
    MenuPage page = MenuPage::Video; // The menu opens on its last page.
    std::vector<std::string> running; // CONKER_RUNNING_VALUES, until the player changes the row (Menu::draw)
    std::chrono::steady_clock::time_point nextDraw{};
    bool recording, replay, quit = false;
#ifdef _WIN32
    void *recordingPipe = nullptr;
#else
    int recordingFd = -1;
#endif
};

// The program icon on each window of SDL: the .ico (port/package/icon/README.md). The presenter
// (window.cpp) and RT64's window (port/rt64/live_window.h) call setWindowIcon after they open a window.
//
// Windows: each program that opens a window holds the .ico as resource ICON 1 (window_icon.cmake). SDL 2.32.10 gives
// its window class the first icon group of the program when SDL_HINT_WINDOWS_INTRESOURCE_ICON is not set, and Windows
// chooses the size for the title bar, the taskbar and Alt+Tab. setWindowIcon does nothing there: one image of
// SDL_SetWindowIcon would take the place of all sizes.
//
// Other systems: the build compiles the bytes of the .ico into the program (sloprano64_icon_source of
// window_icon.cmake), and the window gets its image of 128 x 128 pixels. That needs no file and no library at run time.
#pragma once
#include <SDL.h>

#include <cstddef>
#include <cstdint>
#include <cstring>

#ifndef _WIN32
extern const unsigned char sloprano64Ico[];
extern const std::size_t sloprano64IcoSize;
#endif

// [[maybe_unused]]: Windows does not call iconImage, and a file may include this header without opening a window.
namespace {
    // The image of side x side pixels of an .ico whose images are 32-bit bitmaps with alpha (the program icon), or
    // null. A bitmap starts at its bottom row, and its bytes are blue, green, red and alpha.
    [[maybe_unused]] inline SDL_Surface *iconImage(const unsigned char *ico, std::size_t size, int side) {
        auto u16 = [&](std::size_t at) { return std::uint32_t(ico[at] | ico[at + 1] << 8); };
        auto u32 = [&](std::size_t at) { return u16(at) | u16(at + 2) << 16; };
        if (size < 6 || u16(0) != 0 || u16(2) != 1) return nullptr;
        const std::size_t row = 4 * std::size_t(side);
        for (std::size_t i = 0, count = u16(4); i < count && 6 + 16 * (i + 1) <= size; i++) {
            const std::size_t entry = 6 + 16 * i, bytes = u32(entry + 8), at = u32(entry + 12);
            if ((ico[entry] ? ico[entry] : 256) != side || at > size || bytes > size - at || bytes < 40 + row * side)
                continue;
            if (u32(at) != 40 || u32(at + 4) != std::uint32_t(side) || u32(at + 8) != 2 * std::uint32_t(side) ||
                u16(at + 12) != 1 || u16(at + 14) != 32 || u32(at + 16) != 0)
                continue;
            SDL_Surface *image = SDL_CreateRGBSurfaceWithFormat(0, side, side, 32, SDL_PIXELFORMAT_BGRA32);
            if (!image) return nullptr;
            for (int y = 0; y < side; y++)
                std::memcpy(static_cast<unsigned char *>(image->pixels) + std::size_t(y) * image->pitch,
                            ico + at + 40 + row * std::size_t(side - 1 - y), row);
            return image;
        }
        return nullptr;
    }

    [[maybe_unused]] inline void setWindowIcon(SDL_Window *window) {
#ifdef _WIN32
        (void)window;
#else
        if (SDL_Surface *image = iconImage(sloprano64Ico, sloprano64IcoSize, 128)) {
            SDL_SetWindowIcon(window, image);
            SDL_FreeSurface(image);
        }
#endif
    }
}

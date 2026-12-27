#include "menu_font.h"

#include <imgui.h>

// Made by menu_font.py in the build folder.
extern const unsigned char menuFont[];
extern const int menuFontSize;

void addMenuFont() {
    // The values of ImFontAtlas::AddFontDefault, so that the menu keeps its pixels (tests/menu_font_test.cpp).
    ImFontConfig config;
    config.OversampleH = config.OversampleV = 1;
    config.PixelSnapH = true;
    config.SizePixels = 13;
    config.EllipsisChar = ImWchar(0x0085);
    config.GlyphOffset.y = 1;
    auto &fonts = *ImGui::GetIO().Fonts;
    fonts.AddFontFromMemoryCompressedTTF(menuFont, menuFontSize, config.SizePixels, &config,
                                         fonts.GetGlyphRangesDefault());
}

#pragma once

// Adds the font of the menu to the current ImGui context: the built-in font of Dear ImGui without its table of glyph
// names (menu_font.py). The programs leave the built-in font out (IMGUI_DISABLE_DEFAULT_FONT), so each new context
// needs this call before its first frame.
void addMenuFont();

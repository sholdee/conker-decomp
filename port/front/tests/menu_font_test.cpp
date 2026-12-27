// The font of the menu (menu_font.h) draws the same as the built-in font of Dear ImGui. This program compiles ImGui
// with its built-in font. The builds of the presenter and of RT64 each run it with their own release of ImGui.
#include "menu_font.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#define REQUIRE(...) \
    do { \
        if (!(__VA_ARGS__)) { \
            std::fprintf(stderr, "menu_font_test.cpp:%d: %s\n", __LINE__, #__VA_ARGS__); \
            std::exit(1); \
        } \
    } while (0)

// Everything that a glyph puts on the screen: the box and the advance, then the pixels. And the font's own size, which
// ImGui uses for text without another size.
struct Glyph {
    float x0, y0, x1, y1, advance, fontSize;
    bool own; // Not the fallback glyph.
    std::vector<unsigned char> pixels;
    bool operator==(const Glyph &o) const {
        return x0 == o.x0 && y0 == o.y0 && x1 == o.x1 && y1 == o.y1 && advance == o.advance &&
               fontSize == o.fontSize && own == o.own && pixels == o.pixels;
    }
};

// The glyphs 0x20 to 0xFF and the one that ImGui puts at the end of cut text (EllipsisChar) at one size, as a new
// context draws them.
static std::vector<Glyph> glyphs(float size, void (*add)()) {
    ImGui::CreateContext();
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {876, 648};
#if IMGUI_VERSION_NUM >= 19200
    io.Fonts->TexDesiredFormat = ImTextureFormat_Alpha8; // One byte for each pixel. Set it before the first font.
#endif
    add();
    REQUIRE(io.Fonts->Fonts.Size == 1);
#if IMGUI_VERSION_NUM >= 19200
    // This release draws each size of a font for itself.
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ImGui::NewFrame();
    ImFontBaked *font = io.Fonts->Fonts[0]->GetFontBaked(size);
    const float fontSize = io.Fonts->Fonts[0]->LegacySize;
#else
    // This release draws one size and scales its picture.
    unsigned char *ignored;
    io.Fonts->GetTexDataAsAlpha8(&ignored, nullptr, nullptr);
    ImFont *font = io.Fonts->Fonts[0];
    const float fontSize = font->FontSize;
    (void)size;
#endif
    std::vector<Glyph> out;
    for (unsigned c = 0x20; c <= 0x100; ++c) {
        const unsigned code = c < 0x100 ? c : unsigned(io.Fonts->Fonts[0]->EllipsisChar);
        const ImFontGlyph *g = font->FindGlyph(ImWchar(code));
        REQUIRE(g);
        Glyph glyph{g->X0, g->Y0, g->X1, g->Y1, g->AdvanceX, fontSize, g->Codepoint == code, {}};
#if IMGUI_VERSION_NUM >= 19200
        const ImTextureData *atlas = io.Fonts->TexData; // It can grow with each glyph.
        const int width = atlas->Width, height = atlas->Height, bytes = atlas->BytesPerPixel;
        const unsigned char *pixels = atlas->Pixels;
#else
        const int width = io.Fonts->TexWidth, height = io.Fonts->TexHeight, bytes = 1;
        const unsigned char *pixels = io.Fonts->TexPixelsAlpha8;
#endif
        const int left = int(std::lround(g->U0 * width)), right = int(std::lround(g->U1 * width));
        for (int y = int(std::lround(g->V0 * height)); y < int(std::lround(g->V1 * height)); ++y)
            glyph.pixels.insert(glyph.pixels.end(), pixels + (y * width + left) * bytes,
                                pixels + (y * width + right) * bytes);
        out.push_back(std::move(glyph));
    }
#if IMGUI_VERSION_NUM >= 19200
    ImGui::EndFrame();
    io.BackendFlags &= ~ImGuiBackendFlags_RendererHasTextures;
#endif
    ImGui::DestroyContext();
    return out;
}

int main() {
    // The menu text at 1.4 times 13 (Panel::style), its small text at 0.85 of that, and other sizes of a larger window.
    for (float size : {13.0f, 18.2f, 15.47f, 18.0f, 26.0f, 36.4f}) {
        const auto builtIn = glyphs(size, [] { ImGui::GetIO().Fonts->AddFontDefault(); });
        const auto ours = glyphs(size, addMenuFont);
        REQUIRE(builtIn.size() == 225 && ours.size() == 225);
        size_t ink = 0, own = 0;
        for (size_t i = 0; i < ours.size(); ++i) {
            if (!(ours[i] == builtIn[i])) {
                std::fprintf(stderr, "size %g: glyph %zu differs from the built-in font\n", size, i + 0x20);
                return 1;
            }
            own += ours[i].own;
            for (unsigned char p : ours[i].pixels) ink += p != 0;
        }
        // The comparison saw real glyphs: the letters have pixels, and most codes have a glyph of their own.
        REQUIRE(own >= 190 && ink > 2000);
        std::printf("size %g: %zu glyphs, %zu of their own, %zu pixels with ink, all equal\n", size, ours.size(), own,
                    ink);
    }
    std::printf("menu_font_test: ImGui %s, the menu font draws as the built-in font\n", IMGUI_VERSION);
}

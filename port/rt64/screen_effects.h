// CPU changes of the shown frame: the screen effects at the swap.
#pragma once
#include <cstdint>
#include <cstring>
#include "wide_present.h"

namespace RT64::Conker {
    // colourfb_toGreyscale (conker/src/game/Effects/Greyscale/greyscale.s): each 5-5-5-1 pixel keeps green and
    // the alpha bit, and red and blue take green.
    inline uint16_t greyPixel(uint16_t pixel) {
        const uint16_t green = pixel & 0x07C0;
        return uint16_t((pixel & 0x07C1) | (green << 5) | (green >> 5));
    }

    // Whether the CPU's change of a shown frame is the greyscale of the whole frame: each pixel is the grey of its
    // old value, and at least one pixel changed. The old pixels are RT64's RAM copy, each 32-bit word in host order.
    // Then RT64 greys its own picture, in place of the upload of the changed pixels.
    inline bool greysFrame(const uint8_t *old, const uint16_t *pixels, uint32_t count) {
        bool changed = false;
        for (uint32_t i = 0; i < count; ++i) {
            uint16_t value;
            memcpy(&value, old + 2 * (i ^ 1), 2);
            if (pixels[i] != greyPixel(value)) return false;
            changed |= pixels[i] != value;
        }
        return changed;
    }

    // Whether the present thread greys the target of a present (RenderTarget::conkerGrey): a present of the game's
    // frame (not a scratch present of frame interpolation) that the game greyed whole. RT64 can skip that present
    // (another present waits, or the swap chain is empty). scanout already gave the RAM copy and its hash the grey
    // bytes, so nothing uploads them later: the target is greyed whether RT64 shows or skips the present.
    inline bool greysTarget(bool grey, bool scratch, bool skipped) {
        (void)skipped;
        return grey && !scratch;
    }

    // The columns of a target that RT64 draws an image's CPU changes into (RenderTarget::copyFromChanges), for a
    // target wider than the image's aspect. RT64 centers them at the vertical scale. In wide play the game's screen
    // images hold the whole wide view in their 292 columns (ADR 0024), so their changes take the whole width, as
    // a rectangle with rect aspect STRETCH does (lens, mosaic, a CPU write before a task).
    inline void changeColumns(uint32_t address, uint32_t imageWidth, float scaleX, float scaleY, float &left, float &width) {
        if (screen(address, imageWidth) && scaleX > scaleY) {
            left = 0.0f;
            width = imageWidth * scaleX;
            return;
        }
        width = imageWidth * scaleY;
        left = imageWidth * scaleX / 2.0f - width / 2.0f;
    }
}

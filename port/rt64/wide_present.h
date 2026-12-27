// The game and RT64 use the same pixel fit and horizontal scale (ADR 0024).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include "side_list.h"
extern "C" {
#include "../src/play/widescreen_math.h"
}

namespace RT64::Conker {
    // A column of the game in a target of width columns. Round from the center so opposite quarter edges stay
    // symmetric when an even target is not divisible by four (e.g. 1038).
    inline int targetColumn(int edge, int width) {
        return width / 2 + int(std::lround((edge - 146) * double(width) / 292));
    }

    // K*A + (x-A), in target pixels. Use the same translation for
    // every tile, including the shadow pass. Only the scissor scales.
    inline float artShift(const ConkerPlacement &p, float width, float m) {
        return (width / 292.f - m) * p.origin + m * p.offset;
    }

    template<class Viewport, class Fixed>
    void placeArt(Viewport &vp, const ConkerPlacement &p, const Fixed &r, float width, float m) {
        const float shift = artShift(p, width, m);
        const float left = std::round(r.left(true) * m + shift);
        const float right = std::round(r.right(true) * m + shift);
        // A second draw repeats just the outer texel of a scope strip.
        vp.x = p.edge < 0 ? 0.f : p.edge > 0 ? right : left;
        vp.width = (p.edge < 0 ? left : p.edge > 0 ? width : right) - vp.x;
    }

    template<class Rect>
    void clipArt(Rect &r, const ConkerPlacement &p, int width, int m) {
        r.left = std::max(r.left, targetColumn(p.left, width));
        r.right = std::max(r.left, std::min(r.right, targetColumn(p.right, width)));
        r.top = std::max(r.top, m * p.top);
        r.bottom = std::max(r.top, std::min(r.bottom, m * p.bottom));
    }

    inline bool screen(unsigned address, unsigned width) {
        // The two color slots and depth slot in port_liveSurface.
        return width == 292 && (address == 0x100000 || address == 0x200000 || address == 0x300000);
    }

    // The largest scale of the shadow map. Above it, the
    // points of the softening box (see ShadowSoftWidth) are more than one texel
    // of the large map apart, and the ground shows thin streaks. Above 7x the
    // shadow looks as it does at 7x.
    constexpr float ShadowMaxScale = 7.0f;

    // Only the screen is wider. The shadow map, the camera rows and the echo
    // copy have their own coordinates and keep square pixels.
    template<class Scale> Scale targetScale(Scale wide, unsigned address, unsigned width) {
        if (!screen(address, width)) wide.x = wide.y;
        if (address == LIVE_SHADOW && float(wide[1]) > ShadowMaxScale) {
            wide.x = ShadowMaxScale;
            wide.y = ShadowMaxScale;
        }
        return wide;
    }

    // The game softens the shadow map: it copies the map onto itself, half a texel
    // away, with the average filter. On a map that is drawn larger, that copy mixes
    // only neighbouring texels of the larger map, and the edge stays hard. So RT64
    // does this copy again as a box of ShadowSoftWidth N64 texels on each side of
    // the point that the N64 filter mixes (1 is the N64's own width). The rule is
    // for this copy alone: a draw into the map that reads the map with the average
    // filter. At 1x the map has its N64 size, and the game's own copy runs.
    constexpr float ShadowSoftWidth = 0.5f;
    inline bool softensShadow(unsigned source, unsigned target, bool average) {
        return average && source == LIVE_SHADOW && target == LIVE_SHADOW;
    }

    // The red and green views (tint.c) read the picture back in strips and draw
    // each strip 1:1 onto the same picture with the point filter. The game's tile
    // is one column and one row larger than the load, and RT64 finds a copy only
    // for a tile inside the load. Without the copy the strip shows the picture at
    // the original resolution, with its dither. For a rectangle of this kind that
    // finds no copy, RT64 checks the texels that the rectangle reaches instead.
    // Draws that find a copy by the tile do not change.
    inline bool readsOwnPicture(unsigned source, unsigned target, bool flip, bool point) {
        return point && !flip && source == target;
    }

    // The texels that a rectangle reaches on one axis, counted from the start of
    // its tile: start in s10.5, step in s5.10, the tile's start in 10.2. This is
    // the end coordinate of RT64's drawRect, rounded up as its later texcoord
    // check does. Zero for a step that does not move forward.
    inline unsigned rectangleTexels(int start, int step, int pixels, int tileStart) {
        if (step <= 0 || pixels <= 0) return 0;
        const int end = ((start << 7) + step * (pixels << 2)) >> 7;
        const int texels = (end + 31) / 32 - (tileStart >> 2);
        return texels > 0 ? unsigned(texels) : 0u;
    }

    // A bottom view of split screen ends one row above the scissor. RT64's
    // fixRectLR moves the bottom edge of the last tint strip onto the scissor, so
    // the strip reaches one row past its load and finds no copy. Then the game's
    // 2 rows (213 and 214) are coarse too. RT64 draws such a strip in two parts:
    // the game's rows, and the added row as before. True for whole rows, with
    // edges in 10.2 as fixRectLR compares them.
    inline bool addedRow(int top, int bottom, int scissorBottom) {
        return !(top & 3) && !(bottom & 3) && top < bottom && bottom < scissorBottom && scissorBottom - bottom <= 4;
    }

    // The frame comparison scores on the N64's pixel grid: each output pixel is
    // the mean of scale x scale pixels of the target. A pixel that the target
    // lacks counts as black. out holds width x height pixels, and a larger target
    // writes nothing past them.
    inline void averageBlocks(const uint8_t *pixels, uint32_t targetWidth, uint32_t targetHeight, uint32_t scale,
                              uint8_t *out, uint32_t width, uint32_t height) {
        const uint32_t count = scale * scale;
        for (uint32_t y = 0; y < height && y * scale < targetHeight; y++) {
            for (uint32_t x = 0; x < width && x * scale < targetWidth; x++) {
                uint32_t sum[4] = {};
                for (uint32_t v = y * scale; v < std::min((y + 1) * scale, targetHeight); v++)
                    for (uint32_t u = x * scale; u < std::min((x + 1) * scale, targetWidth); u++)
                        for (int k = 0; k < 4; k++) sum[k] += pixels[(size_t(v) * targetWidth + u) * 4 + k];
                for (int k = 0; k < 4; k++) out[(size_t(y) * width + x) * 4 + k] = uint8_t((sum[k] + count / 2) / count);
            }
        }
    }

    // The screen's scale for tile copies. Zero, with the original aspect, keeps the caller's scale.
    template<class Scale> Scale copyScale(Scale resolution, float ratio) {
        return ratio != 1.f ? resolution : Scale(0.f, 0.f);
    }

    // Convert shared edges once, including for half-width views. The target
    // width accounts for RT64 rounding the expanded allocation to even pixels.
    template<class Rect, class Fixed>
    Rect screenRect(const Fixed &r, int width, int height, int m, bool fill) {
        int left = targetColumn(r.left(true), width), right = targetColumn(r.right(true), width);
        // env_clearDepth and env_drawBackgroundFill use inclusive x=145..147.
        if (fill && r.left(true) == 145 && r.right(true) == 148 && r.top(true) == 0 && r.bottom(true) >= 216) {
            left = (width - 3 * m) / 2;
            right = left + 3 * m;
        }
        return Rect(std::clamp(left, 0, width), std::clamp(r.top(true) * m, 0, height),
                    std::clamp(right, 0, width), std::clamp(r.bottom(true) * m, 0, height));
    }

    // The fixed resolution of RT64 play: 1 to 7 times the N64 picture. 7x is the largest scale of the
    // shadow map (ShadowMaxScale). Zero, and any other value, is Auto: multiplier() or the viewport's
    // updateScale() then follow the window, as before the setting.
    constexpr int ResolutionMax = 7;
    inline int playResolution(int chosen) {
        return chosen >= 1 && chosen <= ResolutionMax ? chosen : 0;
    }

    inline int multiplier(WideAspect target, int width, int height, int limit) {
        const auto fit = wide_viewport(target, width, height);
        if (!fit.width || !fit.height) return 0;
        const int m = 1 + (fit.height - 1) / 216;
        return m < limit ? m : limit;
    }

    // Supersampling: RT64 draws at the window's scale times the factor, and its box filter shrinks the
    // picture by the factor again before the VI. The product stays within limit: the window's scale gives way. Zero
    // (no window size) stays zero.
    inline int superScale(int scale, int factor, int limit) {
        if (scale <= 0) return 0;
        factor = std::clamp(factor, 1, limit);
        return std::clamp(scale, 1, std::max(limit / factor, 1)) * factor;
    }

    // The supersampling factor that the menu chose (choice 0 is off, 1 to 3 are 2x to 4x), or -1 to keep
    // the current one. A comparison keeps its own. The caller discards the targets also when the scale stays equal.
    inline int menuSupersample(bool compare, int current, int choice) {
        if (compare) return -1;
        const int factor = std::clamp(choice + 1, 1, 4);
        return factor == current ? -1 : factor;
    }

    // A software Vulkan driver is not a graphics card: RT64 is slow on it, and lavapipe leaves out large triangles near
    // the camera. Then play does not start RT64, and the launcher starts N64 mode. A driver that the environment names
    // (VK_DRIVER_FILES or VK_ICD_FILENAMES of the Vulkan loader) is a choice, for example for a test, and it stays.
    inline bool refuseDevice(bool software, const char *driverFiles, const char *icdFilenames) {
        return software && !(driverFiles && *driverFiles) && !(icdFilenames && *icdFilenames);
    }

    // The sample count of multisampling that the menu chose (choice 0 is off, 1 to 3 are 2x, 4x and 8x), or
    // -1 to keep the current one. A comparison keeps its own. counts holds the counts of the card as bits
    // (Conker::sampleCounts). A count that the card lacks changes nothing.
    inline int menuSamples(bool compare, int current, int choice, unsigned counts) {
        if (compare || choice < 0 || choice > 3) return -1;
        const int samples = 1 << choice;
        if (samples > 1 && !(counts & unsigned(samples))) return -1;
        return samples == current ? -1 : samples;
    }

    // Card memory. The estimate of RT64 play in MiB for a target of width x height pixels with samples per
    // pixel: a base for RT64's own buffers and textures, and per 2^20 pixels a part for the color and depth targets.
    // Multisampling adds a part for the resolved copies of the color targets and a part for each extra sample. The
    // highest use of a run comes late in the chapter replay, when the game has four color targets of the full size.
    // Fitted above the measured runs on one card with 16 GB (the highest use minus the card use before the
    // game): without multisampling 209 to 2,519 MiB, with 2x, 4x and 8x samples at multipliers 7 to 21, 971 to 4,495
    // MiB. A live change keeps the old targets until the new ones exist, so the estimate also covers the highest use
    // of a change down: 3,676 MiB from 4x to 2x at multiplier 14, and 2,424 and 3,481 MiB from 8x to 4x at
    // multipliers 8 and 10. The parts per 2^20 pixels are 64 MiB without multisampling, and 158, 274 and 506 MiB with
    // 2x, 4x and 8x samples. Without multisampling the base is 608 MiB: at 16:9 with 4x supersampling, the start of
    // the frame echo took play to 2,610 MiB at 5x. At 7x play used 3,822 MiB before the echo, and at least 4,520 MiB
    // at its start, where the limit of the test tool stopped the run. More samples never get a smaller estimate.
    constexpr int64_t MemoryPlainBaseMiB = 608, MemoryBaseMiB = 512;
    constexpr int64_t MemoryTargetMiB = 64, MemoryResolveMiB = 36, MemorySampleMiB = 58;
    inline int64_t playMemoryMiB(int64_t width, int64_t height, int samples) {
        const auto part = [&](int64_t perMi) { return (width * height * perMi + (int64_t(1) << 20) - 1) / (int64_t(1) << 20); };
        const int64_t plain = MemoryPlainBaseMiB + part(MemoryTargetMiB);
        if (samples <= 1) return plain;
        return std::max(plain, MemoryBaseMiB + part(MemoryTargetMiB + MemoryResolveMiB + MemorySampleMiB * (samples - 1)));
    }

    // The part of the card that play may use, in MiB, or -1 for no limit: an unknown size (0) changes nothing. A card
    // keeps a quarter, and at least 1 GiB, for the desktop and other programs. But play may always use 2 GiB: a device
    // that reports less shares the system memory (an integrated GPU with a small carve-out), and the driver puts the
    // rest there. 2 GiB allows 3x supersampling at 1920x1080 (16:9, Auto), but not 4x.
    inline int64_t cardBudgetMiB(int64_t cardMiB) {
        if (cardMiB <= 0) return -1;
        return std::max(cardMiB - std::max(cardMiB / 4, int64_t(1024)), int64_t(2048));
    }

    // The columns of the target for a picture of shape (all 292 columns, no height at 4:3) at the multiplier m with the
    // supersampling factor: a whole number of pairs also after the box filter. The window then shows the picture with
    // one scale for both axes and an equal rest on each side, so 1920x1080 and 3840x2160 keep the exact pixels.
    // The clip of the game (columns 2 to 290) is on whole pixels of the target. At a low resolution it can lose a column
    // on each side, which is several pixels of the window. So the pairs between its edges must be enough for the window.
    // Only the shape of a window (wide_target) has a width that 73 divides. A recording from before
    // version 1.1.0 has another one: it gets no pair on top, so its picture keeps its place and its bars.
    inline int wideColumns(WideAspect shape, int m, int factor) {
        if (!shape.height) return 292 * m;
        const int64_t step = 2 * std::max(factor, 1);
        const auto pairs = [&](int64_t columns, int64_t of) { // Rounded up.
            const int64_t part = step * of * shape.height;
            return (216 * int64_t(m) * shape.width * columns + part - 1) / part;
        };
        int64_t columns = pairs(1, 1) * step;
        const int64_t window = pairs(288, 292) * step;
        while (shape.width % 73 == 0 && targetColumn(290, int(columns)) - targetColumn(2, int(columns)) < window) columns += step;
        return int(columns);
    }

    // The horizontal scale of that target. RT64 multiplies it by 292 again.
    inline float wideScaleX(WideAspect shape, int m, int factor) {
        return float(double(wideColumns(shape, m, factor)) / 292.0);
    }

    // The whole pixels of the picture that the VI shows, on one axis: native columns or rows at the scale of the target
    // (RenderTarget::computeScaledSize), after the box filter. As a float the product can be a little more or less.
    inline int pictureSize(uint32_t native, float scale, uint32_t factor) {
        return int(std::lround(native * scale) / long(std::max(factor, 1u)));
    }

    // The estimate for scale (the player's resolution, or the window's scale on Auto) with factor and samples.
    // shape is the one of wideColumns.
    inline int64_t scaleMemoryMiB(int scale, int factor, int limit, WideAspect shape, int samples) {
        const int m = superScale(scale, factor, limit);
        return playMemoryMiB(wideColumns(shape, m, factor), 216 * int64_t(m), samples);
    }

    // The extra memory of the in-between pictures of the frame echo (conker/rt64_conker_echo.h), in MiB: one more target
    // and its strips at the full size, and two copies after supersampling. Measured 354 MiB at 5x with 4x supersampling
    // at 16:9. The numbers are for color targets of 8 bytes for each pixel, and each sample count has the same ones.
    inline int64_t echoMemoryMiB(int scale, int factor, int limit, WideAspect shape) {
        const int m = superScale(scale, factor, limit);
        const int64_t pixels = int64_t(wideColumns(shape, m, factor)) * 216 * m, f = std::max(factor, 1);
        const int64_t bytes = pixels * 12 + pixels * 16 / (f * f);
        return (bytes + (int64_t(1) << 20) - 1) / (int64_t(1) << 20);
    }

    // The supersampling factor that runs: the chosen one if it fits the budget, else the highest smaller
    // one that fits, else 1. Only supersampling gives way. A budget of -1 and a scale of 0 keep the chosen factor.
    inline int fitSupersample(int chosen, int scale, int limit, WideAspect shape, int samples, int64_t budget) {
        if (budget < 0 || scale <= 0) return chosen;
        for (int factor = chosen; factor > 1; --factor)
            if (scaleMemoryMiB(scale, factor, limit, shape, samples) <= budget) return factor;
        return 1;
    }

    // The order of a live change of the sample count: the factor that the targets must have before they
    // get the new count. More samples that do not fit at the running factor first bring the targets to the factor that
    // fits the new count, so the new count is never made at the larger scale. Fewer samples keep the running factor,
    // and a larger factor can follow after the new count.
    inline int factorBeforeSamples(int chosen, int running, int scale, int limit, WideAspect shape, int oldSamples, int newSamples,
                                   int64_t budget) {
        if (newSamples <= oldSamples) return running;
        return std::min(running, fitSupersample(chosen, scale, limit, shape, newSamples, budget));
    }

    // The scale of the drawable, or the last valid one when it has none (a window of 1 x 648 gives a
    // drawable without height, scale 0). So the card memory limit still holds for a live change then. last keeps the
    // last valid scale, 0 until the first one.
    inline int lastValidScale(int scale, int &last) {
        if (scale > 0) last = scale;
        return last;
    }

    // The scale that supersampling multiplies: the player's resolution (fixed), or on Auto the scale of
    // the window. At 4:3 that is window (Viewport::windowScale), and in wide play the scale at which the picture fills a
    // drawable of width x height. On Auto, a drawable without a scale gives the last valid one (last), 0 until the
    // first one. fixed does not change last.
    inline int baseScale(int fixed, WideAspect target, int window, int width, int height, int limit, int &last) {
        if (fixed) return fixed;
        return lastValidScale(target.height ? multiplier(target, width, height, limit) : window, last);
    }

    // The picture multiplier of the targets with the new sample count. live is the multiplier that the
    // targets have now. The window can have become smaller while the menu was open, so the window's scale of the
    // moment (scale) can give a smaller one: then the new count is made at the multiplier of factorBeforeSamples.
    inline int multiplierBeforeSamples(int live, int chosen, int running, int scale, int limit, WideAspect shape, int oldSamples,
                                       int newSamples, int64_t budget) {
        if (newSamples <= oldSamples || scale <= 0) return live;
        const int factor = factorBeforeSamples(chosen, running, scale, limit, shape, oldSamples, newSamples, budget);
        return std::min(live, superScale(scale, factor, limit));
    }

    // The first source column of RT64's box filter in the final downsample of supersampling (invMisalignX). RT64
    // aligns the boxes to a 4:3 picture inside a wider target. The game centers its wide picture on the whole target
    // (screenRect), and the VI shows the whole target, so the boxes start at column 0. Otherwise the picture moves
    // left at sizes such as 1600x1000 (16:10), where the 4:3 part does not start on a whole pixel.
    inline int32_t downsampleShift(WideAspect target, uint32_t misalignX, float scaleY) {
        if (target.height) return 0;
        return misalignX > 0 ? int32_t(std::lround(scaleY)) - int32_t(misalignX) : 0;
    }

    // Where the window shows a picture of pictureWidth x pictureHeight whole pixels (pictureSize). The VI samples all
    // 292 columns. The game leaves the 2 outer ones black on each side, so the 288 between them fill the window
    // (wide_viewport) and the outer ones lie outside of it. Do not apply the TV crop a second time.
    template<class Viewport, class Rect>
    bool presentArea(WideAspect target, int width, int height, int pictureWidth, int pictureHeight,
                     Viewport &viewport, Rect &scissor) {
        const auto fit = wide_viewport(target, width, height);
        if (!fit.width || !fit.height || pictureWidth <= 0 || pictureHeight <= 0) return false;
        // One scale for both axes. A picture that is narrower than the shape comes from the CPU before the first draw,
        // in 292 narrow columns: it takes the whole shape.
        const bool narrow = int64_t(pictureWidth) * target.height < int64_t(pictureHeight) * target.width;
        if (!narrow && fit.height == pictureHeight) {
            // Without a scale each pixel of the picture is one pixel of the window: whole numbers only.
            const int rest = pictureWidth - width, left = rest > 0 ? -((rest + 1) / 2) : -rest / 2;
            viewport = Viewport(float(left), float(fit.y), float(pictureWidth), float(fit.height));
            scissor = Rect(std::max(left, 0), fit.y, std::min(left + pictureWidth, width), fit.y + fit.height);
            return true;
        }
        const double columns = narrow ? fit.height * double(target.width) / target.height :
                                        pictureWidth * double(fit.height) / pictureHeight;
        const double left = (width - columns) / 2;
        viewport = Viewport(float(left), float(fit.y), float(columns), float(fit.height));
        scissor = Rect(int(std::max(std::floor(left), 0.0)), fit.y, int(std::min(std::ceil(left + columns), double(width))),
                       fit.y + fit.height);
        return true;
    }
}

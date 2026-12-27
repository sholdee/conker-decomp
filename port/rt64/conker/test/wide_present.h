// CPU fixture for the same fixed rectangles, targets and native VI fit as play.
#pragma once
#include "../../wide_present.h"
#include "render/rt64_render_target.h"
#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <vector>

namespace RT64::Conker {
    inline void probePresentation() {
        const char *stage = "widescreen surface selection";
        auto check = [&](bool ok) { if (!ok) throw std::runtime_error(stage); };
        check(screen(0x100000, 292) && screen(0x200000, 292) && screen(0x300000, 292));
        check(!screen(0x400000, 64) && !screen(0x410000, 292) && !screen(0x1000, 292));
        stage = "a software Vulkan driver";
        check(refuseDevice(true, nullptr, nullptr) && refuseDevice(true, "", ""));
        check(!refuseDevice(true, "lvp.json", nullptr) && !refuseDevice(true, nullptr, "lvp.json"));
        check(!refuseDevice(false, nullptr, nullptr) && !refuseDevice(false, "card.json", ""));
        stage = "shadow map scale";
        for (float k : {1.0f, wide_scale(wide_target(1920, 1080))}) {
            // Square at the play scale, at most ShadowMaxScale: 7x at 7x, 10x and 14x.
            for (float m : {1.0f, 3.0f, 7.0f, 10.0f, 14.0f, 20.0f}) {
                const float own = m < 7.0f ? m : 7.0f;
                check(hlslpp::all(targetScale(hlslpp::float2(m * k, m), LIVE_SHADOW, 64) == hlslpp::float2(own, own)));
            }
            // Other images keep the play scale.
            check(hlslpp::all(targetScale(hlslpp::float2(14 * k, 14.0f), 0x410000, 292) == hlslpp::float2(14.0f, 14.0f)));
        }
        stage = "the added row of a tint strip";
        // Edges in 10.2. The scissor of the game ends at row 216. Only a strip that ends at 215 gets a row from fixRectLR.
        check(addedRow(213 * 4, 215 * 4, 216 * 4) && addedRow(0, 215 * 4, 216 * 4));
        check(!addedRow(208 * 4, 216 * 4, 216 * 4) && !addedRow(205 * 4, 213 * 4, 216 * 4) && !addedRow(213 * 4, 217 * 4, 216 * 4));
        check(!addedRow(215 * 4, 215 * 4, 216 * 4) && !addedRow(213 * 4, 215 * 4 + 2, 216 * 4) && !addedRow(213 * 4 + 2, 215 * 4, 216 * 4));
        stage = "the pixel blocks of the frame comparison";
        // 3 x 2 output pixels. The bytes after them must stay, also at a scale above 2 and with a target that is too
        // large. The expected value of scale 1 and 2 is the plain copy and the rounded mean of four.
        for (uint32_t scale : {1u, 2u, 3u, 4u}) {
            for (int extra : {0, -1, 2}) { // Target pixels more or less than the output needs, on both axes.
                const uint32_t tw = uint32_t(int(3 * scale) + extra), th = uint32_t(int(2 * scale) + extra);
                std::vector<uint8_t> pixels(size_t(tw) * th * 4), out(3 * 2 * 4 + 64, 0xee);
                for (size_t i = 0; i < pixels.size(); i++) pixels[i] = uint8_t(i * 37 + i / 7);
                std::fill_n(out.begin(), 3 * 2 * 4, uint8_t(0));
                averageBlocks(pixels.data(), tw, th, scale, out.data(), 3, 2);
                for (size_t i = 3 * 2 * 4; i < out.size(); i++) check(out[i] == 0xee);
                for (uint32_t y = 0; y < 2; y++) for (uint32_t x = 0; x < 3; x++) for (uint32_t k = 0; k < 4; k++) {
                    unsigned sum = 0;
                    for (uint32_t v = 0; v < scale; v++) for (uint32_t u = 0; u < scale; u++) {
                        const uint32_t px = x * scale + u, py = y * scale + v;
                        if (px < tw && py < th) sum += pixels[(size_t(py) * tw + px) * 4 + k];
                    }
                    const unsigned mean = scale == 1 ? sum : scale == 2 ? (sum + 2) / 4 : (sum + scale * scale / 2) / (scale * scale);
                    check(out[(size_t(y) * 3 + x) * 4 + k] == mean);
                }
            }
        }
        stage = "supersampling scale";
        // The window's scale times the factor. The window's scale gives way at the limit of 32.
        check(superScale(3, 1, 32) == 3 && superScale(5, 2, 32) == 10 && superScale(10, 3, 32) == 30);
        check(superScale(10, 4, 32) == 32 && superScale(17, 2, 32) == 32 && superScale(32, 1, 32) == 32);
        check(superScale(1, 4, 32) == 4 && superScale(0, 2, 32) == 0 && superScale(3, 0, 32) == 3);
        for (int factor = 1; factor <= 4; factor++)
            for (int scale = 1; scale <= 32; scale++) {
                const int total = superScale(scale, factor, 32);
                check(total <= 32 && total % factor == 0 && total / factor <= scale);
            }
        stage = "supersampling from the menu";
        // The menu's choice (0 off, 1 to 3 for 2x to 4x) gives the new factor, or -1 to keep the current
        // one. A comparison keeps its own. The renderer then discards the targets also at an equal scale: at the limit
        // a window scale of 16 gives 32 with 2x and with 4x, and only the factor changes.
        check(menuSupersample(false, 1, 1) == 2 && menuSupersample(false, 2, 0) == 1 && menuSupersample(false, 3, 3) == 4);
        check(menuSupersample(false, 2, 1) == -1 && menuSupersample(true, 1, 3) == -1 && menuSupersample(false, 1, 9) == 4);
        check(superScale(16, 2, 32) == superScale(16, 4, 32));
        stage = "multisampling from the menu";
        // The menu's choice (0 off, 1 to 3 for 2x, 4x and 8x) gives the new sample count, or -1 to keep
        // the current one. A comparison keeps its own, and a count that the card lacks (counts as bits) changes
        // nothing: the menu shows it disabled.
        check(menuSamples(false, 1, 2, 2 | 4 | 8) == 4 && menuSamples(false, 4, 0, 2 | 4 | 8) == 1);
        check(menuSamples(false, 2, 3, 2 | 4 | 8) == 8 && menuSamples(false, 4, 2, 2 | 4 | 8) == -1);
        check(menuSamples(true, 1, 2, 2 | 4 | 8) == -1 && menuSamples(false, 1, 3, 2 | 4) == -1);
        check(menuSamples(false, 1, 9, 2 | 4 | 8) == -1 && menuSamples(false, 1, 0, 0) == -1);
        check(menuSamples(false, 1, 1, 2 | 4 | 8) == 2 && menuSamples(false, 8, 1, 2) == 2);
        stage = "supersampling keeps the picture centered";
        // The final downsample (RT64's box filter, by the factor) must not move the picture: its center stays at the
        // center of the presented area, as without supersampling. At 1600x1000 (16:10) with 2x, RT64 draws 3456
        // columns, and a box filter that starts at column 8 moved the center from 800 to 796.3 window pixels.
        int moved = 0;
        for (auto window : {WideAspect{1600, 1000}, {1680, 1050}, {1920, 1200}, {2560, 1600}, {1920, 1080},
                            {2560, 1440}, {1366, 768}, {3440, 1440}, {2560, 1080}, {1024, 768}, {1280, 1024},
                            {1440, 1080}, {876, 648}, {1152, 648}, {1001, 777}, {1333, 801}, {701, 903}}) {
            WideAspect target = wide_target(window.width, window.height);
            if (wide_scale(target) == 1.0f) target = {}; // As inproc.cpp: the original aspect.
            for (int factor = 1; factor <= 4; factor++) {
                const WideAspect shown = target.height ? target : WideAspect{292, 216};
                const int m = superScale(multiplier(shown, window.width, window.height, 32), factor, 32);
                const auto scale = RenderTarget::computeFixedResolutionScale(292, {target.height ? wideScaleX(target, m, factor) : float(m), float(m)});
                uint32_t width, height, misalignment;
                RenderTarget::computeScaledSize(292, 216, scale, width, height, misalignment);
                const int32_t shift = factor > 1 ? downsampleShift(target, misalignment, scale.y) : 0;
                // The game centers its picture on the target (screenRect). The VI spreads the downsampled picture,
                // width / factor pixels, over the presented area.
                RenderViewport vp;
                RenderRect clip;
                check(presentArea(shown, window.width, window.height, pictureSize(292, scale.x, factor), pictureSize(216, scale.y, factor), vp, clip));
                const double center = (width / 2.0 - shift) / factor;
                const double shownCenter = vp.x + center * vp.width / (width / double(factor));
                if (std::abs(shownCenter - window.width / 2.0) > 0.5 && ++moved)
                    std::printf("%dx%d factor %d: target %u columns, box filter from column %d, center %.1f of %.1f\n",
                                window.width, window.height, factor, width, shift, shownCenter, window.width / 2.0);
            }
        }
        check(moved == 0);
        stage = "the 288 columns fill the window";
        // Columns 2 to 290 of the game reach both borders in each window from 4:3 to 16:9, or the top and the
        // bottom, with one scale for both axes. At the size of the picture, each pixel is one pixel of the window. The
        // numbers come from the functions and in the types of play: the scale of the target as a float, its size and the
        // size of the picture from it, and the clip on whole pixels of the target.
        double darkest = 0, widest = 1;
        const auto place = [&](WideAspect shown, int w, int h, int fixed, int factor, bool full) {
            const WideAspect wide = wide_scale(shown) > 1.0f ? shown : WideAspect{}; // As inproc.cpp.
            const int m = superScale(fixed ? fixed : multiplier(shown, w, h, 32), factor, 32);
            const auto scale = RenderTarget::computeFixedResolutionScale(292, {wide.height ? wideScaleX(wide, m, factor) : float(m), float(m)});
            uint32_t width, height, misalignment;
            RenderTarget::computeScaledSize(292, 216, scale, width, height, misalignment);
            const int columns = pictureSize(292, scale.x, uint32_t(factor)), rows = pictureSize(216, scale.y, uint32_t(factor));
            check(int(width) == wideColumns(wide, m, factor) && width % (2 * factor) == 0 && width <= RenderTarget::MaxDimension);
            check(columns * factor == int(width) && rows * factor == int(height));
            // At most two pairs of columns too many, and at 4:3 and 16:9 less than one, as in the approved pictures.
            const double exact = 216.0 * m * shown.width / shown.height;
            check(width >= exact - 0.001 && width < exact + 4 * factor);
            if (!wide.height || shown.width * 81 == shown.height * 146) check(width < exact + 2 * factor);
            // A recording from before version 1.1.0 has no pair on top. It keeps the columns that it had before.
            if (shown.width % 73) check(width < exact + 2 * factor);
            widest = std::max(widest, width / exact);
            RenderViewport vp;
            RenderRect clip;
            check(presentArea(shown, w, h, columns, rows, vp, clip));
            check(clip.left >= 0 && clip.top >= 0 && clip.right <= w && clip.bottom <= h && clip.top == vp.y && clip.bottom == vp.y + vp.height);
            const double zoom = double(vp.width) / columns;
            check(std::abs(zoom * rows - vp.height) < 0.01);
            if (rows == vp.height) check(vp.width == columns && vp.x == std::floor((w - columns) / 2.0));
            const auto art = screenRect<RenderRect>(FixedRect(2 * 4, 0, 290 * 4, 216 * 4), width, height, m, false);
            const double left = vp.x + art.left * zoom / factor, right = vp.x + art.right * zoom / factor;
            check(std::abs(left + right - w) < 1.01);
            if (!full && vp.height == h) return; // A narrower shape in a wide window has bars at the sides.
            // The clip can lose a column of the shape from before version 1.1.0, which keeps its bars.
            const bool old = shown.width % 73 != 0;
            // 1366x768 and 1153x648 are a part of a pixel wider than 16:9 at each side. On whole pixels one side gets it.
            const double rest = std::max((w - vp.height * 288.0 * shown.width / (292.0 * shown.height)) / 2, 0.0);
            const double limit = old ? 0.75 + zoom / factor : (rows == vp.height ? std::ceil(rest) : rest) + 0.03; // The shape has whole numbers.
            if (!old && !rest) darkest = std::max({darkest, left, w - right});
            if (left > limit || right < w - limit)
                std::printf("%dx%d resolution %d factor %d: target %u, columns %.3f to %.3f\n", w, h, fixed, factor, width, left, right);
            check(left <= limit && right >= w - limit && (vp.height == h || std::abs(vp.y * 2 + vp.height - h) <= 1));
        };
        // The reported ones first: a clip that lost a column at 1x, and a float that moved the picture.
        for (auto window : {WideAspect{1824, 1080}, {3648, 2160}, {1530, 1080}, {3840, 2160}, {1920, 1080}, {2560, 1440},
                            {1280, 720}, {1366, 768}, {1920, 1200}, {2560, 1600}, {1680, 1050}, {1440, 1080}, {1600, 1200},
                            {1024, 768}, {864, 648}, {1152, 648}, {1001, 751}, {1333, 801}, {2047, 1153}, {1001, 648}})
            for (int factor = 1; factor <= 4; ++factor)
                for (int fixed = 0; fixed <= ResolutionMax; ++fixed)
                    place(wide_target(window.width, window.height), window.width, window.height, fixed, factor, true);
        // Heights with and without a whole scale, odd widths too.
        for (int h : {401, 432, 498, 648, 700, 864, 957, 1050, 1080, 1200, 1296, 1511, 1512, 1600, 1728, 2003, 2160})
            for (int w = h * 4 / 3; w * 9 <= h * 16 + 9; w += h % 216 ? 7 : 1)
                for (int factor = 1; factor <= 4; ++factor)
                    for (int fixed = 0; fixed <= ResolutionMax; ++fixed) place(wide_target(w, h), w, h, fixed, factor, true);
        // A session keeps its shape in a window of another form. A recording from before version 1.1.0
        // has the shape 16:9 for all 292 columns: it keeps its bars, and in a 16:9 window its place.
        for (WideAspect shape : {wide_target(1920, 1080), wide_target(1920, 1200), wide_target(1440, 1080), wide_target(1280, 730),
                                 WideAspect{16, 9}, {8, 5}, {3, 2}, {5, 3}})
            for (auto window : {WideAspect{3440, 1440}, {1280, 1024}, {701, 903}, {1920, 1080}, {1920, 1200}, {1440, 1080}})
                for (int factor = 1; factor <= 4; ++factor)
                    for (int fixed : {0, 1, 7}) place(shape, window.width, window.height, fixed, factor, false);
        for (auto window : {WideAspect{1920, 1080}, {2560, 1440}, {1366, 768}, {1152, 648}}) {
            RenderViewport vp;
            RenderRect clip;
            // At each resolution and factor the place of version 1.0.1: 384 of the game's columns for each scale, from the
            // left border, and no extra pair.
            for (int fixed = 0; fixed <= ResolutionMax; ++fixed)
                for (int factor = 1; factor <= 4; ++factor) {
                    const int m = superScale(fixed ? fixed : multiplier(WideAspect{16, 9}, window.width, window.height, 32), factor, 32);
                    const int columns = wideColumns(WideAspect{16, 9}, m, factor);
                    check(columns == 384 * m);
                    check(presentArea(WideAspect{16, 9}, window.width, window.height, columns / factor, 216 * m / factor, vp, clip));
                    check(vp.x >= 0 && vp.x < 0.5f && vp.y == 0 && std::abs(vp.width - window.height * 16 / 9.0) < 0.01 && vp.height == window.height);
                }
            // A picture of the CPU before the first draw has 292 narrow columns, and takes the whole shape too.
            RenderViewport narrow;
            check(presentArea(wide_target(1920, 1080), window.width, window.height, 292, 216, narrow, clip));
            check(std::abs(narrow.width - window.height * 146 / 81.0) < 0.01 && narrow.x < 0);
        }
        // In a 4:3 window a recording from before version 1.1.0 has the height of the 288 columns, 822 rows at
        // 1440x1080. Earlier versions gave it 810.
        {
            RenderViewport vp;
            RenderRect clip;
            check(presentArea(WideAspect{16, 9}, 1440, 1080, 384 * 4, 216 * 4, vp, clip) && vp.y == 129 && vp.height == 822);
        }
        std::printf("288 columns: at most %.3f window pixels stay dark at a border, a target at most %.2f%% too wide\n", darkest, (widest - 1) * 100);
        stage = "fixed resolution";
        // 1x to 7x stay as chosen, and 7x is the largest scale of the shadow map. Anything
        // else is Auto (0), which follows the window.
        check(float(ResolutionMax) == ShadowMaxScale);
        for (int chosen = -1; chosen <= 9; ++chosen)
            check(playResolution(chosen) == (chosen >= 1 && chosen <= 7 ? chosen : 0));
        // Supersampling multiplies the player's resolution. 7x with 4x is 28, below the limit of 32, so
        // the chosen resolution never gives way.
        for (int chosen = 1; chosen <= ResolutionMax; ++chosen)
            for (int factor = 1; factor <= 4; ++factor) check(superScale(chosen, factor, 32) == chosen * factor);
        stage = "shadow softening box spacing";
        // The 6 points of the box are 2 * ShadowSoftWidth / 6 N64 texels apart, so the scale times that many texels of
        // the large map. At most 7/6, because the map stops at 7x. Wider spacing shows streaks.
        check(ShadowMaxScale * 2.0f * ShadowSoftWidth / 6.0f <= 7.0f / 6.0f);
        stage = "shadow softening rule";
        check(softensShadow(LIVE_SHADOW, LIVE_SHADOW, true) && !softensShadow(LIVE_SHADOW, LIVE_SHADOW, false) &&
              !softensShadow(LIVE_SHADOW, 0x100000, true) && !softensShadow(0x410000, LIVE_SHADOW, true));
        for (WideAspect target : {wide_target(1920, 1200), wide_target(3440, 1440), WideAspect{16, 9}}) {
            const float k = wide_scale(target);
            float projection[4][4] = {{1}};
            wide_projection(projection, k);
            for (auto size : {WideAspect{1152, 648}, {3440, 1440}, {0, 0}, {701, 903}, {1920, 1080}}) {
                stage = "widescreen viewport and scissor after resize";
                RenderViewport vp;
                RenderRect clip;
                int m = multiplier(target, size.width, size.height, 32);
                const auto scale = RenderTarget::computeFixedResolutionScale(292, {wideScaleX(target, m, 1), float(m)});
                uint32_t width, height, misalignment;
                RenderTarget::computeScaledSize(292, 216, scale, width, height, misalignment);
                if (!presentArea(target, size.width, size.height, pictureSize(292, scale.x, 1), pictureSize(216, scale.y, 1), vp, clip)) {
                    check(!m && !size.width);
                    continue;
                }
                const auto fit = wide_viewport(target, size.width, size.height);
                check(m * 216 >= vp.height && (m - 1) * 216 < vp.height);
                check(clip.left <= fit.x && clip.top == vp.y && clip.right >= fit.x + fit.width &&
                      clip.bottom == vp.y + vp.height && vp.height == fit.height);
                check(std::abs(clip.left + clip.right - size.width) <= 1 &&
                      std::abs(clip.top + clip.bottom - size.height) <= 1);
                if (size.width == 3440) check(fit.x == (target.width == 146 ? 440 : target.width == 16 ? 457 : 568));
                // Grid and circles in logical pixels, with a camera at the center.
                // Project to the unchanged game grid, then traverse the two fits.
                stage = "widescreen center or edge markers";
                auto x = [&](float dx) { return vp.x + (146 + dx * projection[0][0]) * float(scale.x) * vp.width / width; };
                auto y = [&](float dy) { return vp.y + (108 + dy) * float(scale.y) * vp.height / height; };
                check(std::abs(x(0) - size.width / 2.f) <= .501f && std::abs(y(0) - size.height / 2.f) <= .501f);
                // The game's edge columns 2 and 290. The scale of the target can be up to one pair of columns larger.
                check(std::abs(x(-144*k) - fit.x) < 1.51f && std::abs(x(144*k) - (fit.x + fit.width)) < 1.51f);
                stage = "widescreen grid spacing or circle radius";
                for (int i = -6; i <= 6; i++) {
                    check(std::abs(x(i * 16) - x(0) - (y(i * 16) - y(0))) < 1);
                    for (int j = 0; j < 32; j++) {
                        const float a = float(j * 6.283185307 / 32);
                        const float dx = x(i * 16 + 12 * std::cos(a)) - x(i * 16);
                        const float dy = y(12 * std::sin(a)) - y(0);
                        check(std::abs(std::hypot(dx, dy) - vp.height / 18) < .1f);
                    }
                }

                stage = "widescreen split scissors or dividers";
                const FixedRect mask(8, 0, 290*4, 216*4);
                auto rect = [&](int l, int t, int r, int b, bool fill) {
                    // RDP::fillRect includes the last pixel in fill mode.
                    const int last = fill ? 3 : 0;
                    const FixedRect raw(l*4, t*4, r*4+last, b*4+last);
                    return screenRect<RenderRect>(raw.intersection(mask), width, height, m, fill);
                };
                // view_setupView insets each split edge by one pixel before
                // view_clampRect applies the screen mask. Two players use 80% width.
                const auto left = rect(2, 1, 145, 107, false), right = rect(147, 1, 290, 107, false);
                const auto third = rect(74, 109, 218, 215, false);
                const auto top = rect(30, 1, 262, 107, false), bottom = rect(30, 109, 262, 215, false);
                auto vertical = rect(145, 0, 147, 216, true), horizontal = rect(0, 102, 292, 114, true);
                check(left.right < right.left && left.right + right.left == int(width));
                check(left.top == m && left.bottom == 107*m && right.bottom == left.bottom);
                check(third.left + third.right == int(width) && third.top == 109*m && third.bottom == 215*m);
                check(vertical.right - vertical.left == 3*m && std::abs(vertical.left + vertical.right - int(width)) <= 1);
                check(horizontal.bottom - horizontal.top == 13*m && horizontal.left == left.left &&
                      horizontal.right == right.right);
                stage = "widescreen divider leaves a gap after resize";
                check(vertical.left <= left.right && vertical.right >= right.left &&
                      vertical.top == 0 && vertical.bottom == int(height));
                check(horizontal.top <= left.bottom && horizontal.bottom >= third.top);
                check(top.bottom < bottom.top && horizontal.top <= top.bottom && horizontal.bottom >= bottom.top &&
                      horizontal.left <= top.left && horizontal.right >= top.right);
                // Both depth and color clear in fill mode. Exercise the inclusive
                // endpoint and scissor intersection used by the framebuffer renderer.
                stage = "incomplete widescreen depth or pause clear";
                const auto clear = rect(2, 0, 290, 216, true), pause = rect(0, 0, 292, 216, true);
                check(clear.left == left.left && clear.right == right.right && clear.top == 0 &&
                      clear.bottom == int(height) && clear.right + clear.left == int(width));
                check(clear.left == pause.left && clear.top == pause.top &&
                      clear.right == pause.right && clear.bottom == pause.bottom);
                stage = "HUD edge distance, tile join or shadow";
                for (int origin : {0, 73, 146, 219, 292}) {
                    ConkerPlacement art{};
                    art.origin = float(origin);
                    auto tile = [&](int x) {
                        RenderViewport r;
                        placeArt(r, art, FixedRect(x*4, 0, (x+8)*4, 32), float(width), float(m));
                        return r;
                    };
                    auto a = tile(origin-4), b = tile(origin+4), shadow = tile(origin-3);
                    check(a.width == 8*m && a.x+a.width == b.x && shadow.x == a.x+m);
                    check(std::abs(a.x + 4*m - origin*float(width)/292) <= .501f);
                    if (origin == 146) {
                        const auto l = tile(1), r = tile(283);
                        art.edge = -1;
                        check(tile(1).x == 0 && tile(1).width == l.x);
                        art.edge = 1;
                        check(tile(283).x == r.x+r.width && tile(283).x+tile(283).width == width);
                    }
                }
                stage = "HUD split clip or projected anchor";
                for (int i = 0; i < 4; ++i) {
                    ConkerPlacement art{};
                    art.left = i%2 * 146;
                    art.right = art.left + 146;
                    art.top = i/2 * 108;
                    art.bottom = art.top + 108;
                    art.origin = art.left + 22.25f;
                    auto scissor = clear;
                    clipArt(scissor, art, width, m);
                    check((i%2 ? scissor.left : scissor.right) == int(width/2));
                    check((i/2 ? scissor.top : scissor.bottom) == 108*m);
                    check(std::abs(art.origin*m + artShift(art, width, m) - art.origin*width/292) < .001f);
                }
                printf("grid %dx%d fit %d,%d %dx%d target %ux%u clear [%d,%d) divider %dx%d\n",
                       size.width, size.height, clip.left, clip.top, int(vp.width), int(vp.height), width, height,
                       clear.left, clear.right, vertical.right-vertical.left, horizontal.bottom-horizontal.top);
            }
        }
    }
}

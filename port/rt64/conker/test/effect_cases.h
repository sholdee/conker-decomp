// The screen effects at the swap: the greyscale rule and the area of the CPU's changes.
#pragma once
#include "../../screen_effects.h"
#include "render/rt64_render_target.h"
#include <cmath>
#include <stdexcept>
#include <vector>

namespace RT64::Conker {
    inline void probeScreenEffects() {
        const char *stage = "greyscale pixel";
        auto check = [&](bool ok) { if (!ok) throw std::runtime_error(stage); };
        // 5-5-5-1: red 15..11, green 10..6, blue 5..1, alpha 0. Grey: red and blue take green.
        for (uint32_t p = 0; p < 0x10000; ++p) {
            const uint32_t g = (p >> 6) & 31;
            check(greyPixel(uint16_t(p)) == uint16_t((g << 11) | (g << 6) | (g << 1) | (p & 1)));
        }

        // A frame in RT64's RAM order: each 32-bit word in host order, so pixel i is at 2 * (i ^ 1).
        const uint32_t count = 292 * 216;
        std::vector<uint16_t> colour(count), grey(count);
        uint32_t seed = 12345;
        for (uint32_t i = 0; i < count; ++i) {
            seed = seed * 1103515245u + 12345u;
            colour[i] = uint16_t(seed >> 16);
            grey[i] = greyPixel(colour[i]);
        }
        auto ram = [&](const std::vector<uint16_t> &pixels) {
            std::vector<uint8_t> bytes(2 * pixels.size());
            for (uint32_t i = 0; i < pixels.size(); ++i) memcpy(&bytes[2 * (i ^ 1)], &pixels[i], 2);
            return bytes;
        };
        const auto old = ram(colour);
        stage = "greyscale of the whole frame";
        check(greysFrame(old.data(), grey.data(), count));
        stage = "greyscale read in RAM order";
        std::vector<uint16_t> swapped(count);
        for (uint32_t i = 0; i < count; ++i) swapped[i] = grey[i ^ 1];
        check(!greysFrame(old.data(), swapped.data(), count));
        stage = "a frame greyed in part";
        std::vector<uint16_t> part = colour;
        for (uint32_t i = 0; i < count / 2; ++i) part[i] = grey[i];
        check(!greysFrame(old.data(), part.data(), count));
        stage = "a greyed frame with one other change";
        std::vector<uint16_t> other = grey;
        other[count / 3] ^= 0x0800;
        check(!greysFrame(old.data(), other.data(), count));
        stage = "an unchanged frame";
        check(!greysFrame(old.data(), colour.data(), count));
        const auto already = ram(grey);
        check(!greysFrame(already.data(), grey.data(), count));

        for (WideAspect target : {wide_target(1920, 1080), wide_target(2560, 1440), wide_target(1920, 1200)}) {
            const float k = wide_scale(target);
            for (float m : {1.0f, 3.0f, 6.0f, 8.0f}) {
                const auto wide = RenderTarget::computeFixedResolutionScale(292, {wideScaleX(target, int(m), 1), m});
                uint32_t width, height, misalignment;
                RenderTarget::computeScaledSize(292, 216, wide, width, height, misalignment);
                float left, columns;
                stage = "CPU changes of a wide screen image take the whole width";
                for (uint32_t address : {0x100000u, 0x200000u, 0x300000u}) {
                    changeColumns(address, 292, float(wide.x), float(wide.y), left, columns);
                    check(left == 0.0f && std::abs(columns - float(width)) <= 1.0f);
                }
                stage = "CPU changes of another image stay centered";
                changeColumns(0x410000, 292, float(wide.x), float(wide.y), left, columns);
                check(columns == 292 * float(wide.y) && left == (292 * float(wide.x) - columns) / 2);
                changeColumns(LIVE_SHADOW, 64, float(wide.x), float(wide.y), left, columns);
                check(columns == 64 * float(wide.y) && left == (64 * float(wide.x) - columns) / 2);
                stage = "CPU changes at the original aspect";
                changeColumns(0x100000, 292, m, m, left, columns);
                check(left == 0.0f && columns == 292 * m);
            }
        }

        // The present thread (rt64_present_queue.cpp, threadLoop) takes the presents in order. It skips one when
        // another present waits behind it, or when the swap chain is empty. scanout already gave the RAM copy and
        // its hash the grey bytes, so a greyed frame must grey the target even when RT64 skips its present.
        struct Queued { bool grey, scratch; };
        auto greyed = [&](const std::vector<Queued> &presents, size_t waiting, bool emptySwapChain) {
            int count = 0;
            for (size_t i = 0; i < presents.size(); ++i) {
                const bool skipped = (i + 1 < waiting) || emptySwapChain;
                count += greysTarget(presents[i].grey, presents[i].scratch, skipped);
            }
            return count;
        };
        stage = "a greyed frame that RT64 shows";
        check(greyed({{true, false}}, 1, false) == 1);
        stage = "a greyed frame skipped for a present behind it";
        check(greyed({{true, false}, {false, false}}, 2, false) == 1);
        check(greyed({{true, false}, {true, false}}, 2, false) == 2);
        stage = "a greyed frame skipped for an empty swap chain";
        check(greyed({{true, false}}, 1, true) == 1);
        stage = "no grey for other presents";
        check(greyed({{false, false}, {false, true}, {true, true}}, 3, false) == 0);
        check(greyed({{false, false}, {true, true}}, 1, true) == 0);
    }
}

// A made font for the tests of "Sharper text" (letter_cases.h, live_probe.cpp).
#pragma once
#include "../rt64_conker_letters.h"

namespace RT64::Conker {
    // A font in the form of the ROM: FontLetters squares of 5 texels. Each row of 5 columns is the empty one and 4 texels.
    inline std::vector<uint8_t> madeFont() {
        std::vector<uint8_t> font;
        for (size_t i = 0; i < FontLetters; ++i) {
            font.insert(font.end(), {4, 4, 0, 0, 0, 0, 0, 13});
            for (int y = 0; y < 5; ++y) font.push_back(uint8_t((i % 15 + 1) << 4 | 3));
        }
        return font;
    }
}

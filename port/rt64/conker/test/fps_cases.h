// Included by the GPU-free GBI probe: the numbers and the text of Show FPS (show_fps.h). The menu cases
// (menu_cases.h) test the counting and the draw hook.
#pragma once
#include "../../show_fps.h"

#include <cstdio>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace RT64::Conker {
    // Play for some seconds: pictures of the display at a rate, pictures of the game at another one, each up to jitter
    // milliseconds late. A picture of either kind inside [gapStart, gapEnd) does not come. Return each new text with its time.
    struct FpsRun {
        double display, game, jitter = 0, gapStart = -1, gapEnd = -1, length = 20;
        double later = 0;         // The rate of the display after 10 seconds, if not 0.
        double (*lead)(int) = [](int) { return 0.0; }; // RT64 draws the picture so many seconds before the display takes it.

        std::vector<std::pair<double, std::string>> texts() const {
            FpsMeter meter;
            const std::chrono::steady_clock::time_point zero{std::chrono::hours(1)};
            auto at = [&](double s) { return zero + std::chrono::nanoseconds(int64_t(s * 1e9)); };
            uint32_t seed = 1;
            auto late = [&] {
                seed = seed * 1103515245 + 12345;
                return jitter / 1000 * double(seed >> 16 & 0x7FFF) / 0x7FFF;
            };
            auto gap = [&](double s) { return s >= gapStart && s < gapEnd; };
            std::vector<std::pair<double, std::string>> out;
            int games = 0;
            double nextGame = 0;
            int picture = 0;
            for (double due = 0; due < length; due += 1 / (later && due >= 10 ? later : display)) {
                const double now = due + late();
                while (nextGame <= now) {
                    if (!gap(games / game)) meter.game(1, at(nextGame));
                    ++games;
                    nextGame = std::max(games / game + late(), nextGame);
                }
                if (gap(due)) continue;
                const std::string before = meter.text;
                meter.update(at(now - lead(picture++))); // The draw of this picture, then its present.
                meter.shown(1, at(now));
                if (meter.text != before) out.push_back({now, meter.text});
            }
            return out;
        }
    };

    inline void probeFps() {
        auto fail = [](const std::string &what) { throw std::runtime_error("show FPS: " + what); };
        // A steady rate gives one text for the whole time, also when each picture is up to 3 ms late. 240 Hz with the
        // frame rates of its slider, 165 Hz with every 2nd refresh (82.5), 59.94 Hz, and play without interpolation.
        struct Steady { double display, game; const char *text; };
        for (const auto &[display, game, text] : {Steady{80, 30, "80 fps, game 30"}, {120, 30, "120 fps, game 30"},
                {240, 30, "240 fps, game 30"}, {60, 30, "60 fps, game 30"}, {48, 30, "48 fps, game 30"},
                {59.94, 29.97, "60 fps, game 30"}, {30, 30, "30 fps, game 30"}, {240, 20, "240 fps, game 20"}}) {
            for (double jitter : {0.0, 1.0, 3.0}) {
                const auto texts = FpsRun{display, game, jitter}.texts();
                // The first text comes from half a second. A whole second can correct it once.
                if (texts.empty() || texts.size() > 2 || texts.back().second != text || texts[0].first < 0.5 ||
                    texts[0].first > 0.6 || texts.back().first > 1.2 || (!jitter && texts.size() != 1))
                    fail(std::string(text) + ": " + std::to_string(texts.size()) + " texts, first " +
                         (texts.empty() ? "none" : texts[0].second));
            }
        }
        // Between two whole numbers: one of them, and it stays.
        for (double display : {82.5, 72.5, 55.4, 36.5}) {
            for (double jitter : {0.0, 1.0, 3.0}) {
                std::set<std::string> texts;
                const auto all = FpsRun{display, 30, jitter}.texts();
                for (const auto &[time, text] : all) texts.insert(text);
                if (all.size() > 2) fail("the text at " + std::to_string(display) + " changes " +
                                         std::to_string(all.size()) + " times");
                for (const auto &text : texts)
                    if (std::abs(std::stod(text) - display) > 1) fail(std::to_string(display) + " shows " + text);
            }
        }
        // A steady rate while the time between draw and present changes.
        {
            FpsRun run{240, 30};
            run.lead = [](int i) { return i % 481 < 240 || i % 481 == 480 ? 0.0037 : 0.0005; };
            run.length = 60;
            const auto all = run.texts();
            if (all.size() != 1 || all[0].second != "240 fps, game 30")
                fail("a changing time before the present: " + std::to_string(all.size()) + " texts");
        }
        // A real change of 1 or more shows after at most 1.5 seconds and three pictures, and then the number stays right.
        for (const auto &[before, after] : {std::pair{80.0, 78.0}, {80, 79}, {240, 239}, {78, 80}, {240, 235}, {240, 238}, {60, 58}, {80, 60}, {80, 30}}) {
            for (int kind : {0, 1, 2}) {
                FpsRun run{before, 30, kind == 1 ? 1.0 : 0.0, -1, -1, 20, after};
                if (kind == 2) run.lead = [](int i) { return std::min(5e-6 * i, 3e-3); };
                const auto all = run.texts();
                double right = 0; // The time of the last change of the text.
                for (const auto &[time, text] : all) right = time;
                if (all.empty() || std::stoi(all.back().second) != int(after) || right > 11.501 + 3 / after)
                    fail(std::to_string(before) + " to " + std::to_string(after) + ": " +
                         (all.empty() ? "no text" : all.back().second) + " at " + std::to_string(right));
            }
        }
        // 240, then 120 pictures in 503, 500 and 503 ms again and again: 239.04 on average, and each second gives 239.28 or
        // 238.57. And a display that loses about one picture each second. The number is never wrong by 0.75 or
        // more against the last whole second for longer than 2 seconds.
        for (int lost : {0, 80, 240}) {
            FpsMeter meter;
            const std::chrono::steady_clock::time_point zero{std::chrono::hours(1)};
            std::vector<double> shown;
            uint32_t seed = 1;
            double now = 0, right = 0;
            for (int i = 0; now < 60; ++i) {
                const auto time = zero + std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::duration<double>(now));
                meter.update(time);
                seed = seed * 1103515245 + 12345;
                if (!lost || (seed >> 16) % uint32_t(lost)) {
                    meter.shown(1, time);
                    shown.push_back(now);
                }
                const double rate = double(std::count_if(shown.begin(), shown.end(), [&](double t) { return t > now - 1; }));
                if (meter.text[0] != '-' && std::abs(std::stod(meter.text) - rate) < 1.75) right = now; // The count of a second is a whole number.
                if (now - right > 2) fail("wrong for 2 seconds: " + meter.text + " at " + std::to_string(rate));
                now += (now < 5 ? 0.5 : i / 120 % 3 == 1 ? 0.5 : 0.503) / 120;
            }
            if (!lost && std::stoi(meter.text) != 239) fail("239.04 shows " + meter.text);
        }
        // A gap of 100 ms shows in both numbers at the next change of the text, and is gone 1.5 seconds later.
        {
            const auto texts = FpsRun{80, 30, 0, 5, 5.1}.texts();
            // The two numbers can be right again at different updates.
            if (texts.size() < 3 || texts.size() > 4 || texts[1].first > 5.7 || texts.back().first > 6.7 ||
                texts.back().second != texts[0].second) fail("a gap of 100 ms: " + std::to_string(texts.size()) + " texts");
            const int display = std::stoi(texts[1].second), game = std::stoi(texts[1].second.substr(texts[1].second.rfind(' ')));
            if (display < 71 || display > 73 || game < 26 || game > 28) fail("a gap of 100 ms shows " + texts[1].second);
        }
        // A game that stops while the display goes on goes down to 0. A stop of both shows at the next picture.
        {
            FpsMeter meter;
            const std::chrono::steady_clock::time_point zero{std::chrono::hours(1)};
            auto at = [&](int ms) { return zero + std::chrono::milliseconds(ms); };
            if (meter.text != "-- fps, game --") fail("the text before the first number");
            for (int ms = 0; ms < 4000; ms += 10) {
                if (ms < 1000 && ms % 50 == 0) meter.game(1, at(ms));
                meter.update(at(ms));
                meter.shown(1, at(ms));
                if (ms == 900 && meter.text != "100 fps, game 20") fail("20 game pictures: " + meter.text);
            }
            if (meter.text != "100 fps, game 0") fail("a stopped game: " + meter.text);
            // The menu: the text stays, and the time of the menu does not count.
            meter.pause();
            if (meter.text != "100 fps, game 0") fail("the text changes in the menu");
            for (int ms = 60000; ms < 60600; ms += 10) {
                if (ms % 50 == 0) meter.game(1, at(ms));
                meter.update(at(ms));
                meter.shown(1, at(ms));
            }
            if (meter.text != "100 fps, game 20" && meter.text != "100 fps, game 21" && meter.text != "100 fps, game 19")
                fail("after the menu: " + meter.text);
            if (meter.pictures() != 460 || meter.games() != 32) fail("the totals");
        }
        // The letters: each one of the text has a shape of 45 dots, and no two are equal.
        std::set<std::string> shapes;
        const std::string letters = "0123456789-,aefgmps";
        for (char c : letters) {
            const std::string shape = fpsGlyph(c);
            if (shape.size() != GlyphWidth * GlyphHeight || shape == fpsGlyph(' ')) fail(std::string("the letter ") + c);
            shapes.insert(shape);
        }
        if (shapes.size() != letters.size()) fail("two equal letters");
        // The rectangles: inside the window at every size, no two of one color on the same pixel, the letters inside the
        // edge, and the dots of the shapes. The size of a dot follows the window. 0: no text.
        struct Size { int width, height, dot; };
        for (const Size &size : {Size{292, 216, 1}, {640, 480, 1}, {876, 648, 2}, {1152, 648, 2},
                {1920, 1080, 3}, {2560, 1440, 4}, {2044, 1512, 4}, {3840, 2160, 6}, {256, 1080, 2}, {98, 1080, 1},
                {97, 1080, 0}, {400, 12, 1}, {400, 11, 0}, {1, 1, 0}}) {
            const int width = size.width, height = size.height, dot = size.dot;
            const std::string text = "240 fps, game 30";
            const FpsPicture picture(text, width, height);
            std::vector<uint8_t> pixels(size_t(width) * height);
            auto fill = [&](const std::vector<FpsRect> &rects, uint8_t color) {
                for (const auto &r : rects) {
                    if (r.left < 0 || r.top < 0 || r.right > width || r.bottom > height || r.left >= r.right || r.top >= r.bottom)
                        fail("a rectangle outside the window");
                    for (int y = r.top; y < r.bottom; ++y)
                        for (int x = r.left; x < r.right; ++x) {
                            if (pixels[size_t(y) * width + x] == color) fail("a pixel twice");
                            pixels[size_t(y) * width + x] = color;
                        }
                }
            };
            fill(picture.edge, 1);
            fill(picture.letters, 2);
            if (picture.edge.size() + picture.letters.size() > 200) fail("too many rectangles");
            if (!dot) { // The text does not fit.
                if (!picture.edge.empty() || !picture.letters.empty()) fail("a text at " + std::to_string(width));
                continue;
            }
            const int left = width - (int(text.size()) * (GlyphWidth + 1) + 2) * dot;
            for (int y = 0; y < height; ++y)
                for (int x = 0; x < width; ++x) {
                    const int column = (x - left) / dot - 1, row = y / dot - 2;
                    auto dotAt = [&](int c, int r) {
                        return x >= left && c >= 0 && r >= 0 && r < GlyphHeight && c / (GlyphWidth + 1) < int(text.size()) &&
                               c % (GlyphWidth + 1) < GlyphWidth &&
                               fpsGlyph(text[c / (GlyphWidth + 1)])[r * GlyphWidth + c % (GlyphWidth + 1)] == '#';
                    };
                    bool touches = false;
                    if (x >= left && y / dot >= 1)
                        for (int dy = -1; dy <= 1; ++dy)
                            for (int dx = -1; dx <= 1; ++dx) touches |= dotAt(column + dx, row + dy);
                    const int want = dotAt(column, row) ? 2 : touches ? 1 : 0;
                    if (pixels[size_t(y) * width + x] != want)
                        fail("the pixel " + std::to_string(x) + "," + std::to_string(y) + " at " + std::to_string(height));
                }
        }
        printf("show FPS passed\n");
    }
}

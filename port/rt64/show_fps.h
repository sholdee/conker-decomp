// "Show FPS": the numbers, the text and its rectangles, without RT64. live_menu.h draws them in RT64's
// window over the finished picture. conker/test/fps_cases.h runs this part without a GPU.
#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace RT64::Conker {
    // The two numbers over the last second: the pictures that the display got, and the finished pictures of the game.
    // The text changes every half second, so that it is readable and still shows a short drop.
    class FpsMeter {
        using Time = std::chrono::steady_clock::time_point;
        struct Mark {
            Time at{}, picture{}, game{}; // The last picture that the display took, and that the game finished. Zero: none.
            uint64_t pictures = 0, games = 0;
        };
        Mark now, marks[2]; // marks: the last two changes of the text, the older one first.
        int count = 0;

        // One number of the text: the rate, rounded. A rate between two whole numbers (82.5 pictures at every second
        // refresh of 165 Hz) would change the text all the time, so a number stays while it is wrong by less than 0.75.
        class Number {
            long value = 0;

        public:
            std::string set(uint64_t n, double seconds) {
                const double rate = n && seconds > 0 ? double(n) / seconds : 0;
                if (std::abs(rate - double(value)) >= 0.75) value = std::lround(rate);
                return std::to_string(value);
            }
        };
        Number display, gameNumber;

        static double seconds(Time from, Time to) { return std::chrono::duration<double>(to - from).count(); }

        // The time of n pictures. The text changes at a draw, but the pictures of the game and of the display come at
        // their own times, so measure from picture to picture. Without that, a steady 30 would change between 29 and
        // 31. When the next picture is late, the time until now counts too: then the rate is at most n + 1 pictures in
        // that time.
        static double span(uint64_t n, const Mark &from, const Mark &to, Time Mark::*last) {
            const Time start = from.*last == Time{} ? from.at : from.*last;
            return std::max(seconds(start, to.*last), seconds(start, to.at) * double(n) / double(n + 1));
        }

    public:
        static constexpr std::chrono::milliseconds step{500};

        std::string text = "-- fps, game --"; // Before the first half second.

        uint64_t pictures() const { return now.pictures; }
        uint64_t games() const { return now.games; }

        void shown(uint64_t n, Time time) { // time: of the last of them.
            now.pictures += n;
            now.picture = time;
        }
        void game(uint64_t n, Time time) {
            now.games += n;
            now.game = time;
        }

        // The menu holds the game. Keep the text, and measure again from the next update.
        void pause() {
            count = 0;
            now.picture = now.game = {};
        }

        // Call it before each picture is drawn, after shown() for the picture before it.
        void update(Time time) {
            now.at = time;
            if (now.picture == Time{}) return; // Measure from a picture on.
            if (count && time - marks[count - 1].at < step) return;
            if (count) {
                const uint64_t pictures = now.pictures - marks[0].pictures, games = now.games - marks[0].games;
                text = display.set(pictures, span(pictures, marks[0], now, &Mark::picture)) + " fps, game " +
                       gameNumber.set(games, span(games, marks[0], now, &Mark::game));
            }
            if (count == 2) marks[0] = marks[1];
            else count++;
            marks[count - 1] = now;
        }
    };

    // The letters of the text, 5 by 9 dots, row by row. The last two rows are below the line (g, p and the comma).
    constexpr int GlyphWidth = 5, GlyphHeight = 9;
    inline const char *fpsGlyph(char c) {
        switch (c) {
        case '0': return ".###." "#...#" "#...#" "#...#" "#...#" "#...#" ".###." "....." ".....";
        case '1': return "..#.." ".##.." "..#.." "..#.." "..#.." "..#.." ".###." "....." ".....";
        case '2': return ".###." "#...#" "....#" "..##." ".#..." "#...." "#####" "....." ".....";
        case '3': return ".###." "#...#" "....#" "..##." "....#" "#...#" ".###." "....." ".....";
        case '4': return "#..#." "#..#." "#..#." "#####" "...#." "...#." "...#." "....." ".....";
        case '5': return "#####" "#...." "####." "....#" "....#" "#...#" ".###." "....." ".....";
        case '6': return ".###." "#...." "#...." "####." "#...#" "#...#" ".###." "....." ".....";
        case '7': return "#####" "....#" "...#." "...#." "..#.." "..#.." "..#.." "....." ".....";
        case '8': return ".###." "#...#" "#...#" ".###." "#...#" "#...#" ".###." "....." ".....";
        case '9': return ".###." "#...#" "#...#" ".####" "....#" "....#" ".###." "....." ".....";
        case '-': return "....." "....." "....." ".###." "....." "....." "....." "....." ".....";
        case ',': return "....." "....." "....." "....." "....." ".##.." ".##.." "..#.." ".#...";
        case 'a': return "....." "....." ".###." "....#" ".####" "#...#" ".####" "....." ".....";
        case 'e': return "....." "....." ".###." "#...#" "#####" "#...." ".###." "....." ".....";
        case 'f': return "..##." ".#..." "####." ".#..." ".#..." ".#..." ".#..." "....." ".....";
        case 'g': return "....." "....." ".####" "#...#" "#...#" "#...#" ".####" "....#" ".###.";
        case 'm': return "....." "....." "##.#." "#.#.#" "#.#.#" "#.#.#" "#.#.#" "....." ".....";
        case 'p': return "....." "....." "####." "#...#" "#...#" "#...#" "####." "#...." "#....";
        case 's': return "....." "....." ".####" "#...." ".###." "....#" "####." "....." ".....";
        default:  return "....." "....." "....." "....." "....." "....." "....." "....." ".....";
        }
    }

    struct FpsRect {
        int left, top, right, bottom;
    };

    // The rectangles of a text in the top right corner of a window, in pixels: the dark edge, then the letters. The game
    // has its health at the top left and its text further down. The size follows the window, not the resolution of
    // RT64: 2 pixels for a dot at 648 lines, 3 at 1080, 6 at 2160. In a narrow window a dot is smaller, and a text that does
    // not fit at 1 pixel is not drawn. So nothing is outside the window, as Vulkan demands.
    struct FpsPicture {
        std::vector<FpsRect> edge, letters;

        FpsPicture() = default;
        FpsPicture(const std::string &text, int width, int height) {
            // One dot of edge on each side of the letters, and one dot between the edge and the window's border.
            const int columns = int(text.size()) * (GlyphWidth + 1) + 1, rows = GlyphHeight + 2;
            const int dot = std::min({std::max(1, (height + 180) / 360), width / (columns + 1), height / (rows + 1)});
            if (dot < 1) return;
            const int x0 = width - (columns + 1) * dot, y0 = dot;
            std::vector<uint8_t> light(size_t(columns) * rows), dark(light.size());
            for (size_t i = 0; i < text.size(); ++i) {
                const char *glyph = fpsGlyph(text[i]);
                for (int y = 0; y < GlyphHeight; ++y) {
                    for (int x = 0; x < GlyphWidth; ++x) {
                        if (glyph[y * GlyphWidth + x] != '#') continue;
                        const int column = int(i) * (GlyphWidth + 1) + 1 + x, row = y + 1;
                        light[row * columns + column] = 1;
                        for (int dy = -1; dy <= 1; ++dy)
                            for (int dx = -1; dx <= 1; ++dx) dark[(row + dy) * columns + column + dx] = 1;
                    }
                }
            }
            auto cut = [&](std::vector<uint8_t> &dots, std::vector<FpsRect> &out) {
                for (int y = 0; y < rows; ++y) {
                    for (int x = 0; x < columns; ++x) {
                        if (!dots[y * columns + x]) continue;
                        int right = x, bottom = y + 1;
                        while (right < columns && dots[y * columns + right]) right++;
                        // Take equal dots of the rows below too, so that the text needs few rectangles.
                        while (bottom < rows && std::all_of(&dots[bottom * columns + x], &dots[bottom * columns + x] + (right - x),
                                                            [](uint8_t d) { return d != 0; })) bottom++;
                        for (int row = y; row < bottom; ++row)
                            std::fill_n(&dots[row * columns + x], right - x, uint8_t(0));
                        out.push_back({x0 + x * dot, y0 + y * dot, x0 + right * dot, y0 + bottom * dot});
                    }
                }
            };
            cut(dark, edge);
            cut(light, letters);
        }
    };
}

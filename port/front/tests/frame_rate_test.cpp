// The frame rate of interpolation in RT64 play (ADR 0023): every k-th refresh of the display.
#include "frame_rate.h"

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

#define REQUIRE(test) do { if (!(test)) throw std::runtime_error(#test); } while (0)

int main() {
    try {
        // The saved rate of 60 on common displays.
        REQUIRE(refreshStep(60, 60) == 1 && shownFrameRate(60, 1) == 60);
        REQUIRE(refreshStep(120, 60) == 2 && shownFrameRate(120, 2) == 60);
        REQUIRE(refreshStep(144, 60) == 2 && shownFrameRate(144, 2) == 72);
        REQUIRE(refreshStep(165, 60) == 3 && shownFrameRate(165, 3) == 55);
        REQUIRE(refreshStep(240, 60) == 4 && shownFrameRate(240, 4) == 60);
        REQUIRE(refreshStep(240, 120) == 2 && refreshStep(240, 80) == 3 && refreshStep(240, 240) == 1);
        REQUIRE(refreshStep(240, 1000) == 1 && refreshStep(60, 120) == 1);
        // The nearest even rate, not round(refresh / rate): a saved 98 at 240 Hz is 18 from 80 and
        // 22 from 120. At an equal distance the higher rate wins, as 72 fps for 60 at 144 Hz.
        REQUIRE(refreshStep(240, 98) == 3 && refreshStep(144, 100) == 2 && refreshStep(240, 100) == 2);
        REQUIRE(refreshStep(240, 70) == 3 && refreshStep(240, 71) == 3 && refreshStep(240, 50) == 5);
        // Every saved rate on every display: no other step of a rate above 30 comes nearer.
        for (unsigned hz = 31; hz <= 1000; ++hz)
            for (unsigned rate = 31; rate <= 1000; ++rate) {
                const unsigned k = refreshStep(hz, rate);
                REQUIRE(k >= 1 && shownFrameRate(hz, k) > 30);
                const double distance = std::abs(double(hz) / k - rate);
                for (unsigned other = 1; shownFrameRate(hz, other) > 30; ++other)
                    REQUIRE(other == k || std::abs(double(hz) / other - rate) >= distance);
            }
        // Only rates above 30: 240 / 8 is 30, so a saved 31 gives every 7th refresh (34 fps).
        REQUIRE(refreshStep(240, 31) == 7 && shownFrameRate(240, 7) == 34);
        REQUIRE(refreshStep(60, 31) == 1 && refreshStep(144, 31) == 4 && refreshStep(165, 31) == 5);
        // Match refresh rate (0), an unknown display (0) and a low display: every refresh.
        REQUIRE(refreshStep(240, 0) == 1 && refreshStep(0, 60) == 1 && refreshStep(0, 0) == 1);
        REQUIRE(refreshStep(30, 60) == 1 && refreshStep(24, 31) == 1 && refreshStep(50, 31) == 1);

        // The positions of the menu's slider, lowest first.
        REQUIRE(evenFrameRates(60) == std::vector<int>({60}));
        REQUIRE(evenFrameRates(120) == std::vector<int>({40, 60, 120}));
        REQUIRE(evenFrameRates(144) == std::vector<int>({36, 48, 72, 144}));
        REQUIRE(evenFrameRates(165) == std::vector<int>({33, 41, 55, 83, 165}));
        REQUIRE(evenFrameRates(240) == std::vector<int>({34, 40, 48, 60, 80, 120, 240}));
        REQUIRE(evenFrameRates(0).empty() && evenFrameRates(30).empty() && evenFrameRates(1001).empty());
        // A saved position gives the same refresh step again, on every display up to the clock's limit.
        for (unsigned hz = 31; hz <= 1000; ++hz) {
            unsigned k = 0;
            for (int rate : evenFrameRates(hz)) {
                const unsigned step = refreshStep(hz, rate);
                REQUIRE(shownFrameRate(hz, step) == rate && rate > 30);
                REQUIRE(!k || step < k); // each position is another step
                k = step;
            }
            REQUIRE(k == 1);
        }
        // The line below the menu's slider.
        REQUIRE(refreshText(240, 4) == "Every 4th refresh of this 240 Hz display.");
        REQUIRE(refreshText(144, 2) == "Every 2nd refresh of this 144 Hz display.");
        REQUIRE(refreshText(165, 3) == "Every 3rd refresh of this 165 Hz display.");
        REQUIRE(refreshText(240, 1) == "Every refresh of this 240 Hz display.");
        // With a modern control, the saved step does not count. A display that has no in-between pictures says so.
        for (unsigned step : {1u, 4u})
            REQUIRE(refreshText(240, step, true) == "Every refresh (240 Hz): modern controls.");
        REQUIRE(refreshText(30, 1, true) == refreshText(30, 1) && refreshText(0, 1, true) == refreshText(0, 1));
        REQUIRE(refreshText(1000, 11) == "Every 11th refresh of this 1000 Hz display.");
        REQUIRE(refreshText(1000, 21) == "Every 21st refresh of this 1000 Hz display.");
        REQUIRE(refreshText(1000, 22) == "Every 22nd refresh of this 1000 Hz display.");
        REQUIRE(refreshText(0, 1) == "The refresh rate of this display is unknown.");
        REQUIRE(refreshText(30, 1) == "RT64 draws no in-between pictures on this 30 Hz display.");
        REQUIRE(refreshText(1001, 1) == "RT64 draws no in-between pictures on this 1001 Hz display.");
        std::puts("frame rate cases passed");
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    return 0;
}

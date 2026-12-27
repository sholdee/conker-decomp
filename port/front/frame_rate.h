#pragma once

#include <string>
#include <vector>

// The frame rate of interpolation in RT64 play (ADR 0023). RT64 shows a picture on every k-th refresh of
// the display, so each shown picture lies on a refresh and has the pose of that moment. The game makes a picture about
// every 2 fields (30 per second), so a rate of 30 or less leaves no in-between picture: only rates above 30 count.
// Header only, because RT64's inproc.cpp, the menu and the tests all use it.

// The real rate of a refresh step, rounded to whole frames per second. The menu shows and saves this number.
inline int shownFrameRate(unsigned refresh, unsigned step) {
    return int((refresh + step / 2) / step);
}

// k for a saved rate: the step whose real rate refresh / k lies nearest to the rate, among the
// steps with a real rate above 30. At an equal distance the higher rate wins (72 fps for 60 at 144 Hz). A rate of 0
// matches the display. An unknown display rate gives 1, and the clock of RT64 holds every picture there anyway.
inline unsigned refreshStep(unsigned refresh, unsigned rate) {
    if (!refresh || !rate) return 1;
    unsigned best = 1;
    // |refresh / k - rate| compared without division: |refresh - rate k| / k. Not "far", a macro of windows.h.
    auto away = [&](unsigned k) { return refresh > rate * k ? refresh - rate * k : rate * k - refresh; };
    for (unsigned k = 2; shownFrameRate(refresh, k) > 30; ++k)
        if (static_cast<unsigned long long>(away(k)) * best < static_cast<unsigned long long>(away(best)) * k) best = k;
    return best;
}

// The rates that the menu offers on this display, lowest first. None for an unknown display rate or one that RT64's
// clock refuses (30 Hz or less, above 1000 Hz).
inline std::vector<int> evenFrameRates(unsigned refresh) {
    std::vector<int> rates;
    if (refresh > 1000) return rates;
    for (unsigned k = 1; shownFrameRate(refresh, k) > 30; ++k) {
        // Near 1000 Hz two steps can round to the same rate. The saved rate then gives the smaller step.
        if (rates.empty() || rates.front() != shownFrameRate(refresh, k))
            rates.insert(rates.begin(), shownFrameRate(refresh, k));
    }
    return rates;
}

// The line below the menu's slider, for the step that RT64 uses. looks: a modern control is on, so RT64 play shows every
// refresh, whatever the player saved, and the line gives this reason.
inline std::string refreshText(unsigned refresh, unsigned step, bool looks = false) {
    if (!refresh) return "The refresh rate of this display is unknown.";
    const std::string display = "this " + std::to_string(refresh) + " Hz display";
    if (refresh <= 30 || refresh > 1000) return "RT64 draws no in-between pictures on " + display + ".";
    if (looks) return "Every refresh (" + std::to_string(refresh) + " Hz): modern controls.";
    if (step <= 1) return "Every refresh of " + display + ".";
    const unsigned last = step % 10, tens = step / 10 % 10;
    const char *suffix = tens == 1 || last > 3 || !last ? "th" : last == 1 ? "st" : last == 2 ? "nd" : "rd";
    return "Every " + std::to_string(step) + suffix + " refresh of " + display + ".";
}

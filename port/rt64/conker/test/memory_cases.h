// Card memory: the estimate, the budget and the supersampling factor that runs. Pure functions of
// wide_present.h, so the cases need no card and no RT64.
#pragma once
#include "../../wide_present.h"
#include <cstdint>
#include <stdexcept>

namespace RT64::Conker {
    inline void probeCardMemory() {
        auto check = [](bool ok) { if (!ok) throw std::runtime_error("card memory"); };
        // The estimate stays above each measured run on a card: the scale of the window or the
        // player's resolution, the supersampling factor, the shape, the samples, and the measured MiB (the highest
        // use of the run minus the card use before the game). The first ten runs measured only the start of play, and
        // 7x with 4x and 4x passed 4,779 MiB before a memory guard stopped it. The runs of the second group (card memory 2)
        // played the whole chapter replay, and their highest use comes late in it, when the game uses a fourth color
        // target. 7x with 3x and 2x passed 4,495 MiB there before the guard stopped it. The last four are the highest
        // use of a live change down, when the old and the new targets both exist: 4x to 2x samples at 7x with 2x in a
        // sample of the guard, and late in the replay 4x to 2x again, and 8x to 4x at 4x and at 5x with 2x (the steady
        // use plus the growth of the allocator at that moment). The last two are the start of the frame echo in the
        // hangover scene at 16:9 with 4x supersampling: the peak at 5x, and at
        // 7x the last sample below the limit of the guard. The runs at 16:9 had the picture of version 1.0, which
        // was 1.4 percent narrower.
        const WideAspect wide = wide_target(1152, 648), before182{16, 9}, narrow{}; // narrow: 4:3
        struct Run { int scale, factor; WideAspect shape; int samples; int64_t measured; };
        for (const Run &run : {Run{3, 1, narrow, 1, 209}, Run{3, 2, narrow, 1, 420}, Run{3, 4, narrow, 1, 878}, Run{9, 3, narrow, 1, 2519},
                               Run{3, 1, narrow, 4, 390}, Run{7, 1, narrow, 8, 1018}, Run{3, 1, narrow, 8, 346},
                               Run{3, 2, before182, 1, 509}, Run{3, 1, before182, 8, 334}, Run{7, 4, narrow, 4, 4779},
                               Run{7, 2, narrow, 1, 1006}, Run{7, 2, narrow, 2, 2184}, Run{7, 2, narrow, 4, 3337},
                               Run{7, 3, narrow, 2, 4495}, Run{3, 3, narrow, 2, 1062}, Run{4, 3, narrow, 2, 1625},
                               Run{6, 2, narrow, 2, 1625}, Run{4, 2, narrow, 1, 576}, Run{4, 2, narrow, 4, 1390},
                               Run{4, 2, narrow, 8, 2255}, Run{7, 1, narrow, 4, 971}, Run{7, 2, narrow, 4, 3530},
                               Run{7, 2, narrow, 4, 3676}, Run{4, 2, narrow, 8, 2424}, Run{5, 2, narrow, 8, 3481},
                               Run{5, 4, before182, 1, 2610}, Run{7, 4, before182, 1, 4520}})
            check(scaleMemoryMiB(run.scale, run.factor, 32, run.shape, run.samples) > run.measured);
        // The table: 4:3 and 16:9 at the scales of 876x648, 1920x1080 and 2560x1440, and 7x.
        check(scaleMemoryMiB(3, 1, 32, narrow, 1) == 643 && scaleMemoryMiB(3, 4, 32, narrow, 1) == 1163);
        check(scaleMemoryMiB(5, 4, 32, wide, 1) == 2663 && scaleMemoryMiB(7, 4, 32, wide, 1) == 4634);
        check(scaleMemoryMiB(7, 4, 32, narrow, 4) == 13434 && scaleMemoryMiB(7, 1, 32, narrow, 8) == 2004);
        // More samples never need less, also in the smallest targets.
        for (int scale = 1; scale <= 32; ++scale)
            for (const WideAspect shape : {narrow, wide})
                for (int samples = 1; samples < 8; samples *= 2)
                    check(scaleMemoryMiB(scale, 1, 32, shape, samples) <= scaleMemoryMiB(scale, 1, 32, shape, 2 * samples));
        // The in-between pictures of the frame echo: 354 MiB measured at 5x with 4x supersampling. They fit beside the
        // largest choice without multisampling on 16 GB. On a 6 GiB card 7x with 3x runs, also with them. 7x with 4x is
        // 26 MiB too large there since version 1.1.0.
        check(echoMemoryMiB(5, 4, 32, wide) == 418 && echoMemoryMiB(7, 1, 32, wide) == 111);
        check(scaleMemoryMiB(7, 4, 32, wide, 1) + echoMemoryMiB(7, 4, 32, wide) <= cardBudgetMiB(16304));
        check(scaleMemoryMiB(7, 4, 32, wide, 1) == cardBudgetMiB(6144) + 26 && fitSupersample(4, 7, 32, wide, 1, cardBudgetMiB(6144)) == 3);
        check(scaleMemoryMiB(7, 3, 32, wide, 1) + echoMemoryMiB(7, 3, 32, wide) <= cardBudgetMiB(6144));
        // The budget: none for an unknown size, a quarter and at least 1 GiB kept, and always 2 GiB.
        check(cardBudgetMiB(0) == -1 && cardBudgetMiB(-5) == -1 && cardBudgetMiB(512) == 2048);
        check(cardBudgetMiB(3072) == 2048 && cardBudgetMiB(8192) == 6144 && cardBudgetMiB(16304) == 12228);
        for (int64_t card = 1; card < 65536; card += 37) check(cardBudgetMiB(card) <= cardBudgetMiB(card + 37));
        // 2560x1440 on Auto with 4x and no multisampling stays 4x on a 16 GB card, at 16:9 and 4:3.
        check(multiplier(wide_target(2560, 1440), 2560, 1440, 32) == 7);
        check(fitSupersample(4, 7, 32, wide, 1, cardBudgetMiB(16304)) == 4);
        check(fitSupersample(4, 7, 32, narrow, 1, cardBudgetMiB(16304)) == 4);
        // 7x with 4x and 4x samples: 3x runs on 16 GB, 2x on a 6 GiB card, and 1x on 4 GiB.
        check(fitSupersample(4, 7, 32, narrow, 4, cardBudgetMiB(16304)) == 3);
        check(fitSupersample(4, 7, 32, narrow, 4, cardBudgetMiB(6144)) == 2);
        check(fitSupersample(4, 7, 32, narrow, 4, cardBudgetMiB(4096)) == 1);
        // Only supersampling gives way: when 1x does not fit either, 1x runs (and play logs it).
        const int64_t shared = cardBudgetMiB(1024);
        check(fitSupersample(4, 10, 32, wide, 8, shared) == 1 && scaleMemoryMiB(10, 1, 32, wide, 8) > shared);
        // An unknown card, and a scale of 0 (no window yet), keep the choice.
        check(fitSupersample(4, 7, 32, narrow, 8, -1) == 4 && fitSupersample(3, 0, 32, narrow, 8, 1) == 3);
        // A live change of the sample count: more samples first bring the targets to the factor that fits the new count,
        // then the new count comes. No step after the start is above the budget, unless 1x does not fit, and none is
        // above the start. Fewer samples keep the factor until after the new count. 7x with 4x chosen on a 4 GiB card:
        // 3x runs without multisampling, and 8x samples bring it to 1x before the 8x targets. On 16 GB, 4x samples at
        // 2560x1440 (16:9) bring 4x to 3x.
        check(fitSupersample(4, 7, 32, narrow, 1, cardBudgetMiB(4096)) == 3);
        check(factorBeforeSamples(4, 3, 7, 32, narrow, 1, 8, cardBudgetMiB(4096)) == 1);
        check(factorBeforeSamples(4, 1, 7, 32, narrow, 8, 1, cardBudgetMiB(4096)) == 1);
        check(factorBeforeSamples(4, 4, 7, 32, wide, 1, 4, cardBudgetMiB(16304)) == 3);
        for (int64_t card : {1024, 3072, 4096, 6144, 8192, 16304})
            for (int scale = 1; scale <= 12; ++scale)
                for (WideAspect shape : {narrow, wide})
                    for (int chosen = 1; chosen <= 4; ++chosen)
                        for (int from : {1, 2, 4, 8})
                            for (int to : {1, 2, 4, 8}) {
                                const int64_t budget = cardBudgetMiB(card);
                                const int running = fitSupersample(chosen, scale, 32, shape, from, budget);
                                const int before = factorBeforeSamples(chosen, running, scale, 32, shape, from, to, budget);
                                const int after = fitSupersample(chosen, scale, 32, shape, to, budget);
                                const int64_t start = scaleMemoryMiB(scale, running, 32, shape, from);
                                // The steps: the targets at before with the old count, then with the new count, then
                                // the factor that fits the new count.
                                const int64_t steps[3] = {scaleMemoryMiB(scale, before, 32, shape, from),
                                                          scaleMemoryMiB(scale, before, 32, shape, to),
                                                          scaleMemoryMiB(scale, after, 32, shape, to)};
                                check(before <= running && steps[0] <= start);
                                for (int64_t step : steps)
                                    check(step <= std::max(budget, start) ||
                                          (step == scaleMemoryMiB(scale, 1, 32, shape, to) && after == 1));
                                if (to <= from) check(before == running);
                                if (to > from) check(before == std::min(running, after));
                            }
        // The window became smaller while the menu was open. 2560x1440 at 4:3 on a 4 GiB card, 4x chosen,
        // 3x runs at the window's scale 7 (multiplier 21). Now the scale is 3, and 8x samples come: they must be made
        // at multiplier 9 (3x at scale 3), not at the 21 of the targets. Fewer samples, and a window that grew, keep the
        // targets' multiplier.
        check(fitSupersample(4, 7, 32, narrow, 1, cardBudgetMiB(4096)) == 3);
        check(multiplierBeforeSamples(21, 4, 3, 3, 32, narrow, 1, 8, cardBudgetMiB(4096)) == 9);
        check(scaleMemoryMiB(7, 3, 32, narrow, 8) > cardBudgetMiB(4096));
        check(multiplierBeforeSamples(21, 4, 3, 7, 32, narrow, 8, 1, cardBudgetMiB(4096)) == 21);
        check(multiplierBeforeSamples(6, 4, 2, 9, 32, narrow, 1, 2, cardBudgetMiB(16304)) == 6);
        // Also 16:9 at 2560x1440 on a 4 GiB card, 4x chosen, 3x runs at scale 7 (multiplier
        // 21). The window becomes 1 x 648 while the menu is open: the drawable has no height and scale 0. 8x samples
        // must still come at a multiplier that fits (7), with the last valid scale.
        {
            int last = 0;
            check(lastValidScale(0, last) == 0 && lastValidScale(7, last) == 7 && lastValidScale(0, last) == 7);
            check(lastValidScale(5, last) == 5 && last == 5);
            last = 7;
            check(fitSupersample(4, 7, 32, wide, 1, cardBudgetMiB(4096)) == 3);
            const int m = multiplierBeforeSamples(21, 4, 3, lastValidScale(0, last), 32, wide, 1, 8, cardBudgetMiB(4096));
            check(m == 7 && scaleMemoryMiB(7, 1, 32, wide, 8) <= cardBudgetMiB(4096));
            // The scale that inproc.cpp gives to the factor and to the live change: the same window
            // states through baseScale. A window without a scale keeps the last one, the next valid size counts at
            // once, 4:3 takes the scale of the window, and the player's resolution stays in any window.
            const WideAspect aspect = wide_target(2560, 1440);
            last = 0;
            check(baseScale(0, aspect, 1, 1, 648, 32, last) == 0);
            check(baseScale(0, aspect, 5, 2560, 1440, 32, last) == 7);
            const int scale = baseScale(0, aspect, 1, 1, 648, 32, last);
            check(scale == 7 && multiplierBeforeSamples(21, 4, 3, scale, 32, wide, 1, 8, cardBudgetMiB(4096)) == 7);
            check(baseScale(0, aspect, 3, 1152, 648, 32, last) == multiplier(aspect, 1152, 648, 32));
            check(baseScale(5, aspect, 1, 1, 648, 32, last) == 5 && last == multiplier(aspect, 1152, 648, 32));
            check(baseScale(0, {}, 4, 2560, 1440, 32, last) == 4 && last == 4);
        }
        // A larger window or more samples never give a larger factor.
        for (int scale = 1; scale < 32; ++scale)
            for (int samples : {1, 2, 4, 8})
                for (int64_t card : {2048, 4096, 8192, 16304})
                    check(fitSupersample(4, scale + 1, 32, wide, samples, cardBudgetMiB(card)) <=
                              fitSupersample(4, scale, 32, wide, samples, cardBudgetMiB(card)) &&
                          fitSupersample(4, scale, 32, wide, samples * 2, cardBudgetMiB(card)) <=
                              fitSupersample(4, scale, 32, wide, samples, cardBudgetMiB(card)));
    }
}

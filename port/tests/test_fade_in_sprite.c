/* effect_updateFadeInSprite reads and writes a ScreenSprite through a view. The sprite's fade length, fade rate, timer
   and alpha come after the EffectHeader, and the starting value of the timer follows the ScreenSprite. With the
   32-bit offsets, the view reads other fields at 64 bits. The 32-bit builds pass either way. */
#include <stdio.h>
#include <string.h>
#include "conker/effect.h"
#include "conker/sprite.h"

int main(void) {
    static const struct { s16 timer; u8 alpha; } steps[] = { { 100, 0 }, { 96, 100 }, { 91, 225 }, { 90, 255 }, { 50, 255 } };
    struct {
        ScreenSprite sprite;
        s16 duration;
    } tagged, wanted;
    int failed = 0;

    memset(&tagged, 0, sizeof(tagged));
    tagged.sprite.info.halfWidth = 16.0f;
    tagged.sprite.info.halfHeight = 16.0f;
    tagged.sprite.info.fadeStart = 10;
    tagged.sprite.info.fadeRate = 25;
    tagged.sprite.info.color1.alpha = 7;
    tagged.duration = 100;
    for (unsigned i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        tagged.sprite.info.timer = steps[i].timer;
        memcpy(&wanted, &tagged, sizeof(wanted));
        wanted.sprite.info.color1.alpha = steps[i].alpha;
        if (effect_updateFadeInSprite((FadeInSprite *)&tagged) != 1 || memcmp(&tagged, &wanted, sizeof(wanted)) != 0) {
            fprintf(stderr, "timer %d: alpha %d, expected %d%s\n", steps[i].timer, tagged.sprite.info.color1.alpha,
                    steps[i].alpha, tagged.sprite.info.color1.alpha == steps[i].alpha ? ", and another field changed" : "");
            failed = 1;
            memcpy(&tagged, &wanted, sizeof(tagged));
        }
    }
    return failed;
}

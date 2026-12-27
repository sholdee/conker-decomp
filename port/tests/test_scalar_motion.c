/* trail_integrateScalarMotion moves a quad particle (DefParticleHead) through a view: the height is def.pos.y, the
   acceleration and the speed are def.rot.x and def.rot.y, and the fade is def.scale.x and def.scale.y. With the
   32-bit offset, the view starts 0x10 bytes early at 64 bits. The 32-bit builds pass either way. */
#include <stdio.h>
#include <string.h>
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/trail.h"
#include "effects.h"

f32 gFrameDelta = 2.0f;

int main(void) {
    static DefParticleHead particle, wanted;

    particle.def.size.width = 20.0f;
    particle.def.size.height = 80.0f;
    particle.def.pos.x = 1.0f;
    particle.def.pos.y = 10.0f;
    particle.def.pos.z = 3.0f;
    particle.def.rot.x = -1.0f;
    particle.def.rot.y = 4.0f;
    particle.def.scale.x = 0.25f;
    particle.def.scale.y = 0.75f;
    particle.def.scale.z = 1.0f;
    memcpy(&wanted, &particle, sizeof(wanted));
    wanted.def.pos.y = 16.0f; /* 10 + (4 + 0.5 * -1 * 2) * 2 */
    wanted.def.rot.y = 2.0f;
    wanted.def.scale.y = 1.0f; /* 1.25, clamped */
    if (trail_integrateScalarMotion((TrailScalarMotion *)&particle) != 1 || memcmp(&particle, &wanted, sizeof(wanted)) != 0) {
        fprintf(stderr, "y %g speed %g fade %g quad height %g x %g, expected %g %g %g %g %g\n", (double)particle.def.pos.y,
                (double)particle.def.rot.y, (double)particle.def.scale.y, (double)particle.def.size.height,
                (double)particle.def.pos.x, (double)wanted.def.pos.y, (double)wanted.def.rot.y, (double)wanted.def.scale.y,
                (double)wanted.def.size.height, (double)wanted.def.pos.x);
        return 1;
    }
    return 0;
}

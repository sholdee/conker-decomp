#ifndef PORT_PLAY_RETICLE_H
#define PORT_PLAY_RETICLE_H

/*
 * The aiming dot: a small dot at the point that a shot hits, while the player aims and the game shows no sight
 * of its own. PORT_LIVE_DOT=1 turns it on. The launcher sets it only in ordinary RT64 play with the row "Aiming dot" on, and a
 * strict replay hides it (host_getenv). Without it, no code here does anything. It changes nothing in the game: a session with it and one without it have the same states. So it
 * is not part of the look record. No strict program compiles this file.
 */
#include "conker/collision.h"

/* collision_castRay without a trace in the game. The real one puts the vertices of the objects near the ray into blocks of
   the game's heap, keeps them for three frames, writes the bounds of their triangles and selects another map. Returns 0 without a hit in
   HIT if the ray needs more memory than there is for it. */
int port_rayCast(Actor *self, const Vec3f *from, const Vec3f *dir, f32 longest, RayHit *hit);

#endif

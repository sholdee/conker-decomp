#include <ultra64.h>
#include "structs.h"

/* A data-only unit (which of Rare's files defined it is not known): the .bss between
 * game/Script/ScriptInterp/scriptinterp and game/Sprite/SpriteRoutines/spriteroutines (17 units lie between them,
 * from game/Script/TaskExit/taskexit to game/Camera/LevelHookBarnInside/levelhookbarninside; none uses it).
 * The debug and ECTS builds have it in the same place. One of the 17 units, game/Particle/SmokeEmitter/smokeemitter.c,
 * calls trail_spawnNearCamera, the function that fills it; that does not show which unit defines it. */
CollisionHit gNearCameraFloorHit; /* the floor under the last spawn point of game/Effects/Trail/LevelStream/levelstream.c */
